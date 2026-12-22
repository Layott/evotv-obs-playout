#include "rundown.hpp"

#include <QFileInfo>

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

qint64 Rundown::stamp() const
{
	return m_testNow ? m_testNow : QDateTime::currentMSecsSinceEpoch();
}

void Rundown::purgeTombstones()
{
	const qint64 cut = stamp() - kTombstoneKeepMs;
	for (int i = m_tombstones.size() - 1; i >= 0; --i)
		if (m_tombstones[i].deletedAtMs < cut)
			m_tombstones.removeAt(i);
}

void Rundown::bury(const QString &id)
{
	for (Tombstone &t : m_tombstones)
		if (t.id == id) {
			t.deletedAtMs = stamp();
			return;
		}
	m_tombstones.append({id, stamp()});
}

QString Rundown::add(Item item)
{
	if (item.id.isEmpty())
		item.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	item.updatedAtMs = stamp(); // created now
	for (int i = m_tombstones.size() - 1; i >= 0; --i)
		if (m_tombstones[i].id == item.id)
			m_tombstones.removeAt(i); // the id lives again
	purgeTombstones();
	// Keep the list sorted by start (equal starts stay in the order they were added) without sorting it all again.
	const auto pos = std::upper_bound(m_items.begin(), m_items.end(), item.startMs,
					  [](qint64 v, const Item &i) { return v < i.startMs; });
	m_items.insert(pos, item);
	emitDays({dayOf(item.startMs)});
	return item.id;
}

bool Rundown::update(const Item &item)
{
	const int i = indexOf(item.id);
	if (i < 0)
		return false;
	QSet<QDate> days{dayOf(m_items[i].startMs), dayOf(item.startMs)};
	const QString oldPath = m_items[i].path;
	m_items[i] = item;
	if (item.path != oldPath)
		m_items[i].fileId.clear(); // another file: the website's id for the old one no longer applies
	m_items[i].updatedAtMs = stamp(); // edited now
	sortItems();
	emitDays(days);
	return true;
}

bool Rundown::learnFileLength(const QString &id, qint64 lengthMs)
{
	const int i = indexOf(id);
	if (i < 0 || m_items[i].kind != Item::File)
		return false;
	m_items[i].fileLengthMs = lengthMs;
	emitDays({dayOf(m_items[i].startMs)});
	return true;
}

bool Rundown::fillLength(const QString &id, qint64 lengthMs)
{
	const int i = indexOf(id);
	if (i < 0 || m_items[i].kind != Item::File || lengthMs <= 0 || m_items[i].fileLengthMs > 0)
		return false;
	Item &it = m_items[i];
	it.fileLengthMs = lengthMs;
	if (it.durationMs <= 0 && it.playLenMs() > 0) {
		it.durationMs = it.playLenMs();
		it.updatedAtMs = stamp();
	}
	emitDays({dayOf(it.startMs)});
	return true;
}

QList<Item> Rundown::lengthsToRead() const
{
	QList<Item> out;
	for (const Item &it : m_items)
		if (it.kind == Item::File && it.fileLengthMs <= 0 && !it.path.isEmpty())
			out << it;
	return out;
}

QList<Item> Rundown::dayView(const QDate &day, qint64 now) const
{
	QList<Item> out = itemsOnDay(day);
	if (day == dayOf(now)) {
		const auto cur = onAirAt(now);
		if (cur && dayOf(cur->startMs) < day)
			out.prepend(*cur);
	}
	return out;
}

Rundown::RowAir Rundown::rowAir(bool engineItem, bool fillerOn, bool stalled)
{
	if (!engineItem)
		return RowAir::No;
	if (fillerOn)
		return RowAir::Filler; // `stalled` is then about the filler, not this item
	return stalled ? RowAir::Opening : RowAir::Playing;
}

QStringList Rundown::stateWords(RowAir air, const RowFacts &f)
{
	QStringList words;
	if (air == RowAir::Playing)
		words << "On air";
	else if (air == RowAir::Opening)
		words << "Cannot open the file, trying again";
	else if (air == RowAir::Filler)
		words << "Not playing, filler on air";
	else if (f.ended)
		words << "Aired";
	else if (f.isNext)
		words << "Next";
	if (f.fromWebsite)
		words << "From website";
	if (air == RowAir::Playing || air == RowAir::Opening)
		return words;
	if (f.fileMissing)
		words << "File missing";
	if (f.sceneMissing)
		words << "Scene missing";
	if (f.overlaps)
		words << "Overlaps";
	if (f.noLength)
		words << "Set length";
	return words;
}

qint64 Rundown::retryGapMs(int tries, qint64 first, qint64 cap)
{
	return std::min(cap, first << std::clamp(tries, 0, 16));
}

