#include "update-core.hpp"

#include <QDir>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace Update {

Version parseVersion(const QString &s)
{
	static const QRegularExpression re("^v?(\\d{1,4})\\.(\\d{1,4})\\.(\\d{1,4})$");
	const QRegularExpressionMatch m = re.match(s.trimmed());
	Version v;
	if (!m.hasMatch())
		return v;
	v.major = m.captured(1).toInt();
	v.minor = m.captured(2).toInt();
	v.patch = m.captured(3).toInt();
	return v;
}

int compare(const Version &a, const Version &b)
{
	if (!a.valid() || !b.valid())
		return a.valid() == b.valid() ? 0 : (a.valid() ? 1 : -1);
	if (a.major != b.major)
		return a.major < b.major ? -1 : 1;
	if (a.minor != b.minor)
		return a.minor < b.minor ? -1 : 1;
	if (a.patch != b.patch)
		return a.patch < b.patch ? -1 : 1;
	return 0;
}

bool parseRelease(const QByteArray &json, Release *out, QString *why)
{
	auto no = [why](const QString &m) {
		if (why)
			*why = m;
		return false;
	};
	QJsonParseError pe{};
	const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
	if (pe.error != QJsonParseError::NoError || !doc.isObject())
		return no("the release feed did not answer with JSON");
	const QJsonObject o = doc.object();
	if (o.value("draft").toBool() || o.value("prerelease").toBool())
		return no("the latest release is a draft or a pre-release");
	const QString tag = o.value("tag_name").toString();
	const Version v = parseVersion(tag);
	if (!v.valid())
		return no("the latest release tag \"" + tag.left(40) + "\" is not a version");
	QJsonObject asset;
	for (const QJsonValue &a : o.value("assets").toArray()) {
		const QString n = a.toObject().value("name").toString();
		if (n == kAssetName || n == kAssetNameSpaces) {
			asset = a.toObject();
			break;
		}
	}
	if (asset.isEmpty())
		return no("release " + tag + " has no " + QString(kAssetName));
	const QString digest = asset.value("digest").toString();
	static const QRegularExpression hex("^sha256:([0-9a-fA-F]{64})$");
	const QRegularExpressionMatch dm = hex.match(digest);
	if (!dm.hasMatch())
		return no("GitHub publishes no SHA-256 for release " + tag + ", so it cannot be checked");
	const qint64 size = qint64(asset.value("size").toDouble());
	if (size <= 0 || size > kMaxZipBytes)
		return no("release " + tag + " has a zip of an unexpected size (" + QString::number(size) + " bytes)");
	const QUrl url(asset.value("browser_download_url").toString());
	if (!url.isValid() || url.host().isEmpty())
		return no("release " + tag + " has no download address");
	if (out) {
		out->tag = tag;
		out->version = v.text();
		out->name = o.value("name").toString();
		out->notes = o.value("body").toString();
		out->assetUrl = url.toString();
		out->assetSize = size;
		out->sha256 = dm.captured(1).toLower();
	}
	return true;
}

bool isLoopback(const QUrl &u)
{
	const QString h = u.host().toLower();
	if (h == "localhost")
		return true;
	QHostAddress a;
	return a.setAddress(h) && a.isLoopback();
}

QString feedUrl(const QString &envValue, bool *testFeed, QString *ignored)
{
	if (testFeed)
		*testFeed = false;
	if (!envValue.trimmed().isEmpty()) {
		const QUrl u(envValue.trimmed());
		if (u.isValid() && (u.scheme() == "http" || u.scheme() == "https") && isLoopback(u)) {
			if (testFeed)
				*testFeed = true;
			return u.toString();
		}
		if (ignored)
			*ignored = envValue.trimmed();
	}
	return QString(kFeedUrl);
}

bool downloadAllowed(const QUrl &u, bool testFeed)
{
	if (!u.isValid() || u.host().isEmpty())
		return false;
	if (u.scheme() == "https")
		return true;
	return testFeed && u.scheme() == "http" && isLoopback(u);
}

static QString normDir(const QString &p)
{
	QString s = QDir::fromNativeSeparators(p.trimmed());
	while (s.endsWith('/') && s.size() > 3)
		s.chop(1);
	return s;
}

static bool endsWithCi(const QString &s, const QString &tail)
{
	return s.endsWith(tail, Qt::CaseInsensitive);
}

