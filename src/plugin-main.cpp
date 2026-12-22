// EVO TV Playout: runs the EVO TV channel from a hand-set dated schedule inside OBS.
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QCoreApplication>
#include <QFileInfo>
#include <QSslSocket>
#include <QMessageBox>
#include <QTimer>

#include "clock-check.hpp"
#include "dialogs.hpp"
#include "library-service.hpp"
#include "media-probe.hpp"
#include "sync-service.hpp"
#include "now-airing.hpp"
#include "playout-dock.hpp"
#include "playout-engine.hpp"
#include "publisher.hpp"
#include "rundown.hpp"
#include "settings.hpp"
#include "startup.hpp"
#include "updater.hpp"

OBS_DECLARE_MODULE()

namespace {
constexpr int kMaxCrashStreak = 3; // restarts after an unclean stop in a row before the plugin gives up
constexpr int kStableMinutes = 10; // streaming this long counts as "stayed up"
struct Plugin {
	Settings settings;
	Rundown *rundown = nullptr;
	NowAiring *nowAiring = nullptr;
	PublishStatus *publishStatus = nullptr;
	Publisher *publisher = nullptr;
	LibraryService *library = nullptr;
	SyncService *sync = nullptr;
	PlayoutEngine *engine = nullptr;
	PlayoutDock *dock = nullptr;
	ClockCheck *clock = nullptr;
	Updater *updater = nullptr;
	bool endedWhileStreaming = false; // settings.wasStreaming as it was when OBS started: an unclean stop
	bool recovering = false;          // we are starting the stream again after such a stop
	int recoverTries = 0;
	QTimer *recoverTimer = nullptr;
	QTimer *stableTimer = nullptr; // streaming stayed up long enough: the crash streak is over
	QTimer *saveTimer = nullptr;
	QTimer *lengthTimer = nullptr;
	QSet<QString> lengthReading; // items whose length is being read right now
	QHash<QString, QPair<int, qint64>> lengthWait; // item: tries so far, when to try again
	QString rundownPath, settingsPath;
	bool dockMade = false;
	bool blockSave = false; // the rundown file could not be read or set aside: never overwrite it
	QString notice;         // shown to the operator once, when the dock is made
};
Plugin *g = nullptr;

QString configPath(const char *name)
{
	char *p = obs_module_config_path(name);
	QString s = p ? QString::fromUtf8(p) : QString();
	bfree(p);
	return s;
}

void saveRundown()
{
	if (!g)
		return;
	if (g->blockSave)
		return;
	QString err;
	if (!g->rundown->save(g->rundownPath, &err))
		blog(LOG_ERROR, "[evotv-playout] could not save the rundown: %s", err.toUtf8().constData());
}

// Load the rundown without ever losing it. A file that cannot be parsed is moved aside (never
// overwritten), the last good copy (.bak) is tried, and the operator is told in the dock.
void loadRundownSafely()
{
	QString err;
	if (g->rundown->load(g->rundownPath, &err)) {
		g->rundown->prune(QDateTime::currentMSecsSinceEpoch() - qint64(60) * 24 * 3600 * 1000);
		return;
	}
	blog(LOG_ERROR, "[evotv-playout] could not read the rundown: %s", err.toUtf8().constData());
	const QString aside = g->rundownPath + ".corrupt-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss");
	const QString gap = QString("\n\n");
	if (!QFile::rename(g->rundownPath, aside)) {
		// Cannot set it aside: do not write over it either. Saving is off until OBS restarts.
		g->blockSave = true;
		g->notice = "The rundown file could not be read (" + err + ") and could not be moved aside." + gap +
			    QDir::toNativeSeparators(g->rundownPath) + gap +
			    "The schedule shown is empty and nothing will be saved until you fix the file and restart OBS.";
		return;
	}
	blog(LOG_WARNING, "[evotv-playout] unreadable rundown kept as %s", aside.toUtf8().constData());
	QString bakErr;
	const QString bak = g->rundownPath + ".bak";
	if (QFile::exists(bak) && g->rundown->load(bak, &bakErr)) {
		g->rundown->prune(QDateTime::currentMSecsSinceEpoch() - qint64(60) * 24 * 3600 * 1000);
		g->notice = "The saved schedule could not be read (" + err + ")." + gap +
			    "The previous copy was loaded instead, so the last few changes may be missing." + gap +
			    "The unreadable file was kept as: " + QDir::toNativeSeparators(aside);
		return;
	}
	g->notice = "The saved schedule could not be read (" + err + ") and there is no earlier copy." + gap +
		    "The schedule is empty. The unreadable file was kept as: " + QDir::toNativeSeparators(aside);
}

void saveSettings()
{
	if (g)
		g->settings.save(g->settingsPath);
}

