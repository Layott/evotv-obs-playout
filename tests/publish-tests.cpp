// Plain executable tests for publishing: the schedule payload, window splitting, XMLTV, the v0.1.0 settings
// migration, the reply reading and the retry decision. Exit code 0 means all passed.
#include "../src/publish-core.hpp"
#include "../src/secret-store.hpp"
#include "../src/settings.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QXmlStreamReader>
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

static Item mk(Rundown &r, const QDate &d, const char *t, qint64 durMin, const QString &title, const QString &id = QString())
{
	Item it;
	it.id = id.isEmpty() ? QString("id-%1-%2").arg(d.toString("yyyyMMdd"), t) : id;
	it.startMs = r.toMs(d, QTime::fromString(t, "HH:mm"));
	it.durationMs = durMin * MIN;
	it.kind = Item::File;
	it.path = "C:/Users/secret-person/media/" + title + ".mp4";
	it.title = title;
	return it;
}

static void testWindow()
{
	Rundown r(QTimeZone("Africa/Lagos"));
	const qint64 now = r.toMs(QDate(2026, 12, 8), QTime(15, 30));
	qint64 from, to;
	Publish::windowFor(r.zone(), now, 14, &from, &to);
	CHECK(Publish::isoUtc(from) == "2026-12-07T23:00:00.000Z"); // Lagos is UTC+1: local midnight is 23:00 UTC
	CHECK(Publish::isoUtc(to) == "2026-12-21T23:00:00.000Z");
	Publish::windowFor(r.zone(), now, 500, &from, &to); // clamped to 62
	CHECK(to - from == 62 * Publish::kDayMs);
	Publish::windowFor(r.zone(), now, 0, &from, &to); // at least one day
	CHECK(to - from == Publish::kDayMs);
	// a zone with a DST change inside the window: 62 local days is not 62 * 24 h, and the split keeps each request within 62 days
	Rundown ny(QTimeZone("America/New_York"));
	const qint64 n2 = ny.toMs(QDate(2027, 3, 1), QTime(9, 0));
	Publish::windowFor(ny.zone(), n2, 62, &from, &to);
	CHECK(to - from == 62 * Publish::kDayMs - H); // spring forward in the window: one hour short
	Publish::windowFor(ny.zone(), ny.toMs(QDate(2027, 10, 20), QTime(9, 0)), 62, &from, &to);
	CHECK(to - from == 62 * Publish::kDayMs + H); // fall back: one hour long, over the 62 day limit
	const auto chunks = Publish::splitWindow({}, from, to);
	CHECK(chunks.size() == 2); // so it goes out as two requests, each within 62 days
	CHECK(chunks[0].toMs - chunks[0].fromMs <= 62 * Publish::kDayMs && chunks[1].toMs - chunks[1].fromMs <= 62 * Publish::kDayMs);
	CHECK(chunks[0].toMs == chunks[1].fromMs && chunks[0].fromMs == from && chunks[1].toMs == to);
}

