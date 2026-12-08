#include "updater.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <plugin-support.h>

#include <QAbstractButton>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMainWindow>
#include <QMessageBox>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

#ifdef _WIN32
#include <windows.h>
#endif

using namespace Update;

namespace {
const char *kLog = "[evotv-playout] update";

QByteArray userAgent()
{
	return QByteArray("EVO TV Playout/") + PLUGIN_VERSION;
}

// The Setup's own file version (VersionInfoVersion in the .iss), for example "0.4.1.0".
QString fileVersion(const QString &path)
{
#ifdef _WIN32
	const std::wstring p = QDir::toNativeSeparators(path).toStdWString();
	DWORD handle = 0;
	const DWORD n = GetFileVersionInfoSizeW(p.c_str(), &handle);
	if (!n)
		return QString();
	QByteArray buf(int(n), '\0');
	if (!GetFileVersionInfoW(p.c_str(), 0, n, buf.data()))
		return QString();
	VS_FIXEDFILEINFO *fi = nullptr;
	UINT len = 0;
	if (!VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void **>(&fi), &len) || !fi)
		return QString();
	return QString("%1.%2.%3.%4")
		.arg(HIWORD(fi->dwFileVersionMS))
		.arg(LOWORD(fi->dwFileVersionMS))
		.arg(HIWORD(fi->dwFileVersionLS))
		.arg(LOWORD(fi->dwFileVersionLS));
#else
	Q_UNUSED(path);
	return QString();
#endif
}

// SHA-256 of a file on disk, lower case hex (empty when it cannot be read).
QString sha256File(const QString &path)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly))
		return QString();
	QCryptographicHash h(QCryptographicHash::Sha256);
	if (!h.addData(&f))
		return QString();
	return QString::fromLatin1(h.result().toHex());
}

QString moduleFile(const char *name)
{
	char *p = obs_module_file(name);
	const QString s = p ? QString::fromUtf8(p) : QString();
	bfree(p);
	return s;
}

// The plugin dll's full path. OBS's own answer is relative in a portable OBS ("../../obs-plugins/64bit/..."), which
// made the update target "..\.." and the install look like an all users one (found by tools/update-test.mjs), so ask
// Windows for the file this code was loaded from.
QString pluginDllPath()
{
#ifdef _WIN32
	HMODULE self = nullptr;
	if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			       reinterpret_cast<LPCWSTR>(&pluginDllPath), &self)) {
		std::wstring buf(32768, L'\0');
		const DWORD n = GetModuleFileNameW(self, buf.data(), DWORD(buf.size()));
		if (n > 0 && n < buf.size())
			return QDir::fromNativeSeparators(QString::fromWCharArray(buf.data(), int(n)));
	}
#endif
	const char *p = obs_get_module_binary_path(obs_current_module());
	return p ? QFileInfo(QString::fromUtf8(p)).absoluteFilePath() : QString();
}

int envSeconds(const char *name, int fallback)
{
	bool ok = false;
	const int v = qEnvironmentVariableIntValue(name, &ok);
	return ok && v >= 5 ? v : fallback;
}
} // namespace

Updater::Updater(const QString &configDir, QObject *parent) : QObject(parent), m_configDir(configDir)
{
	QString ignored;
	m_feed = feedUrl(qEnvironmentVariable("EVOTV_UPDATE_FEED"), &m_testFeed, &ignored);
	if (!ignored.isEmpty())
		blog(LOG_WARNING, "%s: EVOTV_UPDATE_FEED ignored (only a loopback address is allowed, for tests)", kLog);
	m_timer.setSingleShot(false);
	// 24 h. Only a loopback test feed may shorten it (EVOTV_UPDATE_INTERVAL_SEC), so the repeat can be proven.
	const qint64 every = m_testFeed ? qint64(envSeconds("EVOTV_UPDATE_INTERVAL_SEC", int(kCheckEveryMs / 1000))) * 1000 : kCheckEveryMs;
	m_timer.setInterval(std::chrono::milliseconds(every));
	connect(&m_timer, &QTimer::timeout, this, &Updater::checkNow);
	readLastResult();
}