// "Open OBS when Windows starts": keep the per-user Startup shortcut in step with the setting.
// EVOTV_STARTUP_DRYRUN=1 only logs what would be written (used when testing on a machine whose
// real startup entries must not change); EVOTV_STARTUP_DIR redirects the shortcut to a temp folder.
void applyStartupShortcut()
{
	if (!g)
		return;
	const bool dry = qEnvironmentVariableIntValue("EVOTV_STARTUP_DRYRUN") != 0;
	QString what;
	// --startstreaming only while automation is on: with automation off nothing would be on air.
	const bool ok = StartupShortcut::apply(g->settings.startWithWindows, g->settings.restartAfterCrash && g->settings.automation, dry, &what);
	blog(ok ? LOG_INFO : LOG_WARNING, "[evotv-playout] %s", what.toUtf8().constData());
}

// OBS was streaming when it last stopped without a clean stop. Once automation has taken the
// current item (the clock says where the program is), start streaming again. The network may not
// be up yet after a reboot, so try again every 15 seconds for about 5 minutes.
void recoverStreamingTick()
{
	if (!g || !g->recovering)
		return;
	if (!g->settings.restartAfterCrash || !g->engine->automationOn()) {
		blog(LOG_INFO, "[evotv-playout] not restarting the stream: %s",
		     g->settings.restartAfterCrash ? "automation is off" : "the setting is off");
		g->recovering = false;
		return;
	}
	if (obs_frontend_streaming_active()) { // started by --startstreaming or by hand
		blog(LOG_INFO, "[evotv-playout] stream already running, nothing to restart");
		g->recovering = false;
		return;
	}
	if (++g->recoverTries > 20) {
		blog(LOG_WARNING, "[evotv-playout] could not restart the stream after 20 tries, giving up");
		g->recovering = false;
		return;
	}
	if (g->recoverTries == 1) { // count one restart per unclean stop, however many tries the network needs
		g->settings.crashStreak++;
		saveSettings();
	}
	blog(LOG_INFO, "[evotv-playout] restarting the stream after an unclean stop (try %d, restart %d in a row)", g->recoverTries,
	     g->settings.crashStreak);
	obs_frontend_streaming_start();
	g->recoverTimer->start(15000);
}

void makeDock()
{
	if (g->dockMade)
		return;
	g->dockMade = true;
	g->dock = new PlayoutDock(g->rundown, &g->settings, g->engine, g->clock, g->publishStatus, g->updater);
	QObject::connect(g->dock, &PlayoutDock::gapMinutesChanged, g->dock, []() { saveSettings(); });
	obs_frontend_add_dock_by_id("evotv-playout", "EVO TV Playout", g->dock);
	QObject::connect(g->dock, &PlayoutDock::settingsChanged, g->dock, []() {
		saveSettings();
		g->engine->applyFiller();
		applyStartupShortcut();
		g->clock->checkNow();
		g->library->settingsChanged();
		g->sync->settingsChanged();
		g->publisher->publishNow();
		g->nowAiring->resend();
	});
	if (auto *act = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("EVO TV Playout settings")))
		QObject::connect(act, &QAction::triggered, g->dock, [] { g->dock->openSettings(); });
}

void showNotice()
{
	if (!g->dock || g->notice.isEmpty())
		return;
	const QString msg = g->notice;
	g->notice.clear();
	QTimer::singleShot(0, g->dock, [msg] { QMessageBox::warning(g->dock, "EVO TV Playout", msg); });
}

// Items with no length (the file could not be read when it was added) are read again until it can.
void readMissingLengths()
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	for (const Item &it : g->rundown->lengthsToRead()) {
		if (g->lengthReading.contains(it.id))
			continue;
		// A file that stays unreadable, or on a share that is gone, is asked about less and less often.
		QPair<int, qint64> &wait = g->lengthWait[it.id];
		if (now < wait.second)
			continue;
		wait.second = now + Rundown::retryGapMs(wait.first++, 5000, 60000);
		if (!QFileInfo::exists(it.path))
			continue;
		g->lengthReading.insert(it.id);
		const QString id = it.id;
		MediaProbe::probe(it.path, g->lengthTimer, [id](qint64 ms) {
			if (!g)
				return;
			g->lengthReading.remove(id);
			if (g->rundown->fillLength(id, ms))
				blog(LOG_INFO, "[evotv-playout] length read item=%s length=%lld", id.toUtf8().constData(),
				     static_cast<long long>(ms));
		});
	}
}

