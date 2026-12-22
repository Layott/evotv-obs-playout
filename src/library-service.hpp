#pragma once
// Shares a media list: the videos in the folders the operator picked, as names and lengths only (never the videos,
// never a path). Scans in the background (recursive, lengths from Windows Media Foundation, cached by path + size +
// mtime), rescans when a folder changes (debounced) and every 10 minutes, and sends POST /api/playout/v1/library to every
// destination that shares it, when the list (or the OBS scene list) changed. Owns the index the sync reads.
#include "publisher.hpp"
#include "sync-core.hpp"

#include <QFileSystemWatcher>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <atomic>
#include <functional>
#include <memory>

struct Settings;

class LibraryService : public QObject {
	Q_OBJECT
public:
	LibraryService(Settings *settings, PublishStatus *status, std::function<QStringList()> scenes, const QString &cachePath,
		       QObject *parent = nullptr);
	void start();            // first scan shortly after OBS finished loading, then every 10 minutes
	void settingsChanged();  // folders or destinations changed: rescan and send again
	void scenesChanged();    // an OBS scene was added, removed or renamed
	// At OBS exit, before the plugin is unloaded: stops the timers, tells a running scan to stop and waits for it, so no
	// thread is left running plugin code after the DLL is gone. Safe to call twice.
	void shutdown();
	const Sync::LibraryIndex &index() const { return m_index; }
	// The website has this list (and scene names) as they are now, or sending it has failed for good (then waiting
	// would hold the sync for ever; a scene refusal is named instead).
	bool acceptedBy(const QString &destId) const;
	bool ready() const { return m_index.ready; }
	static constexpr int kEveryMs = 10 * 60 * 1000;
	static constexpr int kMissingRetryMs = 15 * 1000; // a shared folder is not there yet: first look again
	static constexpr int kMissingRetryCapMs = 2 * 60 * 1000; // and no rarer than this while it stays away
	static constexpr int kDebounceMs = 4000;

signals:
	void indexChanged(); // a scan finished (the list may or may not differ)
	void accepted(const QString &destId); // a destination took the list

private:
	struct Send {
		quint64 gen = 0;
		int attempt = 0;
		QString okFingerprint; // what the website was last given successfully
		QTimer *retry = nullptr;
	};
	void scan();
	void scanned(const Sync::LibraryIndex &idx, const QStringList &dirs, bool folderMissing);
	void sendAll(bool force);
	void sendTo(const QString &destId, bool force);
	void rewatch(const QStringList &dirs);

	Settings *m_settings;
	PublishStatus *m_status;
	std::function<QStringList()> m_scenes;
	QString m_cachePath;
	Sync::ProbeCache m_cache;
	QThreadPool m_pool; // one scan at a time, owned here so shutdown can wait for it
	std::shared_ptr<std::atomic<bool>> m_stop = std::make_shared<std::atomic<bool>>(false);
	Sync::LibraryIndex m_index;
	bool m_scanning = false, m_scanAgain = false;
	QFileSystemWatcher m_watch;
	QTimer m_debounce, m_every, m_scenesDebounce;
	QTimer m_missing; // one timer, so scans for other reasons never start a second round of retries
	int m_missingTries = 0;
	QNetworkAccessManager m_net;
	QHash<QString, Send> m_sends;
	QJsonObject m_payload; // the payload of the current index (generatedAt updated per send)
	QString m_fingerprint;
	bool m_dirty = true; // scenes or folders changed and the payload has not been made again yet
};