QDate Rundown::followDay(const QDate &shown, const QDate &oldToday, const QDate &newToday)
{
	return shown == oldToday ? newToday : shown;
}

bool Rundown::resolveFile(const QString &id, const QString &path, qint64 fileLengthMs)
{
	const int i = indexOf(id);
	if (i < 0 || m_items[i].kind != Item::File)
		return false;
	if (m_items[i].path == path && m_items[i].fileLengthMs == fileLengthMs)
		return false;
	m_items[i].path = path;
	m_items[i].fileLengthMs = fileLengthMs;
	emitDays({dayOf(m_items[i].startMs)});
	return true;
}

void Rundown::upsertSynced(const Item &item)
{
	QSet<QDate> days{dayOf(item.startMs)};
	const int i = indexOf(item.id);
	if (i >= 0) {
		days.insert(dayOf(m_items[i].startMs));
		m_items[i] = item;
		sortItems();
	} else {
		const auto pos = std::upper_bound(m_items.begin(), m_items.end(), item.startMs,
						  [](qint64 v, const Item &it) { return v < it.startMs; });
		m_items.insert(pos, item);
	}
	for (int k = m_tombstones.size() - 1; k >= 0; --k)
		if (m_tombstones[k].id == item.id)
			m_tombstones.removeAt(k);
	emitDays(days);
}

bool Rundown::removeSynced(const QString &id, qint64 deletedAtMs)
{
	const int i = indexOf(id);
	if (i < 0)
		return false;
	const QDate d = dayOf(m_items[i].startMs);
	m_items.removeAt(i);
	bool found = false;
	for (Tombstone &t : m_tombstones)
		if (t.id == id) {
			t.deletedAtMs = deletedAtMs;
			found = true;
		}
	if (!found)
		m_tombstones.append({id, deletedAtMs});
	purgeTombstones();
	emitDays({d});
	return true;
}

bool Rundown::forgetSynced(const QString &id)
{
	const int i = indexOf(id);
	if (i < 0)
		return false;
	const QDate d = dayOf(m_items[i].startMs);
	m_items.removeAt(i);
	emitDays({d});
	return true;
}

std::optional<Tombstone> Rundown::tombstoneOf(const QString &id) const
{
	for (const Tombstone &t : m_tombstones)
		if (t.id == id)
			return t;
	return std::nullopt;
}

bool Rundown::remove(const QString &id)
{
	const int i = indexOf(id);
	if (i < 0)
		return false;
	const QDate d = dayOf(m_items[i].startMs);
	bury(m_items[i].id);
	m_items.removeAt(i);
	purgeTombstones();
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
			bury(m_items[i].id);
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
			m_items[k].updatedAtMs = stamp(); // moved: an edit
			++moved;
		}
		cursor = m_items[k].endMs();
	}
	sortItems();
	if (moved)
		emitDays({day, dayOf(cursor)});
	return moved;
}

int Rundown::copyDay(const QDate &from, const QList<QDate> &targets, CopyMode mode, CopyPreview *preview)
{
	return copyRange(from, QTime(0, 0), QTime(0, 0), targets, std::nullopt, mode, preview);
}

void Rundown::planClear(Plan &p, qint64 a, qint64 b) const
{
	for (const Item &it : m_items)
		if (it.startMs >= a && it.startMs < b)
			p.remove.insert(it.id);
	const QDate last = dayOf(b - 1);
	for (QDate d = dayOf(a); d <= last && p.days.size() < 4000; d = d.addDays(1))
		p.days.insert(d);
}

// Shift copies of `source` by whole days and a clock offset. The local clock time is kept (the date
// moves, then the offset is added on the clock), so a copy across a DST change stays at 20:00.
void Rundown::planShift(Plan &p, const QList<Item> &source, qint64 dayShift, qint64 shiftMs) const
{
	for (const Item &src : source) {
		Item c = src;
		c.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		c.updatedAtMs = stamp(); // a copy is a new item
		const QDate sd = dayOf(src.startMs);
		const QTime st = timeOf(src.startMs);
		const QDateTime n = naive(sd.addDays(dayShift), st).addMSecs(shiftMs);
		c.startMs = toMs(n.date(), n.time());
		p.add.append(c);
		p.days.insert(n.date());
	}
}

int Rundown::commit(Plan &p, CopyPreview *preview)
{
	if (preview) { // a count only: nothing is written, nothing is signalled
		QSet<QDate> landed;
		for (const Item &it : p.add)
			landed.insert(dayOf(it.startMs));
		preview->writeItems = p.add.size();
		preview->writeDays = landed.size();
		preview->removeItems = p.remove.size();
		return p.add.size();
	}
	for (int i = m_items.size() - 1; i >= 0; --i)
		if (p.remove.contains(m_items[i].id)) {
			bury(m_items[i].id);
			m_items.removeAt(i);
		}
	m_items.append(p.add);
	purgeTombstones();
	sortItems();
	emitDays(p.days); // one signal for the whole batch
	return p.add.size();
}

