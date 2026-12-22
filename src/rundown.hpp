#pragma once
// The Rundown owns the dated schedule. Only it writes items. Pure Qt Core, no OBS includes.

#include <QDate>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTime>
#include <QTimeZone>
#include <algorithm>
#include <optional>

struct Item {
	enum Kind { File = 0, Live = 1 };

	QString id;
	qint64 startMs = 0;    // UTC epoch ms, fixed, set by hand
	qint64 durationMs = 0; // 0 means "length not known yet"
	Kind kind = File;
	QString path;  // File: absolute local path
	QString scene; // Live: OBS scene name
	QString title;
	QString subtitle;
	// When this item was created or last edited (UTC epoch ms), by the Rundown only. For a later two way sync:
	// per programme the latest change wins. 0 only before the Rundown has seen the item.
	qint64 updatedAtMs = 0;
	// Two way sync: the website's media library id this file came from (or was matched to). Kept so a website item
	// whose file is not on this PC yet still knows what it is waiting for. Empty for a file outside the shared folders.
	QString fileId;

	// File items: play from inPointMs to outPointMs (0 = to the end of the file). fileLengthMs is the
	// full length of the file as probed (0 = unknown). durationMs is the slot and defaults to the
	// part between in and out; the operator may make it shorter.
	qint64 inPointMs = 0;
	qint64 outPointMs = 0;
	qint64 fileLengthMs = 0;

	qint64 endMs() const { return startMs + durationMs; } // end of the slot
	// Length of the part of the file that plays (out minus in), 0 when not known.
	qint64 playLenMs() const
	{
		if (kind != File)
			return 0;
		const qint64 out = outPointMs > 0 ? outPointMs : fileLengthMs;
		return out > inPointMs ? out - inPointMs : 0;
	}
	// When the item stops airing: the slot end or the out point, whichever comes first.
	qint64 airEndMs() const
	{
		const qint64 p = playLenMs();
		return startMs + ((p > 0 && p < durationMs) ? p : durationMs);
	}
	// Where in the file the picture should be at wall clock time ms (in point plus time into the slot).
	qint64 filePositionAt(qint64 ms) const { return inPointMs + std::max<qint64>(0, ms - startMs); }
	// Identity of "what is on air": changes when the operator edits the item.
	QString key() const
	{
		return id + "|" + QString::number(startMs) + "|" + (kind == File ? path + "|" + QString::number(inPointMs) : scene);
	}
};

// What a calendar cell shows for one day (items that START on the day).
struct DaySummary {
	int count = 0;
	qint64 firstStartMs = 0; // valid when count > 0
	qint64 lastEndMs = 0;    // latest air end of the day's items
	int gapCount = 0;        // gaps of at least the threshold between one item ending and the next starting
	qint64 longestGapMs = 0;
	bool overlaps = false;
	int unsetLength = 0;     // items with no length yet
};

// One day of a source month and the day it lands on in a target month.
struct DayMap {
	QDate from;
	QDate to; // invalid when the target month has no such day
};

enum class MonthAlign {
	SameDates,    // the 5th lands on the 5th; a 31st has no place in a 30 day month
	SameWeekdays, // the 2nd Tuesday lands on the 2nd Tuesday; a 5th Monday may have no place
};

struct MonthMapping {
	QList<DayMap> maps;    // days that land somewhere
	QList<DayMap> skipped; // days with no place (to is invalid)
};

struct CopyReport {
	int copied = 0;           // items written
	QList<DayMap> skipped;    // source days that had items but no place in a target month (to = target month's first day)
};

// What a copy would do, counted without changing anything (pass a CopyPreview to a copy function).
struct CopyPreview {
	int writeItems = 0;  // items that would be written
	int writeDays = 0;   // distinct days they land on
	int removeItems = 0; // items Replace would remove first
};

// A deletion kept for 30 days, so a later sync can tell "deleted here" from "never seen".
struct Tombstone {
	QString id;
	qint64 deletedAtMs = 0;
};

