#pragma once
// Plugin settings, saved as settings.json next to the rundown. The secret is kept DPAPI encrypted.
#include <QString>

struct Settings {
	QString fillerPath;
	QString fillerTitle = "EVO TV";
	QString apiBase = "https://api.evotv.co";
	QString streamId;
	QString secretEnc; // base64 DPAPI blob, never plain text
	bool report = true;
	bool automation = false;
	// Recovery (inbox 5)
	bool restartAfterCrash = true;  // start streaming again when OBS was streaming at an unclean stop
	bool startWithWindows = false;  // per-user Startup shortcut to the OBS that loaded the plugin
	bool wasStreaming = false;      // set when streaming starts, cleared by a clean stop or exit
	int crashStreak = 0;            // restarts after an unclean stop that did not stay up for 10 minutes
	// Calendar: a gap between two items counts when it lasts at least this many minutes
	int gapMinutes = 5;

	QString secret() const;           // decrypted on demand
	void setSecret(const QString &s); // encrypts

	bool load(const QString &path);
	bool save(const QString &path) const;
};
