#pragma once
// The Rundown owns the dated schedule. Only it writes items. Pure Qt Core, no OBS includes.

#include <QDate>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTime>
#include <QTimeZone>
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

	qint64 endMs() const { return startMs + durationMs; }
	// Identity of "what is on air": changes when the operator edits the item.
	QString key() const
	{
		return id + "|" + QString::number(startMs) + "|" + (kind == File ? path : scene);
	}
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
	QList<Item> itemsOnDay(const QDate &day) const;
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
	bool remove(const QString &id);
	int clearDay(const QDate &day);
	int chainFrom(const QString &id);
	int copyDay(const QDate &from, const QList<QDate> &targets, CopyMode mode);
	int copyRange(const QDate &fromDay, const QTime &from, const QTime &to, const QList<QDate> &targets,
		      std::optional<QTime> targetStart, CopyMode mode);
	int prune(qint64 beforeMs);

	// Persistence
	QByteArray toJson() const;
	bool fromJson(const QByteArray &data, QString *error = nullptr);
	bool load(const QString &path, QString *error = nullptr);
	bool save(const QString &path, QString *error = nullptr) const;

signals:
	void changed(const QList<QDate> &days);

private:
	void sortItems();
	void emitDays(const QSet<QDate> &days);
	int indexOf(const QString &id) const;
	QDateTime naive(const QDate &d, const QTime &t) const;

	QTimeZone m_zone;
	QList<Item> m_items; // sorted by startMs
};
