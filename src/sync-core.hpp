#pragma once
// The pure part of the media library and the two way schedule sync (docs/PLAYOUT-API.md, "Phase 2 additions"):
// shared folders, file ids, the library scan and payload, the wire form of an item, the merge rules (latest change
// wins per programme, ties keep the server copy), the list of local changes still to send, and the saved sync state.
// Qt Core only, no OBS and no network, so the unit tests run it directly.
#include "publish-core.hpp"
#include "rundown.hpp"

#include <QByteArray>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>

namespace Sync {

constexpr int kMaxLibraryFiles = 20000;  // per request (contract)
constexpr int kPullPage = 5000;          // GET /schedule/changes returns at most this many items per call
constexpr int kPushChunk = 500;          // items plus deletions per POST (the contract allows 5000, a smaller body is gentler)
constexpr qint64 kMaxItemMs = qint64(72) * 3600 * 1000; // the website refuses a longer programme

// A folder the operator chose to share. The id is stable (it is part of every file id there); the label is the
// folder's own name, never its path.
struct SharedFolder {
	QString id;
	QString path;  // local, never sent
	QString label; // sent
};

QString folderLabel(const QString &path);                                // "One Piece" for D:/Anime/One Piece, never a path
QString newFolderId();                                                   // "f" + 12 lowercase hex characters
QString fileId(const QString &folderId, const QString &relativePath);    // sha1 hex of folderId + "/" + relativePath, lowercased
QString normPath(const QString &path);                                   // lower case, forward slashes, no trailing slash: a lookup key
QString relativePath(const QString &folderRoot, const QString &absPath); // forward slashes, "" when absPath is not inside the folder
bool isVideoFile(const QString &name);                                   // mp4 mov mkv ts m4v webm flv avi
bool foldersOverlap(const QString &a, const QString &b);                 // one is the other or lies inside it

struct LibraryFile {
	QString id;
	QString folderId;
	QString relativePath;
	QString name;
	qint64 durationMs = 0;
	qint64 sizeBytes = 0;
	qint64 modifiedMs = 0;
	QString absPath; // local only, never sent
};

struct LibraryIndex {
	QList<SharedFolder> folders;
	QList<LibraryFile> files;
	bool truncated = false; // more than kMaxLibraryFiles were found, the rest are not listed
	bool ready = false;     // a scan has completed (an empty list before that means "not known yet")

	void finish(); // builds the lookups after files are filled in
	const LibraryFile *file(const QString &id) const;
	QString idForPath(const QString &absPath) const; // "" when the file is not in a shared folder
	QString pathForId(const QString &id) const;      // "" when the file is not on this PC
private:
	QHash<QString, int> m_byId;
	QHash<QString, int> m_byPath;
};

// What was measured for a file the last time, so an unchanged file is not opened again (key: path, size, mtime).
class ProbeCache {
public:
	bool lookup(const QString &path, qint64 size, qint64 mtimeMs, qint64 *durationMs) const;
	void store(const QString &path, qint64 size, qint64 mtimeMs, qint64 durationMs);
	int size() const { return int(m_map.size()); }
	QByteArray toJson() const;
	bool fromJson(const QByteArray &data);
	void keepOnly(const QSet<QString> &paths); // drop entries for files that are gone
private:
	struct Entry {
		qint64 size = 0, mtimeMs = 0, durationMs = 0;
	};
	QHash<QString, Entry> m_map;
};

using ProbeFn = std::function<qint64(const QString &absPath)>;
using StopFn = std::function<bool()>;
// Walks every shared folder (recursively, symbolic links not followed), measures new or changed files with `probe`.
// `stopped` is asked between files: when it answers true the walk ends at once and the index comes back NOT ready
// (a part of a list must never be sent, it would mark the rest missing on the website).
LibraryIndex scanFolders(const QList<SharedFolder> &folders, ProbeCache &cache, const ProbeFn &probe, int maxFiles = kMaxLibraryFiles,
			 const StopFn &stopped = {});

// The body of POST /library. No absolute path, no drive letter, no user name: file names and shared-folder-relative paths only.
QJsonObject libraryPayload(const LibraryIndex &idx, const QStringList &scenes, qint64 generatedAtMs);
// Hash of the payload without generatedAt: equal when nothing the website would store has changed.
QString libraryFingerprint(const QJsonObject &payload);

// ---------------------------------------------------------------------------------------------- the schedule

// One programme as the website holds it (a GET /schedule/changes item, or a "current" in a rejection).
struct Remote {
	QString id;
	qint64 startMs = 0, endMs = 0;
	QString title, subtitle;
	bool live = false;
	QString fileId; // "" = none
	qint64 inMs = 0, outMs = 0;
	QString scene; // "" = none
	qint64 updatedAtMs = 0;
	qint64 deletedAtMs = 0; // > 0: a tombstone
	QString origin;
	bool deleted() const { return deletedAtMs > 0; }
	qint64 time() const { return deleted() ? deletedAtMs : updatedAtMs; }
};
bool parseRemote(const QJsonObject &o, Remote *out);
qint64 parseIso(const QString &s); // -1 when it is not an ISO time

struct Refusal {
	qint64 updatedAtMs = 0; // the edit that was refused: it is not sent again until it changes
	QString reason;
};

// What one destination has been told and has told us, saved per destination. The list of local changes still to send
// is the difference between the Rundown and this, so it survives a restart and an offline spell by construction.
struct SyncState {
	QString cursor;                 // kept from GET only
	qint64 fullPullToMs = 0;        // end of the window of the last full pull (0 = none yet)
	qint64 fullPullAtMs = 0;        // when that was
	QHash<QString, qint64> known;     // item id -> updatedAt the website holds for it
	QHash<QString, qint64> knownGone; // item id -> deletedAt the website holds for it
	QHash<QString, Refusal> refused;

