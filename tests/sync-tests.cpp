// Plain executable tests for the media library and the two way sync: file ids, relative paths, the library payload,
// the wire form, the merge rules, the outbox (what is still to send), the cursor paging and the saved state. A small
// in-memory "site" implements the contract's rules (latest change wins, ties keep the server copy, tombstones, cursor,
// pages of 5000) so whole cycles run without a network. Exit code 0 means all passed.
#include "../src/settings.hpp"
#include "../src/sync-core.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <cstdio>
#include <map>

using namespace Sync;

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

static const qint64 SEC = 1000;
static const qint64 MIN = 60 * SEC;
static const qint64 H = 60 * MIN;
static const qint64 T0 = 1796720400000LL; // 2026-12-08T09:00:00Z, the test's "now"

// ----------------------------------------------------------------------------------------------- a site in memory

struct FakeSite {
	struct Row {
		Remote r;
		qint64 seq = 0;
	};
	std::map<QString, Row> rows;
	qint64 seq = 0;
	qint64 now = T0;
	int posts = 0, gets = 0;

	static QJsonObject json(const Remote &r)
	{
		QJsonObject o;
		o["id"] = r.id;
		o["start"] = Publish::isoUtc(r.startMs);
		o["end"] = Publish::isoUtc(r.endMs);
		o["title"] = r.title;
		o["subtitle"] = r.subtitle;
		o["kind"] = r.live ? "live" : "file";
		o["fileId"] = r.fileId.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(r.fileId);
		o["inPointMs"] = double(r.inMs);
		o["outPointMs"] = double(r.outMs);
		o["scene"] = r.scene.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(r.scene);
		o["updatedAt"] = Publish::isoUtc(r.updatedAtMs);
		o["deletedAt"] = r.deleted() ? QJsonValue(Publish::isoUtc(r.deletedAtMs)) : QJsonValue(QJsonValue::Null);
		o["origin"] = r.origin.isEmpty() ? "website" : r.origin;
		return o;
	}
	// A programme made on the website.
	void create(const QString &id, qint64 start, qint64 end, const QString &title, const QString &fileId, qint64 at)
	{
		Remote r;
		r.id = id;
		r.startMs = start;
		r.endMs = end;
		r.title = title;
		r.fileId = fileId;
		r.updatedAtMs = at;
		r.origin = "website";
		rows[id] = Row{r, ++seq};
	}
	void editTitle(const QString &id, const QString &title, qint64 at)
	{
		Row &w = rows.at(id);
		w.r.title = title;
		w.r.updatedAtMs = at;
		w.r.deletedAtMs = 0;
		w.seq = ++seq;
	}
	void remove(const QString &id, qint64 at)
	{
		Row &w = rows.at(id);
		w.r.deletedAtMs = at;
		w.r.updatedAtMs = at;
		w.seq = ++seq;
	}
	static QString cursorOf(qint64 s) { return QString("c1.%1").arg(s); }
	static qint64 seqOf(const QString &c) { return c.isEmpty() ? -1 : c.mid(3).toLongLong(); }

	// GET /schedule/changes: data of the envelope
	QJsonObject get(const QString &since, qint64 from, qint64 to)
	{
		++gets;
		const qint64 head = seq;
		const qint64 s = seqOf(since);
		std::vector<const Row *> hit;
		for (const auto &kv : rows)
			if (kv.second.r.startMs >= from && kv.second.r.startMs < to && (s < 0 || kv.second.seq > s))
				hit.push_back(&kv.second);
		std::sort(hit.begin(), hit.end(), [](const Row *a, const Row *b) { return a->seq < b->seq; });
		QJsonArray arr;
		qint64 last = -1;
		for (size_t i = 0; i < hit.size() && i < size_t(kPullPage); ++i) {
			arr.append(json(hit[i]->r));
			last = hit[i]->seq;
		}
		QJsonObject d;
		d["cursor"] = cursorOf(last >= 0 ? last : (s >= 0 ? s : head));
		d["items"] = arr;
		return d;
	}
	// POST /schedule/changes: data of the envelope. Latest change wins, an exact tie keeps the server copy, future clamped.
	QJsonObject post(const QByteArray &body)
	{
		++posts;
		const qint64 before = seq;
		const QJsonObject b = QJsonDocument::fromJson(body).object();
		QJsonArray applied, rejected;
		auto offer = [&](const Remote &in, bool isDelete) {
			Remote r = in;
			const qint64 t = std::min(isDelete ? in.deletedAtMs : in.updatedAtMs, now);
			auto it = rows.find(r.id);
			if (it != rows.end() && t <= it->second.r.time()) {
				rejected.append(QJsonObject{{"id", r.id}, {"reason", "older"}, {"current", json(it->second.r)}});
				return;
			}
			if (isDelete) {
				if (it == rows.end())
					return;
				it->second.r.deletedAtMs = t;
				it->second.r.updatedAtMs = t;
				it->second.seq = ++seq;
			} else {
				r.updatedAtMs = t;
				r.deletedAtMs = 0;
				r.origin = "plugin";
				rows[r.id] = Row{r, ++seq};
			}
			applied.append(r.id);
		};
		for (const QJsonValue &v : b["items"].toArray()) {
			Remote r;
			parseRemote(v.toObject(), &r);
			offer(r, false);
		}
		for (const QJsonValue &v : b["deletions"].toArray()) {
			Remote r;
			r.id = v.toObject()["id"].toString();
			r.deletedAtMs = parseIso(v.toObject()["deletedAt"].toString());
			if (rows.count(r.id) == 0) {
				applied.append(r.id); // never held: nothing to delete, accepted
				continue;
			}
			offer(r, true);
		}
		QJsonObject d;
		d["cursor"] = cursorOf(before); // the position just before this push (clarification)
		d["applied"] = applied;
		d["rejected"] = rejected;
		return d;
	}
};

// One whole cycle like SyncService::cycle: pull (paging), merge, push (chunks). Returns pages fetched.
struct Plugin {
	Rundown rd;
	SyncState st;
	LibraryIndex lib;
	qint64 now = T0;
	explicit Plugin(const QTimeZone &z = QTimeZone::UTC) : rd(z) { rd.setNowForTests(T0); }

