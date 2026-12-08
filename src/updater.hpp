#pragma once
// The Install update button (inbox 16, owner 8 December 2026: "ADD THE INSTALL UPDATE BUTTON", never automatic).
// Asks GitHub for the latest release at OBS start and every 24 h. When it is newer than this plugin the dock shows
// "Update x.y.z available" and an Install update button. Pressing it downloads the release zip, checks its SHA-256
// against the digest GitHub publishes for it, unpacks the Setup and, after the operator agrees, starts the helper
// (evotv-playout-updater.exe) and closes OBS. The helper installs and reopens OBS. Refused while streaming or
// recording. The rules live in update-core.cpp.
#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QElapsedTimer>
#include <QTimer>

#include "update-core.hpp"

class QNetworkReply;
class QWidget;

class Updater : public QObject {
	Q_OBJECT
public:
	// Confirming: the "Install and restart OBS" question is open. Closing: the helper waits for OBS to close.
	enum class State { Quiet, Available, Downloading, Checking, Confirming, Closing, Failed, Updated };
	// configDir: the plugin's settings folder (the helper writes update-result.txt there).
	explicit Updater(const QString &configDir, QObject *parent = nullptr);
	void start();      // first check shortly after OBS has loaded, then every 24 h
	void checkNow();   // ask the feed
	void install(QWidget *parent); // the Install update button
	void shutdown();   // OBS is exiting: stop the network and the unpacking

	State state() const { return m_state; }
	QString text() const { return m_text; } // the dock line, empty when there is nothing to say
	bool warn() const { return m_state == State::Failed; }
	bool buttonShown() const;
	bool buttonEnabled() const;
	QString availableVersion() const { return m_release.version; }

signals:
	void changed();

private:
	void setState(State s, const QString &text);
	void fail(const QString &why);
	void onFeed(QNetworkReply *reply);
	void startDownload();
	void onDownloadFinished();
	void unpack();
	void onUnpacked(int exitCode);
	void confirm();
	void launchHelper();
	void readLastResult();
	QString workDir() const;
	bool refuseWhileOnAir(QWidget *parent, const QString &when);

	QString m_configDir;
	QString m_feed;
	bool m_testFeed = false;
	QNetworkAccessManager m_net;
	QTimer m_timer;
	QPointer<QNetworkReply> m_feedReply, m_dlReply;
	QPointer<QProcess> m_tar;
	QPointer<QWidget> m_parent;
	QFile m_zip;
	QCryptographicHash m_hash{QCryptographicHash::Sha256};
	qint64 m_received = 0;
	int m_lastPercent = -1;
	Update::Release m_release;
	QString m_setupPath;
	QString m_redirectRefused; // a redirect to a non https address stopped the download
	QString m_setupSha;        // SHA-256 of the unpacked Setup: the helper checks it again right before it runs it
	QElapsedTimer m_helperClock; // since the helper started (it waits at most 10 minutes for OBS to close)
	bool m_closeStuck = false;   // OBS was asked to close and is still open (its close was cancelled)
	bool m_writeFailed = false;  // the download could not be written to the temp folder
	bool m_tarTimedOut = false;  // tar.exe did not finish within kUnpackTimeoutMs
	void closeObs();
	void onCloseTimeout();
	State m_state = State::Quiet;
	QString m_text;
	bool m_shutdown = false;
	int m_checks = 0;
};