	QByteArray toJson() const;
	bool fromJson(const QByteArray &data);
};

enum class MergeResult { Applied, Deleted, KeptLocal, Unchanged };
struct MergeStats {
	int applied = 0, deleted = 0, keptLocal = 0, unchanged = 0;
	QStringList changedIds; // ids whose rows changed because of the website
	void add(MergeResult r, const QString &id);
};

// The item as the plugin keeps it, from the website's copy. `local` (may be null) keeps a path outside the shared folders.
Item itemFromRemote(const Remote &r, const Item *local, const LibraryIndex &lib, qint64 updatedAtMs);
// The wire form of a local item, or an empty object when it cannot be sent (no length, longer than 72 hours).
QJsonObject wireItem(const Item &it, const LibraryIndex &lib);
// Same programme (everything but the time of the change)?
bool sameProgramme(const QJsonObject &wire, const Remote &r);

// Applies one website item or deletion to the Rundown by latest change; ties keep the website's copy. Updates `st`.
MergeResult mergeRemote(Rundown &rd, SyncState &st, const LibraryIndex &lib, const Remote &r, qint64 nowMs);

struct Pending {
	QList<QJsonObject> items;  // wire items, sorted by start
	QList<qint64> itemStamps;  // updatedAt of each, to record when the website applied it
	QList<QJsonObject> deletions; // { id, deletedAt }
	int skipped = 0;           // items that cannot be sent (no length, too long)
	int count() const { return int(items.size() + deletions.size()); }
};
// Local changes the website has not got: items starting at or after windowFromMs (or earlier, when the website holds
// the programme: an edit that moved it into the past must still reach it) whose updatedAt is not the one the website
// holds, and deletions whose time is not the one it holds. Refused edits are left out until they change.
Pending pendingChanges(const Rundown &rd, const SyncState &st, const LibraryIndex &lib, qint64 windowFromMs);

struct PushChunk {
	QByteArray body;
	QStringList itemIds;
	QList<qint64> itemStamps;
	QStringList deletionIds;
	QList<qint64> deletionStamps;
};
QList<PushChunk> pushChunks(const Pending &p, qint64 generatedAtMs, int chunkSize = kPushChunk);
// A chunk the website refused as a whole, cut in two (items and deletions keep their order, generatedAt is kept), so a
// single bad change is found in about 2 x log2(n) requests instead of one request per change. A chunk of one comes
// back unchanged.
QList<PushChunk> splitChunk(const PushChunk &chunk);

// After a COMPLETE full pull of [fromMs, toMs): a programme the website held (st.known) that starts in the window here,
// is unchanged here since, and was not in the pull, was moved out of the window by the website (a move out of the
// window is not reported for it). It is forgotten here without a tombstone and comes back with its new time when the
// window reaches it. Returns the ids forgotten.
QStringList reconcileFullPull(Rundown &rd, SyncState &st, const QSet<QString> &seenIds, qint64 fromMs, qint64 toMs);

// Reads a POST reply (data of the envelope): ids the website applied are recorded as known, a rejected item adopts the
// website's copy. Returns how many were applied and how many rejected. The cursor in the reply is NOT used.
struct PushOutcome {
	int applied = 0, rejected = 0;
	QStringList adoptedIds;
};
PushOutcome applyPushReply(Rundown &rd, SyncState &st, const LibraryIndex &lib, const PushChunk &chunk, const QJsonObject &data, qint64 nowMs);

// Reads a GET reply (data of the envelope).
struct PullPage {
	bool ok = false;
	QString cursor;
	QList<Remote> items;
};
PullPage parsePull(const QJsonObject &data);
// True when another page must be fetched: a full page came back (then keep calling with the returned cursor).
inline bool morePages(const PullPage &p) { return int(p.items.size()) >= kPullPage && !p.cursor.isEmpty(); }
QString pullPath(const QString &cursor, qint64 fromMs, qint64 toMs); // /api/playout/v1/schedule/changes?since=...&from=...&to=...

// Forgets what is remembered about programmes the PC no longer holds at all (neither an item nor a tombstone, e.g. a
// tombstone past its 30 days): the state file would otherwise grow for ever. Returns how many entries went.
int pruneState(SyncState &st, const Rundown &rd);

// Items whose website file is not found yet, or is found now: set the local path from the library.
// Returns how many items changed.
int resolveFiles(Rundown &rd, const LibraryIndex &lib);
// Shared folders that cannot be seen right now (a drive still mounting at start, a share not connected). While there
// is one, the scan is tried again soon instead of at the next 10 minute round.
bool anyFolderMissing(const QList<SharedFolder> &folders);

// Scopes in a whoami reply, e.g. "schedule, now-airing, library, sync"; empty when the reply names none.
QStringList scopesOf(const QJsonObject &whoamiData);

} // namespace Sync
