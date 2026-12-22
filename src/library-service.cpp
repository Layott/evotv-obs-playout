#include "library-service.hpp"
#include "media-probe.hpp"
#include "playout-http.hpp"
#include "rundown.hpp"
#include "settings.hpp"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJsonDocument>
#include <QPointer>
#include <QSaveFile>
#include <QThreadPool>
#include <obs-module.h>
#include <plugin-support.h>

static QStringList collectDirs(const QList<Sync::SharedFolder> &folders, int cap)
{
	QStringList dirs;
	for (const Sync::SharedFolder &f : folders) {
		const QString root = QDir::cleanPath(QDir(f.path).absolutePath());
		if (!QDir(root).exists())
			continue;
		dirs << root;
		QDirIterator it(root, QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
		while (it.hasNext() && dirs.size() < cap)
			dirs << it.next();
	}
	return dirs;
}

LibraryService::LibraryService(Settings *settings, PublishStatus *status, std::function<QStringList()> scenes, const QString &cachePath,
			       QObject *parent)
	: QObject(parent), m_settings(settings), m_status(status), m_scenes(std::move(scenes)), m_cachePath(cachePath)
{
	QFile f(m_cachePath);
	if (f.open(QIODevice::ReadOnly))
		m_cache.fromJson(f.readAll());
	m_debounce.setSingleShot(true);
	m_debounce.setInterval(kDebounceMs);
	connect(&m_debounce, &QTimer::timeout, this, &LibraryService::scan);
	m_scenesDebounce.setSingleShot(true);
	m_scenesDebounce.setInterval(2000);
	connect(&m_scenesDebounce, &QTimer::timeout, this, [this]() { sendAll(false); });
	m_missing.setSingleShot(true);
	connect(&m_missing, &QTimer::timeout, this, &LibraryService::scan);
	m_every.setInterval(kEveryMs);
	connect(&m_every, &QTimer::timeout, this, &LibraryService::scan);
	connect(&m_watch, &QFileSystemWatcher::directoryChanged, this, [this]() { m_debounce.start(); });
	m_pool.setMaxThreadCount(1);
}

void LibraryService::shutdown()
{
	if (m_stop->load())
		return;
	if (m_scanning)
		blog(LOG_INFO, "[evotv-playout] library scan stopped at exit");
	m_stop->store(true);
	m_every.stop();
	m_debounce.stop();
	m_missing.stop();
	m_scenesDebounce.stop();
	for (Send &s : m_sends)
		if (s.retry)
			s.retry->stop();
	if (!m_pool.waitForDone(15000))
		blog(LOG_WARNING, "[evotv-playout] library scan did not stop within 15 s at exit");
}

void LibraryService::start()
{
	m_every.start();
	QTimer::singleShot(1500, this, &LibraryService::scan);
}

bool LibraryService::acceptedBy(const QString &destId) const
{
	if (!m_index.ready)
		return false;
	const auto it = m_sends.constFind(destId);
	if (it == m_sends.constEnd())
		return false;
	if (!m_dirty && !m_fingerprint.isEmpty() && it->okFingerprint == m_fingerprint)
		return true;
	return it->attempt > 0 && !(it->retry && it->retry->isActive()); // failed and not trying again
}

void LibraryService::settingsChanged()
{
	m_dirty = true;
	m_debounce.stop();
	m_missing.stop();
	m_missingTries = 0;
	scan();
}

void LibraryService::scenesChanged()
{
	m_dirty = true; // until the new scene list is made and sent, a push could name a scene the website does not know
	m_scenesDebounce.start();
}

void LibraryService::scan()
{
	m_debounce.stop();
	if (m_stop->load())
		return;
	if (m_scanning) {
		m_scanAgain = true;
		return;
	}
	m_scanning = true;
	const QList<Sync::SharedFolder> folders = m_settings->sharedFolders;
	blog(LOG_INFO, "[evotv-playout] library scan started folders=%d", int(folders.size()));
	QPointer<LibraryService> self(this);
	Sync::ProbeCache cache = m_cache;
	const std::shared_ptr<std::atomic<bool>> stop = m_stop;
	m_pool.start([self, folders, cache, stop]() mutable {
		const QStringList dirs = collectDirs(folders, 1000);
		const Sync::LibraryIndex idx = Sync::scanFolders(
			folders, cache, [](const QString &p) { return MediaProbe::probeBlocking(p); }, Sync::kMaxLibraryFiles,
			[stop]() { return stop->load(); });
		// Looked at here, off the UI thread: asking about a share that is gone can take many seconds.
		const bool missing = Sync::anyFolderMissing(folders);
		if (!self || stop->load())
			return;
		QMetaObject::invokeMethod(
			self.data(),
			[self, idx, dirs, cache, missing]() {
				if (!self)
					return;
				self->m_cache = cache;
				self->scanned(idx, dirs, missing);
			},
			Qt::QueuedConnection);
	});
}

void LibraryService::scanned(const Sync::LibraryIndex &idx, const QStringList &dirs, bool folderMissing)
{
	m_scanning = false;
	if (!idx.ready || m_stop->load())
		return;
	m_index = idx;
	rewatch(dirs);
	QSaveFile cf(m_cachePath);
	if (cf.open(QIODevice::WriteOnly)) {
		cf.write(m_cache.toJson());
		cf.commit();
	}
	blog(LOG_INFO, "[evotv-playout] library scan folders=%d files=%d%s", int(m_index.folders.size()), int(m_index.files.size()),
	     m_index.truncated ? " (truncated at 20000)" : "");
	emit indexChanged();
	sendAll(false);
	if (m_scanAgain) {
		m_scanAgain = false;
		m_debounce.start();
	}
	// The folder watcher cannot watch a folder that is not there, so look again soon, less often as time goes on.
	if (!folderMissing) {
		m_missing.stop();
		m_missingTries = 0;
	} else if (!m_missing.isActive()) {
		m_missing.start(int(Rundown::retryGapMs(m_missingTries++, kMissingRetryMs, kMissingRetryCapMs)));
	}
}

void LibraryService::rewatch(const QStringList &dirs)
{
	const QStringList old = m_watch.directories();
	if (!old.isEmpty())
		m_watch.removePaths(old);
	if (!dirs.isEmpty())
		m_watch.addPaths(dirs);
}

void LibraryService::sendAll(bool force)
{
	if (!m_index.ready)
		return;
	// Drop the retry of a destination that is gone or no longer shares.
	for (auto it = m_sends.begin(); it != m_sends.end();) {
		const int i = m_settings->indexOfId(it.key());
		if (i < 0 || !m_settings->destinations[i].enabled || !(m_settings->destinations[i].shareLibrary || m_settings->destinations[i].twoWaySync)) {
			if (it->retry) {
				it->retry->stop();
				it->retry->deleteLater();
			}
			it = m_sends.erase(it);
		} else {
			++it;
		}
	}
	m_payload = Sync::libraryPayload(m_index, m_scenes ? m_scenes() : QStringList(), QDateTime::currentMSecsSinceEpoch());
	m_fingerprint = Sync::libraryFingerprint(m_payload);
	m_dirty = false;
	for (const Destination &d : m_settings->destinations)
		if (d.enabled && !d.legacy && (d.shareLibrary || d.twoWaySync))
			sendTo(d.id, force);
}

void LibraryService::sendTo(const QString &destId, bool force)
{
	const int di = m_settings->indexOfId(destId);
	if (di < 0)
		return;
	const Destination d = m_settings->destinations[di];
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	QString why;
	if (!Publish::baseUrlAllowed(d.baseUrl, &why)) {
		m_status->setLibrary(d.id, Publish::statusFailed(now, QTimeZone::systemTimeZone(), why), false);
		return;
	}
	if (d.key().isEmpty()) {
		m_status->setLibrary(d.id, Publish::statusFailed(now, QTimeZone::systemTimeZone(), "No key is saved for this destination."), false);
		return;
	}
	Send &s = m_sends[d.id];
	if (!force && s.okFingerprint == m_fingerprint)
		return; // the website already has exactly this list
	if (s.retry)
		s.retry->stop();
	s.gen++;
	const quint64 gen = s.gen;
	const QString fingerprint = m_fingerprint;
	const int files = int(m_index.files.size());
	QJsonObject payload = m_payload;
	payload["generatedAt"] = Publish::isoUtc(now);
	const QByteArray body = QJsonDocument(payload).toJson(QJsonDocument::Compact);
	PlayoutHttp::send(
		m_net, this, "POST", Publish::endpoint(d.baseUrl, "/api/playout/v1/library"), d.key(), body,
		[this, destId, gen, fingerprint, files, name = d.name](const HttpResult &r) {
			auto it = m_sends.find(destId);
			if (it == m_sends.end() || it->gen != gen)
				return; // a newer send took over, or the destination is gone
			const Publish::Envelope env = Publish::parseEnvelope(r.status, r.body);
			const bool ok = r.status >= 200 && r.status < 300 && (!env.parsed || env.ok);
			const qint64 at = QDateTime::currentMSecsSinceEpoch();
			const QTimeZone zone = QTimeZone::systemTimeZone();
			if (ok) {
				it->okFingerprint = fingerprint;
				it->attempt = 0;
				emit accepted(destId);
				blog(LOG_INFO, "[evotv-playout] library sent destination=\"%s\" files=%d status=%d", name.toUtf8().constData(), files, r.status);
				m_status->setLibrary(destId, QString("%1 file(s) shared, sent %2").arg(files).arg(QDateTime::fromMSecsSinceEpoch(at, zone).toString("HH:mm")), true);
				return;
			}
			const QString plain = Publish::failureText(r.status, r.networkError, r.networkMessage, env);
			it->attempt += 1;
			const Publish::RetryDecision rd = Publish::decideRetry(r.status, r.networkError, it->attempt, r.retryAfterSec);
			blog(LOG_WARNING, "[evotv-playout] library send destination=\"%s\" status=%d code=%s try=%d%s", name.toUtf8().constData(), r.status,
			     env.code.toUtf8().constData(), it->attempt, rd.retry ? " (will retry)" : " (not retrying until the next change)");
			m_status->setLibrary(destId,
					     Publish::statusFailed(at, zone, plain + (rd.retry ? QString(" Trying again in %1 s.").arg((rd.delayMs + 500) / 1000) : QString())),
					     false);
			if (!rd.retry)
				return;
			if (!it->retry) {
				it->retry = new QTimer(this);
				it->retry->setSingleShot(true);
				connect(it->retry, &QTimer::timeout, this, [this, destId]() {
					if (m_sends.contains(destId))
						sendTo(destId, true);
				});
			}
			it->retry->start(rd.delayMs);
		},
		60000);
}
