#pragma once
// Tells every enabled destination what is on air. A normal destination gets POST {base}/api/playout/v1/now-airing
// (docs/PLAYOUT-API.md); a legacy destination (the v0.1.0 EVO TV setting) keeps getting POST
// {base}/api/internal/now-airing with the old body, exactly as before. Only while OBS is streaming.
// Retries per destination; the newest report wins.
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>

struct Settings;
struct Destination;
class PublishStatus;
class Rundown;

class NowAiring : public QObject {
	Q_OBJECT
public:
	NowAiring(const Settings *settings, PublishStatus *status, const Rundown *rd, QObject *parent = nullptr);
	// startedAtMs: UTC epoch ms the program began; durationMs: planned length (0 = not known, as for the filler).
	void report(const QString &title, const QString &subtitle, qint64 startedAtMs, qint64 durationMs, const QString &itemId = QString(),
		    bool live = false);
	// Re-send the last report (used when streaming starts).
	void resend();
	// Streaming stopped: tell the (non legacy) destinations the channel is off air, once.
	void reportOffAir();
	// At exit: wait (event loop running) up to maxMs for the off air messages to leave. True when none are left in flight.
	bool waitOffAir(int maxMs);
	bool hasLast() const { return m_hasLast; }

private:
	struct Pending {
		quint64 gen = 0;
		int tries = 0;
		QByteArray body;
		bool needStreaming = true;
		QTimer *timer = nullptr;
	};
	void sendAll();
	void attempt(const QString &destId);
	QByteArray bodyFor(const Destination &d) const;

	struct Last {
		QString title, subtitle, itemId;
		qint64 startedAtMs = 0, durationMs = 0;
		bool live = false;
	} m_last;
	bool m_hasLast = false;
	quint64 m_generation = 0;
	int m_offInFlight = 0;
	QHash<QString, Pending> m_pending;
	QNetworkAccessManager m_net;
	const Settings *m_settings;
	PublishStatus *m_status;
	const Rundown *m_rd;
};