void Updater::start()
{
	blog(LOG_INFO, "%s checks: at start and every %lld s, feed %s%s", kLog, static_cast<long long>(m_timer.interval() / 1000),
	     m_feed.toUtf8().constData(), m_testFeed ? " (test feed)" : "");
	// a moment after OBS has loaded, so the check never competes with the first take
	QTimer::singleShot(m_testFeed ? 3000 : 15000, this, [this] {
		if (m_shutdown)
			return;
		checkNow();
		m_timer.start();
	});
}

void Updater::shutdown()
{
	m_shutdown = true;
	m_timer.stop();
	if (m_feedReply)
		m_feedReply->abort();
	if (m_dlReply)
		m_dlReply->abort();
	if (m_tar)
		m_tar->kill();
}

bool Updater::buttonShown() const
{
	if (m_release.version.isEmpty())
		return false;
	return m_state == State::Available || m_state == State::Downloading || m_state == State::Checking || m_state == State::Confirming ||
	       m_state == State::Failed || (m_state == State::Closing && m_closeStuck);
}

bool Updater::buttonEnabled() const
{
	return m_state == State::Available || m_state == State::Failed || (m_state == State::Closing && m_closeStuck);
}

void Updater::setState(State s, const QString &text)
{
	m_state = s;
	m_text = text;
	emit changed();
}

void Updater::fail(const QString &why)
{
	blog(LOG_WARNING, "%s not installed: %s", kLog, why.toUtf8().constData());
	if (m_zip.isOpen())
		m_zip.close();
	const QString v = m_release.version.isEmpty() ? QString() : m_release.version + " ";
	setState(State::Failed, "Update " + v + "not installed: " + why);
}

QString Updater::workDir() const
{
	return QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/evotv-playout-update/" + m_release.version;
}

// ------------------------------------------------------------------------------------------------ the check

void Updater::checkNow()
{
	if (m_shutdown || m_feedReply)
		return;
	if (m_state == State::Downloading || m_state == State::Checking || m_state == State::Confirming || m_state == State::Closing)
		return; // busy with an update (its release and files must not change under it): the next check comes on the timer
	++m_checks;
	QNetworkRequest req{QUrl(m_feed)};
	req.setRawHeader("Accept", "application/vnd.github+json");
	req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
	req.setRawHeader("User-Agent", userAgent());
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	req.setTransferTimeout(30000);
	QNetworkReply *reply = m_net.get(req);
	m_feedReply = reply;
	connect(reply, &QNetworkReply::finished, this, [this, reply] { onFeed(reply); });
}

