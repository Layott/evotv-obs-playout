// evotv-playout-updater.exe: the small helper of the Install update button (inbox 16).
//
// The plugin copies this exe to a temp folder (Setup replaces the original in the plugin's data folder), starts it,
// then closes OBS. The helper:
//   1. waits for that OBS process to exit (at most 10 minutes; if OBS stays open nothing is installed),
//   2. waits up to a minute for every obs64.exe to be gone (Setup refuses to install while any OBS runs),
//   3. checks the Setup's SHA-256 once more (the plugin checked it; the file is held open against changes from here
//      until Setup has finished) and runs it silently for the same OBS folder (Setup asks Windows for permission
//      itself when the plugin was installed for all users),
//   4. writes what happened to update-result.txt in the plugin's settings folder (the plugin reads it at the next
//      start and shows it in the dock),
//   5. opens OBS again with the arguments it had (never --startstreaming), unless an OBS is still running.
// Plain Win32 with the C runtime linked in, so it runs even where the VC++ runtime is missing.
//
// Arguments (each value in its own argument): --pid N --result F --from V --to V --setup EXE --setup-sha256 HEX
// --setup-log F --obs EXE --log F, then --setup-arg A and --obs-arg A as often as needed. --self-test checks the quoting and the waits and
// prints "OK helper-selftest N".
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <tlhelp32.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

struct Job {
	DWORD pid = 0;
	std::wstring result, from, to, setup, setupSha256, setupLog, obs, log;
	std::vector<std::wstring> setupArgs, obsArgs;
	bool selfTest = false;
	DWORD waitObsMs = 10 * 60 * 1000;
	DWORD waitOthersMs = 60 * 1000;
	DWORD waitSetupMs = 30 * 60 * 1000;
};

std::string utf8(const std::wstring &w)
{
	if (w.empty())
		return std::string();
	const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
	std::string s(size_t(n), '\0');
	WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
	return s;
}

void appendFile(const std::wstring &path, const std::string &text)
{
	if (path.empty())
		return;
	HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (h == INVALID_HANDLE_VALUE)
		return;
	DWORD written = 0;
	WriteFile(h, text.data(), DWORD(text.size()), &written, nullptr);
	CloseHandle(h);
}

std::wstring g_log;
void logLine(const std::wstring &msg)
{
	SYSTEMTIME t;
	GetLocalTime(&t);
	wchar_t stamp[32];
	swprintf(stamp, 32, L"%04u-%02u-%02u %02u:%02u:%02u ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
	appendFile(g_log, utf8(stamp + msg) + "\r\n");
}

// One argument quoted the way CommandLineToArgvW and the C runtime read it back (backslashes before a quote doubled).
std::wstring quote(const std::wstring &a)
{
	if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos)
		return a;
	std::wstring out = L"\"";
	for (size_t i = 0;; ++i) {
		size_t bs = 0;
		while (i < a.size() && a[i] == L'\\') {
			++i;
			++bs;
		}
		if (i == a.size()) {
			out.append(bs * 2, L'\\');
			break;
		}
		if (a[i] == L'"') {
			out.append(bs * 2 + 1, L'\\');
			out.push_back(L'"');
		} else {
			out.append(bs, L'\\');
			out.push_back(a[i]);
		}
	}
	out.push_back(L'"');
	return out;
}

std::wstring join(const std::vector<std::wstring> &args)
{
	std::wstring s;
	for (const std::wstring &a : args) {
		if (!s.empty())
			s.push_back(L' ');
		s += quote(a);
	}
	return s;
}

bool parse(int argc, wchar_t **argv, Job &j)
{
	for (int i = 1; i < argc; ++i) {
		const std::wstring k = argv[i];
		if (k == L"--self-test") {
			j.selfTest = true;
			continue;
		}
		if (i + 1 >= argc)
			return false;
		const std::wstring v = argv[++i];
		if (k == L"--pid")
			j.pid = DWORD(_wtoi(v.c_str()));
		else if (k == L"--result")
			j.result = v;
		else if (k == L"--from")
			j.from = v;
		else if (k == L"--to")
			j.to = v;
		else if (k == L"--setup")
			j.setup = v;
		else if (k == L"--setup-sha256")
			j.setupSha256 = v;
		else if (k == L"--setup-log")
			j.setupLog = v;
		else if (k == L"--obs")
			j.obs = v;
		else if (k == L"--log")
			j.log = v;
		else if (k == L"--setup-arg")
			j.setupArgs.push_back(v);
		else if (k == L"--obs-arg")
			j.obsArgs.push_back(v);
		else if (k == L"--wait-obs-ms") // tests only
			j.waitObsMs = DWORD(_wtoi(v.c_str()));
		else
			return false;
	}
	return true;
}

