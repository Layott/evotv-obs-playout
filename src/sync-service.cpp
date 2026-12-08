#include "sync-service.hpp"
#include "playout-http.hpp"
#include "rundown.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QSaveFile>
#include <obs-module.h>
#include <plugin-support.h>

using namespace Sync;

namespace {
enum FailKind { FailNone = 0, FailTransient = 1, FailRefused = 2 };
const char *kPath = "/api/playout/v1/schedule/changes";
} // namespace

SyncService::SyncService(Rundown *rd, Settings *settings, PublishStatus *status, LibraryService *library, const QString &stateDir,
			 std::function<void()> flushRundown, QObject *parent)
	: QObject(parent), m_rd(rd), m_settings(settings), m_status(status), m_lib(library), m_flush(std::move(flushRundown)), m_dir(stateDir)
{
	m_every.setInterval(kEveryMs);
	connect(&m_every, &QTimer::timeout, this, &SyncService::tick);
	m_debounce.setSingleShot(true);
	m_debounce.setInterval(kDebounceMs);
	connect(&m_debounce, &QTimer::timeout, this, &SyncService::tick);
}

void SyncService::start()
{
	m_every.start();
	QTimer::singleShot(4000, this, &SyncService::tick);
}

void SyncService::rundownChanged()
{
	if (m_applying)
		return;
	m_debounce.start(); // restarts the 1.5 s: a burst of edits is one push
}

void SyncService::settingsChanged()
{
	// A destination that is gone loses its saved state; one with sync off keeps it (it may be switched on again).
	for (auto it = m_runs.begin(); it != m_runs.end();) {
		const int i = m_settings->indexOfId(it.key());
		if (i < 0) {
			QFile::remove(statePath(it.key()));
			it = m_runs.erase(it);
		} else {
			if (!m_settings->destinations[i].twoWaySync)
				it->gen++; // anything in flight is stale
			it->busy = it->busy && m_settings->destinations[i].twoWaySync;
			it->notBeforeMs = 0;
			++it;
		}
	}
	for (const Destination &d : m_settings->destinations)
		if (!d.twoWaySync)
			m_status->setSync(d.id, QString(), true);
	m_debounce.start();
}

void SyncService::libraryChanged()
{
	if (resolveFiles(*m_rd, m_lib->index()) > 0)
		blog(LOG_INFO, "[evotv-playout] sync: website files found on this PC");
	m_debounce.start();
}

void SyncService::libraryAccepted(const QString &destId)
{
	// A change refused because the website did not know a scene yet (it arrives with the media list) is tried again.
	// One that is wrong for another reason is refused again and named, at the cost of a few requests per list change.
	Run &r = run(destId);
	if (!r.st.refused.isEmpty()) {
		r.st.refused.clear();
		r.lastRefusal.clear();
		save(destId);
	}
	m_debounce.start();
}

QString SyncService::statePath(const QString &destId) const
{
	return QDir(m_dir).filePath("sync-" + destId + ".json");
}

SyncService::Run &SyncService::run(const QString &destId)
{
	Run &r = m_runs[destId];
	if (!r.loaded)
		load(destId, r);
	return r;
}

void SyncService::load(const QString &destId, Run &r)
{
	r.loaded = true;
	QFile f(statePath(destId));
	if (f.open(QIODevice::ReadOnly))
		r.st.fromJson(f.readAll());
}

void SyncService::save(const QString &destId)
{
	auto it = m_runs.find(destId);
	if (it == m_runs.end() || !it->loaded)
		return;
	QSaveFile f(statePath(destId));
	if (f.open(QIODevice::WriteOnly)) {
		f.write(it->st.toJson());
		f.commit();
	}
}

void SyncService::saveAll()
{
	for (auto it = m_runs.constBegin(); it != m_runs.constEnd(); ++it)
		save(it.key());
}

QString SyncService::clock(qint64 ms) const
{
	return QDateTime::fromMSecsSinceEpoch(ms, m_rd->zone()).toString("HH:mm");
}

int SyncService::waiting(const QString &destId, qint64 from)
{
	return pendingChanges(*m_rd, run(destId).st, m_lib->index(), from).count();
}

