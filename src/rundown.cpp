#include "rundown.hpp"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>
#include <algorithm>

Rundown::Rundown(const QTimeZone &zone, QObject *parent) : QObject(parent), m_zone(zone) {}

qint64 Rundown::toMs(const QDate &date, const QTime &time) const
{
	return QDateTime(date, time, m_zone).toMSecsSinceEpoch();
}

QDate Rundown::dayOf(qint64 ms) const
{
	return QDateTime::fromMSecsSinceEpoch(ms, m_zone).date();
}

QTime Rundown::timeOf(qint64 ms) const
{
	return QDateTime::fromMSecsSinceEpoch(ms, m_zone).time();
}

qint64 Rundown::dayStartMs(const QDate &date) const
{
	return toMs(date, QTime(0, 0));
}

// A wall clock date/time with no zone attached, used to add clock shifts without DST surprises.
QDateTime Rundown::naive(const QDate &d, const QTime &t) const
{
	return QDateTime(d, t, QTimeZone::UTC);
}

void Rundown::sortItems()
{
	std::stable_sort(m_items.begin(), m_items.end(), [](const Item &a, const Item &b) {
		return a.startMs < b.startMs;
	});
}

void Rundown::emitDays(const QSet<QDate> &days)
{
	if (days.isEmpty())
		return;
	QList<QDate> list(days.begin(), days.end());
	std::sort(list.begin(), list.end());
	emit changed(list);
}

int Rundown::indexOf(const QString &id) const
{
	for (int i = 0; i < m_items.size(); ++i)
		if (m_items[i].id == id)
			return i;
	return -1;
}

QList<Item> Rundown::itemsOnDay(const QDate &day) const
{
	const qint64 a = dayStartMs(day);
	const qint64 b = dayStartMs(day.addDays(1));
	QList<Item> out;
	for (const Item &it : m_items)
		if (it.startMs >= a && it.startMs < b)
			out.append(it);
	return out;
}

std::optional<Item> Rundown::onAirAt(qint64 ms) const
{
	std::optional<Item> best;
	for (const Item &it : m_items) {
		if (it.durationMs <= 0 || it.startMs > ms || ms >= it.airEndMs())
			continue;
		if (!best || it.startMs >= best->startMs)
			best = it;
	}
	return best;
}

std::optional<Item> Rundown::nextAfter(qint64 ms) const
{
	for (const Item &it : m_items)
		if (it.startMs > ms)
			return it;
	return std::nullopt;
}

std::optional<Item> Rundown::find(const QString &id) const
{
	const int i = indexOf(id);
	if (i < 0)
		return std::nullopt;
	return m_items[i];
}

QSet<QString> Rundown::overlappingIds() const
{
	QSet<QString> out;
	for (int i = 0; i < m_items.size(); ++i) {
		const Item &a = m_items[i];
		if (a.durationMs <= 0)
			continue;
		for (int j = i + 1; j < m_items.size(); ++j) {
			const Item &b = m_items[j];
			if (b.startMs >= a.endMs())
				break; // sorted by start: nothing later can overlap a
			if (b.durationMs <= 0)
				continue;
			out.insert(a.id);
			out.insert(b.id);
		}
	}
	return out;
}

qint64 Rundown::lastBoundaryAtOrBefore(qint64 ms) const
{
	qint64 best = -1;
	for (const Item &it : m_items) {
		if (it.durationMs <= 0)
			continue;
		if (it.startMs <= ms)
			best = std::max(best, it.startMs);
		if (it.airEndMs() <= ms)
			best = std::max(best, it.airEndMs());
	}
	return best;
}

qint64 Rundown::nextBoundaryAfter(qint64 ms) const
{
	qint64 best = -1;
	auto consider = [&](qint64 t) {
		if (t > ms && (best < 0 || t < best))
			best = t;
	};
	for (const Item &it : m_items) {
		if (it.durationMs <= 0)
			continue;
		consider(it.startMs);
		consider(it.airEndMs());
	}
	return best;
}

QString Rundown::add(Item item)
{
	if (item.id.isEmpty())
		item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	m_items.append(item);
	sortItems();
	emitDays({dayOf(item.startMs)});
	return item.id;
}

