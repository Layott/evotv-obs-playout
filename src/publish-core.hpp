#pragma once
// The pure part of publishing the schedule to a website (docs/PLAYOUT-API.md) and to an XMLTV file:
// what airs, the payloads, the window splitting, the XMLTV text, the reply reading and the retry decision.
// Qt Core only, no OBS and no network, so the unit tests run it directly.
#include "rundown.hpp"

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QTimeZone>

namespace Publish {

constexpr int kMaxItems = 5000;          // per request (contract)
constexpr int kMaxDays = 62;             // per request (contract)
constexpr qint64 kDayMs = 86400000;

// One programme as it really airs: overlaps already resolved the way the engine resolves them
// (the item with the latest start on air wins). Never carries a file path or a scene name.
struct Programme {
	QString id;
	qint64 startMs = 0;
	qint64 endMs = 0;
	QString title;
	QString subtitle;
	bool live = false;
	qint64 updatedAtMs = 0; // the item's last change, sent as the optional updatedAt
};

// What airs with a start in [fromMs, toMs), sorted by start. An item hidden by a later one is cut where
// that one starts; an item that a nested one interrupts comes back as a second programme with a derived id.
QList<Programme> programmes(const QList<Item> &items, qint64 fromMs, qint64 toMs);

struct Chunk {
	qint64 fromMs = 0;
	qint64 toMs = 0;
	QList<Programme> items;
};
// One chunk per request: never more than maxItems items or maxDays days; the chunks cover [fromMs, toMs)
// back to back. Always at least one chunk (an empty window still has to be sent to clear it).
QList<Chunk> splitWindow(const QList<Programme> &all, qint64 fromMs, qint64 toMs, int maxItems = kMaxItems, int maxDays = kMaxDays);

// The window every publish uses: today 00:00 local to the local midnight daysAhead days later, in UTC ms.
void windowFor(const QTimeZone &zone, qint64 nowMs, int daysAhead, qint64 *fromMs, qint64 *toMs);

QString isoUtc(qint64 ms); // 2026-12-08T10:00:00.000Z
QJsonObject schedulePayload(const Chunk &c, const QString &generator, const QString &tzId, qint64 generatedAtMs);
QJsonObject nowAiringPayload(bool live, const QString &title, const QString &subtitle, qint64 startedAtMs, qint64 endsAtMs,
			     const QString &itemId, const QString &kind);

// XMLTV: one channel, one programme per Programme, times as YYYYMMDDHHMMSS +0100 (the zone's offset at that instant).
QString xmltvTime(qint64 ms, const QTimeZone &zone);
QString xmltvChannelId(const QString &channelName);
QByteArray xmltv(const QList<Programme> &list, const QString &channelName, const QTimeZone &zone, const QString &generator);

// Addresses
bool baseUrlAllowed(const QString &base, QString *why = nullptr); // https; http only for localhost
QString endpoint(const QString &base, const QString &path);       // base without trailing slashes + path

// Replies
struct Envelope {
	bool parsed = false; // the body was the contract's JSON envelope
	bool ok = false;     // HTTP 2xx and status "ok"
	QString message;
	QString code;
	QJsonObject data;
};
Envelope parseEnvelope(int httpStatus, const QByteArray &body);
// One plain sentence for the operator; never includes a key.
QString failureText(int httpStatus, bool networkError, const QString &networkMessage, const Envelope &env);
QString whoamiText(const Envelope &env); // "Connected to EVO TV Channel as Studio PC" or the server's message

struct RetryDecision {
	bool retry = false;
	int delayMs = 0;
};
// attempt = how many tries have already failed (1 after the first failure). The newest-wins rule
// (a newer publish cancels a pending retry) is the caller's: it bumps a generation number.
RetryDecision decideRetry(int httpStatus, bool networkError, int attempt, int retryAfterSec);

QString statusOk(qint64 atMs, const QTimeZone &zone);
QString statusFailed(qint64 atMs, const QTimeZone &zone, const QString &plain);

} // namespace Publish
