#include "clock-check.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QLocale>
#include <QTimeZone>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <obs-module.h>

ClockCheck::ClockCheck(const Settings *settings, QObject *parent) : QObject(parent), m_settings(settings)
{
	m_timer.setInterval(30 * 60 * 1000);
	connect(&m_timer, &QTimer::timeout, this, &ClockCheck::checkNow);
	m_net.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

void ClockCheck::start()
{
	m_timer.start();
	checkNow();
}

qint64 ClockCheck::parseHttpDate(const QByteArray &value)
{
	QDateTime d = QLocale::c().toDateTime(QString::fromLatin1(value).trimmed(), "ddd, dd MMM yyyy HH:mm:ss 'GMT'");
	if (!d.isValid())
		return -1;
	d.setTimeZone(QTimeZone::utc());
	return d.toMSecsSinceEpoch();
}

QString ClockCheck::message(qint64 offsetMs)
{
	const qint64 s = (std::llabs(offsetMs) + 500) / 1000;
	return QString("PC clock is %1 s off. Turn on Set time automatically in Windows.").arg(s);
}

void ClockCheck::checkNow()
{
	QString base = m_settings->apiBase.trimmed();
	while (base.endsWith('/'))
		base.chop(1);
	if (base.isEmpty() || m_busy) { // no address configured: skip quietly
		if (base.isEmpty() && m_known) {
			m_known = false;
			emit updated();
		}
		return;
	}
	const QUrl url(base);
	if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https"))
		return; // only a web address: never a file or any other scheme
	m_busy = true;
	QNetworkRequest req(url);
	req.setTransferTimeout(8000);
	const qint64 sent = QDateTime::currentMSecsSinceEpoch();
	QNetworkReply *reply = m_net.head(req);
	connect(reply, &QNetworkReply::finished, this, [this, reply, sent]() {
		m_busy = false;
		const qint64 got = QDateTime::currentMSecsSinceEpoch();
		const qint64 server = parseHttpDate(reply->rawHeader("Date"));
		reply->deleteLater();
		if (server < 0) { // offline, or a reply with no Date header: say nothing, keep the last answer
			blog(LOG_INFO, "[evotv-playout] clock check: no Date header (%s)", reply->errorString().toUtf8().constData());
			return;
		}
		const qint64 rtt = got - sent;
		if (rtt > 3000) {
			blog(LOG_INFO, "[evotv-playout] clock check: reply took %lld ms, not trusted", static_cast<long long>(rtt));
			return;
		}
		// The Date header has whole seconds: the true time is somewhere in [server, server + 1 s).
		// Compare the middle of that second with the PC clock at the middle of the round trip.
		m_offsetMs = (sent + rtt / 2) - (server + 500);
		m_known = true;
		blog(LOG_INFO, "[evotv-playout] clock check offset=%lld ms rtt=%lld ms%s", static_cast<long long>(m_offsetMs),
		     static_cast<long long>(rtt), tooFar() ? " (more than 2 s off)" : "");
		emit updated();
	});
}
