#include "publish-core.hpp"

#include <QDateTime>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QUuid>
#include <QXmlStreamWriter>
#include <algorithm>
#include <set>

namespace Publish {

static QString cleanText(const QString &in, int maxLen)
{
	QString s;
	s.reserve(in.size());
	for (const QChar c : in) {
		const ushort u = c.unicode();
		if (u < 0x20 || u == 0x7f || u == 0xFFFE || u == 0xFFFF)
			s += ' ';
		else
			s += c;
	}
	s = s.simplified();
	if (s.size() > maxLen) {
		s.truncate(maxLen);
		if (!s.isEmpty() && s.back().isHighSurrogate())
			s.chop(1);
	}
	return s;
}

static QString derivedId(const QString &id, int n)
{
	static const QUuid ns = QUuid::fromString(QStringLiteral("{6f1d3c0e-8a52-4a0e-9d2c-3b7a5a1cb001}"));
	return QUuid::createUuidV5(ns, id + "#" + QString::number(n)).toString(QUuid::WithoutBraces);
}

QList<Programme> programmes(const QList<Item> &items, qint64 fromMs, qint64 toMs)
{
	// Sweep over the boundaries; at each moment the item with the latest start wins, and for equal starts
	// the one later in the list (exactly Rundown::onAirAt).
	struct Ev {
		qint64 t;
		bool start;
		int idx;
	};
	QList<Item> list;
	for (const Item &it : items)
		if (it.durationMs > 0 && it.airEndMs() > it.startMs)
			list << it;
	std::stable_sort(list.begin(), list.end(), [](const Item &a, const Item &b) { return a.startMs < b.startMs; });
	std::vector<Ev> ev;
	ev.reserve(size_t(list.size()) * 2);
	for (int i = 0; i < list.size(); ++i) {
		ev.push_back({list[i].startMs, true, i});
		ev.push_back({list[i].airEndMs(), false, i});
	}
	std::sort(ev.begin(), ev.end(), [](const Ev &a, const Ev &b) { return a.t < b.t; });

	std::set<std::pair<qint64, int>> active;
	QList<Programme> out;
	QHash<QString, int> parts; // how many pieces of an id were emitted
	int curIdx = -1;
	qint64 curStart = 0;
	auto close = [&](qint64 t) {
		if (curIdx < 0)
			return;
		const Item &it = list[curIdx];
		if (t > curStart) {
			Programme p;
			const int n = parts[it.id]++;
			p.id = n == 0 ? it.id : derivedId(it.id, n);
			p.startMs = curStart;
			p.endMs = t;
			p.title = cleanText(it.title, 200);
			if (p.title.isEmpty())
				p.title = "Untitled";
			p.subtitle = cleanText(it.subtitle, 300);
			p.live = it.kind == Item::Live;
			p.updatedAtMs = it.updatedAtMs;
			out << p;
		}
		curIdx = -1;
	};
	size_t i = 0;
	while (i < ev.size()) {
		const qint64 t = ev[i].t;
		for (; i < ev.size() && ev[i].t == t; ++i) {
			const auto key = std::make_pair(list[ev[i].idx].startMs, ev[i].idx);
			if (ev[i].start)
				active.insert(key);
			else
				active.erase(key);
		}
		const int winner = active.empty() ? -1 : active.rbegin()->second;
		if (winner != curIdx) {
			close(t);
			curIdx = winner;
			curStart = t;
		}
	}
	QList<Programme> filtered;
	for (const Programme &p : out)
		if (p.startMs >= fromMs && p.startMs < toMs)
			filtered << p;
	return filtered;
}

QList<Chunk> splitWindow(const QList<Programme> &all, qint64 fromMs, qint64 toMs, int maxItems, int maxDays)
{
	QList<Chunk> chunks;
	const qint64 maxSpan = qint64(maxDays) * kDayMs;
	qint64 cursor = fromMs;
	int pos = 0;
	while (true) {
		qint64 end = std::min(toMs, cursor + maxSpan);
		// items of this chunk: start in [cursor, end)
		int n = 0;
		while (pos + n < all.size() && all[pos + n].startMs < end)
			++n;
		if (n > maxItems) {
			qint64 cut = all[pos + maxItems].startMs;
			if (cut <= cursor) // more than maxItems share one start: cannot split any finer, cut just after it
				cut = cursor + 1;
			end = cut;
			n = 0;
			while (pos + n < all.size() && all[pos + n].startMs < end)
				++n;
		}
		Chunk c;
		c.fromMs = cursor;
		c.toMs = end;
		c.items = all.mid(pos, n);
		chunks << c;
		pos += n;
		cursor = end;
		if (cursor >= toMs)
			break;
	}
	return chunks;
}

void windowFor(const QTimeZone &zone, qint64 nowMs, int daysAhead, qint64 *fromMs, qint64 *toMs)
{
	const QDate today = QDateTime::fromMSecsSinceEpoch(nowMs, zone).date();
	auto midnight = [&](const QDate &d) {
		QDateTime dt(d, QTime(0, 0), zone);
		if (!dt.isValid()) // a day with no local midnight (a DST gap): the first moment of that day
			dt = QDateTime(d, QTime(1, 0), zone);
		return dt.toMSecsSinceEpoch();
	};
	*fromMs = midnight(today);
	*toMs = midnight(today.addDays(std::clamp(daysAhead, 1, kMaxDays)));
}

QString isoUtc(qint64 ms)
{
	return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(Qt::ISODateWithMs);
}

QJsonObject schedulePayload(const Chunk &c, const QString &generator, const QString &tzId, qint64 generatedAtMs)
{
	QJsonArray items;
	for (const Programme &p : c.items) {
		QJsonObject o;
		o["id"] = p.id;
		o["start"] = isoUtc(p.startMs);
		o["end"] = isoUtc(p.endMs);
		o["title"] = p.title;
		o["subtitle"] = p.subtitle;
		o["kind"] = p.live ? "live" : "file";
		if (p.updatedAtMs > 0)
			o["updatedAt"] = isoUtc(p.updatedAtMs);
		items.append(o);
	}
	QJsonObject o;
	o["format"] = "evotv-playout-schedule";
	o["version"] = 1;
	o["generator"] = generator;
	o["timezone"] = tzId;
	o["generatedAt"] = isoUtc(generatedAtMs);
	o["from"] = isoUtc(c.fromMs);
	o["to"] = isoUtc(c.toMs);
	o["items"] = items;
	return o;
}

QJsonObject nowAiringPayload(bool live, const QString &title, const QString &subtitle, qint64 startedAtMs, qint64 endsAtMs,
			     const QString &itemId, const QString &kind)
{
	QJsonObject o;
	o["live"] = live;
	if (!live)
		return o;
	o["title"] = cleanText(title, 200).isEmpty() ? QString("Untitled") : cleanText(title, 200);
	o["subtitle"] = cleanText(subtitle, 300);
	o["startedAt"] = isoUtc(startedAtMs);
	if (endsAtMs > startedAtMs)
		o["endsAt"] = isoUtc(endsAtMs);
	if (!itemId.isEmpty())
		o["itemId"] = itemId;
	o["kind"] = kind == "live" ? "live" : "file";
	return o;
}

QString xmltvTime(qint64 ms, const QTimeZone &zone)
{
	const QDateTime dt = QDateTime::fromMSecsSinceEpoch(ms, zone);
	const int off = dt.offsetFromUtc();
	const int a = std::abs(off) / 60;
	return dt.toString("yyyyMMddHHmmss") + QString(" %1%2%3").arg(off < 0 ? '-' : '+').arg(a / 60, 2, 10, QChar('0')).arg(a % 60, 2, 10, QChar('0'));
}

QString xmltvChannelId(const QString &channelName)
{
	QString s;
	for (const QChar c : channelName.toLower()) {
		if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
			s += c;
		else if (!s.isEmpty() && !s.endsWith('-'))
			s += '-';
	}
	while (s.endsWith('-'))
		s.chop(1);
	if (s.isEmpty())
		s = "channel";
	return s + ".playout";
}

QByteArray xmltv(const QList<Programme> &list, const QString &channelName, const QTimeZone &zone, const QString &generator)
{
	QByteArray out;
	QXmlStreamWriter w(&out);
	w.setAutoFormatting(true);
	w.setAutoFormattingIndent(2);
	w.writeStartDocument("1.0");
	w.writeStartElement("tv");
	w.writeAttribute("generator-info-name", cleanText(generator, 100));
	const QString id = xmltvChannelId(channelName);
	w.writeStartElement("channel");
	w.writeAttribute("id", id);
	w.writeTextElement("display-name", cleanText(channelName, 200).isEmpty() ? QString("Channel") : cleanText(channelName, 200));
	w.writeEndElement();
	for (const Programme &p : list) {
		w.writeStartElement("programme");
		w.writeAttribute("start", xmltvTime(p.startMs, zone));
		w.writeAttribute("stop", xmltvTime(p.endMs, zone));
		w.writeAttribute("channel", id);
		w.writeTextElement("title", p.title);
		if (!p.subtitle.isEmpty())
			w.writeTextElement("sub-title", p.subtitle);
		w.writeEndElement();
	}
	w.writeEndElement();
	w.writeEndDocument();
	return out;
}

bool baseUrlAllowed(const QString &base, QString *why)
{
	auto no = [&](const char *m) {
		if (why)
			*why = m;
		return false;
	};
	const QString b = base.trimmed();
	if (b.isEmpty())
		return no("Type the website address.");
	const QUrl u(b, QUrl::StrictMode);
	if (!u.isValid() || u.host().isEmpty())
		return no("That is not a web address.");
	if (!u.userInfo().isEmpty() || u.hasQuery() || u.hasFragment())
		return no("Use the plain address of the site, with no login, question mark or #.");
	const QString host = u.host().toLower();
	const bool local = host == "localhost" || host == "127.0.0.1" || host == "::1";
	if (u.scheme() == "https")
		return true;
	if (u.scheme() == "http" && local)
		return true;
	if (u.scheme() == "http")
		return no("The address must start with https:// (http is only allowed for localhost).");
	return no("The address must start with https://.");
}

QString endpoint(const QString &base, const QString &path)
{
	QString b = base.trimmed();
	while (b.endsWith('/'))
		b.chop(1);
	return b + path;
}

Envelope parseEnvelope(int httpStatus, const QByteArray &body)
{
	Envelope e;
	QJsonParseError pe;
	const QJsonDocument d = QJsonDocument::fromJson(body, &pe);
	if (!d.isObject())
		return e;
	const QJsonObject o = d.object();
	if (!o.contains("status"))
		return e;
	e.parsed = true;
	e.ok = httpStatus >= 200 && httpStatus < 300 && o["status"].toString() == "ok";
	e.message = cleanText(o["message"].toString(), 200);
	e.code = o["code"].isString() ? cleanText(o["code"].toString(), 40) : QString();
	e.data = o["data"].toObject();
	return e;
}

QString failureText(int httpStatus, bool networkError, const QString &networkMessage, const Envelope &env)
{
	if (networkError && httpStatus == 0)
		return "Could not reach the website (" + cleanText(networkMessage, 120) + ").";
	QString msg = env.message;
	if (msg.isEmpty()) {
		if (env.code == "UNAUTHORIZED" || httpStatus == 401)
			msg = "The website did not accept the key. It may have been revoked.";
		else if (env.code == "FORBIDDEN_CHANNEL" || httpStatus == 403)
			msg = "This key may not write that channel.";
		else if (env.code == "INVALID_BODY" || httpStatus == 422)
			msg = "The website rejected what was sent as invalid.";
		else if (env.code == "RATE_LIMITED" || httpStatus == 429)
			msg = "The website asked to slow down.";
		else if (httpStatus >= 500)
			msg = "The website had an error.";
		else
			msg = "The website did not accept it.";
	}
	return QString("Refused (HTTP %1): %2").arg(httpStatus).arg(msg);
}

QString whoamiText(const Envelope &env)
{
	if (!env.ok)
		return QString();
	const QString ch = env.data["channel"].toObject()["name"].toString();
	const QString label = env.data["keyLabel"].toString();
	if (ch.isEmpty())
		return "Connected.";
	return "Connected to " + cleanText(ch, 100) + (label.isEmpty() ? QString() : " as " + cleanText(label, 100));
}

RetryDecision decideRetry(int httpStatus, bool networkError, int attempt, int retryAfterSec)
{
	static const int backoff[] = {2000, 5000, 15000, 60000, 120000};
	constexpr int n = sizeof(backoff) / sizeof(backoff[0]);
	RetryDecision d;
	if (attempt < 1)
		attempt = 1;
	if (httpStatus == 429) {
		if (attempt > n)
			return d;
		const int s = retryAfterSec > 0 ? retryAfterSec : 30;
		d.retry = true;
		d.delayMs = std::clamp(s, 1, 300) * 1000;
		return d;
	}
	const bool transient = (networkError && httpStatus == 0) || httpStatus >= 500 || httpStatus == 408;
	if (!transient || attempt > n)
		return d; // a refusal (401, 403, 422 ...) will not change by asking again; the next trigger tries afresh
	d.retry = true;
	d.delayMs = backoff[attempt - 1];
	return d;
}

QString statusOk(qint64 atMs, const QTimeZone &zone)
{
	return "Last sent " + QDateTime::fromMSecsSinceEpoch(atMs, zone).toString("HH:mm") + ", OK";
}

QString statusFailed(qint64 atMs, const QTimeZone &zone, const QString &plain)
{
	return "Not sent at " + QDateTime::fromMSecsSinceEpoch(atMs, zone).toString("HH:mm") + ": " + plain;
}

} // namespace Publish