bool pidListed(DWORD pid)
{
	bool found = false;
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snap == INVALID_HANDLE_VALUE)
		return false;
	PROCESSENTRY32W e{};
	e.dwSize = sizeof(e);
	for (BOOL ok = Process32FirstW(snap, &e); ok && !found; ok = Process32NextW(snap, &e))
		found = e.th32ProcessID == pid;
	CloseHandle(snap);
	return found;
}

// true when the process has exited (or was gone already)
bool waitForPid(DWORD pid, DWORD ms)
{
	if (pid == 0)
		return true;
	HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
	if (!h) {
		if (GetLastError() == ERROR_INVALID_PARAMETER)
			return true; // no such process
		// cannot open it (access denied): watch the process list instead
		const ULONGLONG end = GetTickCount64() + ms;
		while (pidListed(pid)) {
			if (GetTickCount64() >= end)
				return false;
			Sleep(500);
		}
		return true;
	}
	const DWORD r = WaitForSingleObject(h, ms);
	CloseHandle(h);
	return r == WAIT_OBJECT_0;
}

// SHA-256 of an open file, lower case hex (empty on error). Windows' own CNG, no runtime needed.
std::wstring sha256Of(HANDLE file)
{
	BCRYPT_ALG_HANDLE alg = nullptr;
	BCRYPT_HASH_HANDLE hash = nullptr;
	std::wstring out;
	if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0)
		return out;
	if (BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0) == 0) {
		LARGE_INTEGER zero{};
		SetFilePointerEx(file, zero, nullptr, FILE_BEGIN);
		std::vector<unsigned char> buf(1 << 20);
		DWORD got = 0;
		bool ok = true;
		while (ok && ReadFile(file, buf.data(), DWORD(buf.size()), &got, nullptr) && got > 0)
			ok = BCryptHashData(hash, buf.data(), got, 0) == 0;
		unsigned char digest[32];
		if (ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) == 0) {
			static const wchar_t *hex = L"0123456789abcdef";
			for (unsigned char c : digest) {
				out.push_back(hex[c >> 4]);
				out.push_back(hex[c & 15]);
			}
		}
		BCryptDestroyHash(hash);
	}
	BCryptCloseAlgorithmProvider(alg, 0);
	return out;
}

// Opens the Setup so nobody can change, replace or delete it until it is closed (Setup itself only needs to read it).
HANDLE lockForRun(const std::wstring &path)
{
	return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
}

std::wstring lower(std::wstring s)
{
	for (wchar_t &c : s)
		if (c >= L'A' && c <= L'Z')
			c = wchar_t(c - L'A' + L'a');
	return s;
}

int obsRunning()
{
	int n = 0;
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
	if (snap == INVALID_HANDLE_VALUE)
		return 0;
	PROCESSENTRY32W e{};
	e.dwSize = sizeof(e);
	for (BOOL ok = Process32FirstW(snap, &e); ok; ok = Process32NextW(snap, &e))
		if (_wcsicmp(e.szExeFile, L"obs64.exe") == 0)
			++n;
	CloseHandle(snap);
	return n;
}

std::wstring setupExitMeaning(DWORD code)
{
	switch (code) {
	case 0:
		return L"";
	case 1:
		return L"Setup could not start";
	case 2:
		return L"Setup was cancelled before it installed anything (for example Windows permission was refused)";
	case 3:
		return L"Setup hit an error before installing";
	case 4:
		return L"Setup hit an error while installing";
	case 5:
		return L"Setup was cancelled while installing";
	case 6:
		return L"Setup was stopped";
	case 7:
		return L"Setup refused to install because OBS Studio was still running";
	case 8:
		return L"Setup needs Windows to restart first";
	default:
		return L"Setup ended with an error";
	}
}