static void testProgrammes()
{
	Rundown r(QTimeZone("Africa/Lagos"));
	const QDate d(2026, 12, 8);
	QList<Item> items;
	items << mk(r, d, "19:00", 24, "One Piece");
	items.last().subtitle = "S1E1";
	Item live = mk(r, d, "20:00", 60, "Match");
	live.kind = Item::Live;
	live.path.clear();
	live.scene = "PRIVATE SCENE NAME";
	items << live;
	qint64 from, to;
	Publish::windowFor(r.zone(), r.toMs(d, QTime(9, 0)), 14, &from, &to);
	auto p = Publish::programmes(items, from, to);
	CHECK(p.size() == 2);
	CHECK(p[0].title == "One Piece" && p[0].subtitle == "S1E1" && !p[0].live);
	CHECK(p[0].endMs - p[0].startMs == 24 * MIN);
	CHECK(p[1].live);
	// the payload never carries a path, a scene name or the owner's folder
	Publish::Chunk c;
	c.fromMs = from;
	c.toMs = to;
	c.items = p;
	const QByteArray json = QJsonDocument(Publish::schedulePayload(c, "EVO TV Playout 0.2.0", r.zone().id(), from)).toJson(QJsonDocument::Compact);
	CHECK(!json.contains("C:/") && !json.contains("secret-person") && !json.contains("PRIVATE SCENE") && !json.contains(".mp4"));
	const QJsonObject o = QJsonDocument::fromJson(json).object();
	CHECK(o["format"].toString() == "evotv-playout-schedule" && o["version"].toInt() == 1);
	CHECK(o["timezone"].toString() == "Africa/Lagos");
	CHECK(o["from"].toString() == "2026-12-07T23:00:00.000Z" && o["to"].toString() == "2026-12-21T23:00:00.000Z");
	CHECK(o["generatedAt"].toString().endsWith("Z"));
	CHECK(o["generator"].toString() == "EVO TV Playout 0.2.0");
	const QJsonObject i0 = o["items"].toArray()[0].toObject();
	CHECK(i0["start"].toString() == "2026-12-08T18:00:00.000Z"); // 19:00 Lagos is 18:00 UTC
	CHECK(i0["end"].toString() == "2026-12-08T18:24:00.000Z");
	CHECK(i0["kind"].toString() == "file" && o["items"].toArray()[1].toObject()["kind"].toString() == "live");
	CHECK(i0.keys().size() == 6); // id, start, end, title, subtitle, kind and nothing else
	CHECK(!o.contains("channel")); // the key decides the channel

	// window edges: start == from is in, start == to is out
	QList<Item> edge;
	edge << mk(r, d, "00:00", 10, "At from");
	Publish::windowFor(r.zone(), r.toMs(d, QTime(9, 0)), 1, &from, &to);
	edge << mk(r, d.addDays(1), "00:00", 10, "At to");
	edge << mk(r, d.addDays(-1), "23:50", 15, "Before");
	p = Publish::programmes(edge, from, to);
	CHECK(p.size() == 1 && p[0].title == "At from");

	// a zero length item is not published, in and out points shorten what airs
	QList<Item> z;
	z << mk(r, d, "10:00", 0, "Unknown length");
	Item cut = mk(r, d, "11:00", 30, "Cut by out point");
	cut.inPointMs = 0;
	cut.outPointMs = 10 * MIN;
	cut.fileLengthMs = 60 * MIN;
	z << cut;
	p = Publish::programmes(z, from, to);
	CHECK(p.size() == 1 && p[0].endMs - p[0].startMs == 10 * MIN);

	// overlap: the later start wins, the earlier is cut where it starts
	QList<Item> ov;
	ov << mk(r, d, "10:00", 60, "A");
	ov << mk(r, d, "10:30", 60, "B");
	p = Publish::programmes(ov, from, to);
	CHECK(p.size() == 2 && p[0].title == "A" && p[0].endMs == p[1].startMs && p[1].title == "B");
	CHECK(p[0].endMs - p[0].startMs == 30 * MIN);
	// the same start: the later in the list wins, the other has no air time and is not sent
	QList<Item> same;
	same << mk(r, d, "12:00", 30, "First", "a");
	same << mk(r, d, "12:00", 30, "Second", "b");
	p = Publish::programmes(same, from, to);
	CHECK(p.size() == 1 && p[0].title == "Second");
	// nested: A 10:00 to 12:00 with B 10:30 to 11:00 inside: A comes back after B as a second piece with its own id
	QList<Item> nest;
	nest << mk(r, d, "10:00", 120, "A", "idA");
	nest << mk(r, d, "10:30", 30, "B", "idB");
	p = Publish::programmes(nest, from, to);
	CHECK(p.size() == 3);
	CHECK(p[0].title == "A" && p[1].title == "B" && p[2].title == "A");
	CHECK(p[0].id == "idA" && p[2].id != "idA" && p[2].id.size() == 36 && p[2].endMs == r.toMs(d, QTime(12, 0)));
	// it matches what the engine airs at every minute
	Rundown eng(QTimeZone("Africa/Lagos"));
	for (const Item &it : nest)
		eng.add(it);
	bool same_air = true;
	for (qint64 t = r.toMs(d, QTime(9, 0)); t < r.toMs(d, QTime(13, 0)); t += MIN) {
		const auto a = eng.onAirAt(t);
		QString pub;
		for (const auto &q : p)
			if (t >= q.startMs && t < q.endMs)
				pub = q.title;
		if ((a ? a->title : QString()) != pub)
			same_air = false;
	}
	CHECK(same_air);
	// text limits: title 1..200, subtitle 0..300, control characters gone
	QList<Item> txt;
	Item t1 = mk(r, d, "13:00", 10, QString(300, 'x'));
	t1.subtitle = QString(500, 'y');
	txt << t1;
	Item t2 = mk(r, d, "14:00", 10, "  \t ");
	t2.subtitle = "tab\there\nnewline";
	txt << t2;
	p = Publish::programmes(txt, from, to);
	CHECK(p[0].title.size() == 200 && p[0].subtitle.size() == 300);
	CHECK(p[1].title == "Untitled" && p[1].subtitle == "tab here newline");
}