bool Rundown::update(const Item &item)
{
	const int i = indexOf(item.id);
	if (i < 0)
		return false;
	QSet<QDate> days{dayOf(m_items[i].startMs), dayOf(item.startMs)};
	m_items[i] = item;
	sortItems();
	emitDays(days);
	return true;
}

bool Rundown::remove(const QString &id)
{
	const int i = indexOf(id);
	if (i < 0)
		return false;
	const QDate d = dayOf(m_items[i].startMs);
	m_items.removeAt(i);
	emitDays({d});
	return true;
}

int Rundown::clearDay(const QDate &day)
{
	const qint64 a = dayStartMs(day);
	const qint64 b = dayStartMs(day.addDays(1));
	int n = 0;
	for (int i = m_items.size() - 1; i >= 0; --i) {
		if (m_items[i].startMs >= a && m_items[i].startMs < b) {
			m_items.removeAt(i);
			++n;
		}
	}
	if (n)
		emitDays({day});
	return n;
}

int Rundown::chainFrom(const QString &id)
{
	const int i = indexOf(id);
	if (i < 0)
		return 0;
	const QDate day = dayOf(m_items[i].startMs);
	const qint64 dayEnd = dayStartMs(day.addDays(1));
	// The items after this one on the same day, in order.
	QList<QString> following;
	for (int j = i + 1; j < m_items.size(); ++j) {
		if (m_items[j].startMs >= dayEnd)
			break;
		following.append(m_items[j].id);
	}
	qint64 cursor = m_items[i].endMs();
	int moved = 0;
	for (const QString &fid : following) {
		const int k = indexOf(fid);
		if (k < 0)
			continue;
		if (m_items[k].startMs != cursor) {
			m_items[k].startMs = cursor;
			++moved;
		}
		cursor = m_items[k].endMs();
	}
	sortItems();
	if (moved)
		emitDays({day, dayOf(cursor)});
	return moved;
}

int Rundown::copyDay(const QDate &from, const QList<QDate> &targets, CopyMode mode)
{
	return copyRange(from, QTime(0, 0), QTime(0, 0), targets, std::nullopt, mode);
}

int Rundown::copyRange(const QDate &fromDay, const QTime &from, const QTime &to, const QList<QDate> &targets,
		       std::optional<QTime> targetStart, CopyMode mode)
{
	// Source window on the source day; if to <= from it runs past midnight.
	const qint64 winStart = toMs(fromDay, from);
	const qint64 winEnd = (to <= from) ? toMs(fromDay.addDays(1), to) : toMs(fromDay, to);
	QList<Item> source;
	for (const Item &it : m_items)
		if (it.startMs >= winStart && it.startMs < winEnd)
			source.append(it);

	// Wall clock length of the window, and the shift of a new start time.
	const QDateTime nFrom = naive(fromDay, from);
	const QDateTime nTo = (to <= from) ? naive(fromDay.addDays(1), to) : naive(fromDay, to);
	const qint64 windowLen = nFrom.msecsTo(nTo);
	const qint64 shiftMs = targetStart ? qint64(from.msecsTo(*targetStart)) : 0;

	QSet<QString> toRemove;
	QList<Item> toAdd;
	QSet<QDate> days;

	for (const QDate &target : targets) {
		const qint64 dayShift = fromDay.daysTo(target);
		if (dayShift == 0 && shiftMs == 0)
			continue; // copying onto itself
		if (mode == CopyMode::Replace) {
			const QDateTime tStart = naive(target, from).addMSecs(shiftMs);
			const QDateTime tEnd = tStart.addMSecs(windowLen);
			const qint64 a = toMs(tStart.date(), tStart.time());
			const qint64 b = toMs(tEnd.date(), tEnd.time());
			for (const Item &it : m_items)
				if (it.startMs >= a && it.startMs < b)
					toRemove.insert(it.id);
			days.insert(tStart.date());
			days.insert(tEnd.date());
		}
		for (const Item &src : source) {
			Item c = src;
			c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
			const QDate sd = dayOf(src.startMs);
			const QTime st = timeOf(src.startMs);
			// Keep the local clock time: shift the date, then add the new start offset on the clock.
			QDateTime n = naive(sd.addDays(dayShift), st).addMSecs(shiftMs);
			c.startMs = toMs(n.date(), n.time());
			toAdd.append(c);
			days.insert(n.date());
		}
	}

	for (int i = m_items.size() - 1; i >= 0; --i)
		if (toRemove.contains(m_items[i].id))
			m_items.removeAt(i);
	m_items.append(toAdd);
	sortItems();
	emitDays(days);
	return toAdd.size();
}