void writeResult(const Job &j, bool ok, long exitCode, const std::wstring &message)
{
	std::wstring s = L"result=" + std::wstring(ok ? L"ok" : L"fail") + L"\r\nfrom=" + j.from + L"\r\nto=" + j.to + L"\r\n";
	if (exitCode >= 0)
		s += L"exit=" + std::to_wstring(exitCode) + L"\r\n";
	if (!message.empty())
		s += L"message=" + message + L"\r\n";
	if (!j.setupLog.empty())
		s += L"setupLog=" + j.setupLog + L"\r\n";
	if (j.result.empty())
		return;
	DeleteFileW(j.result.c_str());
	appendFile(j.result, utf8(s));
	logLine(L"result written: " + std::wstring(ok ? L"ok" : L"fail") + L" " + message);
}

// Runs Setup and waits. Returns its exit code, or -1 with *why set when it never started.
long runSetup(const Job &j, std::wstring *why)
{
	HANDLE held = lockForRun(j.setup);
	if (held == INVALID_HANDLE_VALUE) {
		*why = L"the Setup file could not be opened (Windows error " + std::to_wstring(GetLastError()) + L")";
		return -1;
	}
	const std::wstring got = sha256Of(held);
	if (j.setupSha256.empty() || got != lower(j.setupSha256)) {
		CloseHandle(held);
		logLine(L"Setup sha256 " + got + L" is not the checked " + j.setupSha256 + L": not run");
		*why = L"the Setup file changed after it was checked, so it was not run";
		return -1;
	}
	logLine(L"Setup sha256 checked again: " + got);
	const std::wstring params = join(j.setupArgs);
	logLine(L"running Setup: " + quote(j.setup) + L" " + params);
	SHELLEXECUTEINFOW sei{};
	sei.cbSize = sizeof(sei);
	sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
	sei.lpFile = j.setup.c_str();
	sei.lpParameters = params.c_str();
	sei.nShow = SW_SHOWNORMAL;
	if (!ShellExecuteExW(&sei) || !sei.hProcess) {
		const DWORD e = GetLastError();
		CloseHandle(held);
		*why = e == ERROR_CANCELLED ? L"Windows permission to install was refused" : L"Setup could not be started (Windows error " + std::to_wstring(e) + L")";
		return -1;
	}
	const DWORD w = WaitForSingleObject(sei.hProcess, j.waitSetupMs);
	DWORD code = 0;
	GetExitCodeProcess(sei.hProcess, &code);
	CloseHandle(sei.hProcess);
	CloseHandle(held);
	if (w != WAIT_OBJECT_0) {
		*why = L"Setup did not finish within 30 minutes";
		return -1;
	}
	return long(code);
}