void Updater::onFeed(QNetworkReply *reply)
{
	reply->deleteLater();
	m_feedReply = nullptr;
	if (m_shutdown)
		return;
	const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
	if (reply->error() != QNetworkReply::NoError || status != 200) {
		const QString why = status ? "HTTP " + QString::number(status) : reply->errorString();
		blog(LOG_INFO, "%s check %d failed: %s (next check on the timer)", kLog, m_checks, why.toUtf8().constData());
		return;
	}
	Release r;
	QString why;
	const QByteArray body = reply->read(kMaxFeedBytes + 1);
	if (body.size() > kMaxFeedBytes) {
		blog(LOG_WARNING, "%s check %d: the feed answered with more than %lld bytes, not read", kLog, m_checks, static_cast<long long>(kMaxFeedBytes));
		return;
	}
	if (!parseRelease(body, &r, &why)) {
		blog(LOG_WARNING, "%s check %d: %s", kLog, m_checks, why.toUtf8().constData());
		return;
	}
	const Version running = parseVersion(PLUGIN_VERSION);
	const bool newer = compare(parseVersion(r.version), running) > 0;
	// Old download folders go; the one for the release on offer stays (it holds the last Setup and helper logs).
	QDir base(QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/evotv-playout-update");
	for (const QString &d : base.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
		if (d != r.version)
			QDir(base.filePath(d)).removeRecursively();
	if (!newer) {
		blog(LOG_INFO, "%s check %d: up to date (running %s, latest %s)", kLog, m_checks, PLUGIN_VERSION, r.version.toUtf8().constData());
		if (m_state == State::Available)
			setState(State::Quiet, QString());
		m_release = Release();
		return;
	}
	const bool sameAsBefore = r.version == m_release.version;
	m_release = r;
	blog(LOG_INFO, "%s check %d: %s available (running %s)", kLog, m_checks, r.version.toUtf8().constData(), PLUGIN_VERSION);
	if (m_state == State::Failed && (sameAsBefore || m_text.contains(r.version))) {
		emit changed(); // keep the reason it failed on screen; the button is there to try again
		return;
	}
	setState(State::Available, "Update " + r.version + " available");
}

// ------------------------------------------------------------------------------------------------ the button

bool Updater::refuseWhileOnAir(QWidget *parent, const QString &when)
{
	QString what;
	if (obs_frontend_streaming_active())
		what = "streaming";
	else if (obs_frontend_recording_active())
		what = "recording";
	if (what.isEmpty())
		return false;
	blog(LOG_INFO, "%s refused while %s (%s)", kLog, what.toUtf8().constData(), when.toUtf8().constData());
	auto *box = new QMessageBox(QMessageBox::Information, "EVO TV Playout update",
				    "Stop " + what + " first.\n\nInstalling the update closes OBS, which would end the " +
					    (what == "streaming" ? QString("stream") : QString("recording")) +
					    ". Press Install update again when the channel can go off air for about a minute.",
				    QMessageBox::Ok, parent);
	box->setTextFormat(Qt::PlainText);
	box->setAttribute(Qt::WA_DeleteOnClose);
	box->setWindowModality(Qt::NonModal);
	box->open();
	return true;
}

void Updater::install(QWidget *parent)
{
	if (!buttonEnabled() || m_release.version.isEmpty())
		return;
	m_parent = parent;
	if (refuseWhileOnAir(parent, "on press"))
		return;
	if (m_state == State::Closing) {
		// OBS's close was cancelled while the helper still waits: ask OBS to close again, never start a second helper
		if (m_helperClock.elapsed() > 9 * 60 * 1000 + 30000)
			return; // the helper stops waiting at 10 minutes: let onCloseTimeout offer a fresh start instead
		blog(LOG_INFO, "%s asking OBS to close again (the helper has waited %lld s)", kLog, static_cast<long long>(m_helperClock.elapsed() / 1000));
		closeObs();
		return;
	}
	const Target t = targetFromDll(pluginDllPath(), qEnvironmentVariable("ProgramData"));
	if (!t.valid)
		return fail("this copy of the plugin was not put in place by Setup (" + QDir::toNativeSeparators(pluginDllPath()) +
			    "), so it cannot update itself. Download the update and run its Setup.");
	if (moduleFile(kHelperName).isEmpty())
		return fail(QString(kHelperName) + " is missing from the plugin folder. Download the update and run its Setup.");
	startDownload();
}

void Updater::startDownload()
{
	const QUrl url(m_release.assetUrl);
	if (!downloadAllowed(url, m_testFeed))
		return fail("the download address is not https");
	QDir().mkpath(workDir());
	QDir(workDir() + "/unzipped").removeRecursively();
	m_zip.setFileName(workDir() + "/" + kAssetName);
	if (!m_zip.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return fail("cannot write to the temp folder (" + QDir::toNativeSeparators(workDir()) + ")");
	m_hash.reset();
	m_received = 0;
	m_lastPercent = -1;
	m_redirectRefused.clear();
	m_writeFailed = false;
	m_setupPath.clear();
	m_setupSha.clear(); // a Setup checked for an earlier try is never handed to the helper
	blog(LOG_INFO, "%s downloading %s (%lld bytes)", kLog, url.toString().toUtf8().constData(), static_cast<long long>(m_release.assetSize));
	setState(State::Downloading, "Downloading update " + m_release.version + ": 0%");

	QNetworkRequest req{url};
	req.setRawHeader("Accept", "application/octet-stream");
	req.setRawHeader("User-Agent", userAgent());
	// Each redirect is checked (GitHub sends the file from another host): https only.
	req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::UserVerifiedRedirectPolicy);
	req.setMaximumRedirectsAllowed(5);
	req.setTransferTimeout(60000);
	QNetworkReply *reply = m_net.get(req);
	m_dlReply = reply;
	connect(reply, &QNetworkReply::redirected, this, [this, reply](const QUrl &to) {
		if (downloadAllowed(to, m_testFeed)) {
			emit reply->redirectAllowed();
			return;
		}
		blog(LOG_WARNING, "%s redirect refused: %s", kLog, to.toString().toUtf8().constData());
		m_redirectRefused = to.scheme() + "://" + to.host();
		reply->abort();
	});
	connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
		const QByteArray chunk = reply->readAll();
		m_received += chunk.size();
		if (m_received > m_release.assetSize) {
			reply->abort();
			return;
		}
		if (m_zip.write(chunk) != chunk.size()) {
			m_writeFailed = true;
			reply->abort();
			return;
		}
		m_hash.addData(chunk);
		const int pc = int(m_received * 100 / qMax<qint64>(1, m_release.assetSize));
		if (pc != m_lastPercent) {
			m_lastPercent = pc;
			setState(State::Downloading, "Downloading update " + m_release.version + ": " + QString::number(pc) + "%");
		}
	});
	connect(reply, &QNetworkReply::finished, this, &Updater::onDownloadFinished);
}

