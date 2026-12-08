#include "startup.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef _WIN32
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>
#endif

namespace StartupShortcut {

static const char *kLinkName = "EVO TV Playout (OBS).lnk";

QString startupDir()
{
	const QString over = qEnvironmentVariable("EVOTV_STARTUP_DIR");
	if (!over.isEmpty())
		return over;
#ifdef _WIN32
	PWSTR p = nullptr;
	QString out;
	if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Startup, 0, nullptr, &p)) && p)
		out = QString::fromWCharArray(p);
	CoTaskMemFree(p);
	return out;
#else
	return QString();
#endif
}

Spec spec(bool startStreaming)
{
	Spec s;
#ifdef _WIN32
	wchar_t buf[MAX_PATH * 4] = {};
	const DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(sizeof(buf) / sizeof(buf[0])));
	s.target = QDir::toNativeSeparators(QString::fromWCharArray(buf, int(n)));
#endif
	s.workDir = QDir::toNativeSeparators(QFileInfo(s.target).absolutePath());
	// --disable-shutdown-check: after a crash OBS would otherwise wait for someone to answer the
	// "run in safe mode" question, and nobody is at the streaming PC.
	s.arguments = startStreaming ? "--startstreaming --disable-shutdown-check" : "--disable-shutdown-check";
	const QString dir = startupDir();
	s.linkPath = dir.isEmpty() ? QString() : QDir::toNativeSeparators(QDir(dir).filePath(kLinkName));
	return s;
}

bool apply(bool enable, bool startStreaming, bool dryRun, QString *what)
{
	const Spec s = spec(startStreaming);
	if (s.linkPath.isEmpty() || s.target.isEmpty()) {
		if (what)
			*what = "no Startup folder or OBS path found";
		return false;
	}
	if (!enable) {
		const bool had = QFile::exists(s.linkPath);
		if (!dryRun && had)
			QFile::remove(s.linkPath);
		if (what)
			*what = QString("%1 startup shortcut %2").arg(dryRun ? "dry run: would remove the" : (had ? "removed the" : "no"),
								    s.linkPath);
		return true;
	}
	if (dryRun) {
		if (what)
			*what = QString("dry run: would write %1 target=\"%2\" arguments=\"%3\" workdir=\"%4\"")
					.arg(s.linkPath, s.target, s.arguments, s.workDir);
		return true;
	}
#ifdef _WIN32
	QDir().mkpath(QFileInfo(s.linkPath).absolutePath());
	const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
	const bool uninit = SUCCEEDED(init); // RPC_E_CHANGED_MODE: COM is already set up by OBS, use it as is
	bool ok = false;
	IShellLinkW *link = nullptr;
	if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW,
				       reinterpret_cast<void **>(&link))) && link) {
		link->SetPath(reinterpret_cast<LPCWSTR>(s.target.utf16()));
		link->SetArguments(reinterpret_cast<LPCWSTR>(s.arguments.utf16()));
		link->SetWorkingDirectory(reinterpret_cast<LPCWSTR>(s.workDir.utf16()));
		link->SetDescription(L"Opens OBS for the EVO TV Playout plugin");
		IPersistFile *pf = nullptr;
		if (SUCCEEDED(link->QueryInterface(IID_IPersistFile, reinterpret_cast<void **>(&pf))) && pf) {
			ok = SUCCEEDED(pf->Save(reinterpret_cast<LPCWSTR>(s.linkPath.utf16()), TRUE));
			pf->Release();
		}
		link->Release();
	}
	if (uninit)
		CoUninitialize();
	if (what)
		*what = QString("%1 %2 target=\"%3\" arguments=\"%4\" workdir=\"%5\"")
				.arg(ok ? "wrote startup shortcut" : "FAILED to write startup shortcut", s.linkPath, s.target,
				     s.arguments, s.workDir);
	return ok;
#else
	return false;
#endif
}

} // namespace StartupShortcut
