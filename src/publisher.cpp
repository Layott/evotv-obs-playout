#include "publisher.hpp"
#include "playout-http.hpp"
#include "rundown.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QSaveFile>
#include <QUrl>
#include <obs-module.h>
#include <plugin-support.h>

void PublishStatus::setSchedule(const QString &id, const QString &text, bool ok)
{
	Line &l = m_lines[id];
	l.schedule = text;
	l.scheduleOk = ok;
	emit changed();
}

void PublishStatus::setNow(const QString &id, const QString &text, bool ok)
{
	Line &l = m_lines[id];
	l.now = text;
	l.nowOk = ok;
	emit changed();
}

void PublishStatus::setSync(const QString &id, const QString &text, bool ok)
{
	Line &l = m_lines[id];
	l.sync = text;
	l.syncOk = ok;
	emit changed();
}

void PublishStatus::setLibrary(const QString &id, const QString &text, bool ok)
{
	Line &l = m_lines[id];
	l.library = text;
	l.libraryOk = ok;
	emit changed();
}

void PublishStatus::markFromWebsite(const QStringList &itemIds, qint64 nowMs)
{
	for (auto it = m_remote.begin(); it != m_remote.end();) {
		if (nowMs - it.value() > kFromWebsiteMs)
			it = m_remote.erase(it);
		else
			++it;
	}
	for (const QString &id : itemIds)
		m_remote.insert(id, nowMs);
	if (!itemIds.isEmpty())
		emit changed();
}

bool PublishStatus::fromWebsite(const QString &itemId, qint64 nowMs) const
{
	const auto it = m_remote.constFind(itemId);
	return it != m_remote.constEnd() && nowMs - it.value() <= kFromWebsiteMs;
}

Publisher::Publisher(Rundown *rd, Settings *settings, PublishStatus *status, QObject *parent)
	: QObject(parent), m_rd(rd), m_settings(settings), m_status(status)
{
	m_debounce.setSingleShot(true);
	m_debounce.setInterval(kDebounceMs);
	connect(&m_debounce, &QTimer::timeout, this, &Publisher::run);
	m_every.setInterval(kEveryMs);
	connect(&m_every, &QTimer::timeout, this, &Publisher::run);
}

QString Publisher::generator() const
{
	return QString("EVO TV Playout ") + PLUGIN_VERSION;
}

void Publisher::start()
{
	m_every.start();
	QTimer::singleShot(3000, this, &Publisher::run);
}

void Publisher::requestPublish()
{
	m_debounce.start(); // restarts the 5 s: a burst of edits is one publish
}

void Publisher::publishNow()
{
	m_debounce.stop();
	run();
}

void Publisher::run()
{
	m_debounce.stop();
	++m_gen; // newest wins: every older job still waiting is stale
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	const QList<Item> items = m_rd->all();
	// A job for a destination that is gone or switched off is dropped.
	for (auto it = m_jobs.begin(); it != m_jobs.end();) {
		const int i = m_settings->indexOfId(it.key());
		if (i < 0 || !m_settings->destinations[i].enabled || !m_settings->destinations[i].sendSchedule || m_settings->destinations[i].twoWaySync) {
			if (it->retry) { // a retry still waiting for a removed or switched off destination is cancelled now
				it->retry->stop();
				it->retry->deleteLater();
			}
			it = m_jobs.erase(it);
		} else {
			++it;
		}
	}
	const QString gen = generator();
	for (const Destination &d : m_settings->destinations) {
		if (!d.enabled || !d.sendSchedule || d.legacy || d.twoWaySync)
			continue; // a two way sync destination gets the schedule through SyncService, never as a v1 window
		Job &job = m_jobs[d.id];
		if (job.retry)
			job.retry->stop();
		job.gen = m_gen;
		job.bodies.clear();
		job.next = 0;
		job.attempt = 0;
		QString why;
		if (!Publish::baseUrlAllowed(d.baseUrl, &why)) {
			m_status->setSchedule(d.id, Publish::statusFailed(now, m_rd->zone(), why), false);
			continue;
		}
		if (d.key().isEmpty()) {
			m_status->setSchedule(d.id, Publish::statusFailed(now, m_rd->zone(), "No key is saved for this destination."), false);
			continue;
		}
		qint64 from, to;
		Publish::windowFor(m_rd->zone(), now, d.daysAhead, &from, &to);
		const QList<Publish::Programme> prog = Publish::programmes(items, from, to);
		for (const Publish::Chunk &c : Publish::splitWindow(prog, from, to))
			job.bodies << QJsonDocument(Publish::schedulePayload(c, gen, m_rd->zone().id(), now)).toJson(QJsonDocument::Compact);
		sendNext(d.id);
	}
	writeXmltv();
}

