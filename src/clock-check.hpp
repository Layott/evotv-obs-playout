#pragma once
// Compares the PC clock with internet time: the HTTP Date header of the configured EVO TV address.
// Never changes the system clock; it only reports.
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <cstdlib>

struct Settings;

class ClockCheck : public QObject {
	Q_OBJECT
public:
	static constexpr qint64 kWarnMs = 2000;

	explicit ClockCheck(const Settings *settings, QObject *parent = nullptr);
	void start();         // check now, then every 30 minutes
	void checkNow();
	bool known() const { return m_known; }
	qint64 offsetMs() const { return m_offsetMs; } // PC minus internet, positive = the PC is ahead
	bool tooFar() const { return m_known && std::llabs(m_offsetMs) > kWarnMs; }
	static QString message(qint64 offsetMs); // "PC clock is 7 s off. Turn on Set time automatically in Windows."
	// Parse an HTTP Date header ("Mon, 07 Dec 2026 12:00:00 GMT") to UTC ms, -1 when it is not one.
	static qint64 parseHttpDate(const QByteArray &value);

signals:
	void updated();

private:
	const Settings *m_settings;
	QNetworkAccessManager m_net;
	QTimer m_timer;
	bool m_known = false;
	qint64 m_offsetMs = 0;
	bool m_busy = false;
};