	int pull(FakeSite &site, bool full, qint64 from, qint64 to)
	{
		QString cursor = full ? QString() : st.cursor;
		QString next;
		int pages = 0;
		for (;;) {
			const PullPage p = parsePull(site.get(cursor, from, to));
			++pages;
			for (const Remote &r : p.items)
				mergeRemote(rd, st, lib, r, now);
			if (!p.cursor.isEmpty())
				next = p.cursor;
			if (!morePages(p))
				break;
			cursor = p.cursor;
		}
		st.cursor = next;
		return pages;
	}
	int push(FakeSite &site, qint64 from, int chunk = kPushChunk)
	{
		const Pending p = pendingChanges(rd, st, lib, from);
		int sent = 0;
		for (const PushChunk &c : pushChunks(p, now, chunk)) {
			applyPushReply(rd, st, lib, c, site.post(c.body), now);
			++sent;
		}
		return sent;
	}
	int pending(qint64 from) const { return pendingChanges(rd, st, lib, from).count(); }
};

static Item fileItem(const QString &id, qint64 start, qint64 dur, const QString &title, const QString &path = QString())
{
	Item it;
	it.id = id;
	it.startMs = start;
	it.durationMs = dur;
	it.kind = Item::File;
	it.title = title;
	it.path = path;
	return it;
}

// ----------------------------------------------------------------------------------------------- ids and paths

static void testIds()
{
	CHECK(fileId("f1", "Season 1/One Piece 001.mp4") == "bf6e700d8829101252fe30a61c109773512564b7"); // sha1 of f1/season 1/one piece 001.mp4
	CHECK(fileId("f1", "Season 1/One Piece 001.mp4") == fileId("f1", "season 1/ONE PIECE 001.MP4"));
	CHECK(fileId("f1", "a.mp4") != fileId("f2", "a.mp4"));
	CHECK(fileId("f1", "a/b.mp4") != fileId("f1", "a/c.mp4"));
	const QString nf = newFolderId();
	CHECK(nf.size() == 13 && nf[0] == 'f' && nf == nf.toLower());
	CHECK(newFolderId() != newFolderId());
}

static void testPaths()
{
	CHECK(relativePath("D:/Anime/One Piece", "D:/Anime/One Piece/Season 1/ep1.mp4") == "Season 1/ep1.mp4");
	CHECK(relativePath("D:\\Anime\\One Piece\\", "D:\\Anime\\One Piece\\Season 1\\ep1.mp4") == "Season 1/ep1.mp4");
	CHECK(relativePath("d:/anime/one piece", "D:/Anime/One Piece/ep1.mp4") == "ep1.mp4"); // case does not matter on Windows
	CHECK(relativePath("D:/Anime/One Piece", "D:/Anime/One Piece Extra/ep1.mp4").isEmpty()); // a sibling with the same prefix
	CHECK(relativePath("D:/Anime/One Piece", "D:/Anime/ep1.mp4").isEmpty());
	CHECK(relativePath("D:/Anime/One Piece", "D:/Anime/One Piece/../Other/ep1.mp4").isEmpty()); // goes above the folder
	CHECK(relativePath("D:/Anime/One Piece", "D:/Anime/One Piece").isEmpty());
	CHECK(relativePath("C:/", "C:/clip.mp4") == "clip.mp4");
	CHECK(folderLabel("D:/Anime/One Piece") == "One Piece");
	CHECK(folderLabel("D:/Anime/One Piece/") == "One Piece");
	CHECK(folderLabel("D:/") == "Drive D");
	// a profile folder is named after the person: its name is never sent (review finding, 8 December 2026)
	CHECK(folderLabel("C:/Users/Ada Lovelace") == "Shared folder");
	CHECK(folderLabel("C:/users/someone/") == "Shared folder");
	CHECK(folderLabel("C:/Users/Ada Lovelace/Videos") == "Videos");
	if (!qEnvironmentVariable("USERNAME").isEmpty())
		CHECK(folderLabel("E:/Backup/" + qEnvironmentVariable("USERNAME")) == "Shared folder");
	CHECK(!folderLabel("D:/Anime/One Piece").contains('/') && !folderLabel("D:/").contains(':'));
	CHECK(isVideoFile("a.MP4") && isVideoFile("b.mkv") && isVideoFile("c.ts") && isVideoFile("d.m4v") && isVideoFile("e.webm") && isVideoFile("f.flv") &&
	      isVideoFile("g.avi") && isVideoFile("h.mov"));
	CHECK(!isVideoFile("notes.txt") && !isVideoFile("mp4") && !isVideoFile("clip.mp4.part") && !isVideoFile(".mp4"));
	CHECK(foldersOverlap("D:/Anime", "D:/Anime/One Piece") && foldersOverlap("d:/anime/", "D:/ANIME") && !foldersOverlap("D:/Anime", "D:/Anime2"));
}

// ----------------------------------------------------------------------------------------------- library

static void touch(const QString &path, int bytes = 10)
{
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile f(path);
	f.open(QIODevice::WriteOnly);
	f.write(QByteArray(bytes, 'x'));
}

