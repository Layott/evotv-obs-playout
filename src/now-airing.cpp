#include "now-airing.hpp"
#include "playout-http.hpp"
#include "publish-core.hpp"
#include "publisher.hpp"
#include "rundown.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimeZone>
#include <obs-frontend-api.h>
#include <obs-module.h>

NowAiring::NowAiring(const Settings *settings, PublishStatus *status, const Rundown *rd, QObject *parent)
	: QObject(parent), m_settings(settings), m_status(status), m_rd(rd)
{
}

void NowAiring::report(const QString &title, const QString &subtitle, qint64 startedAtMs, qint64 durationMs, const QString &itemId, bool live)
{
	m_last.title = title;
	m_last.subtitle = subtitle;
	m_last.startedAtMs = startedAtMs;
	m_last.durationMs = durationMs;
	m_last.itemId = itemId;
	m_last.live = live;
	m_hasLast = true;
	resend();
}

QByteArray NowAiring::bodyFor(const Destination &d) const
{
	if (d.legacy) {
		// The v0.1.0 body, field for field.
		QJsonObject o;
		o["streamId"] = d.legacyStreamId;
		o["live"] = true;
		o["title"] = m_last.title;
		o["subtitle"] = m_last.subtitle;
		o["startedAt"] = QDateTime::fromMSecsSinceEpoch(m_last.startedAtMs, QTimeZone::UTC).toString(Qt::ISODateWithMs);
		o["durationMin"] = int((m_last.durationMs + 30000) / 60000);
		return QJsonDocument(o).toJson(QJsonDocument::Compact);
	}
	const qint64 ends = m_last.durationMs > 0 ? m_last.startedAtMs + m_last.durationMs : 0;
	return QJsonDocument(Publish::nowAiringPayload(true, m_last.title, m_last.subtitle, m_last.startedAtMs, ends, m_last.itemId,
						       m_last.live ? "live" : "file"))
		.toJson(QJsonDocument::Compact);
}

void NowAiring::resend()
{
	if (!m_hasLast || !obs_frontend_streaming_active())
		return;
	++m_generation; // newest wins: any earlier retry or reply is stale
	sendAll();
}

void NowAiring::reportOffAir()
{
	++m_generation;
	for (const Destination &d : m_settings->destinations) {
		if (!d.enabled || !d.sendNowAiring || d.legacy)
			continue; // the legacy endpoint has no "off air" message; it never got one
		Pending &p = m_pending[d.id];
		if (p.timer)
			p.timer->stop();
		p.gen = m_generation;
		p.tries = 0;
		p.needStreaming = false;
		p.body = QJsonDocument(Publish::nowAiringPayload(false, {}, {}, 0, 0, {}, {})).toJson(QJsonDocument::Compact);
		attempt(d.id);
	}
}

void NowAiring::sendAll()
{
	for (const Destination &d : m_settings->destinations) {
		if (!d.enabled || !d.sendNowAiring)
			continue;
		if (d.key().isEmpty() || d.baseUrl.trimmed().isEmpty() || (d.legacy && d.legacyStreamId.isEmpty()))
			continue;
		Pending &p = m_pending[d.id];
		if (p.timer)
			p.timer->stop();
		p.gen = m_generation;
		p.tries = 0;
		p.needStreaming = true;
		p.body = bodyFor(d);
		attempt(d.id);
	}
}

void NowAiring::attempt(const QString &destId)
{
	const int di = m_settings->indexOfId(destId);
	auto pit = m_pending.find(destId);
	if (di < 0 || pit == m_pending.end())
		return;
	const Destination d = m_settings->destinations[di];
	if (!d.enabled || !d.sendNowAiring)
		return;
	if (pit->needStreaming && !obs_frontend_streaming_active())
		return; // a retry that fires after the stream stopped is dropped; the next stream resends
	QString why;
	if (!Publish::baseUrlAllowed(d.baseUrl, &why)) { // the secret never goes over plain http to another machine, legacy included
		m_status->setNow(d.id, Publish::statusFailed(QDateTime::currentMSecsSinceEpoch(), m_rd->zone(), why), false);
		return;
	}
	const QString url = Publish::endpoint(d.baseUrl, d.legacy ? "/api/internal/now-airing" : "/api/playout/v1/now-airing");
	const quint64 gen = pit->gen;
	const QByteArray body = pit->body;
	const QString title = m_last.title;
	const bool off = !pit->needStreaming;
	if (off)
		++m_offInFlight;
	PlayoutHttp::send(m_net, this, "POST", url, d.key(), body, [this, destId, gen, title, off, name = d.name, legacy = d.legacy](const HttpResult &r) {
		if (off)
			--m_offInFlight;
		auto it = m_pending.find(destId);
		const bool ok = r.status >= 200 && r.status < 300;
		blog(LOG_INFO, "[evotv-playout] now-airing destination=\"%s\" status=%d title=\"%s\"%s", name.toUtf8().constData(), r.status,
		     title.toUtf8().constData(), ok ? "" : " (will retry)");
		if (it == m_pending.end() || it->gen != gen)
			return;
		const qint64 at = QDateTime::currentMSecsSinceEpoch();
		if (ok) {
			m_status->setNow(destId, Publish::statusOk(at, m_rd->zone()), true);
			return;
		}
		const Publish::Envelope env = Publish::parseEnvelope(r.status, r.body);
		const QString plain = Publish::failureText(r.status, r.networkError, r.networkMessage, env);
		it->tries += 1;
		int delay = 0;
		if (legacy) { // exactly the v0.1.0 retries: 2 s, 5 s, 15 s, then wait for the next report
			static const int delays[] = {2000, 5000, 15000};
			if (it->tries <= 3)
				delay = delays[it->tries - 1];
		} else {
			const Publish::RetryDecision rd = Publish::decideRetry(r.status, r.networkError, it->tries, r.retryAfterSec);
			if (rd.retry)
				delay = rd.delayMs;
		}
		m_status->setNow(destId, Publish::statusFailed(at, m_rd->zone(), plain), false);
		if (delay <= 0)
			return;
		if (!it->timer) {
			it->timer = new QTimer(this);
			it->timer->setSingleShot(true);
			// Stopped by every newer report, so a firing timer is for the current one. It must not remember the
			// generation it was created in, or every retry after the first report would be dropped.
			connect(it->timer, &QTimer::timeout, this, [this, destId]() {
				if (m_pending.contains(destId))
					attempt(destId);
			});
		}
		it->timer->start(delay);
	});
}

bool NowAiring::waitOffAir(int maxMs)
{
	QElapsedTimer t;
	t.start();
	while (m_offInFlight > 0 && t.elapsed() < maxMs) {
		QEventLoop loop;
		QTimer::singleShot(50, &loop, &QEventLoop::quit);
		loop.exec();
	}
	return m_offInFlight == 0;
}