// Phase 2 groundwork: every item carries the time it last changed, and generatedAt is the time of the snapshot.
static void testUpdatedAt()
{
	Rundown r(QTimeZone("Africa/Lagos"));
	const QDate d(2026, 12, 8);
	const qint64 t0 = r.toMs(d, QTime(8, 0));
	r.setNowForTests(t0);
	Item a = mk(r, d, "19:00", 24, "A");
	a.id = "ia";
	Item b = mk(r, d, "20:00", 30, "B");
	b.id = "ib";
	r.add(a);
	r.add(b);
	r.setNowForTests(t0 + 90 * MIN);
	Item e = *r.find("ib");
	e.title = "B edited";
	r.update(e);
	qint64 from, to;
	Publish::windowFor(r.zone(), t0, 14, &from, &to);
	Publish::Chunk c;
	c.fromMs = from;
	c.toMs = to;
	c.items = Publish::programmes(r.all(), from, to);
	const qint64 snapshot = t0 + 100 * MIN; // when the snapshot was taken, not when it is built or sent
	const QJsonObject o = QJsonDocument(Publish::schedulePayload(c, "EVO TV Playout 0.2.0", r.zone().id(), snapshot)).object();
	const QJsonArray items = o["items"].toArray();
	CHECK(items.size() == 2);
	CHECK(items[0].toObject()["updatedAt"].toString() == Publish::isoUtc(t0)); // 07:00Z
	CHECK(items[1].toObject()["updatedAt"].toString() == Publish::isoUtc(t0 + 90 * MIN));
	CHECK(items[0].toObject()["updatedAt"].toString() == "2026-12-08T07:00:00.000Z");
	CHECK(o["generatedAt"].toString() == Publish::isoUtc(snapshot));
	CHECK(items[0].toObject().keys().size() == 7); // id, start, end, title, subtitle, kind, updatedAt
	// an item cut in two by a later one keeps the item's own updatedAt on both pieces
	Item over = mk(r, d, "19:10", 5, "Over");
	over.id = "io";
	r.setNowForTests(t0 + 200 * MIN);
	r.add(over);
	const QList<Publish::Programme> split = Publish::programmes(r.all(), from, to);
	int pieces = 0;
	for (const Publish::Programme &p : split)
		if (p.title == "A") {
			++pieces;
			CHECK(p.updatedAtMs == t0);
		} else if (p.title == "Over") {
			CHECK(p.updatedAtMs == t0 + 200 * MIN);
		}
	CHECK(pieces == 2);
	// XMLTV carries no sync data
	const QByteArray x = Publish::xmltv(split, "EVO TV", r.zone(), "EVO TV Playout 0.2.0");
	CHECK(!x.contains("updatedAt"));
}