static void testLibrary()
{
	QTemporaryDir tmp;
	const QString root = QDir::cleanPath(tmp.path()) + "/Shows/Secret Person Name";
	touch(root + "/Season 1/One Piece 001.mp4");
	touch(root + "/Season 1/One Piece 002.MKV");
	touch(root + "/readme.txt");
	touch(root + "/clip.mp4.part");
	touch(root + "/Season 2/deep/er/ep3.ts");
	SharedFolder sf;
	sf.id = "f1";
	sf.path = root;
	sf.label = folderLabel(root);
	int probes = 0;
	ProbeCache cache;
	auto probe = [&](const QString &p) {
		++probes;
		return qint64(p.endsWith("ep3.ts") ? 90 * SEC : 24 * MIN);
	};
	const LibraryIndex idx = scanFolders({sf}, cache, probe);
	CHECK(idx.ready && !idx.truncated && idx.files.size() == 3);
	CHECK(probes == 3);
	CHECK(idx.files[0].relativePath == "Season 1/One Piece 001.mp4" && idx.files[0].name == "One Piece 001.mp4" && idx.files[0].durationMs == 24 * MIN);
	CHECK(idx.files[2].relativePath == "Season 2/deep/er/ep3.ts" && idx.files[2].durationMs == 90 * SEC);
	CHECK(idx.files[0].id == fileId("f1", "Season 1/One Piece 001.mp4"));
	CHECK(idx.idForPath(root + "/Season 1/One Piece 001.mp4") == idx.files[0].id);
	CHECK(idx.idForPath(QDir::toNativeSeparators(root + "/season 1/one piece 001.mp4")) == idx.files[0].id);
	CHECK(idx.idForPath(root + "/readme.txt").isEmpty());
	CHECK(idx.pathForId(idx.files[1].id) == root + "/Season 1/One Piece 002.MKV");
	CHECK(idx.pathForId("nope").isEmpty());

	// the payload: names, lengths and relative paths; never an absolute path, a drive letter or the folder's parents
	const QJsonObject pl = libraryPayload(idx, {"Match Desk", "Live Studio", "Live Studio"}, T0);
	const QByteArray text = QJsonDocument(pl).toJson(QJsonDocument::Compact);
	CHECK(pl["format"].toString() == "evotv-playout-library" && pl["version"].toInt() == 1);
	CHECK(pl["folders"].toArray().size() == 1 && pl["folders"].toArray()[0].toObject()["label"].toString() == "Secret Person Name");
	CHECK(pl["files"].toArray().size() == 3);
	CHECK(pl["scenes"].toArray().size() == 2 && pl["scenes"].toArray()[0].toString() == "Live Studio"); // sorted, unique
	CHECK(!text.contains(QDir::toNativeSeparators(tmp.path()).toUtf8()) && !text.contains(tmp.path().toUtf8()));
	CHECK(!text.contains("Shows") && !text.contains(":/") && !text.contains(":\\\\") && !text.contains("\\\\"));
	CHECK(!text.contains(".part") && !text.contains("readme"));
	for (const QJsonValue &v : pl["files"].toArray()) {
		const QJsonObject f = v.toObject();
		CHECK(!f["relativePath"].toString().contains(':') && !f["relativePath"].toString().startsWith('/') && !f["relativePath"].toString().contains(".."));
		CHECK(!f["name"].toString().contains('/') && f["durationMs"].toDouble() > 0 && f["sizeBytes"].toDouble() > 0);
		CHECK(f.contains("modifiedAt") && f.contains("folderId") && f["folderId"].toString() == "f1");
	}
	// the fingerprint ignores generatedAt, and changes when a file does
	CHECK(libraryFingerprint(pl) == libraryFingerprint(libraryPayload(idx, {"Match Desk", "Live Studio"}, T0 + H)));
	CHECK(libraryFingerprint(pl) != libraryFingerprint(libraryPayload(idx, {"Match Desk"}, T0)));

	// the cache: a second scan opens nothing; a changed file is measured again; a removed one leaves the cache
	probes = 0;
	const LibraryIndex again = scanFolders({sf}, cache, probe);
	CHECK(probes == 0 && again.files.size() == 3 && cache.size() == 3);
	touch(root + "/Season 1/One Piece 001.mp4", 99); // a different size
	probes = 0;
	scanFolders({sf}, cache, probe);
	CHECK(probes == 1);
	QFile::remove(root + "/Season 2/deep/er/ep3.ts");
	const LibraryIndex gone = scanFolders({sf}, cache, probe);
	CHECK(gone.files.size() == 2 && cache.size() == 2);
	ProbeCache back;
	CHECK(back.fromJson(cache.toJson()) && back.size() == 2);
	probes = 0;
	scanFolders({sf}, back, probe);
	CHECK(probes == 0); // the cache survives a restart

	// a folder that is gone lists nothing and does not throw; the cap truncates
	SharedFolder missing{"f9", tmp.path() + "/nowhere", "nowhere"};
	CHECK(scanFolders({missing}, cache, probe).files.isEmpty());
	const LibraryIndex capped = scanFolders({sf}, cache, probe, 1);
	CHECK(capped.truncated && capped.files.size() == 1);

	// two folders: ids differ per folder even for the same relative path
	const QString root2 = QDir::cleanPath(tmp.path()) + "/Other";
	touch(root2 + "/Season 1/One Piece 001.mp4");
	SharedFolder sf2{"f2", root2, "Other"};
	const LibraryIndex two = scanFolders({sf, sf2}, cache, probe);
	CHECK(two.files.size() == 3 && two.files[0].id != two.files[2].id);
}

// ----------------------------------------------------------------------------------------------- wire form

