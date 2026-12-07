#include "install.hpp"

#ifndef NOMINMAX
#  define NOMINMAX
#endif
#include <windows.h>
#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <cstdint>
#include <string>

namespace vp::install {

namespace {

const wchar_t* const kProgId = L"VOXELPlayer.voxel";
const wchar_t* const kExe = L"voxel-player.exe";
const wchar_t* const kAppName = L"VOXEL Player";

std::wstring g_test;   // test root folder; empty = real installation

std::wstring soft() { return g_test.empty() ? L"Software" : L"Software\\VOXELPlayerTest\\Software"; }
std::wstring classes() { return g_test.empty() ? L"Software\\Classes" : L"Software\\VOXELPlayerTest\\Classes"; }
std::wstring app_key() { return soft() + L"\\VOXEL Player"; }
std::wstring uninstall_key() { return soft() + L"\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\VOXELPlayer"; }

std::wstring known(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::wstring s;
    if (SUCCEEDED(SHGetKnownFolderPath(id, 0, nullptr, &p))) s = p;
    CoTaskMemFree(p);
    return s;
}

std::wstring shortcut_path() {
    if (!g_test.empty()) return g_test + L"\\StartMenu\\VOXEL Player.lnk";
    return known(FOLDERID_Programs) + L"\\VOXEL Player.lnk";
}

bool set_str(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    const LSTATUS r = RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), DWORD((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
bool set_dword(const std::wstring& key, const wchar_t* name, DWORD v) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return false;
    const LSTATUS r = RegSetValueExW(k, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof v);
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}
bool get_str(HKEY root, const std::wstring& key, const wchar_t* name, std::wstring& out) {
    wchar_t buf[1024]; DWORD n = sizeof buf;
    if (RegGetValueW(root, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buf, &n) != ERROR_SUCCESS) return false;
    out = buf;
    return true;
}
void del_tree(const std::wstring& key) { RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str()); RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str()); }
void del_value(const std::wstring& key, const wchar_t* name) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) { RegDeleteValueW(k, name); RegCloseKey(k); }
}
bool key_exists(HKEY root, const std::wstring& key) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(root, key.c_str(), 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    RegCloseKey(k);
    return true;
}

bool same_path(const std::wstring& a, const std::wstring& b) {
    wchar_t fa[MAX_PATH * 2], fb[MAX_PATH * 2];
    if (!GetFullPathNameW(a.c_str(), MAX_PATH * 2, fa, nullptr) || !GetFullPathNameW(b.c_str(), MAX_PATH * 2, fb, nullptr)) return false;
    return CompareStringOrdinal(fa, -1, fb, -1, TRUE) == CSTR_EQUAL;
}

bool make_dirs(const std::wstring& dir) {
    const int r = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return r == ERROR_SUCCESS || r == ERROR_ALREADY_EXISTS || r == ERROR_FILE_EXISTS;
}

bool make_shortcut(const std::wstring& target, const std::wstring& lnk) {
    const bool own = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    IShellLinkW* sl = nullptr; IPersistFile* pf = nullptr;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&sl)));
    if (ok) {
        sl->SetPath(target.c_str());
        sl->SetWorkingDirectory(install_dir().c_str());
        sl->SetIconLocation(target.c_str(), 0);
        sl->SetDescription(L"Plays .voxel music");
        ok = SUCCEEDED(sl->QueryInterface(IID_PPV_ARGS(&pf))) && SUCCEEDED(pf->Save(lnk.c_str(), TRUE));
    }
    if (pf) pf->Release();
    if (sl) sl->Release();
    if (own) CoUninitialize();
    return ok;
}

} // namespace

void set_test_root(const std::wstring& dir) { g_test = dir; }

std::wstring self_path() {
    std::wstring s(32768, L'\0');
    const DWORD n = GetModuleFileNameW(nullptr, s.data(), DWORD(s.size()));
    s.resize(n);
    return s;
}