void Updater::onDownloadFinished()
{
	QNetworkReply *reply = m_dlReply;
	m_dlReply = nullptr;
	if (!reply)
		return;
	reply->deleteLater();
	if (m_shutdown) {
		m_zip.close(); // OBS is exiting: leave the half download, the next check removes it
		return;
	}
	const QByteArray rest = reply->readAll();
	if (!rest.isEmpty() && m_received + rest.size() <= m_release.assetSize) {
		m_received += rest.size();
		m_writeFailed = m_writeFailed || m_zip.write(rest) != rest.size();
		m_hash.addData(rest);
	}
	m_zip.close();
	const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
	if (m_received > m_release.assetSize)
		return fail("the download is bigger than GitHub says it is, so it was thrown away");
	if (m_writeFailed)
		return fail("the download could not be written to the temp folder (is the disk full?)");
	if (!m_redirectRefused.isEmpty())
		return fail("the download was sent to " + m_redirectRefused + ", which is not https, so it was stopped");
	if (reply->error() != QNetworkReply::NoError)
		return fail("the download failed (" + reply->errorString() + ")");
	if (status != 200)
		return fail("the download failed (HTTP " + QString::number(status) + ")");
	if (m_received != m_release.assetSize)
		return fail("the download stopped early (" + QString::number(m_received) + " of " + QString::number(m_release.assetSize) + " bytes)");
	const QString got = QString::fromLatin1(m_hash.result().toHex());
	if (got != m_release.sha256) {
		blog(LOG_WARNING, "%s checksum mismatch: got sha256 %s, GitHub says %s", kLog, got.toUtf8().constData(), m_release.sha256.toUtf8().constData());
		QFile::remove(m_zip.fileName());
		return fail("the download does not match the SHA-256 that GitHub publishes for it, so it was thrown away");
	}
	blog(LOG_INFO, "%s zip verified, sha256 %s matches GitHub", kLog, got.toUtf8().constData());
	unpack();
}

void Updater::unpack()
{
	setState(State::Checking, "Checking update " + m_release.version);
	// The hash above was taken as the bytes arrived. Read the file back from disk too, right before tar reads it.
	if (sha256File(m_zip.fileName()) != m_release.sha256) {
		QFile::remove(m_zip.fileName());
		return fail("the downloaded file changed on disk after it was checked, so it was thrown away");
	}
	const QString out = workDir() + "/unzipped";
	QDir(out).removeRecursively();
	QDir().mkpath(out);
	auto *tar = new QProcess(this);
	m_tar = tar;
	tar->setProgram(qEnvironmentVariable("SystemRoot", "C:\\Windows") + "\\System32\\tar.exe");
	// only the one Setup member is extracted, under a fresh folder (tar refuses absolute and .. paths by default)
	tar->setArguments({"-x", "-f", QDir::toNativeSeparators(m_zip.fileName()), "-C", QDir::toNativeSeparators(out), zipMember(m_release.version)});
	m_tarTimedOut = false;
	connect(tar, &QProcess::finished, this, [this, tar](int code, QProcess::ExitStatus st) {
		tar->deleteLater();
		if (m_shutdown)
			return;
		if (m_tarTimedOut)
			return fail("unpacking the zip took longer than a minute, so it was stopped");
		onUnpacked(st == QProcess::NormalExit ? code : -1);
	});
	connect(tar, &QProcess::errorOccurred, this, [this, tar](QProcess::ProcessError e) {
		if (e != QProcess::FailedToStart)
			return;
		tar->deleteLater();
		fail("Windows could not unpack the zip (tar.exe did not start)");
	});
	tar->start();
	QTimer::singleShot(kUnpackTimeoutMs, tar, [this, tar] { // tied to tar: gone with it when it has finished
		if (tar->state() == QProcess::NotRunning)
			return;
		m_tarTimedOut = true;
		tar->kill();
	});
}