static void testWire()
{
	LibraryIndex lib;
	LibraryFile lf;
	lf.folderId = "f1";
	lf.relativePath = "Season 1/a.mp4";
	lf.id = fileId("f1", lf.relativePath);
	lf.absPath = "D:/Anime/Season 1/a.mp4";
	lf.durationMs = 24 * MIN;
	lib.files << lf;
	lib.ready = true;
	lib.finish();

	Item a = fileItem("i1", T0 + H, 24 * MIN, "One Piece", "D:\\Anime\\season 1\\A.MP4");
	a.updatedAtMs = T0;
	a.inPointMs = 5 * SEC;
	a.outPointMs = 20 * MIN;
	QJsonObject w = wireItem(a, lib);
	CHECK(w["fileId"].toString() == lf.id && w["kind"].toString() == "file" && w["scene"].isNull());
	CHECK(w["start"].toString() == "2026-12-08T10:00:00.000Z" && w["end"].toString() == "2026-12-08T10:24:00.000Z");
	CHECK(qint64(w["inPointMs"].toDouble()) == 5 * SEC && qint64(w["outPointMs"].toDouble()) == 20 * MIN);
	CHECK(w["updatedAt"].toString() == "2026-12-08T09:00:00.000Z");
	const QByteArray wt = QJsonDocument(w).toJson(QJsonDocument::Compact);
	CHECK(!wt.contains("Anime") && !wt.contains("D:") && !wt.contains("\\\\")); // the path never leaves

	Item outside = fileItem("i2", T0 + 2 * H, 10 * MIN, "Elsewhere", "E:/Misc/b.mp4");
	CHECK(wireItem(outside, lib)["fileId"].isNull()); // outside the shared folders: no file id
	CHECK(!QJsonDocument(wireItem(outside, lib)).toJson().contains("Misc"));

	Item waiting = fileItem("i3", T0 + 3 * H, 10 * MIN, "From the site");
	waiting.fileId = "abc123";
	CHECK(wireItem(waiting, lib)["fileId"].toString() == "abc123"); // still waiting for its file: the id stays

	Item moved = fileItem("i4", T0 + 3 * H, 10 * MIN, "Moved to a private file", "E:/Misc/b.mp4");
	moved.fileId = "stale";
	CHECK(wireItem(moved, lib)["fileId"].toString() == "stale"); // path set but not shared: the held id is kept until Rundown::update clears it
	Rundown rd;
	rd.setNowForTests(T0);
	Item base = fileItem("i4", T0 + 3 * H, 10 * MIN, "x", "D:/Anime/Season 1/a.mp4");
	base.fileId = "old";
	rd.add(base);
	Item edited = *rd.find("i4");
	edited.path = "E:/Misc/b.mp4";
	rd.update(edited);
	CHECK(rd.find("i4")->fileId.isEmpty()); // another file: the old website id no longer applies

	Item live;
	live.id = "L1";
	live.kind = Item::Live;
	live.startMs = T0;
	live.durationMs = H;
	live.scene = "Live Studio";
	live.title = "";
	live.updatedAtMs = T0;
	w = wireItem(live, lib);
	CHECK(w["kind"].toString() == "live" && w["scene"].toString() == "Live Studio" && w["fileId"].isNull() && w["title"].toString() == "Untitled");
	CHECK(wireItem(fileItem("z", T0, 0, "no length"), lib).isEmpty());
	CHECK(wireItem(fileItem("z", T0, 73 * H, "too long"), lib).isEmpty());
	Item bad = a;
	bad.inPointMs = 10 * SEC;
	bad.outPointMs = 5 * SEC; // out before in is sent as "to the end"
	CHECK(qint64(wireItem(bad, lib)["outPointMs"].toDouble()) == 0);
	Item longTitle = a;
	longTitle.title = QString(300, 'x');
	longTitle.subtitle = QString(400, 'y');
	CHECK(wireItem(longTitle, lib)["title"].toString().size() == 200 && wireItem(longTitle, lib)["subtitle"].toString().size() == 300);

	// from the website
	Remote r;
	r.id = "R1";
	r.startMs = T0 + 5 * H;
	r.endMs = T0 + 5 * H + 30 * MIN;
	r.title = "Web show";
	r.fileId = lf.id;
	r.inMs = SEC;
	r.updatedAtMs = T0;
	Item got = itemFromRemote(r, nullptr, lib, T0);
	CHECK(got.path == lf.absPath && got.fileLengthMs == 24 * MIN && got.durationMs == 30 * MIN && got.fileId == lf.id && got.inPointMs == SEC);
	r.fileId = "unknownfile";
	got = itemFromRemote(r, nullptr, lib, T0);
	CHECK(got.path.isEmpty() && got.fileId == "unknownfile" && got.kind == Item::File); // File missing: the filler plays
	r.fileId.clear();
	Item mine = fileItem("R1", r.startMs, 30 * MIN, "Web show", "E:/Misc/b.mp4");
	got = itemFromRemote(r, &mine, lib, T0);
	CHECK(got.path == "E:/Misc/b.mp4"); // a file outside the shared folders keeps the PC's own path
	Item inShared = fileItem("R1", r.startMs, 30 * MIN, "Web show", lf.absPath);
	CHECK(itemFromRemote(r, &inShared, lib, T0).path.isEmpty()); // the website took the file away
	r.live = true;
	r.scene = "Match Desk";
	got = itemFromRemote(r, nullptr, lib, T0);
	CHECK(got.kind == Item::Live && got.scene == "Match Desk" && got.path.isEmpty());
}

// ----------------------------------------------------------------------------------------------- merge rules

static const qint64 FROM = T0 - 12 * H, TO = T0 + 14 * 24 * H;

static void testMerge()
{
	{ // website creates a programme: it appears, is known, nothing to send back
		FakeSite site;
		site.create("w1", T0 + H, T0 + 2 * H, "Web", "", T0 - MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		CHECK(p.rd.find("w1") && p.rd.find("w1")->title == "Web" && p.rd.find("w1")->updatedAtMs == T0 - MIN);
		CHECK(p.pending(FROM) == 0);
		CHECK(p.push(site, FROM) == 0 && site.posts == 0);
	}
	{ // edit vs edit: the website is newer
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "v0", "", T0 - 10 * MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		p.rd.setNowForTests(T0 - 5 * MIN);
		Item it = *p.rd.find("a");
		it.title = "local";
		p.rd.update(it); // local edit at T0-5min
		site.editTitle("a", "web", T0 - 2 * MIN); // website edit 3 minutes later
		p.pull(site, false, FROM, TO);
		CHECK(p.rd.find("a")->title == "web");
		CHECK(p.pending(FROM) == 0);
	}
	{ // edit vs edit: the plugin is newer, so it is sent and the website takes it
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "v0", "", T0 - 10 * MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		site.editTitle("a", "web", T0 - 5 * MIN);
		p.rd.setNowForTests(T0 - MIN);
		Item it = *p.rd.find("a");
		it.title = "local";
		p.rd.update(it);
		p.pull(site, false, FROM, TO);
		CHECK(p.rd.find("a")->title == "local"); // the website's older copy did not overwrite it
		CHECK(p.pending(FROM) == 1);
		p.push(site, FROM);
		CHECK(site.rows["a"].r.title == "local" && site.rows["a"].r.origin == "plugin" && p.pending(FROM) == 0);
	}
	{ // a tie keeps the website's copy
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "web", "", T0 - 5 * MIN);
		Plugin p;
		Item it = fileItem("a", T0 + H, H, "local");
		it.updatedAtMs = T0 - 5 * MIN; // the same instant, other content
		p.rd.upsertSynced(it);
		p.pull(site, true, FROM, TO);
		CHECK(p.rd.find("a")->title == "web" && p.pending(FROM) == 0);
		// the same instant and the same content: nothing changes
		Remote r;
		parseRemote(FakeSite::json(site.rows["a"].r), &r);
		CHECK(mergeRemote(p.rd, p.st, p.lib, r, T0) == MergeResult::Unchanged);
	}
	{ // an edit made here after the website deleted: the edit wins and the item comes back there
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "v0", "", T0 - 20 * MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		site.remove("a", T0 - 10 * MIN);
		p.rd.setNowForTests(T0 - 5 * MIN);
		Item it = *p.rd.find("a");
		it.title = "kept";
		p.rd.update(it);
		p.pull(site, false, FROM, TO);
		CHECK(p.rd.find("a") && p.rd.find("a")->title == "kept");
		CHECK(p.pending(FROM) == 1);
		p.push(site, FROM);
		CHECK(!site.rows["a"].r.deleted() && site.rows["a"].r.title == "kept");
	}
	{ // a delete on the website after our edit: the delete wins
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "v0", "", T0 - 20 * MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		p.rd.setNowForTests(T0 - 10 * MIN);
		Item it = *p.rd.find("a");
		it.title = "edited";
		p.rd.update(it);
		site.remove("a", T0 - 5 * MIN);
		p.pull(site, false, FROM, TO);
		CHECK(!p.rd.find("a") && p.pending(FROM) == 0);
		CHECK(p.rd.tombstoneOf("a") && p.rd.tombstoneOf("a")->deletedAtMs == T0 - 5 * MIN);
	}
	{ // a delete here after the website's edit: the delete wins there; an edit after our delete brings it back
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "v0", "", T0 - 20 * MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		site.editTitle("a", "web edit", T0 - 8 * MIN);
		p.rd.setNowForTests(T0 - 4 * MIN);
		p.rd.remove("a");
		p.pull(site, false, FROM, TO);
		CHECK(!p.rd.find("a") && p.pending(FROM) == 1); // our delete is later: it is sent, the edit does not resurrect it
		p.push(site, FROM);
		CHECK(site.rows["a"].r.deleted() && p.pending(FROM) == 0);
		site.editTitle("a", "back", T0 - 1 * MIN); // an even later website edit
		p.pull(site, false, FROM, TO);
		CHECK(p.rd.find("a") && p.rd.find("a")->title == "back" && !p.rd.tombstoneOf("a"));
	}
	{ // the website's delete with the same instant as our edit: the website wins (tie)
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "v0", "", T0 - 20 * MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		p.rd.setNowForTests(T0 - 5 * MIN);
		Item it = *p.rd.find("a");
		it.title = "edited";
		p.rd.update(it);
		site.remove("a", T0 - 5 * MIN);
		p.pull(site, false, FROM, TO);
		CHECK(!p.rd.find("a"));
	}
	{ // a time in the future is clamped to now, both ways
		FakeSite site;
		site.create("a", T0 + H, T0 + 2 * H, "future", "", T0 + 5 * H);
		Plugin p;
		p.pull(site, true, FROM, TO);
		CHECK(p.rd.find("a") && p.rd.find("a")->updatedAtMs == T0);
		CHECK(p.pending(FROM) == 0);
		// our own future edit (a PC clock that ran ahead) reaches the site clamped
		FakeSite site2;
		Plugin q;
		q.rd.setNowForTests(T0 + 3 * H);
		q.rd.add(fileItem("x", T0 + 4 * H, H, "ahead"));
		q.push(site2, FROM);
		CHECK(site2.rows["x"].r.updatedAtMs == T0);
	}
	{ // a website deletion of something never held here changes nothing; the website's tombstone is remembered
		FakeSite site;
		site.create("g", T0 + H, T0 + 2 * H, "gone", "", T0 - 20 * MIN);
		site.remove("g", T0 - 10 * MIN);
		Plugin p;
		p.pull(site, true, FROM, TO);
		CHECK(!p.rd.find("g") && p.pending(FROM) == 0 && p.st.knownGone.value("g") == T0 - 10 * MIN);
	}
}

