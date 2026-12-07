#pragma once
// Tells EVO TV what is on air: POST {apiBase}/api/internal/now-airing with a bearer secret.
// Only called while OBS is streaming. Retries 2 s, 5 s, 15 s; the newest report wins.
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>

struct Settings;

class NowAiring : public QObject {
	Q_OBJECT
public:
	NowAiring(const Settings *settings, QObject *parent = nullptr);
	// startedAtMs: UTC epoch ms the program began; durationMs: planned length.
	void report(const QString &title, const QString &subtitle, qint64 startedAtMs, qint64 durationMs);
	// Re-send the last report (used when streaming starts).
	void resend();
	bool hasLast() const { return m_hasLast; }

private:
	void attempt();
	QJsonObject m_payload;
	bool m_hasLast = false;
	int m_try = 0;
	quint64 m_generation = 0;
	QTimer m_retry;
	QNetworkAccessManager m_net;
	const Settings *m_settings;
};