QString SyncService::waitingText(const QString &destId, qint64 from, const QString &why)
{
	const int n = waiting(destId, from);
	if (n <= 0)
		return why + ", will try again";
	return why + QString(", %1 change%2 waiting").arg(n).arg(n == 1 ? "" : "s");
}

void SyncService::tick()
{
	m_debounce.stop();
	for (const Destination &d : m_settings->destinations)
		if (d.enabled && !d.legacy && d.twoWaySync)
			cycle(d.id);
}

void SyncService::cycle(const QString &destId)
{
	const int di = m_settings->indexOfId(destId);
	if (di < 0)
		return;
	const Destination d = m_settings->destinations[di];
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	Run &r = run(destId);
	if (r.busy) {
		r.again = true;
		return;
	}
	if (now < r.notBeforeMs)
		return;
	if (!m_lib->ready())
		return; // file ids are worked out from the library: wait for the first scan
	QString why;
	if (!Publish::baseUrlAllowed(d.baseUrl, &why)) {
		m_status->setSync(destId, "Refused: " + why, false);
		return;
	}
	if (d.key().isEmpty()) {
		m_status->setSync(destId, "Refused: no key is saved for this destination.", false);
		return;
	}
	r.busy = true;
	r.again = false;
	r.stats = MergeStats();
	r.seen.clear();
	r.cursorNext.clear();
	r.touched = false;
	const quint64 gen = ++r.gen;
	qint64 from, to;
	Publish::windowFor(m_rd->zone(), now, d.daysAhead, &from, &to);
	r.from = from;
	const bool full = r.st.cursor.isEmpty() || r.st.fullPullToMs != to || now - r.st.fullPullAtMs > kFullPullEveryMs;
	pullPage(destId, gen, full ? QString() : r.st.cursor, full, from, to);
}

void SyncService::pullPage(const QString &destId, quint64 gen, const QString &cursor, bool full, qint64 from, qint64 to)
{
	const int di = m_settings->indexOfId(destId);
	if (di < 0)
		return;
	const Destination d = m_settings->destinations[di];
	PlayoutHttp::send(m_net, this, "GET", Publish::endpoint(d.baseUrl, pullPath(cursor, from, to)), d.key(), {},
			  [this, destId, gen, cursor, full, from, to](const HttpResult &r) {
				  auto it = m_runs.find(destId);
				  if (it == m_runs.end() || it->gen != gen)
					  return;
				  const Publish::Envelope env = Publish::parseEnvelope(r.status, r.body);
				  const bool ok = r.status >= 200 && r.status < 300 && env.ok;
				  if (!ok) {
					  const QString plain = Publish::failureText(r.status, r.networkError, r.networkMessage, env);
					  blog(LOG_WARNING, "[evotv-playout] sync pull status=%d code=%s", r.status, env.code.toUtf8().constData());
					  if (!cursor.isEmpty() && r.status == 422) {
						  it->st.cursor.clear(); // the website does not know that cursor: start again with a full pull
						  finish(destId, gen, "Synced again from the start", true, FailTransient);
						  return;
					  }
					  const bool transient = (r.networkError && r.status == 0) || r.status >= 500 || r.status == 408 || r.status == 429;
					  if (transient) {
						  finish(destId, gen, waitingText(destId, from, r.networkError ? "Offline" : "Website busy"), false, FailTransient, r.retryAfterSec);
					  } else {
						  const QString msg = env.parsed && !env.message.isEmpty() ? env.message : plain;
						  finish(destId, gen, "Refused: " + msg, false, FailRefused);
					  }
					  return;
				  }
				  const PullPage page = parsePull(env.data);
				  if (!page.ok) {
					  finish(destId, gen, "Refused: the website's answer was not a list of changes", false, FailRefused);
					  return;
				  }
				  const qint64 now = QDateTime::currentMSecsSinceEpoch();
				  m_applying = true;
				  for (const Remote &rem : page.items) {
					  const MergeResult mr = mergeRemote(*m_rd, it->st, m_lib->index(), rem, now);
					  it->stats.add(mr, rem.id);
					  if (full)
						  it->seen.insert(rem.id);
					  if (mr == MergeResult::Applied || mr == MergeResult::Deleted)
						  it->touched = true;
				  }
				  m_applying = false;
				  if (!page.cursor.isEmpty())
					  it->cursorNext = page.cursor;
				  if (morePages(page)) {
					  pullPage(destId, gen, page.cursor, full, from, to); // paging: more changes after this cursor
					  return;
				  }
				  if (!it->cursorNext.isEmpty())
					  it->st.cursor = it->cursorNext;
				  if (full) {
					  it->st.fullPullToMs = to;
					  it->st.fullPullAtMs = now;
					  // Complete (every page read): a programme the website held that is no longer in its window was
					  // moved out of it there (such a move is not reported); forget it here until the window reaches it.
					  m_applying = true;
					  const QStringList gone = reconcileFullPull(*m_rd, it->st, it->seen, from, to);
					  m_applying = false;
					  if (!gone.isEmpty())
						  it->touched = true;
					  if (!gone.isEmpty())
						  blog(LOG_INFO, "[evotv-playout] sync full pull: %d programme(s) moved out of the window by the website", int(gone.size()));
				  }
				  m_status->markFromWebsite(it->stats.changedIds, now);
				  if (it->stats.applied || it->stats.deleted)
					  blog(LOG_INFO, "[evotv-playout] sync pull applied=%d deleted=%d kept_local=%d%s", it->stats.applied, it->stats.deleted,
					       it->stats.keptLocal, full ? " (full)" : "");
				  push(destId, gen, from);
			  },
			  20000);
}