// ----------------------------------------------------------------------------------------------- outbox and state

static void testOutbox()
{
	FakeSite site;
	site.create("w1", T0 + H, T0 + 2 * H, "Web", "", T0 - 30 * MIN);
	Plugin p;
	p.pull(site, true, FROM, TO);

	// offline: edits pile up, nothing is sent
	p.rd.setNowForTests(T0 + MIN);
	p.rd.add(fileItem("n1", T0 + 3 * H, H, "New one"));
	p.rd.add(fileItem("n2", T0 + 4 * H, H, "New two"));
	Item e = *p.rd.find("w1");
	e.title = "Web edited";
	p.rd.update(e);
	p.rd.remove("n2"); // created and deleted while offline
	CHECK(p.pending(FROM) == 3); // n1, w1, and the deletion of n2
	const QByteArray stateJson = p.st.toJson();
	const QByteArray rundownJson = p.rd.toJson();

	// restart: a new Rundown from its file, the state from its file: the same list is still waiting
	Plugin q;
	QString err;
	q.rd.setNowForTests(T0);
	CHECK(q.rd.fromJson(rundownJson, &err) && q.st.fromJson(stateJson));
	CHECK(q.pending(FROM) == 3);
	CHECK(q.st.cursor == p.st.cursor && q.st.known == p.st.known && q.st.knownGone == p.st.knownGone);

	// the site comes back: the outbox drains, in one request
	q.now = T0 + 2 * MIN;
	const int sent = q.push(site, FROM);
	CHECK(sent == 1 && site.posts == 1 && q.pending(FROM) == 0);
	CHECK(site.rows["n1"].r.title == "New one" && site.rows["w1"].r.title == "Web edited");
	CHECK(site.rows.count("n2") == 0); // the website never held n2: accepted as nothing to delete
	CHECK(q.st.knownGone.contains("n2"));
	// the next pull reads our own push back and changes nothing
	q.pull(site, false, FROM, TO);
	CHECK(q.pending(FROM) == 0 && q.rd.find("w1")->title == "Web edited");

	// a lost state file: everything still in the window is offered again, and the website keeps what is the same or newer
	Plugin r;
	r.rd.fromJson(q.rd.toJson());
	r.push(site, FROM);
	CHECK(r.pending(FROM) == 0);
	CHECK(site.rows["n1"].r.title == "New one");

	// state round trip keeps a refusal
	SyncState st;
	st.cursor = "c1.7";
	st.fullPullToMs = TO;
	st.fullPullAtMs = T0;
	st.known["a"] = 5;
	st.knownGone["b"] = 6;
	st.refused["c"] = Refusal{7, "The website said no."};
	SyncState back;
	CHECK(back.fromJson(st.toJson()) && back.cursor == "c1.7" && back.fullPullToMs == TO && back.known["a"] == 5 && back.knownGone["b"] == 6 &&
	      back.refused["c"].updatedAtMs == 7 && back.refused["c"].reason == "The website said no.");
	CHECK(!back.fromJson("not json"));

	// an item before the window, or without a length, is not waiting
	Plugin s;
	s.rd.setNowForTests(T0);
	s.rd.add(fileItem("old", FROM - H, H, "yesterday"));
	s.rd.add(fileItem("nolen", T0 + H, 0, "no length yet"));
	const Pending pp = pendingChanges(s.rd, s.st, s.lib, FROM);
	CHECK(pp.items.isEmpty() && pp.skipped == 1);

	// a refused change is not offered again until it is edited
	Plugin t;
	t.rd.setNowForTests(T0);
	t.rd.add(fileItem("bad", T0 + H, H, "refused"));
	t.rd.add(fileItem("good", T0 + 2 * H, H, "fine"));
	t.st.refused["bad"] = Refusal{t.rd.find("bad")->updatedAtMs, "no"};
	CHECK(t.pending(FROM) == 1);
	t.rd.setNowForTests(T0 + MIN);
	Item be = *t.rd.find("bad");
	be.title = "edited after the refusal";
	t.rd.update(be);
	CHECK(t.pending(FROM) == 2);

	// chunking: items then deletions, never more than the chunk size, ids and stamps line up
	Plugin u;
	u.rd.setNowForTests(T0);
	for (int i = 0; i < 12; ++i)
		u.rd.add(fileItem(QString("c%1").arg(i), T0 + (i + 1) * H, H / 2, QString("c%1").arg(i)));
	u.rd.remove("c3");
	u.rd.remove("c4");
	const Pending up = pendingChanges(u.rd, u.st, u.lib, FROM);
	CHECK(up.items.size() == 10 && up.deletions.size() == 2);
	const QList<PushChunk> chunks = pushChunks(up, T0, 5);
	CHECK(chunks.size() == 3 && chunks[0].itemIds.size() == 5 && chunks[2].itemIds.isEmpty() && chunks[2].deletionIds.size() == 2);
	int total = 0;
	for (const PushChunk &c : chunks) {
		CHECK(c.itemIds.size() == c.itemStamps.size() && c.deletionIds.size() == c.deletionStamps.size());
		const QJsonObject body = QJsonDocument::fromJson(c.body).object();
		CHECK(body["items"].toArray().size() == c.itemIds.size() && !body.contains("format"));
		total += int(c.itemIds.size() + c.deletionIds.size());
	}
	CHECK(total == 12);
}