void onFrontendEvent(enum obs_frontend_event e, void *)
{
	if (!g)
		return;
	switch (e) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		makeDock();
		showNotice();
		readMissingLengths();
		g->lengthTimer->start();
		if (g->settings.automation)
			g->engine->setAutomation(true);
		else
			g->engine->quiesce();
		applyStartupShortcut();
		g->clock->start();
		g->publisher->start();
		g->library->start();
		g->sync->start();
		g->updater->start();
		if (g->endedWhileStreaming && g->settings.restartAfterCrash) {
			blog(LOG_INFO, "[evotv-playout] the last session ended while streaming (no clean stop)");
			if (g->settings.crashStreak >= kMaxCrashStreak) {
				// OBS keeps dying within minutes of streaming: do not start it again and again.
				blog(LOG_WARNING, "[evotv-playout] not restarting the stream: %d restarts in a row did not stay up for %d minutes",
				     g->settings.crashStreak, kStableMinutes);
				auto *box = new QMessageBox(QMessageBox::Warning, "EVO TV Playout",
							    QString("OBS stopped while streaming %1 times in a row without staying up for %2 minutes, so the "
								    "stream was not started again by itself.\n\nCheck the OBS log, then start streaming by hand. "
								    "The counter resets once streaming has stayed up for %2 minutes or you stop it yourself.")
								    .arg(g->settings.crashStreak)
								    .arg(kStableMinutes),
							    QMessageBox::Ok, g->dock);
				box->setAttribute(Qt::WA_DeleteOnClose);
				box->setWindowModality(Qt::NonModal); // never blocks OBS from closing
				box->show();
			} else {
				g->recovering = true;
				g->recoverTries = 0;
				g->recoverTimer->start(2000); // let the first take settle, then start streaming
			}
		}
		break;
	case OBS_FRONTEND_EVENT_PREVIEW_SCENE_CHANGED:
	case OBS_FRONTEND_EVENT_STUDIO_MODE_ENABLED:
		g->engine->keepPreviewOffPlayout();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGING:
		g->engine->suspend();
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
		g->recovering = false;
		g->recoverTimer->stop();
		g->settings.wasStreaming = true; // cleared again by a clean stop or exit
		saveSettings();
		g->stableTimer->start(kStableMinutes * 60 * 1000);
		blog(LOG_INFO, "[evotv-playout] streaming started at %lld", static_cast<long long>(QDateTime::currentMSecsSinceEpoch()));
		g->engine->onStreamingStarted();
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
		// A failed start while we are recovering must not forget that the stream should be on.
		g->stableTimer->stop();
		if (!g->recovering) {
			g->settings.wasStreaming = false;
			g->settings.crashStreak = 0; // the operator stopped it: a fresh start
			saveSettings();
		}
		blog(LOG_INFO, "[evotv-playout] streaming stopped at %lld", static_cast<long long>(QDateTime::currentMSecsSinceEpoch()));
		g->nowAiring->reportOffAir();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		g->engine->restart();
		g->library->scenesChanged();
		break;
	case OBS_FRONTEND_EVENT_SCENE_LIST_CHANGED:
		g->library->scenesChanged();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		if (obs_frontend_streaming_active()) { // no "streaming stopped" event reaches us at exit: say off air now, wait at most 1 s
			g->nowAiring->reportOffAir();
			g->nowAiring->waitOffAir(1000);
		}
		g->engine->shutdown();
		g->lengthTimer->stop();
		g->updater->shutdown();
		g->library->shutdown(); // a scan thread must not outlive the plugin
		saveRundown();
		g->sync->saveAll();
		g->settings.wasStreaming = false; // a clean exit: not a crash
		g->settings.crashStreak = 0;
		g->stableTimer->stop();
		g->recovering = false;
		saveSettings();
		break;
	default:
		break;
	}
}
} // namespace

// OBS ships Qt without its TLS plugins (OBS's own downloads use libcurl), so Qt networking had no TLS backend and every
// https request failed with "TLS initialization failed" (seen 8 December 2026 on the first real https://api.evotv.co
// connection; every earlier test ran over plain http to a local server). The plugin carries Qt's Windows backend
// (qschannelbackend.dll from obs-deps-qt6-2025-07-11, the Qt that OBS is built with) in its data folder under
// qt-plugins/tls, and adds that folder to Qt's plugin path before any network use.
static void addTlsBackend()
{
	if (char *dir = obs_module_file("qt-plugins")) {
		QCoreApplication::addLibraryPath(QString::fromUtf8(dir));
		bfree(dir);
	}
	const QStringList backends = QSslSocket::availableBackends();
	blog(QSslSocket::supportsSsl() ? LOG_INFO : LOG_WARNING, "[evotv-playout] tls backends=%s active=%s supports=%d",
	     backends.join(",").toUtf8().constData(), QSslSocket::activeBackend().toUtf8().constData(), QSslSocket::supportsSsl() ? 1 : 0);
}