static void testSplit()
{
	Rundown r(QTimeZone::utc());
	const qint64 from = r.toMs(QDate(2026, 12, 8), QTime(0, 0));
	const qint64 to = from + 10 * Publish::kDayMs;
	QList<Publish::Programme> many;
	for (int i = 0; i < 12001; ++i) {
		Publish::Programme p;
		p.id = QString::number(i);
		p.startMs = from + qint64(i) * 60000 / 2; // every 30 s, 12001 items span 100 minutes
		p.endMs = p.startMs + 30000;
		p.title = "t";
		many << p;
	}
	auto chunks = Publish::splitWindow(many, from, to);
	CHECK(chunks.size() == 3);
	int total = 0;
	bool inside = true, contiguous = true;
	for (int i = 0; i < chunks.size(); ++i) {
		CHECK(chunks[i].items.size() <= 5000);
		total += chunks[i].items.size();
		for (const auto &p : chunks[i].items)
			inside = inside && p.startMs >= chunks[i].fromMs && p.startMs < chunks[i].toMs;
		if (i > 0)
			contiguous = contiguous && chunks[i].fromMs == chunks[i - 1].toMs;
	}
	CHECK(total == 12001 && inside && contiguous);
	CHECK(chunks.first().fromMs == from && chunks.last().toMs == to);
	// exactly the limit is one request; one over is two
	QList<Publish::Programme> five = many.mid(0, 5000);
	CHECK(Publish::splitWindow(five, from, to).size() == 1);
	CHECK(Publish::splitWindow(many.mid(0, 5001), from, to).size() == 2);
	// an empty window is still one request (it clears the window on the site)
	chunks = Publish::splitWindow({}, from, to);
	CHECK(chunks.size() == 1 && chunks[0].items.isEmpty() && chunks[0].fromMs == from && chunks[0].toMs == to);
	// 70 days split into 62 + 8
	chunks = Publish::splitWindow({}, from, from + 70 * Publish::kDayMs);
	CHECK(chunks.size() == 2 && chunks[0].toMs - chunks[0].fromMs == 62 * Publish::kDayMs && chunks[1].toMs - chunks[1].fromMs == 8 * Publish::kDayMs);
}

static int count(const QByteArray &xml, const char *tag, QStringList *texts = nullptr)
{
	QXmlStreamReader rd(xml);
	int n = 0;
	while (!rd.atEnd()) {
		rd.readNext();
		if (rd.isStartElement() && rd.name() == QLatin1String(tag)) {
			++n;
			if (texts)
				*texts << rd.readElementText();
		}
	}
	return rd.hasError() ? -1 : n;
}

