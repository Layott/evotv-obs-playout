#pragma once
// Two way schedule sync with each destination that has it switched on (docs/PLAYOUT-API.md, phase 2). One cycle per
// destination: GET /schedule/changes (every 10 s, paging until fewer than 5000, the cursor kept from GET), merge by latest
// change per programme, then POST /schedule/changes with what changed here. What is still to send is the difference
// between the Rundown and the saved state, so it survives a restart and an offline spell. Owns no schedule data: every
// change goes through the Rundown.
#include "library-service.hpp"
#include "sync-core.hpp"

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <functional>

struct Settings;
class Rundown;

class SyncService : public QObject {
	Q_OBJECT
public:
	// flushRundown saves the schedule file now: called before the sync state is saved, so a crash can never leave a
	// state that says "the website's change is applied" beside a schedule file that does not have it yet.
	SyncService(Rundown *rd, Settings *settings, PublishStatus *status, LibraryService *library, const QString &stateDir,
		    std::function<void()> flushRundown, QObject *parent = nullptr);
	void start();            // first cycle shortly after OBS finished loading, then every 10 seconds
	void rundownChanged();   // a local edit: push in 1.5 s unless another edit moves it
	void settingsChanged();  // destinations changed
	void libraryChanged();   // a scan finished: resolve website files, push again
	void libraryAccepted(const QString &destId); // the website took the media list: refused changes get another try
	void saveAll();          // at exit
	static constexpr int kEveryMs = 10 * 1000;
	static constexpr int kDebounceMs = 1500;
	static constexpr qint64 kFullPullEveryMs = 10 * 60 * 1000; // a pull with no cursor now and then cures a change missed in between

private:
	struct Run {
		Sync::SyncState st;
		bool loaded = false;
		bool busy = false;
		bool again = false;
		quint64 gen = 0;
		qint64 notBeforeMs = 0;
		int fails = 0;
		QString cursorNext; // while paging
		QSet<QString> seen; // ids in this full pull so far (all pages)
		bool touched = false; // this cycle changed the schedule here (saved before the state)
		qint64 from = 0;      // start of the compared window of the last cycle
		QString lastRefusal; // the website's words for the last change it would not take
		Sync::MergeStats stats;
	};
	void tick();
	void cycle(const QString &destId);
	void pullPage(const QString &destId, quint64 gen, const QString &cursor, bool full, qint64 from, qint64 to);
	void push(const QString &destId, quint64 gen, qint64 from);
	void pushChunk(const QString &destId, quint64 gen, QList<Sync::PushChunk> chunks, int index, qint64 from);
	void finish(const QString &destId, quint64 gen, const QString &text, bool ok, int failKind, int retryAfterSec = 0);
	void finishOk(const QString &destId);
	Run &run(const QString &destId);
	void load(const QString &destId, Run &r);
	void save(const QString &destId);
	QString statePath(const QString &destId) const;
	int waiting(const QString &destId, qint64 from);
	QString waitingText(const QString &destId, qint64 from, const QString &why);
	QString clock(qint64 ms) const;

	Rundown *m_rd;
	Settings *m_settings;
	PublishStatus *m_status;
	LibraryService *m_lib;
	std::function<void()> m_flush;
	QString m_dir;
	QHash<QString, Run> m_runs;
	QNetworkAccessManager m_net;
	QTimer m_every, m_debounce;
	bool m_applying = false; // a change we are making ourselves: not an edit to send back
};
