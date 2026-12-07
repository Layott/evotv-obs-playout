// EVO TV Playout: runs the EVO TV channel from a hand-set dated schedule inside OBS.
#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>
#include <util/platform.h>

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include "now-airing.hpp"
#include "playout-dock.hpp"
#include "playout-engine.hpp"
#include "rundown.hpp"
#include "settings.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

namespace {
struct Plugin {
	Settings settings;
	Rundown *rundown = nullptr;
	NowAiring *nowAiring = nullptr;
	PlayoutEngine *engine = nullptr;
	PlayoutDock *dock = nullptr;
	QTimer *saveTimer = nullptr;
	QString rundownPath, settingsPath;
	bool dockMade = false;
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
	QString err;
	if (!g->rundown->save(g->rundownPath, &err))
		blog(LOG_ERROR, "[evotv-playout] could not save the rundown: %s", err.toUtf8().constData());
}

void makeDock()
{
	if (g->dockMade)
		return;
	g->dockMade = true;
	g->dock = new PlayoutDock(g->rundown, &g->settings, g->engine);
	obs_frontend_add_dock_by_id("evotv-playout", "EVO TV Playout", g->dock);
	QObject::connect(g->dock, &PlayoutDock::settingsChanged, g->dock, []() {
		g->settings.save(g->settingsPath);
		g->engine->applyFiller();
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
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
		g->engine->onStreamingStarted();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		g->engine->restart();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		g->engine->shutdown();
		saveRundown();
		g->settings.save(g->settingsPath);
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
	g->rundown = new Rundown();
	QString err;
	if (!g->rundown->load(g->rundownPath, &err))
		blog(LOG_ERROR, "[evotv-playout] could not read the rundown: %s", err.toUtf8().constData());
	g->rundown->prune(QDateTime::currentMSecsSinceEpoch() - qint64(60) * 24 * 3600 * 1000);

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
