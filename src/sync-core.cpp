#include "sync-core.hpp"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QJsonDocument>
#include <QUrl>
#include <QUuid>
#include <algorithm>

namespace Sync {

// ---------------------------------------------------------------------------------------------- paths and ids

QString folderLabel(const QString &path)
{
	const QString clean = QDir::cleanPath(path);
	QString name = QFileInfo(clean).fileName();
	if (name.isEmpty() && clean.size() >= 2 && clean[1] == ':')
		name = QString("Drive ") + clean[0].toUpper(); // a drive root has no name of its own, and "D:" would look like a path
	// A Windows profile folder (C:/Users/<name>) is named after the person: never send that name.
	const QString parent = QFileInfo(QFileInfo(clean).absolutePath()).fileName();
	const QString me = qEnvironmentVariable("USERNAME");
	if (parent.compare("Users", Qt::CaseInsensitive) == 0 || (!me.isEmpty() && name.compare(me, Qt::CaseInsensitive) == 0))
		return QString("Shared folder");
	name.remove('/').remove('\\').remove(QChar(0));
	name = name.trimmed();
	return name.isEmpty() ? QString("Shared folder") : name.left(200);
}

QString newFolderId()
{
	return "f" + QUuid::createUuid().toString(QUuid::WithoutBraces).remove('-').left(12);
}

QString fileId(const QString &folderId, const QString &relativePath)
{
	const QByteArray s = (folderId + "/" + relativePath).toLower().toUtf8();
	return QString::fromLatin1(QCryptographicHash::hash(s, QCryptographicHash::Sha1).toHex());
}

QString normPath(const QString &path)
{
	return QDir::cleanPath(path).toLower();
}

QString relativePath(const QString &folderRoot, const QString &absPath)
{
	QString r = QDir::cleanPath(folderRoot);
	const QString a = QDir::cleanPath(absPath);
	if (!r.endsWith('/'))
		r += '/';
	if (a.size() <= r.size() || a.left(r.size()).compare(r, Qt::CaseInsensitive) != 0)
		return QString();
	const QString rest = a.mid(r.size());
	if (rest.startsWith('/') || rest.split('/').contains(".."))
		return QString();
	return rest;
}

bool isVideoFile(const QString &name)
{
	static const QStringList ext = {"mp4", "mov", "mkv", "ts", "m4v", "webm", "flv", "avi"};
	const int dot = name.lastIndexOf('.');
	return dot > 0 && ext.contains(name.mid(dot + 1).toLower());
}

bool foldersOverlap(const QString &a, const QString &b)
{
	QString x = normPath(a), y = normPath(b);
	if (!x.endsWith('/'))
		x += '/';
	if (!y.endsWith('/'))
		y += '/';
	return x.startsWith(y) || y.startsWith(x);
}

// ---------------------------------------------------------------------------------------------- the library

void LibraryIndex::finish()
{
	m_byId.clear();
	m_byPath.clear();
	for (int i = 0; i < files.size(); ++i) {
		m_byId.insert(files[i].id, i);
		if (!files[i].absPath.isEmpty())
			m_byPath.insert(normPath(files[i].absPath), i);
	}
}

const LibraryFile *LibraryIndex::file(const QString &id) const
{
	const auto it = m_byId.constFind(id);
	return it == m_byId.constEnd() ? nullptr : &files[it.value()];
}

QString LibraryIndex::idForPath(const QString &absPath) const
{
	if (absPath.isEmpty())
		return QString();
	const auto it = m_byPath.constFind(normPath(absPath));
	return it == m_byPath.constEnd() ? QString() : files[it.value()].id;
}

QString LibraryIndex::pathForId(const QString &id) const
{
	const LibraryFile *f = file(id);
	return f ? f->absPath : QString();
}

bool ProbeCache::lookup(const QString &path, qint64 size, qint64 mtimeMs, qint64 *durationMs) const
{
	const auto it = m_map.constFind(normPath(path));
	if (it == m_map.constEnd() || it->size != size || it->mtimeMs != mtimeMs)
		return false;
	*durationMs = it->durationMs;
	return true;
}

void ProbeCache::store(const QString &path, qint64 size, qint64 mtimeMs, qint64 durationMs)
{
	m_map.insert(normPath(path), Entry{size, mtimeMs, durationMs});
}

void ProbeCache::keepOnly(const QSet<QString> &paths)
{
	for (auto it = m_map.begin(); it != m_map.end();) {
		if (paths.contains(it.key()))
			++it;
		else
			it = m_map.erase(it);
	}
}

QByteArray ProbeCache::toJson() const
{
	QJsonObject files;
	for (auto it = m_map.constBegin(); it != m_map.constEnd(); ++it)
		files[it.key()] = QJsonArray{double(it->size), double(it->mtimeMs), double(it->durationMs)};
	QJsonObject root;
	root["version"] = 1;
	root["files"] = files;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool ProbeCache::fromJson(const QByteArray &data)
{
	const QJsonDocument doc = QJsonDocument::fromJson(data);
	if (!doc.isObject())
		return false;
	m_map.clear();
	const QJsonObject files = doc.object()["files"].toObject();
	for (auto it = files.constBegin(); it != files.constEnd(); ++it) {
		const QJsonArray a = it.value().toArray();
		if (a.size() == 3)
			m_map.insert(it.key(), Entry{qint64(a[0].toDouble()), qint64(a[1].toDouble()), qint64(a[2].toDouble())});
	}
	return true;
}

LibraryIndex scanFolders(const QList<SharedFolder> &folders, ProbeCache &cache, const ProbeFn &probe, int maxFiles, const StopFn &stopped)
{
	LibraryIndex idx;
	const auto halt = [&stopped]() { return stopped && stopped(); };
	idx.folders = folders;
	struct Cand {
		int folder;
		QString rel;
		QString abs;
		qint64 size, mtime;
	};
	QList<Cand> cands;
	for (int fi = 0; fi < folders.size(); ++fi) {
		const QString root = QDir::cleanPath(QDir(folders[fi].path).absolutePath());
		if (!QDir(root).exists())
			continue;
		QDirIterator it(root, QDir::Files | QDir::NoSymLinks | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
		while (it.hasNext()) {
			if (halt())
				return LibraryIndex{}; // not ready: nothing of a part list is used
			const QString p = it.next();
			const QFileInfo info = it.fileInfo();
			if (!isVideoFile(info.fileName()) || info.fileName().size() > 300)
				continue;
			const QString rel = relativePath(root, p);
			if (rel.isEmpty() || rel.size() > 1000)
				continue;
			cands.append({fi, rel, QDir::cleanPath(p), info.size(), info.lastModified().toMSecsSinceEpoch()});
		}
	}
	std::sort(cands.begin(), cands.end(), [](const Cand &a, const Cand &b) {
		if (a.folder != b.folder)
			return a.folder < b.folder;
		return a.rel.toLower() < b.rel.toLower();
	});
	if (int(cands.size()) > maxFiles) {
		cands.resize(maxFiles);
		idx.truncated = true;
	}
	QSet<QString> seen;
	for (const Cand &c : cands) {
		LibraryFile f;
		f.folderId = folders[c.folder].id;
		f.relativePath = c.rel;
		f.id = fileId(f.folderId, c.rel);
		if (seen.contains(f.id))
			continue;
		seen.insert(f.id);
		f.name = QFileInfo(c.rel).fileName();
		f.sizeBytes = c.size;
		f.modifiedMs = c.mtime;
		f.absPath = c.abs;
		qint64 dur = 0;
		if (halt())
			return LibraryIndex{};
		if (!cache.lookup(c.abs, c.size, c.mtime, &dur)) {
			dur = probe ? probe(c.abs) : 0;
			if (dur > 0)
				cache.store(c.abs, c.size, c.mtime, dur); // a failed measurement (0) is tried again on the next scan
		}
		f.durationMs = std::max<qint64>(0, dur);
		idx.files.append(f);
	}
	QSet<QString> keep;
	for (const LibraryFile &f : idx.files)
		keep.insert(normPath(f.absPath));
	cache.keepOnly(keep);
	idx.finish();
	idx.ready = true;
	return idx;
}

QJsonObject libraryPayload(const LibraryIndex &idx, const QStringList &scenes, qint64 generatedAtMs)
{
	QJsonArray folders;
	for (const SharedFolder &f : idx.folders) {
		QJsonObject o;
		o["id"] = f.id;
		o["label"] = f.label.isEmpty() ? folderLabel(f.path) : f.label;
		folders.append(o);
	}
	QStringList sc;
	for (const QString &s : scenes)
		if (!s.isEmpty() && s.size() <= 200 && !sc.contains(s))
			sc << s;
	std::sort(sc.begin(), sc.end());
	QJsonArray files;
	constexpr qint64 kMaxDur = qint64(7) * 24 * 3600 * 1000;
	for (const LibraryFile &f : idx.files) {
		QJsonObject o;
		o["id"] = f.id;
		o["folderId"] = f.folderId;
		o["relativePath"] = f.relativePath;
		o["name"] = f.name;
		o["durationMs"] = double(std::clamp<qint64>(f.durationMs, 0, kMaxDur));
		o["sizeBytes"] = double(std::max<qint64>(0, f.sizeBytes));
		o["modifiedAt"] = Publish::isoUtc(f.modifiedMs);
		files.append(o);
	}
	QJsonObject root;
	root["format"] = "evotv-playout-library";
	root["version"] = 1;
	root["generatedAt"] = Publish::isoUtc(generatedAtMs);
	root["folders"] = folders;
	root["scenes"] = QJsonArray::fromStringList(sc);
	root["files"] = files;
	return root;
}

QString libraryFingerprint(const QJsonObject &payload)
{
	QJsonObject o = payload;
	o.remove("generatedAt");
	return QString::fromLatin1(QCryptographicHash::hash(QJsonDocument(o).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1).toHex());
}

// ---------------------------------------------------------------------------------------------- the schedule

qint64 parseIso(const QString &s)
{
	QDateTime dt = QDateTime::fromString(s, Qt::ISODateWithMs);
	if (!dt.isValid())
		dt = QDateTime::fromString(s, Qt::ISODate);
	return dt.isValid() ? dt.toMSecsSinceEpoch() : -1;
}

bool parseRemote(const QJsonObject &o, Remote *out)
{
	Remote r;
	r.id = o["id"].toString();
	r.startMs = parseIso(o["start"].toString());
	r.endMs = parseIso(o["end"].toString());
	r.title = o["title"].toString();
	r.subtitle = o["subtitle"].toString();
	r.live = o["kind"].toString() == "live";
	r.fileId = o["fileId"].toString();
	r.inMs = qint64(o["inPointMs"].toDouble());
	r.outMs = qint64(o["outPointMs"].toDouble());
	r.scene = o["scene"].toString();
	r.updatedAtMs = parseIso(o["updatedAt"].toString());
	const QString del = o["deletedAt"].toString();
	if (!del.isEmpty()) {
		r.deletedAtMs = parseIso(del);
		if (r.deletedAtMs <= 0)
			return false;
	}
	r.origin = o["origin"].toString();
	if (r.id.isEmpty() || r.startMs < 0 || r.endMs < 0)
		return false;
	if (r.updatedAtMs < 0) {
		if (!r.deleted())
			return false;
		r.updatedAtMs = r.deletedAtMs;
	}
	*out = r;
	return true;
}

QByteArray SyncState::toJson() const
{
	QJsonObject k, g, rf;
	for (auto it = known.constBegin(); it != known.constEnd(); ++it)
		k[it.key()] = double(it.value());
	for (auto it = knownGone.constBegin(); it != knownGone.constEnd(); ++it)
		g[it.key()] = double(it.value());
	for (auto it = refused.constBegin(); it != refused.constEnd(); ++it)
		rf[it.key()] = QJsonObject{{"at", double(it->updatedAtMs)}, {"reason", it->reason}};
	QJsonObject root;
	root["version"] = 1;
	root["cursor"] = cursor;
	root["fullPullTo"] = double(fullPullToMs);
	root["fullPullAt"] = double(fullPullAtMs);
	root["known"] = k;
	root["knownGone"] = g;
	root["refused"] = rf;
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool SyncState::fromJson(const QByteArray &data)
{
	const QJsonDocument doc = QJsonDocument::fromJson(data);
	if (!doc.isObject())
		return false;
	const QJsonObject o = doc.object();
	cursor = o["cursor"].toString();
	fullPullToMs = qint64(o["fullPullTo"].toDouble());
	fullPullAtMs = qint64(o["fullPullAt"].toDouble());
	known.clear();
	knownGone.clear();
	refused.clear();
	const QJsonObject k = o["known"].toObject(), g = o["knownGone"].toObject(), rf = o["refused"].toObject();
	for (auto it = k.constBegin(); it != k.constEnd(); ++it)
		known.insert(it.key(), qint64(it.value().toDouble()));
	for (auto it = g.constBegin(); it != g.constEnd(); ++it)
		knownGone.insert(it.key(), qint64(it.value().toDouble()));
	for (auto it = rf.constBegin(); it != rf.constEnd(); ++it)
		refused.insert(it.key(), Refusal{qint64(it.value().toObject()["at"].toDouble()), it.value().toObject()["reason"].toString()});
	return true;
}

void MergeStats::add(MergeResult r, const QString &id)
{
	switch (r) {
	case MergeResult::Applied:
		++applied;
		changedIds << id;
		break;
	case MergeResult::Deleted:
		++deleted;
		break;
	case MergeResult::KeptLocal:
		++keptLocal;
		break;
	case MergeResult::Unchanged:
		++unchanged;
		break;
	}
}

Item itemFromRemote(const Remote &r, const Item *local, const LibraryIndex &lib, qint64 updatedAtMs)
{
	Item it;
	it.id = r.id;
	it.startMs = r.startMs;
	it.durationMs = std::max<qint64>(0, r.endMs - r.startMs);
	it.kind = r.live ? Item::Live : Item::File;
	it.title = r.title;
	it.subtitle = r.subtitle;
	it.updatedAtMs = updatedAtMs;
	if (r.live) {
		it.scene = r.scene;
		return it;
	}
	it.inPointMs = r.inMs;
	it.outPointMs = r.outMs;
	it.fileId = r.fileId;
	if (!r.fileId.isEmpty()) {
		it.path = lib.pathForId(r.fileId);
		if (const LibraryFile *f = lib.file(r.fileId)) {
			it.fileLengthMs = f->durationMs;
		} else if (local && local->fileId == r.fileId && !local->path.isEmpty()) {
			// The library does not list it right now (not scanned yet, or a drive is away): keep what was resolved.
			it.path = local->path;
			it.fileLengthMs = local->fileLengthMs;
		}
	} else if (local && !local->path.isEmpty() && lib.idForPath(local->path).isEmpty()) {
		// A file outside the shared folders has no id on the website: keep the PC's own path for it.
		it.path = local->path;
		it.fileLengthMs = local->fileLengthMs;
	}
	return it;
}

QJsonObject wireItem(const Item &it, const LibraryIndex &lib)
{
	if (it.id.isEmpty() || it.durationMs <= 0 || it.durationMs > kMaxItemMs)
		return {};
	constexpr qint64 kMaxPoint = qint64(7) * 24 * 3600 * 1000;
	QString title = it.title.trimmed();
	if (title.isEmpty())
		title = it.kind == Item::File && !it.path.isEmpty() ? QFileInfo(it.path).completeBaseName() : QString();
	if (title.isEmpty())
		title = "Untitled";
	QJsonObject o;
	o["id"] = it.id;
	o["start"] = Publish::isoUtc(it.startMs);
	o["end"] = Publish::isoUtc(it.endMs());
	o["title"] = title.left(200);
	o["subtitle"] = it.subtitle.left(300);
	o["kind"] = it.kind == Item::File ? "file" : "live";
	if (it.kind == Item::File) {
		QString fid = lib.idForPath(it.path);
		if (fid.isEmpty())
			fid = it.fileId; // a website item still waiting for its file, or a file the library cannot see right now
		o["fileId"] = fid.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(fid);
		const qint64 in = std::clamp<qint64>(it.inPointMs, 0, kMaxPoint);
		qint64 out = std::clamp<qint64>(it.outPointMs, 0, kMaxPoint);
		if (out != 0 && out <= in)
			out = 0;
		o["inPointMs"] = double(in);
		o["outPointMs"] = double(out);
		o["scene"] = QJsonValue(QJsonValue::Null);
	} else {
		o["fileId"] = QJsonValue(QJsonValue::Null);
		o["inPointMs"] = 0;
		o["outPointMs"] = 0;
		o["scene"] = it.scene.isEmpty() ? QJsonValue(QJsonValue::Null) : QJsonValue(it.scene.left(200));
	}
	o["updatedAt"] = Publish::isoUtc(it.updatedAtMs);
	return o;
}

bool sameProgramme(const QJsonObject &w, const Remote &r)
{
	if (w.isEmpty())
		return false;
	return parseIso(w["start"].toString()) == r.startMs && parseIso(w["end"].toString()) == r.endMs && w["title"].toString() == r.title &&
	       w["subtitle"].toString() == r.subtitle && (w["kind"].toString() == "live") == r.live && w["fileId"].toString() == r.fileId &&
	       qint64(w["inPointMs"].toDouble()) == r.inMs && qint64(w["outPointMs"].toDouble()) == r.outMs && w["scene"].toString() == r.scene;
}

MergeResult mergeRemote(Rundown &rd, SyncState &st, const LibraryIndex &lib, const Remote &r, qint64 nowMs)
{
	const qint64 rt = std::min(r.time(), nowMs); // a time in the future is clamped to now, as the website does
	const std::optional<Item> local = rd.find(r.id);
	const std::optional<Tombstone> tomb = rd.tombstoneOf(r.id);
	if (r.deleted()) {
		st.known.remove(r.id);
		st.knownGone.insert(r.id, rt);
		if (local && std::min(local->updatedAtMs, nowMs) > rt)
			return MergeResult::KeptLocal; // our later edit beats their delete: it stays dirty and is sent
		if (local) {
			rd.removeSynced(r.id, rt);
			return MergeResult::Deleted;
		}
		return MergeResult::Unchanged;
	}
	bool apply = false;
	if (local) {
		// Our own time is clamped to now the same way the website clamps it, so a PC clock a few seconds ahead settles
		// instead of sending the same edit again and again.
		const qint64 lt = std::min(local->updatedAtMs, nowMs);
		if (sameProgramme(wireItem(*local, lib), r)) {
			st.known.insert(r.id, local->updatedAtMs); // the same programme, whatever the times: nothing is waiting
			return MergeResult::Unchanged;
		}
		apply = rt >= lt; // the later change wins, an exact tie keeps the website's copy
		if (!apply) {
			st.known.insert(r.id, rt);
			return MergeResult::KeptLocal;
		}
	} else if (tomb && std::min(tomb->deletedAtMs, nowMs) > rt) {
		st.known.insert(r.id, rt); // our later delete beats their edit: it stays dirty and is sent
		st.knownGone.remove(r.id);
		return MergeResult::KeptLocal;
	}
	const Item it = itemFromRemote(r, local ? &*local : nullptr, lib, rt);
	rd.upsertSynced(it);
	st.known.insert(r.id, rt);
	st.knownGone.remove(r.id);
	return MergeResult::Applied;
}

Pending pendingChanges(const Rundown &rd, const SyncState &st, const LibraryIndex &lib, qint64 windowFromMs)
{
	Pending p;
	for (const Item &it : rd.all()) {
		if (it.startMs < windowFromMs && !st.known.contains(it.id))
			continue; // the past is not offered, unless the website holds this programme (it was moved into the past)
		if (st.known.value(it.id, -1) == it.updatedAtMs)
			continue;
		const auto ref = st.refused.constFind(it.id);
		if (ref != st.refused.constEnd() && ref->updatedAtMs == it.updatedAtMs)
			continue;
		const QJsonObject w = wireItem(it, lib);
		if (w.isEmpty()) {
			++p.skipped;
			continue;
		}
		p.items.append(w);
		p.itemStamps.append(it.updatedAtMs);
	}
	for (const Tombstone &t : rd.tombstones()) {
		if (rd.find(t.id))
			continue;
		if (st.knownGone.value(t.id, -1) == t.deletedAtMs)
			continue;
		const auto ref = st.refused.constFind(t.id);
		if (ref != st.refused.constEnd() && ref->updatedAtMs == t.deletedAtMs)
			continue;
		p.deletions.append(QJsonObject{{"id", t.id}, {"deletedAt", Publish::isoUtc(t.deletedAtMs)}});
	}
	return p;
}

QList<PushChunk> pushChunks(const Pending &p, qint64 generatedAtMs, int chunkSize)
{
	QList<PushChunk> out;
	chunkSize = std::max(1, chunkSize);
	int i = 0, d = 0;
	while (i < p.items.size() || d < p.deletions.size()) {
		PushChunk c;
		QJsonArray items, dels;
		int n = 0;
		while (i < p.items.size() && n < chunkSize) {
			items.append(p.items[i]);
			c.itemIds << p.items[i]["id"].toString();
			c.itemStamps << p.itemStamps[i];
			++i;
			++n;
		}
		while (d < p.deletions.size() && n < chunkSize) {
			dels.append(p.deletions[d]);
			c.deletionIds << p.deletions[d]["id"].toString();
			c.deletionStamps << parseIso(p.deletions[d]["deletedAt"].toString());
			++d;
			++n;
		}
		QJsonObject body;
		body["generatedAt"] = Publish::isoUtc(generatedAtMs);
		body["items"] = items;
		body["deletions"] = dels;
		c.body = QJsonDocument(body).toJson(QJsonDocument::Compact);
		out.append(c);
	}
	return out;
}

QList<PushChunk> splitChunk(const PushChunk &chunk)
{
	const QJsonObject body = QJsonDocument::fromJson(chunk.body).object();
	const QJsonArray items = body["items"].toArray(), dels = body["deletions"].toArray();
	const int n = int(items.size() + dels.size());
	if (n <= 1)
		return {chunk};
	const int half = n / 2;
	QList<PushChunk> out;
	for (int part = 0; part < 2; ++part) {
		const int from = part == 0 ? 0 : half, to = part == 0 ? half : n;
		PushChunk c;
		QJsonArray pi, pd;
		for (int k = from; k < to; ++k) {
			if (k < items.size()) {
				pi.append(items[k]);
				c.itemIds << chunk.itemIds[k];
				c.itemStamps << chunk.itemStamps[k];
			} else {
				const int d = k - int(items.size());
				pd.append(dels[d]);
				c.deletionIds << chunk.deletionIds[d];
				c.deletionStamps << chunk.deletionStamps[d];
			}
		}
		QJsonObject b;
		b["generatedAt"] = body["generatedAt"];
		b["items"] = pi;
		b["deletions"] = pd;
		c.body = QJsonDocument(b).toJson(QJsonDocument::Compact);
		out << c;
	}
	return out;
}

QStringList reconcileFullPull(Rundown &rd, SyncState &st, const QSet<QString> &seenIds, qint64 fromMs, qint64 toMs)
{
	QStringList gone;
	for (const Item &it : rd.all()) {
		if (it.startMs < fromMs || it.startMs >= toMs || seenIds.contains(it.id))
			continue;
		const auto k = st.known.constFind(it.id);
		if (k == st.known.constEnd() || k.value() != it.updatedAtMs)
			continue; // the website never held it, or it changed here since: it is sent, not forgotten
		gone << it.id;
	}
	for (const QString &id : gone) {
		rd.forgetSynced(id);
		st.known.remove(id);
		st.refused.remove(id);
	}
	return gone;
}

PushOutcome applyPushReply(Rundown &rd, SyncState &st, const LibraryIndex &lib, const PushChunk &chunk, const QJsonObject &data, qint64 nowMs)
{
	PushOutcome out;
	QSet<QString> applied;
	for (const QJsonValue &v : data["applied"].toArray())
		applied.insert(v.toString());
	for (int i = 0; i < chunk.itemIds.size(); ++i)
		if (applied.contains(chunk.itemIds[i])) {
			st.known.insert(chunk.itemIds[i], chunk.itemStamps[i]);
			st.knownGone.remove(chunk.itemIds[i]);
			st.refused.remove(chunk.itemIds[i]);
			++out.applied;
		}
	for (int i = 0; i < chunk.deletionIds.size(); ++i)
		if (applied.contains(chunk.deletionIds[i])) {
			st.knownGone.insert(chunk.deletionIds[i], chunk.deletionStamps[i]);
			st.known.remove(chunk.deletionIds[i]);
			st.refused.remove(chunk.deletionIds[i]);
			++out.applied;
		}
	for (const QJsonValue &v : data["rejected"].toArray()) {
		const QJsonObject o = v.toObject();
		Remote cur;
		if (!parseRemote(o["current"].toObject(), &cur))
			continue;
		++out.rejected;
		// The website holds a later change (or the same time with other content): the website's copy stays and is adopted.
		if (mergeRemote(rd, st, lib, cur, nowMs) == MergeResult::Applied)
			out.adoptedIds << cur.id;
	}
	return out;
}

PullPage parsePull(const QJsonObject &data)
{
	PullPage p;
	if (!data.contains("items") || !data["items"].isArray())
		return p;
	p.cursor = data["cursor"].toString();
	for (const QJsonValue &v : data["items"].toArray()) {
		Remote r;
		if (parseRemote(v.toObject(), &r))
			p.items.append(r);
	}
	p.ok = true;
	return p;
}

QString pullPath(const QString &cursor, qint64 fromMs, qint64 toMs)
{
	QString q;
	if (!cursor.isEmpty())
		q += "since=" + QString::fromLatin1(QUrl::toPercentEncoding(cursor)) + "&";
	q += "from=" + QString::fromLatin1(QUrl::toPercentEncoding(Publish::isoUtc(fromMs))) + "&to=" +
	     QString::fromLatin1(QUrl::toPercentEncoding(Publish::isoUtc(toMs)));
	return "/api/playout/v1/schedule/changes?" + q;
}

int pruneState(SyncState &st, const Rundown &rd)
{
	QSet<QString> held;
	for (const Item &it : rd.all())
		held.insert(it.id);
	for (const Tombstone &t : rd.tombstones())
		held.insert(t.id);
	int n = 0;
	const auto prune = [&](auto &map) {
		for (auto it = map.begin(); it != map.end();) {
			if (held.contains(it.key())) {
				++it;
			} else {
				it = map.erase(it);
				++n;
			}
		}
	};
	prune(st.known);
	prune(st.knownGone);
	prune(st.refused);
	return n;
}

bool anyFolderMissing(const QList<SharedFolder> &folders)
{
	for (const SharedFolder &f : folders)
		if (!QDir(f.path).exists())
			return true;
	return false;
}

int resolveFiles(Rundown &rd, const LibraryIndex &lib)
{
	if (!lib.ready)
		return 0;
	int n = 0;
	for (const Item &it : rd.all()) {
		if (it.kind != Item::File || it.fileId.isEmpty())
			continue;
		const LibraryFile *f = lib.file(it.fileId);
		if (!f)
			continue;
		if (!it.path.isEmpty() && QFileInfo::exists(it.path))
			continue; // the PC already has a working path for it
		if (rd.resolveFile(it.id, f->absPath, f->durationMs))
			++n;
	}
	return n;
}

QStringList scopesOf(const QJsonObject &whoamiData)
{
	QStringList out;
	for (const QJsonValue &v : whoamiData["scopes"].toArray())
		out << v.toString();
	return out;
}

} // namespace Sync