static void testXmltv()
{
	Rundown r(QTimeZone("Africa/Lagos"));
	CHECK(Publish::xmltvTime(r.toMs(QDate(2026, 12, 8), QTime(19, 5, 9)), r.zone()) == "20261208190509 +0100");
	Rundown ny(QTimeZone("America/New_York"));
	CHECK(Publish::xmltvTime(ny.toMs(QDate(2026, 12, 8), QTime(19, 0)), ny.zone()) == "20261208190000 -0500");
	CHECK(Publish::xmltvTime(ny.toMs(QDate(2026, 7, 8), QTime(19, 0)), ny.zone()) == "20260708190000 -0400");
	Rundown kol(QTimeZone("Asia/Kolkata"));
	CHECK(Publish::xmltvTime(kol.toMs(QDate(2026, 12, 8), QTime(8, 0)), kol.zone()) == "20261208080000 +0530");
	Rundown utc(QTimeZone::utc());
	CHECK(Publish::xmltvTime(utc.toMs(QDate(2026, 12, 8), QTime(8, 0)), utc.zone()) == "20261208080000 +0000");

	CHECK(Publish::xmltvChannelId("EVO TV") == "evo-tv.playout");
	CHECK(Publish::xmltvChannelId("  !!  ") == "channel.playout");

	QList<Publish::Programme> list;
	Publish::Programme a;
	a.id = "1";
	a.startMs = r.toMs(QDate(2026, 12, 8), QTime(19, 0));
	a.endMs = a.startMs + 24 * MIN;
	a.title = "Tom & Jerry <the \"best\"> 'show'";
	a.subtitle = "S1E1 & more";
	list << a;
	Publish::Programme b = a;
	b.id = "2";
	b.startMs = a.endMs;
	b.endMs = b.startMs + 30 * MIN;
	b.title = "Plain";
	b.subtitle.clear();
	list << b;
	const QByteArray xml = Publish::xmltv(list, "EVO <TV> & Co", r.zone(), "EVO TV Playout 0.2.0");
	QStringList titles, subs;
	CHECK(count(xml, "tv") == 1);
	CHECK(count(xml, "channel") == 1);
	CHECK(count(xml, "programme") == 2);
	CHECK(count(xml, "title", &titles) == 2 && titles[0] == a.title && titles[1] == "Plain"); // escaped on the way out, equal on the way back
	CHECK(count(xml, "sub-title", &subs) == 1 && subs[0] == "S1E1 & more"); // empty subtitle: no element
	CHECK(xml.contains("start=\"20261208190000 +0100\"") && xml.contains("stop=\"20261208192400 +0100\""));
	CHECK(xml.contains("&amp;") && xml.contains("&lt;"));
	CHECK(!xml.contains("Tom & Jerry")); // never raw
	CHECK(xml.contains("channel=\"evo-tv-co.playout\""));
	CHECK(count(Publish::xmltv({}, "EVO TV", r.zone(), "g"), "programme") == 0); // an empty schedule is still well formed
	CHECK(count(Publish::xmltv({}, "EVO TV", r.zone(), "g"), "tv") == 1);
}