int Rundown::prune(qint64 beforeMs)
{
	int n = 0;
	for (int i = m_items.size() - 1; i >= 0; --i) {
		if (m_items[i].endMs() < beforeMs && m_items[i].startMs < beforeMs) {
			m_items.removeAt(i);
			++n;
		}
	}
	return n;
}

static QString isoUtc(qint64 ms)
{
	return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(Qt::ISODateWithMs);
}

static qint64 fromIso(const QString &s)
{
	return QDateTime::fromString(s, Qt::ISODateWithMs).toMSecsSinceEpoch();
}

QByteArray Rundown::toJson() const
{
	QJsonArray arr;
	for (const Item &it : m_items) {
		QJsonObject o;
		o["id"] = it.id;
		o["start"] = isoUtc(it.startMs);
		o["durationMs"] = double(it.durationMs);
		o["kind"] = it.kind == Item::File ? "file" : "live";
		o["path"] = it.path;
		o["scene"] = it.scene;
		o["inPointMs"] = double(it.inPointMs);
		o["outPointMs"] = double(it.outPointMs);
		o["fileLengthMs"] = double(it.fileLengthMs);
		o["title"] = it.title;
		o["subtitle"] = it.subtitle;
		arr.append(o);
	}
	QJsonObject root;
	root["format"] = "evotv-playout-rundown";
	root["version"] = 2; // 2 adds inPointMs, outPointMs, fileLengthMs; 1 files still load
	root["items"] = arr;
	return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool Rundown::fromJson(const QByteArray &data, QString *error)
{
	QJsonParseError pe;
	const QJsonDocument doc = QJsonDocument::fromJson(data, &pe);
	if (doc.isNull() || !doc.isObject()) {
		if (error)
			*error = "Not a valid rundown file: " + pe.errorString();
		return false;
	}
	const QJsonObject root = doc.object();
	if (root["format"].toString() != "evotv-playout-rundown") {
		if (error)
			*error = "Not an EVO TV rundown file";
		return false;
	}
	if (!root["items"].isArray()) {
		if (error)
			*error = "The rundown file has no item list";
		return false;
	}
	if (root["version"].toInt(1) > 2) {
		if (error)
			*error = "The rundown file was written by a newer version of the plugin";
		return false;
	}
	QList<Item> items;
	for (const QJsonValue &v : root["items"].toArray()) {
		const QJsonObject o = v.toObject();
		Item it;
		it.id = o["id"].toString();
		if (!QDateTime::fromString(o["start"].toString(), Qt::ISODateWithMs).isValid()) {
			if (error)
				*error = "An item in the rundown file has no valid start time";
			return false;
		}
		it.startMs = fromIso(o["start"].toString());
		it.durationMs = qint64(o["durationMs"].toDouble());
		it.kind = o["kind"].toString() == "live" ? Item::Live : Item::File;
		it.path = o["path"].toString();
		it.scene = o["scene"].toString();
		it.inPointMs = qint64(o["inPointMs"].toDouble());
		it.outPointMs = qint64(o["outPointMs"].toDouble());
		it.fileLengthMs = qint64(o["fileLengthMs"].toDouble());
		it.title = o["title"].toString();
		it.subtitle = o["subtitle"].toString();
		if (it.id.isEmpty())
			it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		items.append(it);
	}
	m_items = items;
	sortItems();
	return true;
}

bool Rundown::load(const QString &path, QString *error)
{
	QFile f(path);
	if (!f.exists())
		return true; // first run: empty rundown
	if (!f.open(QIODevice::ReadOnly)) {
		if (error)
			*error = f.errorString();
		return false;
	}
	return fromJson(f.readAll(), error);
}

bool Rundown::save(const QString &path, QString *error) const
{
	// Keep the previous file as .bak, then write atomically.
	if (QFile::exists(path)) {
		QFile::remove(path + ".bak");
		QFile::copy(path, path + ".bak");
	}
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly)) {
		if (error)
			*error = f.errorString();
		return false;
	}
	f.write(toJson());
	if (!f.commit()) {
		if (error)
			*error = f.errorString();
		return false;
	}
	return true;
}