// ----------------------------------------------------------------------------------------------- a rejection adopts the website

static void testRejected()
{
	FakeSite site;
	site.create("a", T0 + H, T0 + 2 * H, "v0", "", T0 - 20 * MIN);
	Plugin p;
	p.pull(site, true, FROM, TO);
	// we edit, but before we push the website edits later: the push is refused and the website's copy is adopted
	p.rd.setNowForTests(T0 - 10 * MIN);
	Item it = *p.rd.find("a");
	it.title = "ours";
	p.rd.update(it);
	site.editTitle("a", "theirs", T0 - 5 * MIN);
	const Pending pd = pendingChanges(p.rd, p.st, p.lib, FROM);
	CHECK(pd.count() == 1);
	for (const PushChunk &c : pushChunks(pd, T0, 500)) {
		const PushOutcome o = applyPushReply(p.rd, p.st, p.lib, c, site.post(c.body), T0);
		CHECK(o.applied == 0 && o.rejected == 1 && o.adoptedIds == QStringList{"a"});
	}
	CHECK(p.rd.find("a")->title == "theirs" && p.pending(FROM) == 0);
	CHECK(site.rows["a"].r.title == "theirs");
}

// ----------------------------------------------------------------------------------------------- cursor paging

static void testPaging()
{
	FakeSite site;
	for (int i = 0; i < 12000; ++i)
		site.create(QString("p%1").arg(i, 5, 10, QChar('0')), T0 + H + i * 10 * SEC, T0 + H + i * 10 * SEC + 5 * SEC, "t", "", T0 - H);
	Plugin p;
	const qint64 to = T0 + 40 * 24 * H;
	const int pages = p.pull(site, true, FROM, to);
	CHECK(pages == 3 && site.gets == 3); // 5000, 5000, 2000: calls continue until fewer than 5000
	CHECK(p.rd.all().size() == 12000);
	CHECK(p.st.cursor == FakeSite::cursorOf(12000));
	// the next pull with the kept cursor returns nothing new and keeps the cursor
	const int pages2 = p.pull(site, false, FROM, to);
	CHECK(pages2 == 1 && p.st.cursor == FakeSite::cursorOf(12000));
	CHECK(p.pending(FROM) == 0);
	// exactly 5000 on the last page means one more (empty) call
	FakeSite exact;
	for (int i = 0; i < 5000; ++i)
		exact.create(QString("e%1").arg(i), T0 + H + i * 10 * SEC, T0 + H + i * 10 * SEC + 5 * SEC, "t", "", T0 - H);
	Plugin q;
	CHECK(q.pull(exact, true, FROM, to) == 2);
	// the cursor in a POST reply is not kept
	FakeSite s3;
	Plugin r;
	r.pull(s3, true, FROM, to);
	const QString kept = r.st.cursor;
	r.rd.setNowForTests(T0);
	r.rd.add(fileItem("n", T0 + H, H, "n"));
	r.push(s3, FROM);
	CHECK(r.st.cursor == kept);
	PullPage empty;
	CHECK(!morePages(empty));
	PullPage full;
	full.cursor = "c";
	for (int i = 0; i < 5000; ++i)
		full.items.append(Remote());
	CHECK(morePages(full));
	full.items.removeLast();
	CHECK(!morePages(full));
	const QString path = pullPath("c1.5=", FROM, to);
	CHECK(path.startsWith("/api/playout/v1/schedule/changes?since=c1.5%3D&from=") && path.contains("&to="));
	CHECK(!pullPath(QString(), FROM, to).contains("since="));
}

// ----------------------------------------------------------------------------------------------- website files and the library

