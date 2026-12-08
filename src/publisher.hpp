#pragma once
// Publishes the schedule to every enabled destination (POST /api/playout/v1/schedule) and writes the XMLTV
// file. Triggers: any rundown change (debounced 5 s), start, every 10 minutes, settings changed. A newer
// publish replaces an older one still waiting to retry. Reads the Rundown, never writes it.
#include "publish-core.hpp"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>

struct Settings;
class Rundown;

// What the dock shows per destination. Owned by the plugin, written by Publisher and NowAiring.
class PublishStatus : public QObject {
	Q_OBJECT
public:
	struct Line {
		QString schedule;
		QString now;
		bool scheduleOk = true;
		bool nowOk = true;
	};
	void setSchedule(const QString &id, const QString &text, bool ok);
	void setNow(const QString &id, const QString &text, bool ok);
	Line line(const QString &id) const { return m_lines.value(id); }
	void forget(const QString &id) { m_lines.remove(id); emit changed(); }

signals:
	void changed();

private:
	QHash<QString, Line> m_lines;
};

class Publisher : public QObject {
	Q_OBJECT
public:
	Publisher(Rundown *rd, Settings *settings, PublishStatus *status, QObject *parent = nullptr);
	void start();          // first publish shortly after OBS finished loading, then every 10 minutes
	void requestPublish(); // a rundown change: publish in 5 s unless another change moves it
	void publishNow();     // settings changed
	static constexpr int kDebounceMs = 5000;
	static constexpr int kEveryMs = 10 * 60 * 1000;

private:
	struct Job {
		quint64 gen = 0;
		QList<QByteArray> bodies;
		int next = 0;
		int attempt = 0;
		QTimer *retry = nullptr;
	};
	void run();
	void sendNext(const QString &destId);
	void writeXmltv();
	QString generator() const;

	Rundown *m_rd;
	Settings *m_settings;
	PublishStatus *m_status;
	QNetworkAccessManager m_net;
	QHash<QString, Job> m_jobs;
	QTimer m_debounce, m_every;
	quint64 m_gen = 0;
};
