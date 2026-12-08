// Plain executable tests for the Install update button's rules (src/update-core.cpp): the release feed, versions, the
// test feed and download address rules, the install target, the Setup and relaunch arguments, the helper's result
// file. Exit code 0 means all passed.
#include "../src/update-core.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

using namespace Update;

static int g_pass = 0, g_fail = 0;
#define CHECK(cond)                                                                      \
	do {                                                                             \
		if (cond) {                                                              \
			++g_pass;                                                        \
		} else {                                                                 \
			++g_fail;                                                        \
			std::printf("FAIL line %d: %s\n", __LINE__, #cond);              \
		}                                                                        \
	} while (0)

static const QString kHex = "2da98e340a4a014be54164029cd8b7e140d3838dc9e8bbc3334a947b660f0f85";

// GitHub's answer for releases/latest, as seen for v0.3.1 on 8 December 2026 (trimmed to the fields that matter).
static QJsonObject feed(const QString &tag = "v0.4.1", const QString &digest = "sha256:" + kHex, const QString &asset = "EVO.TV.Playout.zip",
			double size = 39531822)
{
	QJsonObject a;
	a["name"] = asset;
	a["size"] = size;
	a["digest"] = digest;
	a["browser_download_url"] = "https://github.com/Layott/evotv-obs-playout/releases/download/" + tag + "/" + asset;
	QJsonObject src; // the source archive GitHub lists is not an asset; a second, unrelated asset must be skipped
	src["name"] = "notes.txt";
	src["size"] = 12;
	src["digest"] = "sha256:" + QString(64, 'a');
	src["browser_download_url"] = "https://example.test/notes.txt";
	QJsonObject o;
	o["tag_name"] = tag;
	o["name"] = "EVO TV Playout " + tag.mid(1);
	o["body"] = "Fixed since 0.3.0: https works inside OBS.";
	o["draft"] = false;
	o["prerelease"] = false;
	o["assets"] = QJsonArray{src, a};
	return o;
}
static QByteArray js(const QJsonObject &o)
{
	return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

static void testVersions()
{
	CHECK(parseVersion("v0.4.1").text() == "0.4.1");
	CHECK(parseVersion("0.4.1").text() == "0.4.1");
	CHECK(parseVersion(" v10.20.30 ").text() == "10.20.30");
	CHECK(!parseVersion("v0.4").valid());
	CHECK(!parseVersion("v0.4.1.2").valid());
	CHECK(!parseVersion("v0.4.1-beta").valid());
	CHECK(!parseVersion("latest").valid());
	CHECK(!parseVersion("").valid());
	CHECK(compare(parseVersion("0.4.1"), parseVersion("0.4.0")) == 1);
	CHECK(compare(parseVersion("0.4.0"), parseVersion("0.4.1")) == -1);
	CHECK(compare(parseVersion("0.10.0"), parseVersion("0.9.9")) == 1); // numbers, not text
	CHECK(compare(parseVersion("1.0.0"), parseVersion("0.99.99")) == 1);
	CHECK(compare(parseVersion("0.3.1"), parseVersion("v0.3.1")) == 0);
	CHECK(compare(parseVersion("junk"), parseVersion("0.0.1")) == -1); // an unreadable tag is never "newer"
	CHECK(compare(parseVersion("0.0.1"), parseVersion("junk")) == 1);
}

static void testFeed()
{
	Release r;
	QString why;
	CHECK(parseRelease(js(feed()), &r, &why));
	CHECK(r.tag == "v0.4.1" && r.version == "0.4.1");
	CHECK(r.sha256 == kHex);
	CHECK(r.assetSize == 39531822);
	CHECK(r.assetUrl.endsWith("/releases/download/v0.4.1/EVO.TV.Playout.zip"));
	CHECK(r.notes.startsWith("Fixed since"));
	// upper case hex is accepted and kept lower case
	CHECK(parseRelease(js(feed("v0.4.1", "sha256:" + kHex.toUpper())), &r, &why) && r.sha256 == kHex);
	// the name with spaces (an upload GitHub did not rename) is the same file
	CHECK(parseRelease(js(feed("v0.4.1", "sha256:" + kHex, "EVO TV Playout.zip")), &r, &why));

	why.clear();
	CHECK(!parseRelease(js(feed("v0.4.1", "")), &r, &why) && why.contains("SHA-256"));
	CHECK(!parseRelease(js(feed("v0.4.1", "sha1:" + QString(40, 'a'))), &r, &why));
	CHECK(!parseRelease(js(feed("v0.4.1", "sha256:" + kHex.left(63))), &r, &why));
	CHECK(!parseRelease(js(feed("v0.4.1", "sha256:" + kHex + "0")), &r, &why));
	CHECK(!parseRelease(js(feed("v0.4.1", "sha256:" + QString(64, 'g'))), &r, &why));
	CHECK(!parseRelease(js(feed("v0.4.1", "sha256:" + kHex, "Other.zip")), &r, &why) && why.contains("has no"));
	CHECK(!parseRelease(js(feed("nightly")), &r, &why) && why.contains("not a version"));
	CHECK(!parseRelease(js(feed("v0.4.1", "sha256:" + kHex, "EVO.TV.Playout.zip", 0)), &r, &why));
	CHECK(!parseRelease(js(feed("v0.4.1", "sha256:" + kHex, "EVO.TV.Playout.zip", double(kMaxZipBytes) + 1)), &r, &why));
	QJsonObject d = feed();
	d["draft"] = true;
	CHECK(!parseRelease(js(d), &r, &why));
	QJsonObject p = feed();
	p["prerelease"] = true;
	CHECK(!parseRelease(js(p), &r, &why));
	CHECK(!parseRelease("<html>rate limited</html>", &r, &why) && why.contains("JSON"));
	CHECK(!parseRelease("[]", &r, &why));
	QJsonObject noUrl = feed();
	QJsonArray as = noUrl["assets"].toArray();
	QJsonObject a1 = as[1].toObject();
	a1["browser_download_url"] = "";
	as[1] = a1;
	noUrl["assets"] = as;
	CHECK(!parseRelease(js(noUrl), &r, &why));
	// a refused feed leaves the output untouched
	Release keep;
	keep.version = "untouched";
	CHECK(!parseRelease(js(feed("v0.4.1", "")), &keep, &why) && keep.version == "untouched");
}

static void testAddresses()
{
	bool test = true;
	QString ignored;
	CHECK(feedUrl("", &test) == kFeedUrl && !test);
	CHECK(feedUrl("http://127.0.0.1:8123/releases/latest", &test) == "http://127.0.0.1:8123/releases/latest" && test);
	CHECK(feedUrl("http://localhost:8123/x", &test).startsWith("http://localhost") && test);
	CHECK(feedUrl("http://[::1]:8123/x", &test).contains("::1") && test);
	CHECK(feedUrl("https://evil.example/releases/latest", &test, &ignored) == kFeedUrl && !test && ignored.contains("evil"));
	CHECK(feedUrl("http://10.0.0.5/x", &test) == kFeedUrl && !test);
	CHECK(feedUrl("http://127.0.0.1.evil.example/x", &test) == kFeedUrl && !test);
	CHECK(feedUrl("file:///C:/x.json", &test) == kFeedUrl && !test);
	CHECK(QUrl(kFeedUrl).scheme() == "https");

	CHECK(downloadAllowed(QUrl("https://github.com/Layott/evotv-obs-playout/releases/download/v0.4.1/EVO.TV.Playout.zip"), false));
	CHECK(downloadAllowed(QUrl("https://release-assets.githubusercontent.com/x"), false));
	CHECK(!downloadAllowed(QUrl("http://github.com/x"), false)); // never plain http for the real feed
	CHECK(!downloadAllowed(QUrl("http://127.0.0.1:8123/x"), false));
	CHECK(downloadAllowed(QUrl("http://127.0.0.1:8123/x"), true));
	CHECK(!downloadAllowed(QUrl("http://example.test/x"), true)); // a test feed cannot send the download elsewhere over http
	CHECK(downloadAllowed(QUrl("https://example.test/x"), true));
	CHECK(!downloadAllowed(QUrl("ftp://127.0.0.1/x"), true));
	CHECK(!downloadAllowed(QUrl(""), true));
}

static void testTarget()
{
	const QString pd = "C:\\ProgramData";
	Target t = targetFromDll("C:\\ProgramData\\obs-studio\\plugins\\evotv-playout\\bin\\64bit\\evotv-playout.dll", pd);
	CHECK(t.valid && !t.obsFolder && t.obsRoot.isEmpty());
	CHECK(t.appFolder == "C:\\ProgramData\\obs-studio\\plugins\\evotv-playout");
	CHECK(targetFromDll("c:/programdata/OBS-STUDIO/plugins/evotv-playout/bin/64bit/EVOTV-PLAYOUT.DLL", pd).valid);
	// the same layout outside ProgramData is not where Setup installs: refused
	CHECK(!targetFromDll("C:\\Users\\op\\AppData\\Roaming\\obs-studio\\plugins\\evotv-playout\\bin\\64bit\\evotv-playout.dll", pd).valid);
	Target f = targetFromDll("D:\\OBS Portable\\obs-plugins\\64bit\\evotv-playout.dll", pd);
	CHECK(f.valid && f.obsFolder);
	CHECK(f.obsRoot == "D:\\OBS Portable");
	CHECK(f.appFolder == "D:\\OBS Portable\\obs-plugins\\evotv-playout");
	Target pf = targetFromDll("C:/Program Files/obs-studio/obs-plugins/64bit/evotv-playout.dll", pd);
	CHECK(pf.valid && pf.obsFolder && pf.obsRoot == "C:\\Program Files\\obs-studio");
	CHECK(!targetFromDll("D:\\somewhere\\evotv-playout.dll", pd).valid);
	// OBS gives a portable plugin's path relative to bin\64bit: never a target (it once made the target "..\..")
	CHECK(!targetFromDll("../../obs-plugins/64bit/evotv-playout.dll", pd).valid);
	CHECK(!targetFromDll("D:\\OBS\\bin\\64bit\\..\\..\\obs-plugins\\64bit\\evotv-playout.dll", pd).valid);
	CHECK(!targetFromDll("D:\\OBS\\obs-plugins\\64bit\\other.dll", pd).valid);
	CHECK(!targetFromDll("", pd).valid);

	// the per user uninstall entry decides /CURRENTUSER, only when it is this folder's
	CHECK(perUserInstall("D:\\OBS Portable\\obs-plugins\\evotv-playout", f));
	CHECK(perUserInstall("d:/obs portable/obs-plugins/evotv-playout/", f));
	CHECK(!perUserInstall("E:\\Other OBS\\obs-plugins\\evotv-playout", f));
	CHECK(!perUserInstall("", f));
	CHECK(!perUserInstall("C:\\ProgramData\\obs-studio\\plugins\\evotv-playout", f));
	CHECK(perUserInstall("C:\\ProgramData\\obs-studio\\plugins\\evotv-playout", t));
	CHECK(!perUserInstall("x", Target{}));

	const QStringList folderUser = setupArgs(f, true, "C:\\T\\setup.log");
	CHECK(folderUser.contains("/VERYSILENT") && folderUser.contains("/SUPPRESSMSGBOXES") && folderUser.contains("/NORESTART"));
	CHECK(folderUser.contains("/CURRENTUSER") && !folderUser.contains("/ALLUSERS"));
	CHECK(folderUser.contains("/OBSDIR=D:\\OBS Portable"));
	CHECK(folderUser.contains("/LOG=C:\\T\\setup.log"));
	const QStringList standardAdmin = setupArgs(t, false, "C:/T/setup.log");
	CHECK(standardAdmin.contains("/ALLUSERS") && !standardAdmin.contains("/CURRENTUSER"));
	CHECK(standardAdmin.filter("/OBSDIR").isEmpty()); // the standard install never names a folder
	CHECK(standardAdmin.contains("/LOG=C:\\T\\setup.log"));

	const QStringList re = relaunchArgs({"C:/OBS/bin/64bit/obs64.exe", "--portable", "--startstreaming", "--multi", "--STARTRECORDING",
					     "--profile", "EVO TV", "--startvirtualcam", "--startreplaybuffer", "--disable-shutdown-check"});
	CHECK(re == QStringList({"--portable", "--multi", "--profile", "EVO TV", "--disable-shutdown-check"}));
	CHECK(relaunchArgs({"obs64.exe"}).isEmpty());
	CHECK(relaunchArgs({}).isEmpty());

	CHECK(setupFileName("0.4.1") == "EVO TV Playout Setup 0.4.1.exe");
	CHECK(zipMember("0.4.1") == "EVO TV Playout/EVO TV Playout Setup 0.4.1.exe");
	CHECK(setupFileVersion("0.4.1") == "0.4.1.0");
}

static void testResult()
{
	const Result ok = parseResult("result=ok\r\nfrom=0.4.0\r\nto=0.4.1\r\nexit=0\r\nsetupLog=C:\\T\\setup.log\r\n");
	CHECK(ok.present && ok.helperOk && ok.from == "0.4.0" && ok.to == "0.4.1" && ok.setupExit == 0);
	CHECK(ok.setupLog == "C:\\T\\setup.log");
	bool good = false;
	CHECK(resultLine(ok, "0.4.1", &good) == "Updated to 0.4.1" && good);
	CHECK(resultLine(ok, "0.4.0", &good).contains("did not take effect") && !good); // exit 0 but the old dll loaded
	const Result bad = parseResult("result=fail\nfrom=0.4.0\nto=0.4.1\nexit=2\nmessage=Setup was cancelled or Windows permission was refused\n");
	CHECK(bad.present && !bad.helperOk && bad.setupExit == 2);
	const QString line = resultLine(bad, "0.4.0", &good);
	CHECK(!good && line.contains("did not install") && line.contains("permission") && line.contains("exit code 2"));
	const Result noObs = parseResult("result=fail\nto=0.4.1\nmessage=OBS did not close\n");
	CHECK(resultLine(noObs, "0.4.0", &good) == "The update to 0.4.1 did not install: OBS did not close" && !good);
	CHECK(!parseResult("").present);
	CHECK(!parseResult("garbage without equals\n").present);
	CHECK(resultLine(parseResult(""), "0.4.0", &good).isEmpty() && !good);
	CHECK(parseResult("message=a=b\n").message == "a=b"); // only the first = splits
}

static void testHelperArgs()
{
	HelperJob j;
	j.pid = 4242;
	j.resultFile = "C:/cfg/update-result.txt";
	j.from = "0.4.0";
	j.to = "0.4.1";
	j.setupExe = "C:/T/EVO TV Playout Setup 0.4.1.exe";
	j.setupSha256 = kHex;
	j.setupLog = "C:/T/setup.log";
	j.obsExe = "D:/OBS Portable/bin/64bit/obs64.exe";
	j.helperLog = "C:/T/helper.log";
	j.setupArgs = {"/VERYSILENT", "/OBSDIR=D:\\OBS Portable"};
	j.obsArgs = {"--portable", "--profile", "EVO TV"};
	const QStringList a = helperArgs(j);
	CHECK(a.indexOf("--pid") >= 0 && a[a.indexOf("--pid") + 1] == "4242");
	CHECK(a[a.indexOf("--setup") + 1] == "C:\\T\\EVO TV Playout Setup 0.4.1.exe");
	CHECK(a.indexOf("--setup-sha256") >= 0 && a[a.indexOf("--setup-sha256") + 1] == kHex); // the helper checks the Setup again
	CHECK(a[a.indexOf("--obs") + 1] == "D:\\OBS Portable\\bin\\64bit\\obs64.exe");
	CHECK(a.count("--setup-arg") == 2 && a.count("--obs-arg") == 3);
	// each value follows its own flag, so a value that starts with -- (an OBS switch) is never read as a flag
	const int first = a.indexOf("--obs-arg");
	CHECK(a[first + 1] == "--portable" && a[first + 3] == "--profile" && a[first + 5] == "EVO TV");
	CHECK(a.size() % 2 == 0);
}

int main(int argc, char **argv)
{
	QCoreApplication app(argc, argv);
	testVersions();
	testFeed();
	testAddresses();
	testTarget();
	testResult();
	testHelperArgs();
	std::printf("%s update-unit %d passed, %d failed\n", g_fail ? "FAIL" : "OK", g_pass, g_fail);
	return g_fail ? 1 : 0;
}
