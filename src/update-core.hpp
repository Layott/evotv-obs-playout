#pragma once
// The rules of the Install update button (inbox 16), with no network, no OBS and no Windows calls, so every rule is
// unit tested (tests/update-tests.cpp). The service that uses them is updater.cpp; the helper that installs is
// helper/updater-helper.cpp.
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace Update {

// Where releases are published. The repository is public, so no key is ever sent.
inline const char *kFeedUrl = "https://api.github.com/repos/Layott/evotv-obs-playout/releases/latest";
// GitHub turns the spaces of "EVO TV Playout.zip" into dots when the file is uploaded; both names are accepted.
inline const char *kAssetName = "EVO.TV.Playout.zip";
inline const char *kAssetNameSpaces = "EVO TV Playout.zip";
inline const char *kHelperName = "evotv-playout-updater.exe";
inline const char *kResultName = "update-result.txt";
// The AppId of the Setup (installer/EVOTVPlayout.iss): Inno Setup keeps its uninstall entry under this name.
inline const char *kUninstallKey = "Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\{6D3F9B52-8C1E-4A7B-B0D4-EC7A51F2A9C3}_is1";
constexpr qint64 kCheckEveryMs = qint64(24) * 3600 * 1000; // owner: "at OBS start and every 24 h"
constexpr qint64 kMaxZipBytes = qint64(300) * 1024 * 1024; // a release zip is about 40 MB; anything far bigger is refused
constexpr qint64 kMaxFeedBytes = qint64(2) * 1024 * 1024;  // GitHub's answer is a few kB; a bigger one is not read
constexpr int kUnpackTimeoutMs = 60000;                       // tar.exe unpacks one 21 MB file in about a second

struct Version {
	int major = -1, minor = 0, patch = 0;
	bool valid() const { return major >= 0; }
	QString text() const { return valid() ? QString("%1.%2.%3").arg(major).arg(minor).arg(patch) : QString(); }
};
// "v0.4.1" or "0.4.1". Anything else (a suffix, four parts, letters) is not valid.
Version parseVersion(const QString &s);
// -1, 0, 1. An invalid version is older than any valid one.
int compare(const Version &a, const Version &b);

struct Release {
	QString tag;     // as published, for example "v0.4.1"
	QString version; // "0.4.1"
	QString name;    // the release title
	QString notes;   // the release text
	QString assetUrl;
	qint64 assetSize = 0;
	QString sha256; // 64 lower case hex characters, from the asset's "digest"
};
// Reads GitHub's "latest release" answer. False, with a plain reason, when it cannot be used: not JSON, a draft or a
// pre-release, a tag that is not a version, no zip asset, no digest or one that is not sha256, a size of 0 or too big.
bool parseRelease(const QByteArray &json, Release *out, QString *why);

// The feed address. EVOTV_UPDATE_FEED replaces it only when it is a loopback address (tests on this PC); anything
// else is ignored, so nobody can point the plugin at another server by setting a variable.
QString feedUrl(const QString &envValue, bool *testFeed, QString *ignored = nullptr);
bool isLoopback(const QUrl &u);
// May the download follow this address (the asset address and each redirect)? https always; plain http only when the
// feed is a loopback test feed and the address is loopback too.
bool downloadAllowed(const QUrl &u, bool testFeed);

// Which OBS the plugin is installed in, read from the plugin's own dll path.
//   <OBS folder>\obs-plugins\64bit\evotv-playout.dll                      an OBS folder (portable or a custom one): /OBSDIR
//   ...\obs-studio\plugins\evotv-playout\bin\64bit\evotv-playout.dll     the standard install (ProgramData)
struct Target {
	bool valid = false;
	bool obsFolder = false;
	QString obsRoot;   // only for an OBS folder, native separators, no trailing separator
	QString appFolder; // where Setup puts the uninstaller ({app} in the .iss), for matching the uninstall entry
};
Target targetFromDll(const QString &dllPath, const QString &programData);
// Setup was run with /CURRENTUSER for this target when the per user uninstall entry points at its folder.
bool perUserInstall(const QString &hkcuAppPath, const Target &t);
QStringList setupArgs(const Target &t, bool perUser, const QString &logPath);
// The arguments OBS was started with, for reopening it: argv[0] dropped, and the --start... switches too (an update
// never starts streaming or recording by itself; it is refused while streaming anyway).
QStringList relaunchArgs(const QStringList &obsArgs);
QString setupFileName(const QString &version);
QString zipMember(const QString &version); // the Setup's path inside the zip
// "0.4.1" -> "0.4.1.0", the Setup's file version (VersionInfoVersion in the .iss)
QString setupFileVersion(const QString &version);

// What the helper wrote after it ran Setup (key=value lines). The plugin reads it once at the next start.
struct Result {
	bool present = false;
	bool helperOk = false; // the helper ran Setup and Setup exited 0
	QString from, to, message, setupLog;
	int setupExit = -1;
};
Result parseResult(const QByteArray &text);
// The line the dock shows after a restart. *good is true only when the helper said so AND the running plugin is the
// new version (a Setup that exited 0 but left the old dll is still a failure).
QString resultLine(const Result &r, const QString &runningVersion, bool *good);

// The helper's arguments, one value per argument (Qt quotes each when it starts the helper).
struct HelperJob {
	qint64 pid = 0;
	QString resultFile, from, to, setupExe, setupLog, obsExe, helperLog;
	QString setupSha256; // the helper hashes the Setup again right before it runs it and refuses any other file
	QStringList setupArgs, obsArgs;
};
QStringList helperArgs(const HelperJob &j);

} // namespace Update
