// EVO TV Playout: runs the EVO TV channel from a hand-set dated schedule inside OBS.
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QTimer>

#include "clock-check.hpp"
#include "now-airing.hpp"
#include "playout-dock.hpp"
#include "playout-engine.hpp"
#include "rundown.hpp"
#include "settings.hpp"
#include "startup.hpp"

OBS_DECLARE_MODULE()

namespace {
struct Plugin {
	Settings settings;
	Rundown *rundown = nullptr;
	NowAiring *nowAiring = nullptr;
	PlayoutEngine *engine = nullptr;
	PlayoutDock *dock = nullptr;
	ClockCheck *clock = nullptr;
	bool endedWhileStreaming = false; // settings.wasStreaming as it was when OBS started: an unclean stop
	bool recovering = false;          // we are starting the stream again after such a stop
	int recoverTries = 0;
	QTimer *recoverTimer = nullptr;
	QTimer *saveTimer = nullptr;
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
	const bool ok = StartupShortcut::apply(g->settings.startWithWindows, g->settings.restartAfterCrash, dry, &what);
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
	blog(LOG_INFO, "[evotv-playout] restarting the stream after an unclean stop (try %d)", g->recoverTries);
	obs_frontend_streaming_start();
	g->recoverTimer->start(15000);
}

void makeDock()
{
	if (g->dockMade)
		return;
	g->dockMade = true;
	g->dock = new PlayoutDock(g->rundown, &g->settings, g->engine, g->clock);
	if (!g->notice.isEmpty()) {
		const QString msg = g->notice;
		g->notice.clear();
		QTimer::singleShot(0, g->dock, [msg] { QMessageBox::warning(g->dock, "EVO TV Playout", msg); });
	}
	QObject::connect(g->dock, &PlayoutDock::gapMinutesChanged, g->dock, []() { saveSettings(); });
	obs_frontend_add_dock_by_id("evotv-playout", "EVO TV Playout", g->dock);
	QObject::connect(g->dock, &PlayoutDock::settingsChanged, g->dock, []() {
		saveSettings();
		g->engine->applyFiller();
		applyStartupShortcut();
		g->clock->checkNow();
	});
	if (auto *act = static_cast<QAction *>(obs_frontend_add_tools_menu_qaction("EVO TV Playout settings")))
		QObject::connect(act, &QAction::triggered, g->dock, [] { g->dock->openSettings(); });
}

void onFrontendEvent(enum obs_frontend_event e, void *)
{
	if (!g)
		return;
	switch (e) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		makeDock();
		if (g->settings.automation)
			g->engine->setAutomation(true);
		else
			g->engine->quiesce();
		applyStartupShortcut();
		g->clock->start();
		if (g->endedWhileStreaming && g->settings.restartAfterCrash) {
			blog(LOG_INFO, "[evotv-playout] the last session ended while streaming (no clean stop)");
			g->recovering = true;
			g->recoverTries = 0;
			g->recoverTimer->start(2000); // let the first take settle, then start streaming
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
		blog(LOG_INFO, "[evotv-playout] streaming started at %lld", static_cast<long long>(QDateTime::currentMSecsSinceEpoch()));
		g->engine->onStreamingStarted();
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
		// A failed start while we are recovering must not forget that the stream should be on.
		if (!g->recovering) {
			g->settings.wasStreaming = false;
			saveSettings();
		}
		blog(LOG_INFO, "[evotv-playout] streaming stopped at %lld", static_cast<long long>(QDateTime::currentMSecsSinceEpoch()));
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		g->engine->restart();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		g->engine->shutdown();
		saveRundown();
		g->settings.wasStreaming = false; // a clean exit: not a crash
		g->recovering = false;
		saveSettings();
		break;
	default:
		break;
	}
}
} // namespace

bool obs_module_load(void)
{
	g = new Plugin;
	g->rundownPath = configPath("rundown.json");
	g->settingsPath = configPath("settings.json");
	os_mkdirs(QFileInfo(g->rundownPath).absolutePath().toUtf8().constData());

	g->settings.load(g->settingsPath);
	g->endedWhileStreaming = g->settings.wasStreaming;
	g->rundown = new Rundown();
	loadRundownSafely();

	g->clock = new ClockCheck(&g->settings);
	g->recoverTimer = new QTimer;
	g->recoverTimer->setSingleShot(true);
	QObject::connect(g->recoverTimer, &QTimer::timeout, [] { recoverStreamingTick(); });
	g->nowAiring = new NowAiring(&g->settings);
	g->engine = new PlayoutEngine(g->rundown, &g->settings, g->nowAiring);

	g->saveTimer = new QTimer;
	g->saveTimer->setSingleShot(true);
	g->saveTimer->setInterval(300);
	QObject::connect(g->saveTimer, &QTimer::timeout, [] { saveRundown(); });
	QObject::connect(g->rundown, &Rundown::changed, g->saveTimer, [] { g->saveTimer->start(); });
	QObject::connect(g->engine, &PlayoutEngine::automationChanged, g->engine, [](bool on) {
		g->settings.automation = on;
		g->settings.save(g->settingsPath);
	});

	obs_frontend_add_event_callback(onFrontendEvent, nullptr);
	blog(LOG_INFO, "[evotv-playout] loaded version %s", PLUGIN_VERSION);
	return true;
}

void obs_module_unload(void)
{
	if (!g)
		return;
	obs_frontend_remove_event_callback(onFrontendEvent, nullptr);
	g->engine->shutdown();
	saveRundown();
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