void Publisher::sendNext(const QString &destId)
{
	const int di = m_settings->indexOfId(destId);
	if (di < 0 || !m_jobs.contains(destId))
		return;
	const Destination d = m_settings->destinations[di];
	if (!d.enabled || !d.sendSchedule || d.legacy || d.twoWaySync)
		return;
	Job &job = m_jobs[destId];
	if (job.next >= job.bodies.size())
		return;
	const quint64 gen = job.gen;
	const int chunk = job.next;
	const int total = job.bodies.size();
	const QByteArray body = job.bodies[chunk];
	const QString url = Publish::endpoint(d.baseUrl, "/api/playout/v1/schedule");
	PlayoutHttp::send(m_net, this, "POST", url, d.key(), body, [this, destId, gen, chunk, total, name = d.name](const HttpResult &r) {
		auto jit = m_jobs.find(destId);
		if (jit == m_jobs.end() || jit->gen != gen)
			return; // a newer publish took over
		const Publish::Envelope env = Publish::parseEnvelope(r.status, r.body);
		const bool ok = r.status >= 200 && r.status < 300 && (!env.parsed || env.ok);
		const qint64 at = QDateTime::currentMSecsSinceEpoch();
		if (ok) {
			blog(LOG_INFO, "[evotv-playout] publish schedule destination=\"%s\" part=%d/%d status=%d", name.toUtf8().constData(), chunk + 1, total, r.status);
			jit->attempt = 0;
			jit->next = chunk + 1;
			if (jit->next < jit->bodies.size())
				sendNext(destId);
			else
				m_status->setSchedule(destId, Publish::statusOk(at, m_rd->zone()), true);
			return;
		}
		const QString plain = Publish::failureText(r.status, r.networkError, r.networkMessage, env);
		jit->attempt += 1;
		const Publish::RetryDecision rd = Publish::decideRetry(r.status, r.networkError, jit->attempt, r.retryAfterSec);
		blog(LOG_WARNING, "[evotv-playout] publish schedule destination=\"%s\" part=%d/%d status=%d code=%s try=%d%s", name.toUtf8().constData(),
		     chunk + 1, total, r.status, env.code.toUtf8().constData(), jit->attempt, rd.retry ? " (will retry)" : " (not retrying until the next change)");
		if (!rd.retry) {
			m_status->setSchedule(destId, Publish::statusFailed(at, m_rd->zone(), plain), false);
			return;
		}
		m_status->setSchedule(destId, Publish::statusFailed(at, m_rd->zone(), plain + QString(" Trying again in %1 s.").arg((rd.delayMs + 500) / 1000)), false);
		if (!jit->retry) {
			jit->retry = new QTimer(this);
			jit->retry->setSingleShot(true);
			// The timer lives as long as the job and is stopped by every newer publish, so when it fires it is for the
			// current publish: it must not remember the generation it was created in (it would never fire again).
			connect(jit->retry, &QTimer::timeout, this, [this, destId]() {
				if (m_jobs.contains(destId))
					sendNext(destId);
			});
		}
		jit->retry->start(rd.delayMs);
	});
}

void Publisher::writeXmltv()
{
	if (!m_settings->xmltvOn)
		return;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	auto fail = [&](const QString &why) {
		blog(LOG_WARNING, "[evotv-playout] xmltv not written: %s", why.toUtf8().constData());
		m_status->setSchedule("xmltv", Publish::statusFailed(now, m_rd->zone(), why), false);
	};
	if (m_settings->xmltvFolder.trimmed().isEmpty())
		return fail("Choose a folder for the XMLTV file.");
	QDir dir(m_settings->xmltvFolder);
	if (!dir.exists() && !dir.mkpath("."))
		return fail("The XMLTV folder cannot be created.");
	qint64 from, to;
	Publish::windowFor(m_rd->zone(), now, m_settings->xmltvDays, &from, &to);
	const QList<Publish::Programme> prog = Publish::programmes(m_rd->all(), from, to);
	const QByteArray xml = Publish::xmltv(prog, m_settings->xmltvChannel, m_rd->zone(), generator());
	const QString path = dir.filePath(Publish::xmltvChannelId(m_settings->xmltvChannel) + ".xml");
	QSaveFile f(path); // written aside and renamed, so a reader never sees half a file
	if (!f.open(QIODevice::WriteOnly) || f.write(xml) != xml.size() || !f.commit())
		return fail("The XMLTV file cannot be written.");
	blog(LOG_INFO, "[evotv-playout] xmltv written programmes=%d", int(prog.size()));
	m_status->setSchedule("xmltv", QString("XMLTV file saved at %1, %2 programme(s)").arg(QDateTime::fromMSecsSinceEpoch(now, m_rd->zone()).toString("HH:mm")).arg(prog.size()), true);
}