std::wstring install_dir() {
    if (!g_test.empty()) return g_test + L"\\Programs\\VOXEL Player";
    return known(FOLDERID_UserProgramFiles) + L"\\VOXEL Player";   // %LOCALAPPDATA%\Programs\VOXEL Player
}
std::wstring installed_exe() { return install_dir() + L"\\" + kExe; }
bool is_installed() { return GetFileAttributesW(installed_exe().c_str()) != INVALID_FILE_ATTRIBUTES; }
bool running_installed() { return same_path(self_path(), installed_exe()); }

bool install(std::wstring& msg) {
    const std::wstring dir = install_dir(), exe = installed_exe(), self = self_path();
    if (!make_dirs(dir)) { msg = L"Cannot create the folder " + dir; return false; }
    if (!same_path(self, exe) && !CopyFileW(self.c_str(), exe.c_str(), FALSE)) {
        msg = L"Copying failed. Is the installed VOXEL Player still running? Close it and try again.";
        return false;
    }
    const std::wstring q = L"\"" + exe + L"\"";
    const std::wstring type_name = L"VOXEL audio";
    const std::wstring cl = classes();
    bool ok = true;
    // file type
    ok &= set_str(cl + L"\\" + kProgId, nullptr, type_name);
    ok &= set_str(cl + L"\\" + kProgId, L"FriendlyTypeName", type_name);
    ok &= set_str(cl + L"\\" + kProgId + L"\\DefaultIcon", nullptr, q + L",0");
    ok &= set_str(cl + L"\\" + kProgId + L"\\shell", nullptr, L"open");
    ok &= set_str(cl + L"\\" + kProgId + L"\\shell\\open", nullptr, L"Play");
    ok &= set_str(cl + L"\\" + kProgId + L"\\shell\\open\\command", nullptr, q + L" \"%1\"");
    ok &= set_str(cl + L"\\" + kProgId + L"\\shell\\enqueue", nullptr, L"Add to play list");
    ok &= set_str(cl + L"\\" + kProgId + L"\\shell\\enqueue\\command", nullptr, q + L" --add \"%1\"");
    // the extension: this player becomes the default unless another program owns it
    const std::wstring ext = cl + L"\\.voxel";
    std::wstring cur;
    if (!get_str(HKEY_CURRENT_USER, ext, nullptr, cur) || cur.empty() || cur == kProgId || !key_exists(HKEY_CLASSES_ROOT, cur))
        ok &= set_str(ext, nullptr, kProgId);
    ok &= set_str(ext, L"Content Type", L"audio/x-voxel");
    ok &= set_str(ext, L"PerceivedType", L"audio");
    ok &= set_str(ext + L"\\OpenWithProgids", kProgId, L"");
    // "Open with" list
    const std::wstring ap = cl + L"\\Applications\\" + kExe;
    ok &= set_str(ap, L"FriendlyAppName", kAppName);
    ok &= set_str(ap + L"\\SupportedTypes", L".voxel", L"");
    ok &= set_str(ap + L"\\shell\\open\\command", nullptr, q + L" \"%1\"");
    // Settings > Default apps
    const std::wstring caps = app_key() + L"\\Capabilities";
    ok &= set_str(caps, L"ApplicationName", kAppName);
    ok &= set_str(caps, L"ApplicationDescription", L"A plain player for .voxel music");
    ok &= set_str(caps + L"\\FileAssociations", L".voxel", kProgId);
    ok &= set_str(soft() + L"\\RegisteredApplications", kAppName, (g_test.empty() ? L"Software" : soft()) + L"\\VOXEL Player\\Capabilities");
    ok &= set_str(app_key(), L"InstallLocation", dir);
    // Settings > Apps (uninstall)
    const std::wstring un = uninstall_key();
    ok &= set_str(un, L"DisplayName", kAppName);
    ok &= set_str(un, L"DisplayIcon", exe + L",0");
    ok &= set_str(un, L"DisplayVersion", VOXEL_PLAYER_VERSION_W);
    ok &= set_str(un, L"Publisher", L"LX-VOXEL");
    ok &= set_str(un, L"InstallLocation", dir);
    ok &= set_str(un, L"UninstallString", q + L" --uninstall");
    ok &= set_str(un, L"QuietUninstallString", q + L" --uninstall --quiet");
    ok &= set_dword(un, L"NoModify", 1);
    ok &= set_dword(un, L"NoRepair", 1);
    {
        WIN32_FILE_ATTRIBUTE_DATA fa{};
        if (GetFileAttributesExW(exe.c_str(), GetFileExInfoStandard, &fa)) set_dword(un, L"EstimatedSize", DWORD((uint64_t(fa.nFileSizeHigh) << 32 | fa.nFileSizeLow) / 1024));
    }
    // Start menu
    const std::wstring lnk = shortcut_path();
    make_dirs(lnk.substr(0, lnk.find_last_of(L'\\')));
    if (!make_shortcut(exe, lnk)) ok = false;
    if (g_test.empty()) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (!ok) msg = L"Installed, but not every entry could be written.";
    return ok;
}

