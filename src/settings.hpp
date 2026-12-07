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

	QString secret() const;           // decrypted on demand
	void setSecret(const QString &s); // encrypts

	bool load(const QString &path);
	bool save(const QString &path) const;
};