int Rundown::copyRange(const QDate &fromDay, const QTime &from, const QTime &to, const QList<QDate> &targets,
		       std::optional<QTime> targetStart, CopyMode mode, CopyPreview *preview)
{
	// Source window on the source day; if to <= from it runs past midnight.
	const qint64 winStart = toMs(fromDay, from);
	const qint64 winEnd = (to <= from) ? toMs(fromDay.addDays(1), to) : toMs(fromDay, to);
	QList<Item> source = itemsInRange(winStart, winEnd);

	// Wall clock length of the window, and the shift of a new start time.
	const QDateTime nFrom = naive(fromDay, from);
	const QDateTime nTo = (to <= from) ? naive(fromDay.addDays(1), to) : naive(fromDay, to);
	const qint64 windowLen = nFrom.msecsTo(nTo);
	const qint64 shiftMs = targetStart ? qint64(from.msecsTo(*targetStart)) : 0;

	Plan p;
	for (const QDate &target : targets) {
		const qint64 dayShift = fromDay.daysTo(target);
		if (dayShift == 0 && shiftMs == 0)
			continue; // copying onto itself
		if (mode == CopyMode::Replace) {
			const QDateTime tStart = naive(target, from).addMSecs(shiftMs);
			const QDateTime tEnd = tStart.addMSecs(windowLen);
			planClear(p, toMs(tStart.date(), tStart.time()), toMs(tEnd.date(), tEnd.time()));
		}
		planShift(p, source, dayShift, shiftMs);
	}
	return commit(p, preview);
}

int Rundown::copyWeek(const QDate &blockStart, const QList<QDate> &targetBlockStarts, CopyMode mode,
		      CopyPreview *preview)
{
	const qint64 a = dayStartMs(blockStart);
	const qint64 b = dayStartMs(blockStart.addDays(7));
	const QList<Item> source = itemsInRange(a, b);
	Plan p;
	for (const QDate &t : targetBlockStarts) {
		const qint64 dayShift = blockStart.daysTo(t);
		if (dayShift == 0)
			continue;
		if (mode == CopyMode::Replace)
			planClear(p, dayStartMs(t), dayStartMs(t.addDays(7)));
		planShift(p, source, dayShift, 0);
	}
	return commit(p, preview);
}

CopyReport Rundown::copyMonth(const QDate &sourceMonth, const QList<QDate> &targetMonths, MonthAlign align,
			      CopyMode mode, CopyPreview *preview)
{
	CopyReport rep;
	const QDate src1(sourceMonth.year(), sourceMonth.month(), 1);
	Plan p;
	for (const QDate &tm : targetMonths) {
		const QDate t1(tm.year(), tm.month(), 1);
		if (t1 == src1)
			continue;
		if (mode == CopyMode::Replace)
			planClear(p, dayStartMs(t1), dayStartMs(t1.addMonths(1)));
		const MonthMapping mm = mapMonth(src1, t1, align);
		for (const DayMap &m : mm.maps) {
			const QList<Item> day = itemsOnDay(m.from);
			planShift(p, day, m.from.daysTo(m.to), 0);
		}
		for (const DayMap &m : mm.skipped)
			if (!itemsOnDay(m.from).isEmpty())
				rep.skipped.append({m.from, t1});
	}
	rep.copied = commit(p, preview);
	return rep;
}

QList<QDate> Rundown::repeatDates(const QDate &first, int everyDays, const QDate &until, int max)
{
	QList<QDate> out;
	if (everyDays < 1 || !first.isValid() || !until.isValid())
		return out;
	for (QDate d = first; d <= until && out.size() < max; d = d.addDays(everyDays))
		out << d;
	return out;
}

QList<QDate> Rundown::weekTargets(const QDate &blockStart, int weeks, const QDate &until)
{
	QList<QDate> out;
	if (weeks > 0) {
		for (int i = 1; i <= weeks && i <= 520; ++i)
			out << blockStart.addDays(7 * i);
	} else {
		for (int i = 1; i <= 520; ++i) {
			const QDate d = blockStart.addDays(7 * i);
			if (d > until)
				break;
			out << d;
		}
	}
	return out;
}

QList<QDate> Rundown::monthTargets(const QDate &sourceMonth, int count)
{
	QList<QDate> out;
	const QDate first(sourceMonth.year(), sourceMonth.month(), 1);
	for (int i = 1; i <= count && i <= 120; ++i)
		out << first.addMonths(i);
	return out;
}