bool uninstall(std::wstring& msg) {
    const std::wstring cl = classes();
    del_tree(cl + L"\\" + kProgId);
    del_tree(cl + L"\\Applications\\" + kExe);
    del_value(cl + L"\\.voxel\\OpenWithProgids", kProgId);
    std::wstring cur;
    if (get_str(HKEY_CURRENT_USER, cl + L"\\.voxel", nullptr, cur) && cur == kProgId) del_value(cl + L"\\.voxel", nullptr);
    del_value(soft() + L"\\RegisteredApplications", kAppName);
    del_tree(app_key());
    del_tree(uninstall_key());
    DeleteFileW(shortcut_path().c_str());
    if (g_test.empty()) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    // the program folder: removed by a small command once this process has ended (only our file, the folder only if empty)
    const std::wstring dir = install_dir(), exe = installed_exe();
    if (GetFileAttributesW(exe.c_str()) != INVALID_FILE_ATTRIBUTES) {
        std::wstring cmd = L"cmd.exe /d /c ping 127.0.0.1 -n 3 >nul & del /f /q \"" + exe + L"\" & rmdir \"" + dir + L"\"";
        STARTUPINFOW si{}; si.cb = sizeof si;
        PROCESS_INFORMATION pi{};
        wchar_t sysdir[MAX_PATH]; GetSystemDirectoryW(sysdir, MAX_PATH);
        if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, sysdir, &si, &pi)) {
            CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
        }
    }
    msg = L"VOXEL Player was removed.";
    return true;
}

bool default_is_ours() {
    std::wstring pid;
    const std::wstring base = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\.voxel\\";
    // Windows 11 keeps the choice in UserChoiceLatest\ProgId, older versions in UserChoice
    for (const wchar_t* sub : {L"UserChoiceLatest\\ProgId", L"UserChoice"}) {
        if (get_str(HKEY_CURRENT_USER, base + sub, L"ProgId", pid) && !pid.empty())
            return pid == kProgId || pid == std::wstring(L"Applications\\") + kExe;
    }
    return true;   // no choice made: Windows uses our ProgID
}

void open_default_settings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps?registeredAppUser=VOXEL%20Player", nullptr, nullptr, SW_SHOWNORMAL);
}

unsigned read_setting(const wchar_t* name, unsigned dflt) {
    DWORD v = 0, n = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, (app_key() + L"\\Settings").c_str(), name, RRF_RT_REG_DWORD, nullptr, &v, &n) != ERROR_SUCCESS) return dflt;
    return v;
}
void write_setting(const wchar_t* name, unsigned value) { set_dword(app_key() + L"\\Settings", name, value); }

} // namespace vp::install