static void testResolve()
{
	QTemporaryDir tmp;
	const QString root = QDir::cleanPath(tmp.path()) + "/Lib";
	touch(root + "/ep1.mp4");
	SharedFolder sf{"f1", root, "Lib"};
	ProbeCache cache;
	LibraryIndex empty;
	empty.ready = true;
	empty.finish();
	const QString fid = fileId("f1", "ep1.mp4");

	FakeSite site;
	site.create("w1", T0 + H, T0 + 2 * H, "Web show", fid, T0 - H);
	Plugin p;
	p.lib = empty; // the file is not on this PC (yet)
	p.pull(site, true, FROM, TO);
	CHECK(p.rd.find("w1") && p.rd.find("w1")->path.isEmpty() && p.rd.find("w1")->fileId == fid); // File missing, the filler plays
	CHECK(p.pending(FROM) == 0);
	// the id survives being sent back by an edit made here
	Item e = *p.rd.find("w1");
	e.title = "Web show, edited here";
	p.rd.setNowForTests(T0);
	p.rd.update(e);
	CHECK(wireItem(*p.rd.find("w1"), p.lib)["fileId"].toString() == fid);

	// the file shows up in a shared folder: the path is resolved without counting as an edit
	p.lib = scanFolders({sf}, cache, [](const QString &) { return qint64(24 * MIN); });
	const qint64 stampBefore = p.rd.find("w1")->updatedAtMs;
	CHECK(resolveFiles(p.rd, p.lib) == 1);
	CHECK(p.rd.find("w1")->path == root + "/ep1.mp4" && p.rd.find("w1")->fileLengthMs == 24 * MIN && p.rd.find("w1")->updatedAtMs == stampBefore);
	CHECK(resolveFiles(p.rd, p.lib) == 0);
	// and a file created in the plugin for that file carries the same id
	Item mine = fileItem("m1", T0 + 3 * H, H, "Made here", root + "/ep1.mp4");
	CHECK(wireItem(mine, p.lib)["fileId"].toString() == fid);

	// the library is not ready: nothing is changed
	LibraryIndex notReady;
	Plugin q;
	q.rd.upsertSynced([&] { Item i = fileItem("x", T0, H, "x"); i.fileId = fid; return i; }());
	CHECK(resolveFiles(q.rd, notReady) == 0 && q.rd.find("x")->path.isEmpty());
}

// ----------------------------------------------------------------------------------------------- settings

static void testSettings()
{
	Settings s;
	Destination d;
	d.id = "d1";
	d.name = "Site";
	d.baseUrl = "https://example.com";
	d.shareLibrary = true;
	d.twoWaySync = true;
	s.destinations << d;
	SharedFolder f;
	f.path = "D:/Anime/One Piece";
	f.label = folderLabel(f.path);
	f.id = s.idForFolderPath(f.path);
	s.sharedFolders << f;
	const QJsonObject j = s.toJson();
	Settings t;
	t.fromJson(j);
	CHECK(t.destinations.size() == 1 && t.destinations[0].twoWaySync && t.destinations[0].shareLibrary);
	CHECK(t.sharedFolders.size() == 1 && t.sharedFolders[0].id == f.id && t.sharedFolders[0].label == "One Piece");
	// a folder removed and added again gets its id back (the website's mappings survive)
	t.sharedFolders.clear();
	CHECK(t.idForFolderPath("d:\\anime\\one piece\\") == f.id);
	CHECK(t.idForFolderPath("D:/Other") != f.id);
	// a v0.2.0 file: both switches off, no folders
	QJsonObject old = j;
	old.remove("sharedFolders");
	old.remove("folderIds");
	QJsonArray dests = old["destinations"].toArray();
	QJsonObject d0 = dests[0].toObject();
	d0.remove("twoWaySync");
	d0.remove("shareLibrary");
	dests[0] = d0;
	old["destinations"] = dests;
	Settings u;
	u.fromJson(old);
	CHECK(!u.destinations[0].twoWaySync && !u.destinations[0].shareLibrary && u.sharedFolders.isEmpty());
	CHECK(scopesOf(QJsonObject{{"scopes", QJsonArray{"schedule", "sync"}}}) == QStringList({"schedule", "sync"}));
}

// A scan asked to stop ends at once and is not ready (a part list would mark the rest missing on a website); the
// remembered state forgets programmes the PC no longer holds at all.
static void testStopAndPrune()
{
	QTemporaryDir tmp;
	const QString root = QDir::cleanPath(tmp.path()) + "/Stop";
	for (int i = 0; i < 5; ++i)
		touch(root + QString("/ep%1.mp4").arg(i));
	SharedFolder sf{"fs", root, "Stop"};
	ProbeCache cache;
	int probes = 0;
	const auto probe = [&](const QString &) {
		++probes;
		return qint64(MIN);
	};
	const LibraryIndex never = scanFolders({sf}, cache, probe, kMaxLibraryFiles, [] { return false; });
	CHECK(never.ready && never.files.size() == 5 && probes == 5);
	ProbeCache fresh;
	probes = 0;
	const LibraryIndex at0 = scanFolders({sf}, fresh, probe, kMaxLibraryFiles, [] { return true; });
	CHECK(!at0.ready && at0.files.isEmpty() && probes == 0);
	int asked = 0;
	probes = 0;
	const LibraryIndex mid = scanFolders({sf}, fresh, probe, kMaxLibraryFiles, [&] { return ++asked > 7; }); // stops among the probes
	CHECK(!mid.ready && mid.files.isEmpty() && probes > 0 && probes < 5);

	Rundown rd;
	rd.setNowForTests(T0);
	rd.add(fileItem("keep", T0 + H, H, "Keep"));
	rd.add(fileItem("dead", T0 + 2 * H, H, "Dead"));
	rd.remove("dead"); // a tombstone
	SyncState st;
	st.known["keep"] = 1;
	st.known["ghost"] = 2;
	st.knownGone["dead"] = 3;
	st.knownGone["ghost2"] = 4;
	st.refused["keep"] = Refusal{5, "no"};
	st.refused["ghost3"] = Refusal{6, "no"};
	CHECK(pruneState(st, rd) == 3);
	CHECK(st.known.size() == 1 && st.known.contains("keep"));
	CHECK(st.knownGone.size() == 1 && st.knownGone.contains("dead"));
	CHECK(st.refused.size() == 1 && st.refused.contains("keep"));
	CHECK(pruneState(st, rd) == 0);
}