static void testSettings()
{
	const QString secret = SecretStore::encrypt("old-secret-ABCD");
	CHECK(!secret.isEmpty());
	QJsonObject v1;
	v1["fillerPath"] = "C:/f.mp4";
	v1["fillerTitle"] = "EVO TV";
	v1["apiBase"] = "https://api.evotv.co";
	v1["streamId"] = "stream-1";
	v1["secretDpapi"] = secret;
	v1["report"] = true;
	v1["automation"] = true;
	Settings s;
	bool migrated = false;
	CHECK(s.fromJson(v1, &migrated));
	CHECK(migrated && s.destinations.size() == 1);
	const Destination &d = s.destinations[0];
	CHECK(d.legacy && d.name.contains("legacy EVO TV") && d.name.contains("now airing only"));
	CHECK(d.baseUrl == "https://api.evotv.co" && d.legacyStreamId == "stream-1");
	CHECK(d.key() == "old-secret-ABCD"); // the same secret, still readable
	CHECK(d.sendNowAiring && !d.sendSchedule && d.enabled);
	CHECK(s.fillerPath == "C:/f.mp4" && s.automation);
	// the old on/off switch carries over
	v1["report"] = false;
	Settings off;
	off.fromJson(v1);
	CHECK(!off.destinations[0].sendNowAiring);
	// a v0.1.0 file that never had a connection set up gets no destination
	QJsonObject bare;
	bare["apiBase"] = "https://api.evotv.co";
	bare["fillerTitle"] = "EVO TV";
	Settings none;
	migrated = true;
	none.fromJson(bare, &migrated);
	CHECK(!migrated && none.destinations.isEmpty());
	CHECK(none.clockBase().isEmpty());
	CHECK(s.clockBase() == "https://api.evotv.co");

	// saved as v2, read back the same, and migrating again does not duplicate
	const QJsonObject saved = s.toJson();
	CHECK(saved["version"].toInt() == 2 && saved["destinations"].toArray().size() == 1);
	CHECK(!saved.contains("secretDpapi") && !saved.contains("apiBase"));
	Settings again;
	migrated = true;
	again.fromJson(saved, &migrated);
	CHECK(!migrated && again.destinations.size() == 1 && again.destinations[0].id == s.destinations[0].id);
	CHECK(again.destinations[0].legacy && again.destinations[0].key() == "old-secret-ABCD");

	// a new destination: key encrypted at rest, last 4 kept, limits clamped
	Destination nd;
	nd.id = "n1";
	nd.name = "Site";
	nd.baseUrl = "https://example.com";
	nd.setKey("  evo_pk_live_1234567890wxyz ");
	nd.daysAhead = 500;
	Settings two;
	two.destinations << nd;
	two.xmltvOn = true;
	two.xmltvFolder = "C:/guide";
	two.xmltvChannel = "My TV";
	two.xmltvDays = 7;
	const QByteArray json = QJsonDocument(two.toJson()).toJson();
	CHECK(!json.contains("1234567890wxyz") && !json.contains("evo_pk_live")); // the key is never in the file
	CHECK(nd.keyLast4 == "wxyz");
	Settings back;
	back.fromJson(QJsonDocument::fromJson(json).object());
	CHECK(back.destinations[0].key() == "evo_pk_live_1234567890wxyz");
	CHECK(back.destinations[0].daysAhead == Destination::kMaxDays);
	CHECK(back.xmltvOn && back.xmltvFolder == "C:/guide" && back.xmltvChannel == "My TV" && back.xmltvDays == 7);
	CHECK(back.clockBase() == "https://example.com");

	// load from disk: the v0.1.0 file is kept once as a backup, and the plain secret never appears
	QTemporaryDir tmp;
	const QString path = tmp.filePath("settings.json");
	QFile f(path);
	CHECK(f.open(QIODevice::WriteOnly));
	f.write(QJsonDocument(v1).toJson());
	f.close();
	Settings disk;
	CHECK(disk.load(path));
	CHECK(disk.destinations.size() == 1 && QFile::exists(path + ".v0.1.0.bak"));
	CHECK(disk.save(path));
	QFile rf(path);
	CHECK(rf.open(QIODevice::ReadOnly));
	const QByteArray saved2 = rf.readAll();
	CHECK(saved2.contains("\"destinations\"") && !saved2.contains("old-secret-ABCD"));
	Settings reload;
	CHECK(reload.load(path) && reload.destinations.size() == 1 && reload.destinations[0].key() == "old-secret-ABCD");
}