void Updater::onUnpacked(int exitCode)
{
	const QString setup = workDir() + "/unzipped/" + zipMember(m_release.version);
	if (exitCode != 0 || !QFileInfo::exists(setup))
		return fail("the zip holds no " + setupFileName(m_release.version));
	const QString fv = fileVersion(setup);
	if (fv != setupFileVersion(m_release.version))
		return fail("the Setup in the zip says version " + (fv.isEmpty() ? QString("unknown") : fv) + ", not " + m_release.version);
	m_setupPath = setup;
	m_setupSha = sha256File(setup); // the helper hashes the file again right before it runs it, and refuses another file
	blog(LOG_INFO, "%s Setup %s unpacked and checked (file version %s, sha256 %s)", kLog, setupFileName(m_release.version).toUtf8().constData(),
	     fv.toUtf8().constData(), m_setupSha.toUtf8().constData());
	confirm();
}

void Updater::confirm()
{
	if (refuseWhileOnAir(m_parent, "before closing")) { // streaming may have started during the download
		setState(State::Available, "Update " + m_release.version + " available");
		return;
	}
	setState(State::Confirming, "Update " + m_release.version + " is ready to install");
	const Target t = targetFromDll(pluginDllPath(), qEnvironmentVariable("ProgramData"));
	const bool perUser =
		perUserInstall(QSettings("HKEY_CURRENT_USER\\" + QString(kUninstallKey), QSettings::NativeFormat).value("Inno Setup: App Path").toString(), t);
	QString notes = m_release.notes.trimmed();
	if (notes.size() > 1200)
		notes = notes.left(1200) + " ...";
	QString text = "EVO TV Playout " + m_release.version + " is downloaded and checked.\n\n" +
		       "OBS will close, the update installs, and OBS opens again by itself (about a minute). Your schedule, settings and "
		       "playout keys are kept.";
	if (!perUser)
		text += "\n\nWindows will ask for permission to install: press Yes.";
	if (!notes.isEmpty())
		text += "\n\nWhat is new:\n" + notes;
	auto *box = new QMessageBox(QMessageBox::Question, "EVO TV Playout update", text, QMessageBox::NoButton, m_parent);
	box->setTextFormat(Qt::PlainText); // the release text is shown as written, never as HTML
	QAbstractButton *go = box->addButton("Install and restart OBS", QMessageBox::AcceptRole);
	box->addButton("Not now", QMessageBox::RejectRole);
	box->setAttribute(Qt::WA_DeleteOnClose);
	box->setWindowModality(Qt::NonModal);
	connect(box, &QMessageBox::finished, this, [this, box, go](int) {
		if (m_shutdown)
			return;
		if (box->clickedButton() == go) {
			launchHelper();
		} else {
			blog(LOG_INFO, "%s %s: not now", kLog, m_release.version.toUtf8().constData());
			setState(State::Available, "Update " + m_release.version + " available");
		}
	});
	box->open();
}

