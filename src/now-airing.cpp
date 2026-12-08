#include "now-airing.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QDir>
#include <QTimeZone>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <obs-frontend-api.h>
#include <obs-module.h>

NowAiring::NowAiring(const Settings *settings, QObject *parent) : QObject(parent), m_settings(settings)
{
	m_retry.setSingleShot(true);
	connect(&m_retry, &QTimer::timeout, this, &NowAiring::attempt);
}

void NowAiring::report(const QString &title, const QString &subtitle, qint64 startedAtMs, qint64 durationMs)
{
	QJsonObject o;
	o["streamId"] = m_settings->streamId;
	o["live"] = true;
	o["title"] = title;
	o["subtitle"] = subtitle;
	o["startedAt"] = QDateTime::fromMSecsSinceEpoch(startedAtMs, QTimeZone::UTC).toString(Qt::ISODateWithMs);
	o["durationMin"] = int((durationMs + 30000) / 60000);
	m_payload = o;
	m_hasLast = true;
	resend();
}

void NowAiring::resend()
{
	if (!m_hasLast)
		return;
	// Only while OBS is streaming, and only when reporting is on and configured.
	if (!m_settings->report || !obs_frontend_streaming_active())
		return;
	if (m_settings->streamId.isEmpty() || m_settings->secretEnc.isEmpty())
		return;
	m_retry.stop();
	++m_generation; // newest wins: any earlier retry or reply is stale
	m_try = 0;
	attempt();
}

void NowAiring::attempt()
{
	if (!obs_frontend_streaming_active())
		return; // a retry that fires after the stream stopped is dropped; the next stream resends
	const QString secret = m_settings->secret();
	QString base = m_settings->apiBase.trimmed();
	while (base.endsWith('/'))
		base.chop(1);
	if (secret.isEmpty() || base.isEmpty())
		return;
	QNetworkRequest req(QUrl(base + "/api/internal/now-airing"));
	req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
	req.setRawHeader("Authorization", ("Bearer " + secret).toUtf8());
	req.setTransferTimeout(10000);
	const quint64 gen = m_generation;
	const QByteArray body = QJsonDocument(m_payload).toJson(QJsonDocument::Compact);
	const QString title = m_payload["title"].toString();
	QNetworkReply *reply = m_net.post(req, body);
	connect(reply, &QNetworkReply::finished, this, [this, reply, gen, title]() {
		const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		const bool ok = reply->error() == QNetworkReply::NoError && status >= 200 && status < 300;
		blog(LOG_INFO, "[evotv-playout] now-airing status=%d title=\"%s\"%s", status,
		     title.toUtf8().constData(), ok ? "" : " (will retry)");
		reply->deleteLater();
		if (gen != m_generation || ok)
			return;
		static const int delays[] = {2000, 5000, 15000};
		if (m_try < 3)
			m_retry.start(delays[m_try++]);
	});
}