Target targetFromDll(const QString &dllPath, const QString &programData)
{
	Target t;
	const QString f = normDir(dllPath);
	if (!endsWithCi(f, "/evotv-playout.dll") || !QDir::isAbsolutePath(f) || f.contains("/../") || f.startsWith("../"))
		return t;
	const QString dir = f.left(f.lastIndexOf('/'));
	const QString folderTail = "/obs-plugins/64bit";
	const QString standardTail = "/obs-studio/plugins/evotv-playout/bin/64bit";
	if (endsWithCi(dir, folderTail)) {
		const QString root = dir.left(dir.size() - folderTail.size());
		if (root.isEmpty())
			return t;
		t.valid = true;
		t.obsFolder = true;
		t.obsRoot = QDir::toNativeSeparators(root);
		t.appFolder = QDir::toNativeSeparators(root + "/obs-plugins/evotv-playout");
		return t;
	}
	const QString pd = normDir(programData);
	if (!pd.isEmpty() && QString::compare(dir, pd + standardTail, Qt::CaseInsensitive) == 0) {
		t.valid = true;
		t.appFolder = QDir::toNativeSeparators(dir.left(dir.size() - QString("/bin/64bit").size()));
		return t;
	}
	return t;
}

bool perUserInstall(const QString &hkcuAppPath, const Target &t)
{
	if (!t.valid || hkcuAppPath.trimmed().isEmpty())
		return false;
	return QString::compare(normDir(hkcuAppPath), normDir(t.appFolder), Qt::CaseInsensitive) == 0;
}

QStringList setupArgs(const Target &t, bool perUser, const QString &logPath)
{
	QStringList a{"/VERYSILENT", "/SUPPRESSMSGBOXES", "/NORESTART", "/SP-"};
	a << (perUser ? "/CURRENTUSER" : "/ALLUSERS");
	if (t.obsFolder)
		a << "/OBSDIR=" + t.obsRoot;
	if (!logPath.isEmpty())
		a << "/LOG=" + QDir::toNativeSeparators(logPath);
	return a;
}

QStringList relaunchArgs(const QStringList &obsArgs)
{
	static const QStringList drop{"--startstreaming", "--startrecording", "--startvirtualcam", "--startreplaybuffer"};
	QStringList out;
	for (int i = 1; i < obsArgs.size(); ++i) {
		bool skip = false;
		for (const QString &d : drop)
			skip = skip || QString::compare(obsArgs[i], d, Qt::CaseInsensitive) == 0;
		if (!skip)
			out << obsArgs[i];
	}
	return out;
}

QString setupFileName(const QString &version)
{
	return "EVO TV Playout Setup " + version + ".exe";
}

QString zipMember(const QString &version)
{
	return "EVO TV Playout/" + setupFileName(version);
}

QString setupFileVersion(const QString &version)
{
	return version + ".0";
}

Result parseResult(const QByteArray &text)
{
	Result r;
	for (const QByteArray &raw : text.split('\n')) {
		const QString line = QString::fromUtf8(raw).trimmed();
		const int eq = line.indexOf('=');
		if (eq <= 0)
			continue;
		const QString k = line.left(eq).trimmed();
		const QString v = line.mid(eq + 1).trimmed();
		r.present = true;
		if (k == "result")
			r.helperOk = v == "ok";
		else if (k == "from")
			r.from = v;
		else if (k == "to")
			r.to = v;
		else if (k == "exit")
			r.setupExit = v.isEmpty() ? -1 : v.toInt();
		else if (k == "message")
			r.message = v;
		else if (k == "setupLog")
			r.setupLog = v;
	}
	return r;
}

QString resultLine(const Result &r, const QString &runningVersion, bool *good)
{
	if (good)
		*good = false;
	if (!r.present)
		return QString();
	const QString to = r.to.isEmpty() ? QString("the new version") : r.to;
	if (r.helperOk && !r.to.isEmpty() && runningVersion == r.to) {
		if (good)
			*good = true;
		return "Updated to " + r.to;
	}
	if (r.helperOk)
		return "The update to " + to + " did not take effect: this OBS still loaded " + runningVersion;
	QString why = r.message.isEmpty() ? QString("Setup did not finish") : r.message;
	if (r.setupExit >= 0)
		why += " (Setup exit code " + QString::number(r.setupExit) + ")";
	return "The update to " + to + " did not install: " + why;
}

QStringList helperArgs(const HelperJob &j)
{
	QStringList a{"--pid", QString::number(j.pid), "--result", QDir::toNativeSeparators(j.resultFile), "--from", j.from, "--to", j.to,
		      "--setup", QDir::toNativeSeparators(j.setupExe), "--setup-sha256", j.setupSha256, "--setup-log", QDir::toNativeSeparators(j.setupLog), "--obs",
		      QDir::toNativeSeparators(j.obsExe), "--log", QDir::toNativeSeparators(j.helperLog)};
	for (const QString &s : j.setupArgs)
		a << "--setup-arg" << s;
	for (const QString &s : j.obsArgs)
		a << "--obs-arg" << s;
	return a;
}

} // namespace Update