class Rundown : public QObject {
	Q_OBJECT
public:
	enum class CopyMode { Replace, Add };

	explicit Rundown(const QTimeZone &zone = QTimeZone::systemTimeZone(), QObject *parent = nullptr);

	QTimeZone zone() const { return m_zone; }
	void setZone(const QTimeZone &zone) { m_zone = zone; }

	// Local date + time to UTC ms (DST safe), and back.
	qint64 toMs(const QDate &date, const QTime &time) const;
	QDate dayOf(qint64 ms) const;
	QTime timeOf(qint64 ms) const;
	qint64 dayStartMs(const QDate &date) const;

	// Queries
	QList<Item> all() const { return m_items; }
	QList<Tombstone> tombstones() const { return m_tombstones; }
	static constexpr qint64 kTombstoneKeepMs = qint64(30) * 24 * 3600 * 1000;
	// Tests only: make "now" for timestamps a fixed value (0 = the real clock).
	void setNowForTests(qint64 ms) { m_testNow = ms; }
	QList<Item> itemsOnDay(const QDate &day) const;
	QList<Item> itemsInRange(qint64 fromMs, qint64 toMs) const; // items STARTING in [fromMs, toMs)
	DaySummary summarize(const QDate &day, qint64 gapThresholdMs) const;
	std::optional<Item> onAirAt(qint64 ms) const;
	std::optional<Item> nextAfter(qint64 ms) const;
	std::optional<Item> find(const QString &id) const;
	QSet<QString> overlappingIds() const; // ids of every item that overlaps another
	// Most recent boundary (an item start or end) at or before ms, or -1.
	qint64 lastBoundaryAtOrBefore(qint64 ms) const;
	// Next boundary (an item start or end) strictly after ms, or -1.
	qint64 nextBoundaryAfter(qint64 ms) const;

	// Edits (each emits changed with the days touched)
	QString add(Item item); // assigns an id when empty, returns the id
	bool update(const Item &item);
	// The measured length of a file, learned on air. A measurement, not an edit: updatedAt stays as it was, so it
	// can never win a later two way sync against what a person changed.
	bool learnFileLength(const QString &id, qint64 lengthMs);
	// A length that could not be read when the file was added (still being copied, a drive not ready, OK pressed
	// while it was still being read), read now. A file item with no slot length gets the part between in and out as
	// its slot, so it can air; that changes the programme, so it is stamped.
	bool fillLength(const QString &id, qint64 lengthMs);
	// File items that still have no length: the ones to read again.
	QList<Item> lengthsToRead() const;
	// What the day list shows: the day's items, and on today also the item that started before midnight and is
	// still on air, so what is playing is always in the list.
	QList<Item> dayView(const QDate &day, qint64 now) const;
	// A day list showing today follows the date over midnight; one the operator moved to another day stays there.
	static QDate followDay(const QDate &shown, const QDate &oldToday, const QDate &newToday);
	// What the engine is doing with one row of the day list.
	enum class RowAir {
		No,      // not the item the engine is on
		Playing, // it is on air
		Opening, // it is on the player, which has not opened the file yet
		Filler   // it is due, it could not play, the filler is on air instead
	};
	struct RowFacts {
		bool ended = false, isNext = false, fromWebsite = false;
		bool fileMissing = false, sceneMissing = false, overlaps = false, noLength = false;
	};
	static RowAir rowAir(bool engineItem, bool fillerOn, bool stalled);
	// The words in the State column. The item that is on air carries no problem word, whatever a file check says
	// at that moment (a USB or network drive can blink while the file is playing).
	static QStringList stateWords(RowAir air, const RowFacts &f);
	// The wait before trying something again after `tries` tries: first, then twice as long each time, up to cap.
	static qint64 retryGapMs(int tries, qint64 first, qint64 cap);
	// A file path worked out from the shared media list (a website item whose file was found, or lost). Like a
	// measured length it is not an edit: updatedAt stays as it was.
	bool resolveFile(const QString &id, const QString &path, qint64 fileLengthMs);
	// Two way sync: take an item or a deletion from the website exactly as it is (the website's time, not now), so
	// it is never sent straight back. The id lives again if it had a tombstone.
	void upsertSynced(const Item &item);
	bool removeSynced(const QString &id, qint64 deletedAtMs);
	// Two way sync: the website moved this programme out of the compared window, so its new time is not known here.
	// Gone from the PC WITHOUT a tombstone (a tombstone would be sent as a deletion); it comes back with its new time
	// when the window reaches it.
	bool forgetSynced(const QString &id);
	std::optional<Tombstone> tombstoneOf(const QString &id) const;
	bool remove(const QString &id);
	int clearDay(const QDate &day);
	int chainFrom(const QString &id);
	// Every copy function takes an optional preview: when given, nothing is changed, the preview is filled.
	int copyDay(const QDate &from, const QList<QDate> &targets, CopyMode mode, CopyPreview *preview = nullptr);
	int copyRange(const QDate &fromDay, const QTime &from, const QTime &to, const QList<QDate> &targets,
		      std::optional<QTime> targetStart, CopyMode mode, CopyPreview *preview = nullptr);
	// Copy a 7 day block starting on blockStart onto each block start in targets (the days of a block
	// keep their time of day). Replace empties the target blocks first.
	int copyWeek(const QDate &blockStart, const QList<QDate> &targetBlockStarts, CopyMode mode,
		     CopyPreview *preview = nullptr);
	// Copy a calendar month (sourceMonth = any day of it) onto each target month (any day of it).
	// Replace empties the whole target months first, then the days that have a place are copied.
	CopyReport copyMonth(const QDate &sourceMonth, const QList<QDate> &targetMonths, MonthAlign align,
			     CopyMode mode, CopyPreview *preview = nullptr);
	int prune(qint64 beforeMs);

