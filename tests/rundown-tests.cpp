// Plain executable tests for the Rundown (no Qt Test in the deps). Exit code 0 means all passed.
#include "../src/rundown.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QTemporaryDir>
#include <cstdio>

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
	CHECK(!r.fromJson("{\"format\":\"evotv-playout-rundown\",\"version\":3,\"items\":[]}", &err));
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
	CHECK(j.contains("\"version\": 2"));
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

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	testZone(QTimeZone("Africa/Lagos"), "Africa/Lagos");
	testZone(QTimeZone::utc(), "UTC");
	testZone(QTimeZone("America/New_York"), "America/New_York");
	testDst();
	testCorrupt();
	testInOut();
	std::printf("OK unit %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
