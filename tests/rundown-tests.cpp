// Plain executable tests for the Rundown (no Qt Test in the deps). Exit code 0 means all passed.
#include "../src/rundown.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTemporaryDir>
#include <cstdio>
#include <cstdlib>

static int g_pass = 0, g_fail = 0;
#define CHECK(cond)                                                                      \
	do {                                                                             \
		if (cond) {                                                              \
			++g_pass;                                                        \
		} else {                                                                 \
			++g_fail;                                                        \
			std::printf("FAIL line %d: %s\n", __LINE__, #cond);              \
		}                                                                        \
	} while (0)

static const qint64 MIN = 60 * 1000;
static const qint64 H = 60 * MIN;

static Item mk(Rundown &r, const QDate &d, const char *t, qint64 durMin, const char *title)
{
	Item it;
	it.startMs = r.toMs(d, QTime::fromString(t, "HH:mm"));
	it.durationMs = durMin * MIN;
	it.kind = Item::File;
	it.path = QString("C:/media/%1.mp4").arg(title);
	it.title = title;
	return it;
}

static QStringList titles(const QList<Item> &l)
{
	QStringList s;
	for (const Item &i : l)
		s << i.title;
	return s;
}

static void testZone(const QTimeZone &zone, const char *label)
{
	std::printf("-- zone %s\n", label);
	Rundown r(zone);
	const QDate d(2026, 12, 7);
	r.add(mk(r, d, "08:00", 60, "A"));
	r.add(mk(r, d, "09:00", 30, "B"));
	r.add(mk(r, d, "20:00", 90, "C"));
	r.add(mk(r, d.addDays(1), "01:00", 45, "N"));

	// itemsOnDay is by local day
	CHECK(titles(r.itemsOnDay(d)) == QStringList({"A", "B", "C"}));
	CHECK(titles(r.itemsOnDay(d.addDays(1))) == QStringList({"N"}));

	// onAirAt / nextAfter
	CHECK(r.onAirAt(r.toMs(d, QTime(8, 30)))->title == "A");
	CHECK(r.onAirAt(r.toMs(d, QTime(9, 0)))->title == "B"); // start inclusive, end exclusive
	CHECK(!r.onAirAt(r.toMs(d, QTime(9, 30))).has_value());
	CHECK(r.nextAfter(r.toMs(d, QTime(9, 30)))->title == "C");
	CHECK(r.nextAfter(r.toMs(d, QTime(8, 0)))->title == "B"); // strictly after
	CHECK(!r.nextAfter(r.toMs(d.addDays(1), QTime(1, 0))).has_value());

	// Copy day, Add: target keeps its own item and gets three more
	QList<QDate> t{d.addDays(2)};
	r.add(mk(r, d.addDays(2), "12:00", 10, "X"));
	CHECK(r.copyDay(d, t, Rundown::CopyMode::Add) == 3);
	CHECK(titles(r.itemsOnDay(d.addDays(2))) == QStringList({"A", "B", "X", "C"}));
	// Copy day, Replace: target is emptied first
	CHECK(r.copyDay(d, t, Rundown::CopyMode::Replace) == 3);
	CHECK(titles(r.itemsOnDay(d.addDays(2))) == QStringList({"A", "B", "C"}));
	// Clock times are kept on the new day
	CHECK(r.itemsOnDay(d.addDays(2))[0].startMs == r.toMs(d.addDays(2), QTime(8, 0)));
	// Source untouched, copies have new ids
	CHECK(r.itemsOnDay(d).size() == 3);
	CHECK(r.itemsOnDay(d)[0].id != r.itemsOnDay(d.addDays(2))[0].id);
	// A target equal to the source is skipped
	CHECK(r.copyDay(d, {d}, Rundown::CopyMode::Replace) == 0);
	CHECK(r.itemsOnDay(d).size() == 3);

	// Copy range: only STARTS in [08:30, 21:00) -> B (09:00) and C (20:00)
	const QDate e = d.addDays(10);
	CHECK(r.copyRange(d, QTime(8, 30), QTime(21, 0), {e}, std::nullopt, Rundown::CopyMode::Add) == 2);
	CHECK(titles(r.itemsOnDay(e)) == QStringList({"B", "C"}));
	CHECK(r.itemsOnDay(e)[0].startMs == r.toMs(e, QTime(9, 0)));
	// New start time: window starts 08:30, target start 10:00 -> shift +1h30
	const QDate f = d.addDays(11);
	CHECK(r.copyRange(d, QTime(8, 30), QTime(21, 0), {f}, QTime(10, 0), Rundown::CopyMode::Add) == 2);
	CHECK(r.itemsOnDay(f)[0].startMs == r.toMs(f, QTime(10, 30)));
	CHECK(r.itemsOnDay(f)[1].startMs == r.toMs(f, QTime(21, 30)));
	// Replace removes only items whose START is in the target window
	const QDate g = d.addDays(12);
	r.add(mk(r, g, "07:00", 30, "before"));  // outside window
	r.add(mk(r, g, "09:30", 30, "inside"));  // inside [08:30,21:00)
	r.add(mk(r, g, "21:30", 30, "after"));   // outside
	CHECK(r.copyRange(d, QTime(8, 30), QTime(21, 0), {g}, std::nullopt, Rundown::CopyMode::Replace) == 2);
	CHECK(titles(r.itemsOnDay(g)) == QStringList({"before", "B", "C", "after"}));
	// Window past midnight: from 20:00 to 02:00 next day picks C (20:00) and N (01:00 next day)
	const QDate h = d.addDays(20);
	CHECK(r.copyRange(d, QTime(20, 0), QTime(2, 0), {h}, std::nullopt, Rundown::CopyMode::Add) == 2);
	CHECK(titles(r.itemsOnDay(h)) == QStringList({"C"}));
	CHECK(titles(r.itemsOnDay(h.addDays(1))) == QStringList({"N"}));
	// Several targets at once
	const QDate m1 = d.addDays(30), m2 = d.addDays(31), m3 = d.addDays(32);
	CHECK(r.copyDay(d, {m1, m2, m3}, Rundown::CopyMode::Add) == 9);

	// onAirAt with overlaps: later start wins, earlier resumes after the short insert ends
	Rundown o(zone);
	const QDate od(2027, 1, 4);
	o.add(mk(o, od, "10:00", 60, "long"));
	o.add(mk(o, od, "10:20", 10, "insert"));
	CHECK(o.onAirAt(o.toMs(od, QTime(10, 10)))->title == "long");
	CHECK(o.onAirAt(o.toMs(od, QTime(10, 25)))->title == "insert");
	CHECK(o.onAirAt(o.toMs(od, QTime(10, 30)))->title == "long");
	CHECK(o.onAirAt(o.toMs(od, QTime(11, 0))) == std::nullopt);
	CHECK(o.overlappingIds().size() == 2);
	CHECK(o.nextBoundaryAfter(o.toMs(od, QTime(10, 10))) == o.toMs(od, QTime(10, 20)));
	CHECK(o.lastBoundaryAtOrBefore(o.toMs(od, QTime(10, 25))) == o.toMs(od, QTime(10, 20)));

	// Chain: following items start when the previous one ends
	Rundown c(zone);
	const QDate cd(2027, 1, 5);
	const QString first = c.add(mk(c, cd, "06:00", 30, "one"));
	c.add(mk(c, cd, "07:00", 20, "two"));
	c.add(mk(c, cd, "09:00", 10, "three"));
	CHECK(c.chainFrom(first) == 2);
	const QList<Item> day = c.itemsOnDay(cd);
	CHECK(day[1].startMs == c.toMs(cd, QTime(6, 30)));
	CHECK(day[2].startMs == c.toMs(cd, QTime(6, 50)));
	CHECK(titles(day) == QStringList({"one", "two", "three"}));
	CHECK(c.overlappingIds().isEmpty());

	// Edit and remove, clear day
	Item two = day[1];
	two.title = "two b";
	CHECK(c.update(two));
	CHECK(c.find(two.id)->title == "two b");
	CHECK(c.remove(two.id));
	CHECK(!c.find(two.id).has_value());
	CHECK(c.clearDay(cd) == 2);
	CHECK(c.all().isEmpty());

	// Prune drops items that ended long ago, keeps the rest
	Rundown p(zone);
	p.add(mk(p, QDate(2026, 1, 1), "10:00", 30, "old"));
	p.add(mk(p, QDate(2027, 1, 1), "10:00", 30, "new"));
	CHECK(p.prune(p.toMs(QDate(2026, 6, 1), QTime(0, 0))) == 1);
	CHECK(p.all().size() == 1 && p.all()[0].title == "new");

	// JSON round trip, including a live item and zone-independent UTC start
	Rundown j(zone);
	Item live;
	live.startMs = j.toMs(od, QTime(18, 0));
	live.durationMs = 2 * H;
	live.kind = Item::Live;
	live.scene = "Test Live";
	live.title = "Final";
	live.subtitle = "Grand final";
	j.add(live);
	j.add(mk(j, od, "09:00", 20, "file"));
	QTemporaryDir dir;
	const QString path = dir.filePath("rundown.json");
	CHECK(j.save(path));
	CHECK(j.save(path)); // second save leaves the previous one as .bak
	CHECK(QFile::exists(path + ".bak"));
	Rundown k(zone);
	CHECK(k.load(path));
	CHECK(k.all().size() == 2);
	CHECK(k.all()[1].kind == Item::Live && k.all()[1].scene == "Test Live");
	CHECK(k.all()[1].startMs == live.startMs && k.all()[1].durationMs == 2 * H);
	CHECK(k.all()[1].subtitle == "Grand final");
	CHECK(k.all()[0].path == "C:/media/file.mp4");
	CHECK(k.toJson().contains("evotv-playout-rundown"));
	Rundown bad(zone);
	QString err;
	CHECK(!bad.fromJson("{\"format\":\"nope\"}", &err));
}

static void testDst()
{
	std::printf("-- DST (America/New_York, spring forward 2027-03-14)\n");
	QTimeZone ny("America/New_York");
	CHECK(ny.isValid());
	if (!ny.isValid())
		return;
	Rundown r(ny);
	const QDate before(2027, 3, 13), after(2027, 3, 14);
	Item it;
	it.startMs = r.toMs(before, QTime(20, 0));
	it.durationMs = H;
	it.title = "evening";
	r.add(it);
	// Copy the next day (DST day): 20:00 local stays 20:00 local, UTC offset differs by one hour
	CHECK(r.copyDay(before, {after}, Rundown::CopyMode::Add) == 1);
	const Item c = r.itemsOnDay(after)[0];
	CHECK(r.timeOf(c.startMs) == QTime(20, 0));
	CHECK(c.startMs - it.startMs == 23 * H);
	// A day has 23 hours: next-day start is 23h after this day's start
	CHECK(r.dayStartMs(after.addDays(1)) - r.dayStartMs(after) == 23 * H);
}

static void testCorrupt()
{
	Rundown r(QTimeZone::utc());
	QString err;
	Item it;
	it.startMs = 1000000;
	it.durationMs = 60000;
	it.title = "keep";
	r.add(it);
	// Garbage, wrong format, bad item: every one fails and leaves the rundown untouched.
	CHECK(!r.fromJson("{ not json", &err));
	CHECK(!r.fromJson("{\"format\":\"other\",\"items\":[]}", &err));
	CHECK(!r.fromJson("{\"format\":\"evotv-playout-rundown\"}", &err));
	CHECK(!r.fromJson("{\"format\":\"evotv-playout-rundown\",\"items\":[{\"id\":\"x\",\"start\":\"nope\"}]}", &err));
	CHECK(r.all().size() == 1 && r.all()[0].title == "keep");
	CHECK(r.fromJson(r.toJson(), &err));
	CHECK(r.all().size() == 1);
}

static void testInOut()
{
	Rundown r(QTimeZone::utc());
	QString err;
	// A version 1 file (no in/out fields) still loads, with in 0 and out 0.
	const QByteArray v1 = "{\"format\":\"evotv-playout-rundown\",\"version\":1,\"items\":[{\"id\":\"a\","
			      "\"start\":\"2026-12-08T10:00:00.000Z\",\"durationMs\":60000,\"kind\":\"file\","
			      "\"path\":\"x.mp4\",\"scene\":\"\",\"title\":\"old\",\"subtitle\":\"\"}]}";
	CHECK(r.fromJson(v1, &err));
	CHECK(r.all().size() == 1);
	CHECK(r.all()[0].inPointMs == 0 && r.all()[0].outPointMs == 0 && r.all()[0].fileLengthMs == 0);
	CHECK(r.all()[0].durationMs == 60000);
	CHECK(!r.fromJson("{\"format\":\"evotv-playout-rundown\",\"version\":4,\"items\":[]}", &err));
	CHECK(r.all().size() == 1);

	// Version 2 round trip.
	Rundown r2(QTimeZone::utc());
	Item it;
	it.startMs = r2.toMs(QDate(2026, 12, 8), QTime(10, 0));
	it.inPointMs = 10000;
	it.outPointMs = 40000;
	it.fileLengthMs = 60000;
	it.durationMs = 30000;
	it.title = "part";
	it.path = "y.mp4";
	r2.add(it);
	const QByteArray j = r2.toJson();
	CHECK(j.contains("\"version\": 3"));
	Rundown r3(QTimeZone::utc());
	CHECK(r3.fromJson(j, &err));
	const Item b = r3.all()[0];
	CHECK(b.inPointMs == 10000 && b.outPointMs == 40000 && b.fileLengthMs == 60000 && b.durationMs == 30000);

	// Lengths: out minus in, or file length minus in when out is 0.
	CHECK(b.playLenMs() == 30000);
	Item c = b;
	c.outPointMs = 0;
	CHECK(c.playLenMs() == 50000);
	c.fileLengthMs = 0;
	CHECK(c.playLenMs() == 0); // unknown

	// Take offset math: position in the file is the in point plus the time into the slot.
	const qint64 S = b.startMs;
	CHECK(b.filePositionAt(S) == 10000);
	CHECK(b.filePositionAt(S + 5000) == 15000);
	CHECK(b.filePositionAt(S - 1000) == 10000);
	// Resume after a restart 20 s into the slot lands at in + 20 s.
	CHECK(b.filePositionAt(S + 20000) == 30000);

	// Out point earlier than the slot end: the slot is 60 s but the picture stops after 30 s.
	Item d = b;
	d.durationMs = 60000;
	CHECK(d.endMs() == S + 60000);
	CHECK(d.airEndMs() == S + 30000);
	Rundown r4(QTimeZone::utc());
	r4.add(d);
	CHECK(r4.onAirAt(S + 29999).has_value());
	CHECK(!r4.onAirAt(S + 30000).has_value()); // filler from here to the next boundary
	CHECK(r4.nextBoundaryAfter(S + 1) == S + 30000);
	CHECK(r4.lastBoundaryAtOrBefore(S + 31000) == S + 30000);
	// A slot shorter than the part keeps the slot.
	Item e = b;
	e.durationMs = 20000;
	CHECK(e.airEndMs() == S + 20000);

	// Copy day carries in and out.
	const QDate day(2026, 12, 8), next(2026, 12, 9);
	CHECK(r4.copyDay(day, {next}, Rundown::CopyMode::Add) == 1);
	const Item cp = r4.itemsOnDay(next)[0];
	CHECK(cp.inPointMs == 10000 && cp.outPointMs == 40000 && cp.fileLengthMs == 60000);
	// Key changes with the in point so an edit retakes the item.
	Item f = b;
	f.inPointMs = 12000;
	CHECK(f.key() != b.key());
}


// ------------------------------------------------------------------ planning ahead (inbox 6 and 7)

static void testPlanning(const QTimeZone &zone, const char *label)
{
	std::printf("-- planning %s\n", label);
	// Pure date helpers
	const QDate a(2027, 1, 28);
	CHECK(Rundown::repeatDates(a, 7, QDate(2027, 3, 1)) ==
	      QList<QDate>({QDate(2027, 1, 28), QDate(2027, 2, 4), QDate(2027, 2, 11), QDate(2027, 2, 18), QDate(2027, 2, 25)}));
	CHECK(Rundown::repeatDates(a, 0, QDate(2027, 3, 1)).isEmpty());
	CHECK(Rundown::repeatDates(a, 7, QDate(2027, 1, 1)).isEmpty());
	CHECK(Rundown::repeatDates(a, 1, QDate(2027, 12, 31), 10).size() == 10);
	CHECK(Rundown::repeatDates(a, 7, a) == QList<QDate>({a})); // until is inclusive
	const QDate mon(2026, 12, 7);
	CHECK(Rundown::weekTargets(mon, 3, QDate()) ==
	      QList<QDate>({QDate(2026, 12, 14), QDate(2026, 12, 21), QDate(2026, 12, 28)}));
	CHECK(Rundown::weekTargets(mon, 0, QDate(2027, 1, 5)).size() == 4); // Dec 14, 21, 28, Jan 4
	CHECK(Rundown::weekTargets(mon, 0, QDate(2027, 1, 3)).size() == 3);
	CHECK(Rundown::weekTargets(mon, 0, QDate(2026, 12, 10)).isEmpty());
	CHECK(Rundown::monthTargets(QDate(2026, 11, 17), 3) ==
	      QList<QDate>({QDate(2026, 12, 1), QDate(2027, 1, 1), QDate(2027, 2, 1)}));

	// itemsInRange is half open and summarize reads gaps, overlaps and unset lengths
	{
		Rundown r(zone);
		const QDate d(2027, 1, 6);
		r.add(mk(r, d, "08:00", 60, "A"));
		r.add(mk(r, d, "10:00", 30, "B")); // gap 08:00+60 = 09:00 to 10:00 = 60 min
		r.add(mk(r, d, "10:20", 30, "C")); // overlaps B (B ends 10:30)
		r.add(mk(r, d, "11:00", 0, "D"));  // no length yet
		r.add(mk(r, d.addDays(1), "00:00", 30, "next day"));
		CHECK(r.itemsInRange(r.toMs(d, QTime(8, 0)), r.toMs(d, QTime(10, 0))).size() == 1); // end excluded
		CHECK(r.itemsInRange(r.toMs(d, QTime(8, 0)), r.toMs(d, QTime(10, 1))).size() == 2);
		CHECK(r.itemsInRange(r.dayStartMs(d), r.dayStartMs(d.addDays(2))).size() == 5);
		const DaySummary s = r.summarize(d, 5 * MIN);
		CHECK(s.count == 4);
		CHECK(s.firstStartMs == r.toMs(d, QTime(8, 0)));
		CHECK(s.lastEndMs == r.toMs(d, QTime(10, 50)));
		CHECK(s.gapCount == 1 && s.longestGapMs == 60 * MIN);
		CHECK(s.overlaps);
		CHECK(s.unsetLength == 1);
		CHECK(r.summarize(d, 61 * MIN).gapCount == 0); // threshold is "at least"
		CHECK(r.summarize(d, 60 * MIN).gapCount == 1);
		CHECK(r.summarize(d.addDays(5), 5 * MIN).count == 0);
		CHECK(!r.summarize(d.addDays(1), 5 * MIN).overlaps);
	}

	// Copy week: a 7 day block starting on a Wednesday, onto the following 2 weeks
	{
		Rundown r(zone);
		const QDate wed(2027, 1, 6); // a Wednesday
		r.add(mk(r, wed, "08:00", 60, "W1"));
		r.add(mk(r, wed.addDays(2), "20:00", 60, "W2")); // Friday
		r.add(mk(r, wed.addDays(6), "23:30", 60, "W3")); // next Tuesday, last day of the block
		r.add(mk(r, wed.addDays(7), "09:00", 30, "outside")); // the next block, not copied
		int nsig = 0;
		QObject::connect(&r, &Rundown::changed, [&](const QList<QDate> &) { ++nsig; });
		CHECK(r.copyWeek(wed, Rundown::weekTargets(wed, 2, QDate()), Rundown::CopyMode::Add) == 6);
		CHECK(nsig == 1); // one batch, one signal
		CHECK(titles(r.itemsOnDay(wed.addDays(7))) == QStringList({"W1", "outside"}));
		CHECK(r.itemsOnDay(wed.addDays(7))[0].startMs == r.toMs(wed.addDays(7), QTime(8, 0)));
		CHECK(titles(r.itemsOnDay(wed.addDays(9))) == QStringList({"W2"}));
		CHECK(titles(r.itemsOnDay(wed.addDays(13))) == QStringList({"W3"}));
		CHECK(titles(r.itemsOnDay(wed.addDays(14))) == QStringList({"W1"}));
		CHECK(titles(r.itemsOnDay(wed.addDays(20))) == QStringList({"W3"}));
		CHECK(r.itemsOnDay(wed).size() == 1); // source untouched
		// Replace empties the target block first, only inside the 7 days
		Rundown q(zone);
		q.add(mk(q, wed, "08:00", 60, "S"));
		q.add(mk(q, wed.addDays(8), "12:00", 30, "gone"));        // inside block 1
		q.add(mk(q, wed.addDays(14), "00:00", 30, "kept"));       // first moment of block 2 start is block 2: replaced
		q.add(mk(q, wed.addDays(21), "00:00", 30, "after"));      // first moment after block 2: kept
		CHECK(q.copyWeek(wed, {wed.addDays(7), wed.addDays(14)}, Rundown::CopyMode::Replace) == 2);
		CHECK(titles(q.itemsInRange(q.dayStartMs(wed.addDays(7)), q.dayStartMs(wed.addDays(21)))) == QStringList({"S", "S"}));
		CHECK(titles(q.itemsOnDay(wed.addDays(21))) == QStringList({"after"}));
		// A block copied onto itself is skipped
		CHECK(q.copyWeek(wed, {wed}, Rundown::CopyMode::Replace) == 0);
	}

	// Repeat until on Copy day and Copy time range (month end crossed)
	{
		Rundown r(zone);
		const QDate d(2027, 1, 25);
		r.add(mk(r, d, "09:00", 30, "A"));
		r.add(mk(r, d, "21:00", 30, "B"));
		const QList<QDate> t = Rundown::repeatDates(d.addDays(2), 2, QDate(2027, 2, 6)); // 27, 29 Jan, 31 Jan, 2, 4, 6 Feb
		CHECK(t.size() == 6);
		CHECK(r.copyDay(d, t, Rundown::CopyMode::Add) == 12);
		CHECK(r.itemsOnDay(QDate(2027, 1, 31)).size() == 2);
		CHECK(r.itemsOnDay(QDate(2027, 2, 6)).size() == 2);
		CHECK(r.itemsOnDay(QDate(2027, 2, 5)).size() == 0);
		CHECK(r.copyRange(d, QTime(20, 0), QTime(23, 0), Rundown::repeatDates(QDate(2027, 2, 8), 7, QDate(2027, 3, 1)),
				  std::nullopt, Rundown::CopyMode::Add) == 4); // Feb 8, 15, 22, Mar 1
		CHECK(titles(r.itemsOnDay(QDate(2027, 3, 1))) == QStringList({"B"}));
	}

	// Month mapping
	{
		const MonthMapping same = Rundown::mapMonth(QDate(2027, 1, 10), QDate(2027, 2, 3), MonthAlign::SameDates);
		CHECK(same.maps.size() == 28 && same.skipped.size() == 3);
		CHECK(same.maps[4].from == QDate(2027, 1, 5) && same.maps[4].to == QDate(2027, 2, 5));
		CHECK(same.skipped[0].from == QDate(2027, 1, 29) && same.skipped[2].from == QDate(2027, 1, 31));
		const MonthMapping wd = Rundown::mapMonth(QDate(2027, 1, 1), QDate(2027, 2, 1), MonthAlign::SameWeekdays);
		// 1 Jan 2027 is a Friday and 1 Feb 2027 is a Monday: first Friday is 5 Feb
		CHECK(wd.maps[0].from == QDate(2027, 1, 1) && wd.maps[0].to == QDate(2027, 2, 5));
		CHECK(wd.maps[4].from == QDate(2027, 1, 5) && wd.maps[4].to == QDate(2027, 2, 2)); // 1st Tuesday
		CHECK(wd.maps[11].from == QDate(2027, 1, 12) && wd.maps[11].to == QDate(2027, 2, 9)); // 2nd Tuesday
		for (const DayMap &m : wd.maps)
			CHECK(m.from.dayOfWeek() == m.to.dayOfWeek() && (m.from.day() - 1) / 7 == (m.to.day() - 1) / 7);
		// 5th Fri, Sat, Sun of January have no place in February 2027
		CHECK(wd.skipped.size() == 3 && wd.skipped[0].from == QDate(2027, 1, 29));
		CHECK(wd.maps.size() + wd.skipped.size() == 31);
		// 2028 is a leap year: 29 Jan lands on 29 Feb
		const MonthMapping leap = Rundown::mapMonth(QDate(2028, 1, 1), QDate(2028, 2, 1), MonthAlign::SameDates);
		CHECK(leap.skipped.size() == 2 && leap.maps.size() == 29);
	}

	// Copy month: same dates, skipped days listed, Replace empties the whole target month
	{
		Rundown r(zone);
		r.add(mk(r, QDate(2027, 1, 5), "20:00", 60, "tue5"));
		r.add(mk(r, QDate(2027, 1, 12), "20:00", 60, "tue12"));
		r.add(mk(r, QDate(2027, 1, 29), "20:00", 60, "fri29"));
		r.add(mk(r, QDate(2027, 1, 31), "20:00", 60, "sun31"));
		r.add(mk(r, QDate(2027, 2, 20), "10:00", 60, "old"));
		r.add(mk(r, QDate(2027, 3, 1), "10:00", 60, "march"));
		int nsig = 0;
		QObject::connect(&r, &Rundown::changed, [&](const QList<QDate> &) { ++nsig; });
		CopyReport rep = r.copyMonth(QDate(2027, 1, 15), {QDate(2027, 2, 1)}, MonthAlign::SameDates, Rundown::CopyMode::Replace);
		CHECK(nsig == 1);
		CHECK(rep.copied == 2);
		CHECK(rep.skipped.size() == 2 && rep.skipped[0].from == QDate(2027, 1, 29) && rep.skipped[1].from == QDate(2027, 1, 31));
		CHECK(rep.skipped[0].to == QDate(2027, 2, 1));
		CHECK(r.itemsOnDay(QDate(2027, 2, 5)).size() == 1 && r.itemsOnDay(QDate(2027, 2, 12)).size() == 1);
		CHECK(r.itemsOnDay(QDate(2027, 2, 20)).isEmpty()); // Replace emptied February
		CHECK(r.itemsOnDay(QDate(2027, 3, 1)).size() == 1); // March untouched
		// Same weekdays onto March: the 1st Tuesday (5 Jan) lands on 2 Mar, the 2nd (12 Jan) on 9 Mar
		rep = r.copyMonth(QDate(2027, 1, 1), {QDate(2027, 3, 1)}, MonthAlign::SameWeekdays, Rundown::CopyMode::Add);
		CHECK(r.itemsOnDay(QDate(2027, 3, 2)).size() == 1 && r.itemsOnDay(QDate(2027, 3, 2))[0].title == "tue5");
		CHECK(r.itemsOnDay(QDate(2027, 3, 9)).size() == 1 && r.itemsOnDay(QDate(2027, 3, 9))[0].title == "tue12");
		// 29 Jan is a 5th Friday and 31 Jan a 5th Sunday; March 2027 has only four of each
		CHECK(rep.skipped.size() == 2 && rep.skipped[0].from == QDate(2027, 1, 29) && rep.skipped[1].from == QDate(2027, 1, 31));
		CHECK(r.itemsOnDay(QDate(2027, 3, 28)).isEmpty());
		CHECK(r.itemsOnDay(QDate(2027, 3, 1)).size() == 1);                           // Add kept "march"
		// A month copied onto itself is skipped
		CHECK(r.copyMonth(QDate(2027, 1, 1), {QDate(2027, 1, 20)}, MonthAlign::SameDates, Rundown::CopyMode::Replace).copied == 0);
		CHECK(r.itemsOnDay(QDate(2027, 1, 5)).size() == 1);
		// Following months over the year end
		Rundown y(zone);
		y.add(mk(y, QDate(2026, 11, 10), "18:00", 30, "N"));
		CHECK(y.copyMonth(QDate(2026, 11, 1), Rundown::monthTargets(QDate(2026, 11, 1), 3), MonthAlign::SameDates, Rundown::CopyMode::Add).copied == 3);
		CHECK(y.itemsOnDay(QDate(2027, 1, 10)).size() == 1 && y.itemsOnDay(QDate(2027, 2, 10)).size() == 1);
	}

	// A preview counts what a copy would do and changes nothing (the confirmation in the dock reads it)
	{
		Rundown r(zone);
		const QDate wed(2027, 1, 6);
		r.add(mk(r, wed, "08:00", 60, "W1"));
		r.add(mk(r, wed.addDays(2), "20:00", 60, "W2"));
		r.add(mk(r, wed.addDays(7), "09:00", 30, "old1")); // in the first target week
		r.add(mk(r, wed.addDays(8), "09:00", 30, "old2"));
		r.add(mk(r, wed.addDays(14), "09:00", 30, "after")); // in no target week
		int nsig = 0;
		QObject::connect(&r, &Rundown::changed, [&](const QList<QDate> &) { ++nsig; });
		const int before = r.all().size();
		CopyPreview pv;
		CHECK(r.copyWeek(wed, Rundown::weekTargets(wed, 1, QDate()), Rundown::CopyMode::Replace, &pv) == 2);
		CHECK(pv.writeItems == 2 && pv.writeDays == 2 && pv.removeItems == 2);
		CHECK(r.all().size() == before && nsig == 0); // nothing written, nothing signalled
		CHECK(r.copyWeek(wed, Rundown::weekTargets(wed, 1, QDate()), Rundown::CopyMode::Add, &pv) == 2 && pv.removeItems == 0);
		CHECK(r.copyDay(wed, {wed.addDays(1), wed.addDays(3)}, Rundown::CopyMode::Add, &pv) == 2 && pv.writeDays == 2);
		CHECK(r.copyRange(wed, QTime(8, 0), QTime(9, 0), {wed.addDays(1)}, std::nullopt, Rundown::CopyMode::Replace, &pv) == 1);
		CHECK(r.all().size() == before && nsig == 0);
		// The same copy for real then matches the preview
		CHECK(r.copyWeek(wed, Rundown::weekTargets(wed, 1, QDate()), Rundown::CopyMode::Replace) == 2);
		CHECK(r.all().size() == before - 2 + 2 && nsig == 1);
		CHECK(titles(r.itemsOnDay(wed.addDays(14))) == QStringList({"after"})); // outside the window: kept
	}
}

static void testPlanningDst()
{
	std::printf("-- planning across DST\n");
	// America/New_York: clocks go forward on Sunday 14 March 2027 and back on 7 November 2027.
	const QTimeZone ny("America/New_York");
	Rundown r(ny);
	const QDate mon(2027, 3, 8); // block 8 to 14 March ends on the spring forward day
	r.add(mk(r, mon, "20:00", 60, "evening"));
	r.add(mk(r, QDate(2027, 3, 14), "23:30", 30, "late"));
	CHECK(r.copyWeek(mon, {QDate(2027, 3, 15), QDate(2027, 3, 22)}, Rundown::CopyMode::Add) == 4);
	const Item e1 = r.itemsOnDay(QDate(2027, 3, 15))[0];
	CHECK(r.timeOf(e1.startMs) == QTime(20, 0));
	// 8 March 20:00 is EST (UTC-5), 15 March 20:00 is EDT (UTC-4): the UTC gap is 7 days minus 1 hour
	CHECK(e1.startMs - r.itemsOnDay(mon)[0].startMs == 7 * 24 * H - H);
	CHECK(r.timeOf(r.itemsOnDay(QDate(2027, 3, 21))[0].startMs) == QTime(23, 30));
	// A Replace of the block that holds the 23 hour day removes everything in it, nothing after it
	r.add(mk(r, QDate(2027, 3, 14), "02:30", 30, "in the gap")); // does not exist on that day, resolved forward
	r.add(mk(r, QDate(2027, 3, 29), "00:00", 30, "after block"));
	CHECK(r.copyWeek(QDate(2027, 3, 15), {QDate(2027, 3, 8)}, Rundown::CopyMode::Replace) == 2);
	CHECK(r.itemsOnDay(QDate(2027, 3, 8)).size() == 1 && r.itemsOnDay(QDate(2027, 3, 14)).size() == 1);
	CHECK(r.itemsOnDay(QDate(2027, 3, 14))[0].title == "late");
	// Month copy over the DST change keeps the clock time: 20 Feb (EST) to 20 March (EDT)
	Rundown m(ny);
	m.add(mk(m, QDate(2027, 2, 20), "20:00", 60, "show"));
	CHECK(m.copyMonth(QDate(2027, 2, 1), {QDate(2027, 3, 1)}, MonthAlign::SameDates, Rundown::CopyMode::Add).copied == 1);
	CHECK(m.timeOf(m.itemsOnDay(QDate(2027, 3, 20))[0].startMs) == QTime(20, 0));
	// Repeat across the autumn change
	Rundown f(ny);
	f.add(mk(f, QDate(2027, 10, 31), "21:00", 30, "x"));
	CHECK(f.copyDay(QDate(2027, 10, 31), Rundown::repeatDates(QDate(2027, 11, 1), 1, QDate(2027, 11, 9)), Rundown::CopyMode::Add) == 9);
	CHECK(f.timeOf(f.itemsOnDay(QDate(2027, 11, 8))[0].startMs) == QTime(21, 0));
	CHECK(f.summarize(QDate(2027, 11, 7), 5 * MIN).count == 1); // the 25 hour day still lists its item
}

// A busy channel: 6000 items over 200 days. What the calendar and the engine do on every refresh must stay quick.
static void testScale()
{
	std::printf("-- scale\n");
	Rundown r(QTimeZone("Africa/Lagos"));
	const QDate first(2027, 1, 1);
	QElapsedTimer t;
	t.start();
	for (int d = 0; d < 200; ++d)
		for (int k = 0; k < 30; ++k) {
			Item it = mk(r, first.addDays(d), "00:00", 48, "x");
			it.startMs += qint64(k) * 48 * MIN;
			it.id = QString("i%1-%2").arg(d).arg(k);
			it.title = QString("item %1 %2").arg(d).arg(k);
			r.add(it);
		}
	const qint64 build = t.elapsed();
	t.restart();
	for (int pass = 0; pass < 10; ++pass)
		for (int i = 0; i < 42; ++i) { // one month grid, ten refreshes
			(void)r.summarize(first.addDays(60 + i), 5 * MIN);
			(void)r.itemsOnDay(first.addDays(60 + i));
		}
	const qint64 grid = t.elapsed();
	t.restart();
	CopyPreview pv;
	r.copyMonth(QDate(2027, 2, 1), Rundown::monthTargets(QDate(2027, 2, 1), 3), MonthAlign::SameDates, Rundown::CopyMode::Replace, &pv);
	const qint64 preview = t.elapsed();
	std::printf("   6000 items: built in %lld ms, 10 month grids in %lld ms, a 3 month copy preview in %lld ms\n", (long long)build, (long long)grid, (long long)preview);
	CHECK(r.all().size() == 6000);
	CHECK(grid < 1500);
	CHECK(preview < 1500);
	CHECK(pv.writeItems > 0);
}

static const qint64 DAY = 24 * H;

static const Item *byId(const QList<Item> &l, const QString &id)
{
	for (const Item &i : l)
		if (i.id == id)
			return &i;
	return nullptr;
}

// Phase 2 groundwork: updatedAt per item, tombstones for 30 days, version 3 file, older files default to the file time.
static void testSync()
{
	std::printf("-- sync groundwork\n");
	const qint64 T0 = QDateTime(QDate(2026, 12, 8), QTime(10, 0), QTimeZone::utc()).toMSecsSinceEpoch();
	Rundown r(QTimeZone::utc());
	r.setNowForTests(T0);
	const QDate d(2026, 12, 9);
	Item a = mk(r, d, "08:00", 60, "A");
	a.id = "id-a";
	Item b = mk(r, d, "09:00", 30, "B");
	b.id = "id-b";
	Item c = mk(r, d, "10:00", 30, "C");
	c.id = "id-c";
	a.updatedAtMs = 12345; // whatever the caller sets, the Rundown stamps it
	r.add(a);
	r.add(b);
	r.add(c);
	CHECK(byId(r.all(), "id-a")->updatedAtMs == T0 && byId(r.all(), "id-b")->updatedAtMs == T0);

	// an edit stamps the edited item only
	r.setNowForTests(T0 + 5 * MIN);
	Item e = *byId(r.all(), "id-b");
	e.title = "B edited";
	CHECK(r.update(e));
	CHECK(byId(r.all(), "id-b")->updatedAtMs == T0 + 5 * MIN);
	CHECK(byId(r.all(), "id-a")->updatedAtMs == T0 && byId(r.all(), "id-c")->updatedAtMs == T0);

	// a measured file length is not an edit
	r.setNowForTests(T0 + 6 * MIN);
	CHECK(r.learnFileLength("id-a", 3600000));
	CHECK(byId(r.all(), "id-a")->fileLengthMs == 3600000 && byId(r.all(), "id-a")->updatedAtMs == T0);

	// chain moves only what moves
	r.setNowForTests(T0 + 7 * MIN);
	Item gap = *byId(r.all(), "id-c");
	gap.startMs += 30 * MIN; // C now starts at 10:30 after a 30 min gap; chain from B pulls it back to 09:30
	r.setNowForTests(T0 + 7 * MIN);
	r.update(gap);
	r.setNowForTests(T0 + 8 * MIN);
	CHECK(r.chainFrom("id-b") == 1);
	CHECK(byId(r.all(), "id-c")->updatedAtMs == T0 + 8 * MIN && byId(r.all(), "id-b")->updatedAtMs == T0 + 5 * MIN);

	// copies are new items: new ids, new times, the originals untouched
	r.setNowForTests(T0 + 9 * MIN);
	const QList<Item> before = r.all();
	CHECK(r.copyDay(d, {d.addDays(1)}, Rundown::CopyMode::Add) == 3);
	CHECK(r.all().size() == 6);
	int fresh = 0;
	for (const Item &i : r.all()) {
		if (byId(before, i.id)) {
			CHECK(i.updatedAtMs == byId(before, i.id)->updatedAtMs);
		} else {
			++fresh;
			CHECK(i.updatedAtMs == T0 + 9 * MIN);
			CHECK(i.id != "id-a" && i.id != "id-b" && i.id != "id-c");
		}
	}
	CHECK(fresh == 3);
	// a preview writes nothing, buries nothing
	CopyPreview pv;
	r.copyDay(d, {d.addDays(2)}, Rundown::CopyMode::Replace, &pv);
	CHECK(r.all().size() == 6 && r.tombstones().isEmpty());

	// deletions leave tombstones (id and time), by every route
	r.setNowForTests(T0 + 10 * MIN);
	CHECK(r.remove("id-b"));
	CHECK(r.tombstones().size() == 1 && r.tombstones()[0].id == "id-b" && r.tombstones()[0].deletedAtMs == T0 + 10 * MIN);
	r.setNowForTests(T0 + 11 * MIN);
	CHECK(r.clearDay(d) == 2); // A and C
	CHECK(r.tombstones().size() == 3);
	r.setNowForTests(T0 + 12 * MIN);
	CHECK(r.copyDay(d.addDays(1), {d.addDays(2)}, Rundown::CopyMode::Add) == 3);
	CHECK(r.copyDay(d.addDays(2), {d.addDays(1)}, Rundown::CopyMode::Replace) == 3); // Replace buries the 3 it removes
	CHECK(r.tombstones().size() == 6);
	// an id that comes back is no longer a tombstone
	Item back = mk(r, d, "08:00", 60, "A again");
	back.id = "id-a";
	r.add(back);
	CHECK(r.tombstones().size() == 5);
	for (const Tombstone &t : r.tombstones())
		CHECK(t.id != "id-a");

	// ageing out old items is housekeeping, not a deletion
	const int tombsBefore = r.tombstones().size();
	CHECK(r.prune(r.toMs(d, QTime(0, 0)) + DAY * 400) > 0);
	CHECK(r.tombstones().size() <= tombsBefore);

	// a tombstone lives 30 days: still there at 29 days 23 h, gone after 30 days
	Rundown t(QTimeZone::utc());
	t.setNowForTests(T0);
	Item x = mk(t, d, "08:00", 10, "X");
	x.id = "x1";
	t.add(x);
	t.remove("x1");
	CHECK(t.tombstones().size() == 1);
	t.setNowForTests(T0 + 30 * DAY - H);
	Item y = mk(t, d, "09:00", 10, "Y");
	y.id = "y1";
	t.add(y);
	CHECK(t.tombstones().size() == 1);
	t.setNowForTests(T0 + 30 * DAY + MIN);
	Item z = mk(t, d, "10:00", 10, "Z");
	z.id = "z1";
	t.add(z);
	CHECK(t.tombstones().isEmpty());

	// version 3 round trip keeps updatedAt and the tombstones
	Rundown u(QTimeZone::utc());
	u.setNowForTests(T0);
	Item p = mk(u, d, "08:00", 10, "P");
	p.id = "p1";
	u.add(p);
	Item q = mk(u, d, "09:00", 10, "Q");
	q.id = "q1";
	u.add(q);
	u.setNowForTests(T0 + 2 * H);
	u.remove("q1");
	const QByteArray j = u.toJson();
	CHECK(j.contains("\"version\": 3") && j.contains("\"updatedAt\"") && j.contains("\"tombstones\"") && j.contains("\"deletedAt\""));
	Rundown v(QTimeZone::utc());
	v.setNowForTests(T0 + 40 * DAY); // far later: the loaded values must not be re-stamped
	QString err;
	CHECK(v.fromJson(j, &err));
	CHECK(v.all().size() == 1 && v.all()[0].updatedAtMs == T0);
	CHECK(v.tombstones().size() == 0); // 40 days after the deletion it is already purged on load
	Rundown v2(QTimeZone::utc());
	v2.setNowForTests(T0 + 3 * H);
	CHECK(v2.fromJson(j, &err));
	CHECK(v2.tombstones().size() == 1 && v2.tombstones()[0].id == "q1" && v2.tombstones()[0].deletedAtMs == T0 + 2 * H);

	// version 1 and 2 files carry no updatedAt: they get the file time, never "now" and never zero
	const QByteArray v2file = "{\"format\":\"evotv-playout-rundown\",\"version\":2,\"items\":[{\"id\":\"old\","
				  "\"start\":\"2026-12-08T10:00:00.000Z\",\"durationMs\":60000,\"kind\":\"file\","
				  "\"path\":\"x.mp4\",\"scene\":\"\",\"title\":\"old\",\"subtitle\":\"\"}]}";
	Rundown w(QTimeZone::utc());
	w.setNowForTests(T0 + 50 * DAY);
	CHECK(w.fromJson(v2file, &err, T0 - 3 * DAY));
	CHECK(w.all()[0].updatedAtMs == T0 - 3 * DAY && w.tombstones().isEmpty());
	QTemporaryDir dir;
	CHECK(dir.isValid());
	const QString path = dir.filePath("rundown.json");
	{
		QFile f(path);
		CHECK(f.open(QIODevice::WriteOnly));
		f.write(v2file);
		f.close();
		QFile g(path);
		CHECK(g.open(QIODevice::ReadWrite));
		CHECK(g.setFileTime(QDateTime::fromMSecsSinceEpoch(T0 - 2 * DAY, QTimeZone::utc()), QFileDevice::FileModificationTime));
	}
	Rundown fl(QTimeZone::utc());
	CHECK(fl.load(path, &err));
	CHECK(std::llabs(fl.all()[0].updatedAtMs - (T0 - 2 * DAY)) < 2000);
	// a file from a newer plugin is refused
	CHECK(!fl.fromJson("{\"format\":\"evotv-playout-rundown\",\"version\":4,\"items\":[]}", &err));
}

// The rules behind the 0.4.1 fixes: a length read later, the day list at midnight (inbox 17 to 20).
static void testRestartFixes()
{
	std::printf("-- restart fixes\n");
	Rundown r(QTimeZone::utc());
	const QDate d(2026, 12, 21);

	Item noLen = mk(r, d, "10:00", 0, "copying");
	noLen.inPointMs = 2 * MIN;
	const QString a = r.add(noLen);
	Item typed = mk(r, d, "12:00", 15, "typed");
	const QString b = r.add(typed);
	CHECK(r.lengthsToRead().size() == 2);
	r.setNowForTests(r.toMs(d, QTime(9, 0)));
	CHECK(!r.fillLength(a, 0));
	CHECK(r.fillLength(a, 32 * MIN));
	CHECK(r.find(a)->fileLengthMs == 32 * MIN);
	CHECK(r.find(a)->durationMs == 30 * MIN); // from the in point to the end
	CHECK(r.find(a)->updatedAtMs == r.toMs(d, QTime(9, 0)));
	CHECK(!r.fillLength(a, 50 * MIN)); // once
	CHECK(r.fillLength(b, 60 * MIN));
	CHECK(r.find(b)->durationMs == 15 * MIN); // a length the operator set stays
	CHECK(r.lengthsToRead().isEmpty());

	// Today's list also shows what started yesterday and is still on air.
	const QDate next = d.addDays(1);
	r.add(mk(r, d, "23:30", 90, "over midnight"));
	r.add(mk(r, next, "03:00", 30, "morning"));
	CHECK(titles(r.dayView(next, r.toMs(next, QTime(0, 10)))) == QStringList({"over midnight", "morning"}));
	CHECK(titles(r.dayView(next, r.toMs(next, QTime(2, 0)))) == QStringList({"morning"}));  // it has ended
	CHECK(titles(r.dayView(next, r.toMs(d, QTime(23, 45)))) == QStringList({"morning"}));   // not today yet
	CHECK(titles(r.dayView(d, r.toMs(d, QTime(23, 45)))).count("over midnight") == 1);      // never twice

	CHECK(Rundown::retryGapMs(0, 5000, 30000) == 5000);
	CHECK(Rundown::retryGapMs(1, 5000, 30000) == 10000);
	CHECK(Rundown::retryGapMs(2, 5000, 30000) == 20000);
	CHECK(Rundown::retryGapMs(3, 5000, 30000) == 30000);
	CHECK(Rundown::retryGapMs(1000, 5000, 30000) == 30000); // never overflows

	CHECK(Rundown::followDay(d, d, next) == next);                        // showing today: moves on
	CHECK(Rundown::followDay(d.addDays(-3), d, next) == d.addDays(-3));   // looking elsewhere: stays
}

// The State column (inbox 19): the item on air is never shown as broken, and a fallback to the filler is said.
static void testStateWords()
{
	std::printf("-- state words\n");
	using Air = Rundown::RowAir;
	CHECK(Rundown::rowAir(true, false, false) == Air::Playing);
	CHECK(Rundown::rowAir(true, false, true) == Air::Opening);
	CHECK(Rundown::rowAir(true, true, false) == Air::Filler);
	CHECK(Rundown::rowAir(true, true, true) == Air::Filler); // the filler is the one that has not opened
	CHECK(Rundown::rowAir(false, false, true) == Air::No);
	CHECK(Rundown::rowAir(false, true, false) == Air::No);

	Rundown::RowFacts bad;
	bad.fileMissing = bad.noLength = bad.sceneMissing = bad.overlaps = bad.ended = bad.isNext = true;
	CHECK(Rundown::stateWords(Air::Playing, bad) == QStringList({"On air"}));
	CHECK(Rundown::stateWords(Air::Opening, bad) == QStringList({"Cannot open the file, trying again"}));

	Rundown::RowFacts gone;
	gone.fileMissing = true;
	CHECK(Rundown::stateWords(Air::Filler, gone) == QStringList({"Not playing, filler on air", "File missing"}));
	CHECK(Rundown::stateWords(Air::Filler, {}) == QStringList({"Not playing, filler on air"}));

	Rundown::RowFacts next;
	next.isNext = next.fileMissing = next.noLength = true; // problems still show on what has not started
	CHECK(Rundown::stateWords(Air::No, next) == QStringList({"Next", "File missing", "Set length"}));
	Rundown::RowFacts past;
	past.ended = past.fromWebsite = true;
	CHECK(Rundown::stateWords(Air::No, past) == QStringList({"Aired", "From website"}));
	CHECK(Rundown::stateWords(Air::Playing, past) == QStringList({"On air", "From website"}));
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	testZone(QTimeZone("Africa/Lagos"), "Africa/Lagos");
	testZone(QTimeZone::utc(), "UTC");
	testZone(QTimeZone("America/New_York"), "America/New_York");
	testDst();
	testCorrupt();
	testRestartFixes();
	testStateWords();
	testInOut();
	testPlanning(QTimeZone("Africa/Lagos"), "Africa/Lagos");
	testPlanning(QTimeZone::utc(), "UTC");
	testPlanning(QTimeZone("America/New_York"), "America/New_York");
	testPlanningDst();
	testScale();
	testSync();
	std::printf("OK unit %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