	// Pure date helpers shared by the dialogs and the tests (no zone, no items).
	// first + every, first + 2*every ... up to and including until (at most max dates).
	static QList<QDate> repeatDates(const QDate &first, int everyDays, const QDate &until, int max = 800);
	// Block starts for "the following N weeks" (weeks > 0) or "every week until a date" (weeks == 0,
	// a block is used when its first day is on or before until).
	static QList<QDate> weekTargets(const QDate &blockStart, int weeks, const QDate &until);
	// The first day of each of the following `count` months.
	static QList<QDate> monthTargets(const QDate &sourceMonth, int count);
	static MonthMapping mapMonth(const QDate &sourceMonth, const QDate &targetMonth, MonthAlign align);

	// Persistence
	QByteArray toJson() const;
	// defaultUpdatedMs: updatedAt given to items of a file that has none (v1 and v2 files): the file time. 0 = now.
	bool fromJson(const QByteArray &data, QString *error = nullptr, qint64 defaultUpdatedMs = 0);
	bool load(const QString &path, QString *error = nullptr);
	bool save(const QString &path, QString *error = nullptr) const;

signals:
	void changed(const QList<QDate> &days);

private:
	void sortItems();
	qint64 stamp() const;
	void bury(const QString &id); // remember a deletion
	void purgeTombstones();
	void emitDays(const QSet<QDate> &days);
	int indexOf(const QString &id) const;
	QDateTime naive(const QDate &d, const QTime &t) const;
	struct Plan {
		QSet<QString> remove;
		QList<Item> add;
		QSet<QDate> days;
	};
	void planClear(Plan &p, qint64 a, qint64 b) const;
	void planShift(Plan &p, const QList<Item> &source, qint64 dayShift, qint64 shiftMs) const;
	int commit(Plan &p, CopyPreview *preview);

	QTimeZone m_zone;
	QList<Item> m_items; // sorted by startMs
	QList<Tombstone> m_tombstones;
	qint64 m_testNow = 0;
};