bool obs_module_load(void)
{
	addTlsBackend();
	g = new Plugin;
	g->rundownPath = configPath("rundown.json");
	g->settingsPath = configPath("settings.json");
	os_mkdirs(QFileInfo(g->rundownPath).absolutePath().toUtf8().constData());

	g->settings.load(g->settingsPath);
	if (g->settings.migratedFromV1) {
		// The v0.1.0 connection becomes one legacy destination; write the new file now (the old one is kept as .v0.1.0.bak).
		blog(LOG_INFO, "[evotv-playout] settings from v0.1.0 migrated: the EVO TV connection is now the destination \"%s\"",
		     g->settings.destinations.isEmpty() ? "" : g->settings.destinations[0].name.toUtf8().constData());
		g->settings.save(g->settingsPath);
	}
	g->endedWhileStreaming = g->settings.wasStreaming;
	g->rundown = new Rundown();
	loadRundownSafely();

	g->clock = new ClockCheck(&g->settings);
	g->recoverTimer = new QTimer;
	g->recoverTimer->setSingleShot(true);
	QObject::connect(g->recoverTimer, &QTimer::timeout, [] { recoverStreamingTick(); });
	g->stableTimer = new QTimer;
	g->stableTimer->setSingleShot(true);
	QObject::connect(g->stableTimer, &QTimer::timeout, [] {
		if (g->settings.crashStreak != 0) {
			g->settings.crashStreak = 0;
			saveSettings();
		}
	});
	g->publishStatus = new PublishStatus;
	g->nowAiring = new NowAiring(&g->settings, g->publishStatus, g->rundown);
	g->publisher = new Publisher(g->rundown, &g->settings, g->publishStatus);
	g->library = new LibraryService(&g->settings, g->publishStatus, [] { return liveSceneNames(); }, configPath("library-cache.json"));
	g->sync = new SyncService(g->rundown, &g->settings, g->publishStatus, g->library, QFileInfo(g->rundownPath).absolutePath(),
				  [] { saveRundown(); });
	QObject::connect(g->library, &LibraryService::indexChanged, g->sync, [] { g->sync->libraryChanged(); });
	QObject::connect(g->library, &LibraryService::accepted, g->sync, [](const QString &id) { g->sync->libraryAccepted(id); });
	g->engine = new PlayoutEngine(g->rundown, &g->settings, g->nowAiring);
	g->updater = new Updater(QFileInfo(g->rundownPath).absolutePath());

	g->saveTimer = new QTimer;
	g->saveTimer->setSingleShot(true);
	g->saveTimer->setInterval(300);
	QObject::connect(g->saveTimer, &QTimer::timeout, [] { saveRundown(); });
	QObject::connect(g->rundown, &Rundown::changed, g->saveTimer, [] { g->saveTimer->start(); });
	QObject::connect(g->rundown, &Rundown::changed, g->publisher, [] { g->publisher->requestPublish(); });
	QObject::connect(g->rundown, &Rundown::changed, g->sync, [] { g->sync->rundownChanged(); });
	QObject::connect(g->engine, &PlayoutEngine::automationChanged, g->engine, [](bool on) {
		g->settings.automation = on;
		g->settings.save(g->settingsPath);
		if (g->settings.startWithWindows)
			applyStartupShortcut(); // the shortcut's --startstreaming follows the automation switch
	});

	g->lengthTimer = new QTimer;
	g->lengthTimer->setInterval(5000);
	QObject::connect(g->lengthTimer, &QTimer::timeout, [] { readMissingLengths(); });

	obs_frontend_add_event_callback(onFrontendEvent, nullptr);
	// The dock is made while OBS loads its modules: OBS puts its docks back where they were right after that, and a
	// dock added later (at "finished loading") is never put back, so it came up hidden on every start.
	makeDock();
	blog(LOG_INFO, "[evotv-playout] loaded version %s", PLUGIN_VERSION);
	{
		int keys = 0;
		for (const Destination &d : g->settings.destinations)
			keys += d.key().isEmpty() ? 0 : 1; // a key that still decrypts on this PC (the key itself is never logged)
		blog(LOG_INFO, "[evotv-playout] schedule has %d programmes; %d destinations, %d with a readable key", int(g->rundown->all().size()),
		     int(g->settings.destinations.size()), keys);
	}
	return true;
}

void obs_module_unload(void)
{
	if (!g)
		return;
	obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
	g->engine->shutdown();
	if (g->updater)
		g->updater->shutdown();
	if (g->library)
		g->library->shutdown();
	saveRundown();
	if (g->sync)
		g->sync->saveAll();
	blog(LOG_INFO, "[evotv-playout] unloaded");
}

const char *obs_module_name(void)
{
	return "EVO TV Playout";
}

const char *obs_module_description(void)
{
	return "Runs the EVO TV channel from a hand-set dated schedule inside OBS.";
}
