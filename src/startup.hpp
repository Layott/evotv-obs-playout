#pragma once
// "Open OBS when Windows starts": a per-user Startup folder shortcut to the OBS that loaded the plugin.
// No admin rights, no registry, no scheduled task. Only this plugin's own named shortcut is ever
// created or removed.
#include <QString>

namespace StartupShortcut {
struct Spec {
	QString linkPath;  // where the .lnk goes
	QString target;    // the OBS executable that loaded the plugin
	QString arguments; // command line of the shortcut
	QString workDir;   // OBS must start in its own bin folder
};

// The Startup folder of the current user, or the folder in EVOTV_STARTUP_DIR when that is set
// (tests write there so the real Startup folder is never touched).
QString startupDir();
// What the shortcut would be. startStreaming adds --startstreaming.
Spec spec(bool startStreaming);
// Create (enable) or remove (disable) the shortcut. Returns a one line description for the log.
// dryRun: only describe, write nothing.
bool apply(bool enable, bool startStreaming, bool dryRun, QString *what);
} // namespace StartupShortcut
