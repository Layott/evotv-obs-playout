#pragma once
// Plugin settings, saved as settings.json next to the rundown. Every API key is kept DPAPI encrypted.
#include <QJsonObject>
#include <QList>
#include <QString>

// One website the schedule and "now airing" are sent to. Any site that follows docs/PLAYOUT-API.md works.
// A legacy destination is the v0.1.0 single EVO TV setting carried over: it only reports now airing,
// to the old endpoint, exactly as before.
struct Destination {
	QString id;
	QString name;
	QString baseUrl; // https, or http for localhost only (not enforced for a legacy destination)
	QString keyEnc;  // base64 DPAPI blob, never plain text
	QString keyLast4; // shown in the dialog so the operator can tell keys apart
	bool enabled = true;
	bool sendSchedule = true;
	bool sendNowAiring = true;
	int daysAhead = 14; // 1 to 62
	bool legacy = false;
	QString legacyStreamId; // legacy only

	QString key() const;           // decrypted on demand
	void setKey(const QString &k); // encrypts, remembers the last 4
	static constexpr int kMaxDays = 62;
	static constexpr int kDefaultDays = 14;
};

struct Settings {
	QString fillerPath;
	QString fillerTitle = "EVO TV";
	QList<Destination> destinations;
	bool automation = false;
	// Recovery (inbox 5)
	bool restartAfterCrash = true;  // start streaming again when OBS was streaming at an unclean stop
	bool startWithWindows = false;  // per-user Startup shortcut to the OBS that loaded the plugin
	bool wasStreaming = false;      // set when streaming starts, cleared by a clean stop or exit
	int crashStreak = 0;            // restarts after an unclean stop that did not stay up for 10 minutes
	// Calendar: a gap between two items counts when it lasts at least this many minutes
	int gapMinutes = 5;
	// XMLTV file export (inbox 12): written on the same triggers as the publishing
	bool xmltvOn = false;
	QString xmltvFolder;
	QString xmltvChannel = "EVO TV";
	int xmltvDays = Destination::kDefaultDays;
	bool migratedFromV1 = false; // set by load(): the file was a v0.1.0 file and has been converted in memory

	// The address the PC clock check uses: the first enabled destination.
	QString clockBase() const;
	int indexOfId(const QString &id) const;

	// Reads the JSON of settings.json. A file with no "destinations" is a v0.1.0 file: its single
	// apiBase / streamId / secretDpapi / report setting becomes one legacy destination (migrated is set).
	bool fromJson(const QJsonObject &o, bool *migrated = nullptr);
	QJsonObject toJson() const;

	bool load(const QString &path);
	bool save(const QString &path) const;
};