bool reopenObs(const Job &j)
{
	if (j.obs.empty())
		return false;
	std::wstring dir = j.obs.substr(0, j.obs.find_last_of(L"\\/"));
	std::vector<std::wstring> all{j.obs};
	all.insert(all.end(), j.obsArgs.begin(), j.obsArgs.end());
	std::wstring cmd = join(all);
	STARTUPINFOW si{};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi{};
	// OBS must start in its own bin\64bit folder, or it cannot find its locale and data files.
	if (!CreateProcessW(j.obs.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) {
		logLine(L"could not reopen OBS (Windows error " + std::to_wstring(GetLastError()) + L"): " + cmd);
		return false;
	}
	logLine(L"reopened OBS, pid " + std::to_wstring(pi.dwProcessId) + L": " + cmd);
	CloseHandle(pi.hThread);
	CloseHandle(pi.hProcess);
	return true;
}

int selfTest()
{
	int pass = 0, fail = 0;
	auto check = [&](bool c, const wchar_t *what) {
		if (c) {
			++pass;
		} else {
			++fail;
			std::fwprintf(stdout, L"FAIL %ls\n", what);
		}
	};
	const std::vector<std::wstring> tricky{L"plain",
					      L"with space",
					      L"C:\\Program Files\\obs-studio\\bin\\64bit\\obs64.exe",
					      L"/OBSDIR=D:\\OBS Portable",
					      L"/LOG=C:\\Users\\a b\\AppData\\Local\\Temp\\evotv-playout-update\\0.4.1\\setup.log",
					      L"ends with backslash\\",
					      L"two\\\\",
					      L"quote\"inside",
					      L"back\\\"slash quote",
					      L"",
					      L"--profile",
					      L"EVO TV",
					      L"\u00e9\u00e8 unicode \u4e2d"};
	std::wstring line = L"helper.exe " + join(tricky);
	int n = 0;
	wchar_t **back = CommandLineToArgvW(line.c_str(), &n);
	check(back && n == int(tricky.size()) + 1, L"argument count survives quoting");
	for (int i = 0; back && i < n - 1 && i < int(tricky.size()); ++i)
		check(tricky[size_t(i)] == back[i + 1], (L"argument survives quoting: " + tricky[size_t(i)]).c_str());
	if (back)
		LocalFree(back);
	check(quote(L"plain") == L"plain", L"plain argument not quoted");
	check(quote(L"/OBSDIR=D:\\OBS Portable") == L"\"/OBSDIR=D:\\OBS Portable\"", L"Inno switch quoted whole");
	// waits: a pid that does not exist is "gone"; a live process is waited for
	check(waitForPid(0xFFFFFFF0u, 100), L"missing pid counts as exited");
	STARTUPINFOW si{};
	si.cb = sizeof(si);
	PROCESS_INFORMATION pi{};
	wchar_t cmd[] = L"cmd.exe /c ping -n 3 127.0.0.1 >nul";
	if (CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
		const ULONGLONG t0 = GetTickCount64();
		check(!waitForPid(pi.dwProcessId, 200), L"a running process is not exited after 200 ms");
		check(waitForPid(pi.dwProcessId, 10000), L"the process is seen to exit");
		check(GetTickCount64() - t0 >= 1500, L"the wait really waited");
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
	} else {
		check(false, L"could not start a test process");
	}
	{
		wchar_t tmp[MAX_PATH], file[MAX_PATH];
		GetTempPathW(MAX_PATH, tmp);
		GetTempFileNameW(tmp, L"evu", 0, file);
		appendFile(file, "abc");
		HANDLE h = lockForRun(file);
		check(h != INVALID_HANDLE_VALUE, L"the Setup can be opened for the run");
		check(sha256Of(h) == L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", L"sha256 of abc");
		HANDLE w = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
		check(w == INVALID_HANDLE_VALUE, L"nobody can write the Setup while it is held for the run");
		if (w != INVALID_HANDLE_VALUE)
			CloseHandle(w);
		check(!DeleteFileW(file), L"nobody can delete the Setup while it is held for the run");
		CloseHandle(h);
		DeleteFileW(file);
	}
	check(setupExitMeaning(7).find(L"OBS Studio was still running") != std::wstring::npos, L"exit 7 explained");
	check(setupExitMeaning(0).empty(), L"exit 0 has no message");
	std::fwprintf(stdout, L"%ls helper-selftest %d passed, %d failed\n", fail ? L"FAIL" : L"OK", pass, fail);
	std::fflush(stdout);
	return fail ? 1 : 0;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
	int argc = 0;
	wchar_t **argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	Job j;
	const bool ok = argv && parse(argc, argv, j);
	if (argv)
		LocalFree(argv);
	if (ok && j.selfTest)
		return selfTest();
	g_log = j.log;
	if (!ok || j.setup.empty() || j.result.empty()) {
		logLine(L"bad arguments, nothing done");
		return 64;
	}
	logLine(L"update " + j.from + L" to " + j.to + L": waiting for OBS (pid " + std::to_wstring(j.pid) + L") to close");
	if (!waitForPid(j.pid, j.waitObsMs)) {
		writeResult(j, false, -1, L"OBS did not close, so nothing was installed");
		return 2; // OBS is still open: never start a second one
	}
	logLine(L"OBS closed");
	const ULONGLONG t0 = GetTickCount64();
	int others = obsRunning();
	while (others > 0 && GetTickCount64() - t0 < j.waitOthersMs) {
		Sleep(500);
		others = obsRunning();
	}
	if (others > 0)
		logLine(L"another obs64.exe is still running; Setup will refuse");
	std::wstring why;
	const long code = runSetup(j, &why);
	logLine(L"Setup exit code " + std::to_wstring(code));
	if (code == 0) {
		writeResult(j, true, 0, L"");
	} else {
		std::wstring msg = code < 0 ? why : setupExitMeaning(DWORD(code));
		if (code == 7 && others > 0)
			msg = L"another OBS Studio window was still open, and Setup does not install while OBS runs";
		writeResult(j, false, code, msg);
	}
	if (obsRunning() > 0)
		logLine(L"an OBS is already running: not opening a second one");
	else
		reopenObs(j);
	return code == 0 ? 0 : 1;
}