MonthMapping Rundown::mapMonth(const QDate &sourceMonth, const QDate &targetMonth, MonthAlign align)
{
	MonthMapping mm;
	const QDate s1(sourceMonth.year(), sourceMonth.month(), 1);
	const QDate t1(targetMonth.year(), targetMonth.month(), 1);
	for (int d = 1; d <= s1.daysInMonth(); ++d) {
		const QDate from(s1.year(), s1.month(), d);
		QDate to;
		if (align == MonthAlign::SameDates) {
			if (d <= t1.daysInMonth())
				to = QDate(t1.year(), t1.month(), d);
		} else {
			// The nth weekday of the source month lands on the nth same weekday of the target month.
			const int n = (d - 1) / 7;
			const int wd = from.dayOfWeek();
			const int first = 1 + ((wd - t1.dayOfWeek() + 7) % 7);
			const int day = first + 7 * n;
			if (day <= t1.daysInMonth())
				to = QDate(t1.year(), t1.month(), day);
		}
		if (to.isValid())
			mm.maps.append({from, to});
		else
			mm.skipped.append({from, QDate()});
	}
	return mm;
}

QList<Item> Rundown::itemsInRange(qint64 fromMs, qint64 toMs) const
{
	QList<Item> out;
	for (const Item &it : m_items) {
		if (it.startMs >= toMs)
			break; // sorted by start
		if (it.startMs >= fromMs)
			out.append(it);
	}
	return out;
}

DaySummary Rundown::summarize(const QDate &day, qint64 gapThresholdMs) const
{
	DaySummary s;
	const QList<Item> items = itemsInRange(dayStartMs(day), dayStartMs(day.addDays(1)));
	s.count = items.size();
	if (items.isEmpty())
		return s;
	s.firstStartMs = items.first().startMs;
	qint64 airCursor = -1, slotCursor = -1;
	for (const Item &it : items) {
		if (it.durationMs <= 0) {
			++s.unsetLength;
			continue;
		}
		if (airCursor >= 0 && it.startMs - airCursor >= gapThresholdMs) {
			++s.gapCount;
			s.longestGapMs = std::max(s.longestGapMs, it.startMs - airCursor);
		}
		if (slotCursor >= 0 && it.startMs < slotCursor)
			s.overlaps = true;
		airCursor = std::max(airCursor, it.airEndMs());
		slotCursor = std::max(slotCursor, it.endMs());
	}
	s.lastEndMs = airCursor >= 0 ? airCursor : s.firstStartMs;
	return s;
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
	purgeTombstones(); // ageing out old items is housekeeping, not a deletion: no tombstone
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
		o["updatedAt"] = isoUtc(it.updatedAtMs);
		if (!it.fileId.isEmpty())
			o["fileId"] = it.fileId;
		arr.append(o);
	}
	QJsonArray tomb;
	for (const Tombstone &t : m_tombstones) {
		QJsonObject o;
		o["id"] = t.id;
		o["deletedAt"] = isoUtc(t.deletedAtMs);
		tomb.append(o);
	}
	QJsonObject root;
	root["format"] = "evotv-playout-rundown";
	root["version"] = 3; // 3 adds updatedAt per item and the tombstones; 2 added in/out points; 1 and 2 files still load
	root["items"] = arr;
	root["tombstones"] = tomb;
	return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

bool Rundown::fromJson(const QByteArray &data, QString *error, qint64 defaultUpdatedMs)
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
	if (root["version"].toInt(1) > 3) {
		if (error)
			*error = "The rundown file was written by a newer version of the plugin";
		return false;
	}
	const qint64 fallback = defaultUpdatedMs > 0 ? defaultUpdatedMs : stamp();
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
		it.fileId = o["fileId"].toString();
		const QString up = o["updatedAt"].toString();
		it.updatedAtMs = (!up.isEmpty() && QDateTime::fromString(up, Qt::ISODateWithMs).isValid()) ? fromIso(up) : fallback;
		if (it.id.isEmpty())
			it.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		items.append(it);
	}
	QList<Tombstone> tombs;
	for (const QJsonValue &v : root["tombstones"].toArray()) {
		const QJsonObject o = v.toObject();
		const QString at = o["deletedAt"].toString();
		if (o["id"].toString().isEmpty() || !QDateTime::fromString(at, Qt::ISODateWithMs).isValid())
			continue;
		tombs.append({o["id"].toString(), fromIso(at)});
	}
	m_items = items;
	m_tombstones = tombs;
	purgeTombstones();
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
	const qint64 fileTime = QFileInfo(f).lastModified().toMSecsSinceEpoch();
	return fromJson(f.readAll(), error, fileTime);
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