void SyncService::push(const QString &destId, quint64 gen, qint64 from)
{
	Run &r = run(destId);
	const Pending p = pendingChanges(*m_rd, r.st, m_lib->index(), from);
	if (p.count() == 0) {
		finishOk(destId);
		return;
	}
	if (!m_lib->acceptedBy(destId)) {
		// The website checks a live block's scene against the list it was sent with the media list: pushing before that
		// list is there would get a scene refused. Wait for it (libraryAccepted starts the next cycle).
		r.busy = false;
		m_status->setSync(destId, waitingText(destId, from, "Waiting for the media list to reach the website"), true);
		save(destId);
		if (r.again)
			QTimer::singleShot(200, this, [this, destId]() { cycle(destId); });
		return;
	}
	const QList<PushChunk> chunks = pushChunks(p, QDateTime::currentMSecsSinceEpoch(), kPushChunk);
	pushChunk(destId, gen, chunks, 0, from);
}

void SyncService::pushChunk(const QString &destId, quint64 gen, QList<PushChunk> chunks, int index, qint64 from)
{
	if (index >= chunks.size()) {
		finishOk(destId);
		return;
	}
	const int di = m_settings->indexOfId(destId);
	if (di < 0)
		return;
	const Destination d = m_settings->destinations[di];
	const PushChunk chunk = chunks[index];
	PlayoutHttp::send(
		m_net, this, "POST", Publish::endpoint(d.baseUrl, kPath), d.key(), chunk.body,
		[this, destId, gen, chunks, index, from, chunk](const HttpResult &r) {
			auto it = m_runs.find(destId);
			if (it == m_runs.end() || it->gen != gen)
				return;
			const Publish::Envelope env = Publish::parseEnvelope(r.status, r.body);
			const bool ok = r.status >= 200 && r.status < 300 && env.ok;
			if (ok) {
				const qint64 now = QDateTime::currentMSecsSinceEpoch();
				m_applying = true;
				const PushOutcome out = applyPushReply(*m_rd, it->st, m_lib->index(), chunk, env.data, now);
				m_applying = false;
				m_status->markFromWebsite(out.adoptedIds, now);
				if (!out.adoptedIds.isEmpty())
					it->touched = true;
				blog(LOG_INFO, "[evotv-playout] sync push items=%d deletions=%d applied=%d rejected=%d", int(chunk.itemIds.size()),
				     int(chunk.deletionIds.size()), out.applied, out.rejected);
				pushChunk(destId, gen, chunks, index + 1, from);
				return;
			}
			const QString plain = Publish::failureText(r.status, r.networkError, r.networkMessage, env);
			blog(LOG_WARNING, "[evotv-playout] sync push status=%d code=%s items=%d", r.status, env.code.toUtf8().constData(), int(chunk.itemIds.size()));
			const bool transient = (r.networkError && r.status == 0) || r.status >= 500 || r.status == 408 || r.status == 429;
			if (transient) {
				finish(destId, gen, waitingText(destId, from, r.networkError ? "Offline" : "Website busy"), false, FailTransient, r.retryAfterSec);
				return;
			}
			const QString msg = env.parsed && !env.message.isEmpty() ? env.message : plain;
			if (r.status == 422 && chunk.itemIds.size() + chunk.deletionIds.size() > 1) {
				// One bad change must not hold back the rest: cut the refused chunk in two and send each half, until the
				// culprit is alone (about 2 x log2(n) requests, well inside the website's rate limit).
				QList<PushChunk> next = chunks;
				const QList<PushChunk> halves = splitChunk(chunk);
				next.removeAt(index);
				for (int h = int(halves.size()) - 1; h >= 0; --h)
					next.insert(index, halves[h]);
				pushChunk(destId, gen, next, index, from);
				return;
			}
			if (r.status == 422) {
				// A single change the website will not take: leave it out until it is edited again, and go on with the others.
				// The words name the programme, so the operator knows which one to fix.
				QString named = msg;
				if (!chunk.itemIds.isEmpty()) {
					const std::optional<Item> item = m_rd->find(chunk.itemIds[0]);
					if (item)
						named = "\"" + item->title + "\" at " + clock(item->startMs) + ": " + msg;
				}
				for (int i = 0; i < chunk.itemIds.size(); ++i)
					it->st.refused.insert(chunk.itemIds[i], Refusal{chunk.itemStamps[i], named});
				for (int i = 0; i < chunk.deletionIds.size(); ++i)
					it->st.refused.insert(chunk.deletionIds[i], Refusal{chunk.deletionStamps[i], named});
				it->lastRefusal = named;
				blog(LOG_WARNING, "[evotv-playout] sync refused one change: %s", msg.toUtf8().constData());
				pushChunk(destId, gen, chunks, index + 1, from);
				return;
			}
			finish(destId, gen, "Refused: " + msg, false, FailRefused);
		},
		30000);
}