// Review fixes of 8 December 2026: a refused chunk is cut in halves (not one request per change); a programme the
// website moved out of the window is forgotten here without a tombstone and comes back at its new time; an edit that
// moves a programme the website holds into the past is still sent; a failed measurement is not cached.
static void testReviewFixes()
{
	// splitChunk: 5 items and 2 deletions in, two halves out, every id once, order and generatedAt kept
	Pending p;
	for (int i = 0; i < 5; ++i) {
		p.items << QJsonObject{{"id", QString("i%1").arg(i)}, {"start", Publish::isoUtc(T0 + i * H)}};
		p.itemStamps << T0 + i;
	}
	p.deletions << QJsonObject{{"id", "d0"}, {"deletedAt", Publish::isoUtc(T0)}} << QJsonObject{{"id", "d1"}, {"deletedAt", Publish::isoUtc(T0 + SEC)}};
	const QList<PushChunk> one = pushChunks(p, T0 + MIN);
	CHECK(one.size() == 1);
	const QList<PushChunk> halves = splitChunk(one[0]);
	CHECK(halves.size() == 2);
	CHECK(halves[0].itemIds == QStringList({"i0", "i1", "i2"}) && halves[0].deletionIds.isEmpty());
	CHECK(halves[1].itemIds == QStringList({"i3", "i4"}) && halves[1].deletionIds == QStringList({"d0", "d1"}));
	CHECK(halves[1].itemStamps == QList<qint64>({T0 + 3, T0 + 4}) && halves[1].deletionStamps == QList<qint64>({T0, T0 + SEC}));
	const QJsonObject b1 = QJsonDocument::fromJson(halves[1].body).object();
	CHECK(b1["generatedAt"].toString() == Publish::isoUtc(T0 + MIN) && b1["items"].toArray().size() == 2 && b1["deletions"].toArray().size() == 2);
	// halving until the culprit is alone: 7 changes need at most 2 x 3 requests, never 7 single ones
	int requests = 0;
	QList<PushChunk> queue = one;
	while (!queue.isEmpty()) {
		const PushChunk c = queue.takeFirst();
		++requests;
		const bool bad = c.itemIds.contains("i3"); // the website refuses any body holding i3
		if (bad && c.itemIds.size() + c.deletionIds.size() > 1) {
			const QList<PushChunk> h = splitChunk(c);
			queue = h + queue;
		}
	}
	CHECK(requests <= 7);
	CHECK(splitChunk(halves[0]).size() == 2 && splitChunk(splitChunk(splitChunk(halves[0])[0])[0]).size() == 1);

	// moved out of the window on the website: not in the full pull, forgotten here, no deletion sent, back later
	FakeSite site;
	site.create("w1", T0 + 2 * H, T0 + 3 * H, "Web one", "", T0 - H);
	site.create("w2", T0 + 4 * H, T0 + 5 * H, "Web two", "", T0 - H);
	Plugin q;
	q.pull(site, true, FROM, TO);
	CHECK(q.rd.find("w1") && q.rd.find("w2"));
	site.rows.at("w1").r.startMs = TO + 3 * 24 * H; // a month away, outside the 14 day window
	site.rows.at("w1").r.endMs = TO + 3 * 24 * H + H;
	site.rows.at("w1").r.updatedAtMs = T0 + MIN;
	site.rows.at("w1").seq = ++site.seq;
	// a programme the website held, edited here since (newer): it is sent, not forgotten
	Item mine = *q.rd.find("w2");
	q.rd.setNowForTests(T0 + 2 * MIN);
	mine.title = "Edited here";
	q.rd.update(mine);
	QSet<QString> seen;
	for (const Remote &r : parsePull(site.get(QString(), FROM, TO)).items)
		seen.insert(r.id);
	CHECK(!seen.contains("w1") && seen.contains("w2"));
	q.st.known["w2"] = site.rows.at("w2").r.updatedAtMs; // what a full pull records for w2 (kept local, ours is newer)
	const QStringList gone = reconcileFullPull(q.rd, q.st, seen, FROM, TO);
	CHECK(gone == QStringList({"w1"}));
	CHECK(!q.rd.find("w1") && !q.rd.tombstoneOf("w1") && !q.st.known.contains("w1"));
	CHECK(q.rd.find("w2") && q.rd.find("w2")->title == "Edited here"); // changed here: kept and pending
	const Pending after = pendingChanges(q.rd, q.st, q.lib, FROM);
	CHECK(after.deletions.isEmpty() && after.items.size() == 1 && after.items[0]["id"].toString() == "w2");
	// the window reaches the new time: it comes back as the website has it
	q.pull(site, true, FROM, TO + 30 * 24 * H);
	CHECK(q.rd.find("w1") && q.rd.find("w1")->startMs == TO + 3 * 24 * H);
	// a pull that is not complete must not be reconciled against: nothing forgotten when everything was seen
	CHECK(reconcileFullPull(q.rd, q.st, {"w1", "w2"}, FROM, TO + 30 * 24 * H).isEmpty());

	// an edit moving a programme the website holds into the past is still sent; the plain past is not offered
	Plugin r;
	r.rd.setNowForTests(T0);
	r.rd.add(fileItem("old", FROM - 5 * H, H, "Old, never synced"));
	r.rd.add(fileItem("held", T0 + H, H, "Held by the website"));
	r.st.known["held"] = r.rd.find("held")->updatedAtMs;
	CHECK(r.pending(FROM) == 0); // "old" is before the window and the website never held it; "held" is unchanged
	Item moved = *r.rd.find("held");
	r.rd.setNowForTests(T0 + MIN);
	moved.startMs = FROM - 2 * H; // moved into the past
	r.rd.update(moved);
	const Pending pp = pendingChanges(r.rd, r.st, r.lib, FROM);
	QStringList ids;
	for (const QJsonObject &o : pp.items)
		ids << o["id"].toString();
	CHECK(ids.contains("held") && !ids.contains("old"));

	// a failed measurement (0) is not cached: the next scan measures the file again
	QTemporaryDir tmp;
	const QString root = QDir::cleanPath(tmp.path()) + "/Probe";
	touch(root + "/a.mp4");
	SharedFolder sf{"fp", root, "Probe"};
	ProbeCache cache;
	int probes = 0;
	qint64 answer = 0;
	const auto probe = [&](const QString &) {
		++probes;
		return answer;
	};
	scanFolders({sf}, cache, probe);
	CHECK(probes == 1 && cache.size() == 0);
	answer = 90 * SEC;
	const LibraryIndex idx = scanFolders({sf}, cache, probe);
	CHECK(probes == 2 && cache.size() == 1 && idx.files[0].durationMs == 90 * SEC);
	scanFolders({sf}, cache, probe);
	CHECK(probes == 2); // a good measurement is cached
}

static void testMissingFolder()
{
	QTemporaryDir tmp;
	Sync::SharedFolder here;
	here.path = tmp.path();
	Sync::SharedFolder away;
	away.path = tmp.path() + "/not-mounted-yet";
	CHECK(!Sync::anyFolderMissing({}));
	CHECK(!Sync::anyFolderMissing({here}));
	CHECK(Sync::anyFolderMissing({here, away}));
	QDir().mkpath(away.path);
	CHECK(!Sync::anyFolderMissing({here, away}));
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	testIds();
	testPaths();
	testLibrary();
	testWire();
	testMerge();
	testOutbox();
	testRejected();
	testPaging();
	testResolve();
	testSettings();
	testStopAndPrune();
	testReviewFixes();
	testMissingFolder();
	std::printf("OK sync %d passed, %d failed\n", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