static void testReplies()
{
	using namespace Publish;
	// addresses
	QString why;
	CHECK(baseUrlAllowed("https://evotv.co"));
	CHECK(baseUrlAllowed("https://evotv.co/", &why));
	CHECK(baseUrlAllowed("https://example.com/sub/path"));
	CHECK(baseUrlAllowed("http://localhost:8090"));
	CHECK(baseUrlAllowed("http://127.0.0.1:8090"));
	CHECK(baseUrlAllowed("http://[::1]:8090"));
	CHECK(!baseUrlAllowed("http://evotv.co", &why) && why.contains("https"));
	CHECK(!baseUrlAllowed("http://192.168.1.5"));
	CHECK(!baseUrlAllowed("ftp://evotv.co"));
	CHECK(!baseUrlAllowed("file:///C:/x"));
	CHECK(!baseUrlAllowed(""));
	CHECK(!baseUrlAllowed("evotv.co"));
	CHECK(!baseUrlAllowed("https://user:pw@evotv.co"));
	CHECK(!baseUrlAllowed("https://evotv.co/?x=1"));
	CHECK(endpoint("https://evotv.co/", "/api/playout/v1/schedule") == "https://evotv.co/api/playout/v1/schedule");
	CHECK(endpoint(" https://evotv.co// ", "/x") == "https://evotv.co/x");

	// envelopes
	Envelope ok = parseEnvelope(200, R"({"status":"ok","data":{"stored":3},"message":"Stored","code":null})");
	CHECK(ok.parsed && ok.ok && ok.data["stored"].toInt() == 3 && ok.code.isEmpty());
	Envelope bad = parseEnvelope(401, R"({"status":"error","data":null,"message":"That key was revoked.","code":"UNAUTHORIZED"})");
	CHECK(bad.parsed && !bad.ok && bad.code == "UNAUTHORIZED");
	CHECK(failureText(401, false, "", bad) == "Refused (HTTP 401): That key was revoked.");
	Envelope html = parseEnvelope(502, "<html>Bad gateway</html>");
	CHECK(!html.parsed && !html.ok);
	CHECK(failureText(502, false, "", html).contains("HTTP 502"));
	CHECK(failureText(0, true, "Connection refused", html).startsWith("Could not reach the website"));
	CHECK(failureText(403, false, "", parseEnvelope(403, R"({"status":"error","code":"FORBIDDEN_CHANNEL"})")).contains("may not write"));
	CHECK(failureText(429, false, "", Envelope()).contains("slow down"));
	CHECK(!parseEnvelope(200, R"({"status":"error"})").ok); // a 200 that says error is an error
	Envelope who = parseEnvelope(200, R"({"status":"ok","data":{"channel":{"id":"c1","name":"EVO TV Channel"},"keyLabel":"Studio PC","scopes":["schedule"]},"message":"ok","code":null})");
	CHECK(whoamiText(who) == "Connected to EVO TV Channel as Studio PC");

	// retry decision
	CHECK(decideRetry(200, false, 1, 0).retry == false);
	CHECK(decideRetry(401, false, 1, 0).retry == false); // revoked key: asking again changes nothing
	CHECK(decideRetry(403, false, 1, 0).retry == false);
	CHECK(decideRetry(422, false, 1, 0).retry == false);
	CHECK(decideRetry(404, false, 1, 0).retry == false);
	CHECK(decideRetry(500, false, 1, 0).retry && decideRetry(500, false, 1, 0).delayMs == 2000);
	CHECK(decideRetry(503, false, 2, 0).delayMs == 5000);
	CHECK(decideRetry(0, true, 3, 0).delayMs == 15000);
	CHECK(decideRetry(0, true, 4, 0).delayMs == 60000);
	CHECK(decideRetry(0, true, 5, 0).delayMs == 120000);
	CHECK(!decideRetry(0, true, 6, 0).retry); // gives up; the next change or the 10 minute timer tries afresh
	CHECK(decideRetry(408, false, 1, 0).retry);
	CHECK(decideRetry(429, false, 1, 7).retry && decideRetry(429, false, 1, 7).delayMs == 7000); // Retry-After honoured
	CHECK(decideRetry(429, false, 1, 0).delayMs == 30000);
	CHECK(decideRetry(429, false, 1, 99999).delayMs == 300000); // capped
	CHECK(!decideRetry(429, false, 9, 5).retry);

	// status words
	Rundown lagos(QTimeZone("Africa/Lagos"));
	const qint64 at = lagos.toMs(QDate(2026, 12, 8), QTime(10, 42));
	CHECK(statusOk(at, lagos.zone()) == "Last sent 10:42, OK");
	CHECK(statusFailed(at, lagos.zone(), "Refused (HTTP 401): x") == "Not sent at 10:42: Refused (HTTP 401): x");
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	testWindow();
	testProgrammes();
	testUpdatedAt();
	testSplit();
	testXmltv();
	testSettings();
	testReplies();
	std::printf("OK publish %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