void SyncService::finishOk(const QString &destId)
{
	Run &r = run(destId);
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	r.busy = false;
	r.fails = 0;
	r.notBeforeMs = 0;
	pruneState(r.st, *m_rd);
	if (r.touched && m_flush)
		m_flush(); // the schedule file first, then the state that describes it
	r.touched = false;
	QString text = "Synced " + clock(now);
	// Programmes that cannot be sent at all (no length yet, or longer than 72 hours) are said, never skipped in silence.
	const int skipped = pendingChanges(*m_rd, r.st, m_lib->index(), r.from).skipped;
	const QString cannot = skipped > 0 ? QString(", %1 programme%2 not sent (no length yet, or longer than 72 hours)").arg(skipped).arg(skipped == 1 ? "" : "s")
					   : QString();
	if (!r.st.refused.isEmpty()) {
		const QString why = !r.lastRefusal.isEmpty() ? r.lastRefusal : r.st.refused.constBegin()->reason;
		text += cannot + QString(", %1 change%2 refused: %3").arg(r.st.refused.size()).arg(r.st.refused.size() == 1 ? "" : "s").arg(why);
		m_status->setSync(destId, text, false);
	} else if (skipped > 0) {
		r.lastRefusal.clear();
		m_status->setSync(destId, text + cannot, false);
	} else {
		r.lastRefusal.clear();
		m_status->setSync(destId, text, true);
	}
	save(destId);
	if (r.again)
		QTimer::singleShot(200, this, [this, destId]() { cycle(destId); });
}

void SyncService::finish(const QString &destId, quint64 gen, const QString &text, bool ok, int failKind, int retryAfterSec)
{
	auto it = m_runs.find(destId);
	if (it == m_runs.end() || it->gen != gen)
		return;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	it->busy = false;
	it->fails += 1;
	qint64 wait = 0;
	if (failKind == FailRefused)
		wait = 60 * 1000;
	else if (failKind == FailTransient)
		wait = std::min<qint64>(60 * 1000, qint64(kEveryMs) << std::min(it->fails - 1, 3)) - kEveryMs;
	if (retryAfterSec > 0)
		wait = std::max<qint64>(wait, qint64(std::min(retryAfterSec, 300)) * 1000);
	it->notBeforeMs = now + wait;
	m_status->setSync(destId, text, ok);
	if (it->touched && m_flush)
		m_flush();
	it->touched = false;
	save(destId);
}