void Updater::launchHelper()
{
	if (m_state != State::Confirming || m_setupSha.isEmpty())
		return; // only from the open question, once: never a second helper
	if (refuseWhileOnAir(m_parent, "on install")) {
		setState(State::Available, "Update " + m_release.version + " available");
		return;
	}
	const Target t = targetFromDll(pluginDllPath(), qEnvironmentVariable("ProgramData"));
	if (!t.valid)
		return fail("this copy of the plugin was not put in place by Setup, so it cannot update itself");
	const QString appPath = QSettings("HKEY_CURRENT_USER\\" + QString(kUninstallKey), QSettings::NativeFormat).value("Inno Setup: App Path").toString();
	const bool perUser = perUserInstall(appPath, t);
	const QString helperSrc = moduleFile(kHelperName);
	const QString helper = workDir() + "/" + kHelperName;
	QFile::remove(helper);
	if (helperSrc.isEmpty() || !QFile::copy(helperSrc, helper))
		return fail("could not copy " + QString(kHelperName) + " to the temp folder");
	HelperJob j;
	j.pid = QCoreApplication::applicationPid();
	j.resultFile = m_configDir + "/" + kResultName;
	j.from = PLUGIN_VERSION;
	j.to = m_release.version;
	j.setupExe = m_setupPath;
	j.setupSha256 = m_setupSha;
	j.setupLog = workDir() + "/setup.log";
	j.obsExe = QCoreApplication::applicationFilePath();
	j.helperLog = workDir() + "/helper.log";
	j.setupArgs = setupArgs(t, perUser, j.setupLog);
	j.obsArgs = relaunchArgs(QCoreApplication::arguments());
	QFile::remove(j.resultFile);
	QFile::remove(j.setupLog);
	qint64 helperPid = 0;
	// The helper must not inherit OBS's handles: it held obs-websocket's listening socket open, so OBS could not finish
	// exiting while the helper waited for it to exit (both waited 10 minutes, found by tools/update-test.mjs).
	QProcess launcher;
	launcher.setProgram(helper);
	launcher.setArguments(helperArgs(j));
	launcher.setWorkingDirectory(workDir());
#ifdef Q_OS_WIN
	launcher.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
		a->inheritHandles = false;
		if (a->startupInfo)
			a->startupInfo->dwFlags &= ~STARTF_USESTDHANDLES;
	});
#endif
	if (!launcher.startDetached(&helperPid))
		return fail("the update helper did not start");
	m_helperClock.start();
	m_closeStuck = false;
	blog(LOG_INFO, "%s helper started (pid %lld): %s to %s, %s, %s; closing OBS", kLog, static_cast<long long>(helperPid), PLUGIN_VERSION,
	     m_release.version.toUtf8().constData(), t.obsFolder ? ("OBS folder " + t.obsRoot).toUtf8().constData() : "standard install",
	     perUser ? "per user" : "all users");
	setState(State::Closing, "Closing OBS to install " + m_release.version + ". It opens again by itself.");
	closeObs();
	// Still open after 30 s: its close was cancelled (for example a question OBS asked). The helper waits 10 minutes.
	QTimer::singleShot(30000, this, [this] {
		if (m_shutdown || m_state != State::Closing)
			return;
		m_closeStuck = true;
		setState(State::Closing, "OBS did not close, so update " + m_release.version +
						 " has not started. Close OBS within 10 minutes and it installs, or press Install update to close it now.");
	});
	QTimer::singleShot(10 * 60 * 1000 + 30000, this, &Updater::onCloseTimeout);
}

void Updater::closeObs()
{
	QTimer::singleShot(300, this, [] {
		if (auto *w = static_cast<QMainWindow *>(obs_frontend_get_main_window()))
			QMetaObject::invokeMethod(w, "close", Qt::QueuedConnection);
	});
}

// The helper has given up waiting (it wrote "OBS did not close" and installed nothing): offer the update again.
void Updater::onCloseTimeout()
{
	if (m_shutdown || m_state != State::Closing)
		return;
	QFile::remove(m_configDir + "/" + kResultName); // this session already knows; the next start must not report it again
	m_closeStuck = false;
	blog(LOG_WARNING, "%s not installed: OBS did not close within 10 minutes", kLog);
	setState(State::Failed, "Update " + m_release.version + " not installed: OBS did not close within 10 minutes. Press Install update to try again.");
}

void Updater::readLastResult()
{
	const QString f = m_configDir + "/" + kResultName;
	QFile file(f);
	if (!file.exists() || !file.open(QIODevice::ReadOnly))
		return;
	const Result r = parseResult(file.readAll());
	file.close();
	QFile::remove(f);
	bool good = false;
	const QString line = resultLine(r, PLUGIN_VERSION, &good);
	if (line.isEmpty())
		return;
	blog(good ? LOG_INFO : LOG_WARNING, "%s result: %s (from %s, Setup exit %d, Setup log %s)", kLog, line.toUtf8().constData(),
	     r.from.toUtf8().constData(), r.setupExit, r.setupLog.toUtf8().constData());
	m_state = good ? State::Updated : State::Failed;
	m_text = line;
	if (good && parseVersion(r.to).valid()) {
		// installed: the 40 MB zip and the unpacked Setup are not needed any more (the Setup and helper logs stay)
		const QString done = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/evotv-playout-update/" + r.to;
		QFile::remove(done + "/" + kAssetName);
		QDir(done + "/unzipped").removeRecursively();
	}
}
