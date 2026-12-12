#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <objbase.h>
#include <shlobj.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <winhttp.h>
#include <WebView2.h>

#include "launcher_ui_html.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kApiHost[]   = L"api.github.com";
constexpr wchar_t kApiPath[]   = L"/repos/anth9sha/cnc-generals-coop/releases/latest";
constexpr wchar_t kUserAgent[] = L"GeneralsCoopLauncher/2.2";
constexpr char kCurrentAppVersion[] = "v1.0.4";
constexpr int kWinW = 1060;
constexpr int kWinH = 640;

struct DetectedGame {
    std::string title;
    std::string path;
    bool isZeroHour = false;
    bool hasCoop = false;
};

struct LauncherCfg {
    bool borderless = true;
    bool camDrag = true;
    bool briefings = true;
    int targetFps = 60;
    int aiPreset = 1;
};

HWND g_hwnd = nullptr;
ICoreWebView2Controller* g_wvCtrl = nullptr;
ICoreWebView2* g_wv = nullptr;
std::string g_exeDir;
std::string g_gameDir;
LauncherCfg g_cfg;
std::vector<DetectedGame> g_detected;
bool g_busy = false;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return "";
    std::string out(n - 1, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
}

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') {}
        else out.push_back(c);
    }
    return out;
}

void PostJson(const std::string& jsonUtf8) {
    if (!g_wv) return;
    std::wstring w = Utf8ToWide(jsonUtf8);
    g_wv->PostWebMessageAsJson(w.c_str());
}

void PostStatus(const std::string& textUtf8, const std::string& subUtf8, int pct) {
    char buf[1024];
    std::snprintf(buf, sizeof(buf),
                  "{\"type\":\"status\",\"text\":\"%s\",\"sub\":\"%s\",\"pct\":%d}",
                  JsonEscape(textUtf8).c_str(), JsonEscape(subUtf8).c_str(), pct);
    PostJson(buf);
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

bool FileExists(const std::string& p) {
    DWORD a = GetFileAttributesA(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool IsSteamRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32 pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32First(snap, &pe)) {
        do {
            if (_stricmp(pe.szExeFile, "steam.exe") == 0) { found = true; break; }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

void TryAddDetected(const std::string& rawPath, bool forceZH = false) {
    if (rawPath.empty()) return;
    std::string p = rawPath;
    while (!p.empty() && (p.back() == '\\' || p.back() == '/')) p.pop_back();
    if (!FileExists(p + "\\Generals.exe") && !FileExists(p + "\\GeneralsCoop.exe")) return;

    for (const auto& d : g_detected) {
        if (_stricmp(d.path.c_str(), p.c_str()) == 0) return;
    }
    bool isZH = forceZH || FileExists(p + "\\INIZH.big") || FileExists(p + "\\MapsZH.big");
    DetectedGame dg;
    dg.path = p;
    dg.isZeroHour = isZH;
    dg.title = isZH ? "C&C: Generals — Zero Hour" : "C&C: Generals";
    dg.hasCoop = FileExists(p + "\\GeneralsCoop.exe") && FileExists(p + "\\d3d8.dll");
    g_detected.push_back(std::move(dg));
}

void ReadRegGamePath(HKEY root, const char* subkey, bool isZH) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExA(root, subkey, 0, KEY_READ | KEY_WOW64_32KEY, &hKey) == ERROR_SUCCESS) {
        char val[MAX_PATH] = {};
        DWORD sz = sizeof(val);
        if (RegQueryValueExA(hKey, "InstallPath", nullptr, nullptr, reinterpret_cast<LPBYTE>(val), &sz) == ERROR_SUCCESS) {
            TryAddDetected(val, isZH);
        }
        RegCloseKey(hKey);
    }
}

void ScanInstalledGames() {
    g_detected.clear();
    TryAddDetected(g_exeDir);
    if (!g_gameDir.empty()) TryAddDetected(g_gameDir);

    ReadRegGamePath(HKEY_LOCAL_MACHINE, "SOFTWARE\\Electronic Arts\\EA Games\\Generals", false);
    ReadRegGamePath(HKEY_LOCAL_MACHINE, "SOFTWARE\\Electronic Arts\\EA Games\\Command and Conquer Generals Zero Hour", true);

    const char* suffixes[] = {
        "\\CCGenerals\\Command and Conquer Generals",
        "\\CCGenerals\\Command and Conquer Generals Zero Hour",
        "\\Program Files (x86)\\Steam\\steamapps\\common\\Command and Conquer Generals",
        "\\Program Files (x86)\\Steam\\steamapps\\common\\Command & Conquer Generals - Zero Hour",
        "\\Steam\\steamapps\\common\\Command and Conquer Generals",
        "\\SteamLibrary\\steamapps\\common\\Command and Conquer Generals",
        "\\SteamLibrary\\steamapps\\common\\Command & Conquer Generals - Zero Hour",
        "\\Games\\Command and Conquer Generals",
        "\\Program Files (x86)\\EA Games\\Command & Conquer Generals",
    };
    const char drives[] = {'C', 'D', 'E', 'F', 'G', 'K'};
    for (char d : drives) {
        std::string root;
        root.push_back(d);
        root.push_back(':');
        for (const char* suf : suffixes) {
            TryAddDetected(root + suf);
        }
    }

    if (g_gameDir.empty()) {
        for (const auto& dg : g_detected) {
            if (!dg.isZeroHour) { g_gameDir = dg.path; break; }
        }
    }
    if (g_gameDir.empty()) g_gameDir = g_exeDir;
}

std::string GetLauncherDataDir() {
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, appData)) && appData[0]) {
        std::string dir = WideToUtf8(appData) + "\\GeneralsCoopLauncher";
        CreateDirectoryA(dir.c_str(), nullptr);
        return dir;
    }
    return g_exeDir;
}

void LoadSettings() {
    std::string stateIni = GetLauncherDataDir() + "\\launcher_state.ini";
    char savedDir[MAX_PATH] = {};
    GetPrivateProfileStringA("launcher", "game_dir", "", savedDir, sizeof(savedDir), stateIni.c_str());
    if (savedDir[0] && (FileExists(std::string(savedDir) + "\\Generals.exe") || FileExists(std::string(savedDir) + "\\GeneralsCoop.exe"))) {
        g_gameDir = savedDir;
    }
    ScanInstalledGames();

    std::string ini = g_gameDir + "\\coop_config.ini";
    g_cfg.borderless = GetPrivateProfileIntA("qol", "borderless_fullscreen", 1, ini.c_str()) != 0;
    g_cfg.camDrag    = GetPrivateProfileIntA("qol", "camera_drag_pan", 1, ini.c_str()) != 0;
    g_cfg.briefings  = GetPrivateProfileIntA("coop", "play_briefings", 1, ini.c_str()) != 0;
    g_cfg.targetFps  = GetPrivateProfileIntA("qol", "target_fps", 60, ini.c_str());
    g_cfg.aiPreset   = GetPrivateProfileIntA("ai", "preset", 1, ini.c_str());
}

void SaveSettings() {
    std::string stateIni = GetLauncherDataDir() + "\\launcher_state.ini";
    WritePrivateProfileStringA("launcher", "game_dir", g_gameDir.c_str(), stateIni.c_str());

    std::string ini = g_gameDir + "\\coop_config.ini";
    char num[16];
    WritePrivateProfileStringA("coop", "enabled", "1", ini.c_str());
    WritePrivateProfileStringA("coop", "net_mode", "1", ini.c_str());
    WritePrivateProfileStringA("coop", "play_briefings", g_cfg.briefings ? "1" : "0", ini.c_str());
    WritePrivateProfileStringA("qol", "borderless_fullscreen", g_cfg.borderless ? "1" : "0", ini.c_str());
    WritePrivateProfileStringA("qol", "camera_drag_pan", g_cfg.camDrag ? "1" : "0", ini.c_str());
    std::snprintf(num, sizeof(num), "%d", g_cfg.targetFps);
    WritePrivateProfileStringA("qol", "target_fps", num, ini.c_str());
    WritePrivateProfileStringA("qol", "logic_hz", "30", ini.c_str());
    std::snprintf(num, sizeof(num), "%d", g_cfg.aiPreset);
    WritePrivateProfileStringA("ai", "preset", num, ini.c_str());
}

std::string ReadLocalVersionTag() {
    if (g_gameDir.empty()) return kCurrentAppVersion;
    std::string verFile = g_gameDir + "\\coop_version.txt";
    if (FILE* f = std::fopen(verFile.c_str(), "rb")) {
        char b[128] = {};
        size_t n = std::fread(b, 1, sizeof(b) - 1, f);
        std::fclose(f);
        std::string s(b, n);
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        size_t bar = s.find('|');
        if (bar != std::string::npos && bar > 0) return s.substr(0, bar);
        if (!s.empty() && s[0] == 'v') return s;
    }
    return kCurrentAppVersion;
}

void PushStateToUi() {
    bool hasCoop = !g_gameDir.empty() && FileExists(g_gameDir + "\\GeneralsCoop.exe");
    std::string ver = ReadLocalVersionTag();
    std::string j = "{\"type\":\"state\",\"version\":\"" + JsonEscape(ver) + "\"";
    j += ",\"steamRunning\":" + std::string(IsSteamRunning() ? "true" : "false");
    j += ",\"gameDir\":\"" + JsonEscape(g_gameDir) + "\"";
    j += ",\"hasCoopInstalled\":" + std::string(hasCoop ? "true" : "false");
    j += ",\"cfg\":{\"borderless\":" + std::string(g_cfg.borderless ? "true" : "false");
    j += ",\"camDrag\":" + std::string(g_cfg.camDrag ? "true" : "false");
    j += ",\"briefings\":" + std::string(g_cfg.briefings ? "true" : "false");
    j += ",\"targetFps\":" + std::to_string(g_cfg.targetFps);
    j += ",\"aiPreset\":" + std::to_string(g_cfg.aiPreset) + "}";
    j += ",\"detected\":[";
    for (size_t i = 0; i < g_detected.size(); ++i) {
        if (i > 0) j += ",";
        j += "{\"title\":\"" + JsonEscape(g_detected[i].title) +
             "\",\"path\":\"" + JsonEscape(g_detected[i].path) +
             "\",\"isZeroHour\":" + (g_detected[i].isZeroHour ? "true" : "false") +
             ",\"hasCoop\":" + (g_detected[i].hasCoop ? "true" : "false") + "}";
    }
    j += "]}";
    PostJson(j);
}

// ---- WinHTTP Updater / Installer ----
bool HttpGetToString(const std::wstring& host, const std::wstring& path, std::string& out) {
    out.clear();
    HINTERNET hSess = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 5000, 5000, 8000, 10000);
    HINTERNET hConn = WinHttpConnect(hSess, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return false; }
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path.c_str(), nullptr, nullptr, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }
    WinHttpAddRequestHeaders(hReq, L"Accept: application/vnd.github+json\r\n", -1L, WINHTTP_ADDREQ_FLAG_ADD);
    bool ok = false;
    if (WinHttpSendRequest(hReq, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD sc = 0, sz = sizeof(sc);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &sc, &sz, nullptr);
        if (sc == 200) {
            char buf[8192]; DWORD av = 0;
            while (WinHttpQueryDataAvailable(hReq, &av) && av > 0) {
                DWORD rd = 0;
                if (!WinHttpReadData(hReq, buf, av < sizeof(buf) ? av : sizeof(buf), &rd) || rd == 0) break;
                out.append(buf, rd);
            }
            ok = !out.empty();
        }
    }
    WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
    return ok;
}

bool HttpDownloadUrlToFile(const std::string& urlUtf8, const std::string& dstPath) {
    std::wstring wurl = Utf8ToWide(urlUtf8);
    URL_COMPONENTS uc{}; uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256] = {}, pathBuf[2048] = {};
    uc.lpszHostName = hostBuf; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;  uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) return false;

    HINTERNET hSess = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 6000, 6000, 15000, 25000);
    HINTERNET hConn = WinHttpConnect(hSess, uc.lpszHostName, uc.nPort, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return false; }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", uc.lpszUrlPath, nullptr, nullptr, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    bool ok = false;
    if (WinHttpSendRequest(hReq, nullptr, 0, nullptr, 0, 0, 0) && WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD sc = 0, sz = sizeof(sc), total = 0, tsz = sizeof(total);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &sc, &sz, nullptr);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &total, &tsz, nullptr);
        if (sc == 200) {
            HANDLE hf = CreateFileA(dstPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hf != INVALID_HANDLE_VALUE) {
                char buf[32768]; DWORD dl = 0, av = 0, lastTick = 0; ok = true;
                while (WinHttpQueryDataAvailable(hReq, &av) && av > 0) {
                    DWORD rd = 0, wr = 0;
                    if (!WinHttpReadData(hReq, buf, av < sizeof(buf) ? av : sizeof(buf), &rd) || rd == 0) break;
                    if (!WriteFile(hf, buf, rd, &wr, nullptr) || wr != rd) { ok = false; break; }
                    dl += rd;
                    DWORD now = GetTickCount();
                    if (total > 0 && (now - lastTick >= 80 || dl >= total)) {
                        lastTick = now;
                        int pct = 15 + static_cast<int>((static_cast<uint64_t>(dl) * 75) / total);
                        char s[96];
                        std::snprintf(s, sizeof(s), "%.1f / %.1f MB", dl / 1048576.0, total / 1048576.0);
                        PostStatus("Загрузка обновления с GitHub...", s, pct);
                    }
                }
                CloseHandle(hf);
                if (dl < 50000) ok = false;
            }
        }
    }
    WinHttpCloseHandle(hReq); WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess);
    return ok;
}

std::string ExtractJsonStr(const std::string& json, size_t from, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle, from);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return "";
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return "";
    size_t end = json.find('"', pos + 1);
    if (end == std::string::npos) return "";
    return json.substr(pos + 1, end - pos - 1);
}

bool ExtractZipTo(const std::string& zipPath, const std::string& targetDir) {
    std::string tmpDir = targetDir + "\\_coop_update_tmp";
    CreateDirectoryA(tmpDir.c_str(), nullptr);
    STARTUPINFOA si{}; si.cb = sizeof(si); si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::string cmd = "tar.exe -xf \"" + zipPath + "\" -C \"" + tmpDir + "\"";
    if (!CreateProcessA(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, targetDir.c_str(), &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD ec = 1; GetExitCodeProcess(pi.hProcess, &ec);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    if (ec != 0) return false;

    DeleteFileA((targetDir + "\\dinput8.dll").c_str());
    DeleteFileA((targetDir + "\\GeneralsCoopLauncher.exe.old").c_str());
    const char* files[] = {
        "GeneralsCoop.exe", "d3d8.dll", "steam_api.dll", "steam_appid.txt",
        "libgcc_s_dw2-1.dll", "libwinpthread-1.dll", "libstdc++-6.dll", "WebView2Loader.dll"
    };
    for (const char* f : files) {
        std::string s = tmpDir + "\\" + f, d = targetDir + "\\" + f;
        if (FileExists(s)) CopyFileA(s.c_str(), d.c_str(), FALSE);
    }
    // Self-update launcher safely (Windows allows renaming a running .exe)
    std::string newLauncher = tmpDir + "\\GeneralsCoopLauncher.exe";
    if (FileExists(newLauncher)) {
        std::string curLauncher = targetDir + "\\GeneralsCoopLauncher.exe";
        std::string oldLauncher = targetDir + "\\GeneralsCoopLauncher.exe.old";
        MoveFileExA(curLauncher.c_str(), oldLauncher.c_str(), MOVEFILE_REPLACE_EXISTING);
        CopyFileA(newLauncher.c_str(), curLauncher.c_str(), FALSE);
    }
    // Native Co-op Lobby WND layout
    std::string newWnd = tmpDir + "\\Window\\Menus\\CoopLobbyMenu.wnd";
    if (FileExists(newWnd)) {
        CreateDirectoryA((targetDir + "\\Window").c_str(), nullptr);
        CreateDirectoryA((targetDir + "\\Window\\Menus").c_str(), nullptr);
        CopyFileA(newWnd.c_str(), (targetDir + "\\Window\\Menus\\CoopLobbyMenu.wnd").c_str(), FALSE);
    }
    std::string rmdirCmd = "cmd.exe /c rmdir /s /q \"" + tmpDir + "\"";
    if (CreateProcessA(nullptr, rmdirCmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, targetDir.c_str(), &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 10000);
        CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    }
    DeleteFileA(zipPath.c_str());
    return true;
}

void DoCheckUpdate(bool forceDownload) {
    if (g_busy) return;
    g_busy = true;
    PostStatus("Проверка обновлений...", "GitHub Releases", 15);
    std::string json;
    if (!HttpGetToString(kApiHost, kApiPath, json)) {
        PostStatus("Офлайн-режим (" + ReadLocalVersionTag() + ")", "Готов к запуску", 100);
        g_busy = false;
        return;
    }
    std::string remoteTag = ExtractJsonStr(json, 0, "tag_name");
    if (remoteTag.empty()) remoteTag = kCurrentAppVersion;

    // Find any GeneralsCoop*.zip asset in the latest release
    size_t pos = json.find("GeneralsCoop");
    while (pos != std::string::npos) {
        size_t qEnd = json.find('"', pos);
        if (qEnd != std::string::npos && qEnd - pos >= 4 &&
            json.compare(qEnd - 4, 4, ".zip") == 0) {
            break;
        }
        pos = json.find("GeneralsCoop", pos + 12);
    }
    if (pos == std::string::npos) {
        PostStatus("Установлена актуальная версия " + remoteTag, "Готов к запуску", 100);
        g_busy = false;
        return;
    }
    std::string stamp = ExtractJsonStr(json, pos, "updated_at");
    std::string url   = ExtractJsonStr(json, pos, "browser_download_url");
    std::string fullRemoteKey = remoteTag + "|" + stamp;
    std::string verFile = g_gameDir + "\\coop_version.txt";
    std::string localKey;
    if (FILE* f = std::fopen(verFile.c_str(), "rb")) {
        char b[160] = {}; size_t n = std::fread(b, 1, sizeof(b) - 1, f); std::fclose(f);
        localKey.assign(b, n);
        while (!localKey.empty() && (localKey.back() == '\r' || localKey.back() == '\n')) localKey.pop_back();
    }
    bool installed = FileExists(g_gameDir + "\\GeneralsCoop.exe") &&
                     FileExists(g_gameDir + "\\libgcc_s_dw2-1.dll") &&
                     FileExists(g_gameDir + "\\Window\\Menus\\CoopLobbyMenu.wnd");
    if (!forceDownload && installed && !stamp.empty() && fullRemoteKey == localKey) {
        PostStatus("Установлена актуальная версия " + remoteTag, "Актуально", 100);
    } else if (!url.empty() && !g_gameDir.empty()) {
        PostStatus("Загрузка обновления " + remoteTag + "...", "GitHub", 20);
        std::string zip = g_gameDir + "\\_coop_update.zip";
        if (HttpDownloadUrlToFile(url, zip) && ExtractZipTo(zip, g_gameDir)) {
            if (FILE* f = std::fopen(verFile.c_str(), "wb")) {
                std::fwrite(fullRemoteKey.data(), 1, fullRemoteKey.size(), f);
                std::fclose(f);
            }
            ScanInstalledGames();
            PushStateToUi();
            PostStatus("Обновление " + remoteTag + " установлено!", "Готово к запуску", 100);
        } else {
            PostStatus("Не удалось загрузить обновление " + remoteTag, "Проверьте интернет", 0);
        }
    } else {
        PostStatus("Готов к запуску (" + remoteTag + ")", remoteTag, 100);
    }
    g_busy = false;
}

void DoBrowseFolder() {
    BROWSEINFOW bi{};
    bi.hwndOwner = g_hwnd;
    bi.lpszTitle = L"Выберите папку с установленной игрой C&C: Generals (где лежит Generals.exe)";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    LPITEMIDLIST pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t path[MAX_PATH] = {};
        if (SHGetPathFromIDListW(pidl, path)) {
            g_gameDir = WideToUtf8(path);
            SaveSettings();
            ScanInstalledGames();
            PushStateToUi();
        }
        CoTaskMemFree(pidl);
    }
}

void DoLaunchGame() {
    SaveSettings();
    std::string exe = g_gameDir + "\\GeneralsCoop.exe";
    if (!FileExists(exe)) {
        PostStatus("GeneralsCoop.exe не найден — установка...", "", 10);
        DoCheckUpdate(true);
        if (!FileExists(exe)) return;
    }
    std::string cmd = "\"" + exe + "\"" + (g_cfg.borderless ? " -win" : "");
    STARTUPINFOA si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (CreateProcessA(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, g_gameDir.c_str(), &si, &pi)) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
        PostQuitMessage(0);
    }
}

void HandleWebMessage(const std::string& msg) {
    std::string cmd = ExtractJsonStr(msg, 0, "action");
    if (cmd.empty()) cmd = ExtractJsonStr(msg, 0, "cmd");
    if (cmd == "init" || cmd == "ready") {
        PushStateToUi();
        DoCheckUpdate(false);
    } else if (cmd == "dragWindow" || cmd == "drag") {
        ReleaseCapture();
        SendMessageW(g_hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
    } else if (cmd == "minimize") {
        ShowWindow(g_hwnd, SW_MINIMIZE);
    } else if (cmd == "maximize") {
        ShowWindow(g_hwnd, IsZoomed(g_hwnd) ? SW_RESTORE : SW_MAXIMIZE);
    } else if (cmd == "close") {
        PostQuitMessage(0);
    } else if (cmd == "openFolder") {
        ShellExecuteA(nullptr, "open", g_gameDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == "openGithub") {
        ShellExecuteA(nullptr, "open", "https://github.com/anth9sha/cnc-generals-coop", nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == "installOrUpdate" || cmd == "checkUpdate" || cmd == "installToSelected") {
        DoCheckUpdate(true);
    } else if (cmd == "rescan") {
        ScanInstalledGames();
        PushStateToUi();
    } else if (cmd == "browseFolder") {
        DoBrowseFolder();
    } else if (cmd == "selectDir" || cmd == "setGameDir") {
        std::string p = ExtractJsonStr(msg, 0, "path");
        if (!p.empty()) {
            // Unescape double backslashes from JSON
            std::string clean;
            for (size_t i = 0; i < p.size(); ++i) {
                if (p[i] == '\\' && i + 1 < p.size() && p[i + 1] == '\\') { clean.push_back('\\'); ++i; }
                else clean.push_back(p[i]);
            }
            g_gameDir = clean;
            SaveSettings();
            PushStateToUi();
        }
    } else if (cmd == "saveConfig" || cmd == "saveSettings") {
        g_cfg.borderless = msg.find("\"borderless\":true") != std::string::npos;
        g_cfg.camDrag    = msg.find("\"camDrag\":true") != std::string::npos;
        g_cfg.briefings  = msg.find("\"briefings\":true") != std::string::npos;
        auto parseNum = [&](const char* k, int defVal) -> int {
            size_t p = msg.find(std::string("\"") + k + "\":");
            if (p == std::string::npos) return defVal;
            return std::atoi(msg.c_str() + p + std::strlen(k) + 3);
        };
        g_cfg.targetFps = parseNum("targetFps", 60);
        g_cfg.aiPreset  = parseNum("aiPreset", 1);
        SaveSettings();
    } else if (cmd == "launch" || cmd == "play") {
        DoLaunchGame();
    }
}

// ---- Minimal COM Callback Helpers for MinGW WebView2 ----
template <typename Interface, typename Fn>
class ComCallback : public Interface {
    std::atomic<ULONG> m_ref{1};
    Fn m_fn;
public:
    explicit ComCallback(Fn fn) : m_fn(std::move(fn)) {}
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --m_ref; if (r == 0) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown) { *ppv = static_cast<Interface*>(this); AddRef(); return S_OK; }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    template <typename... Args>
    HRESULT InvokeImpl(Args... args) { return m_fn(args...); }
};

class MsgHandler final : public ICoreWebView2WebMessageReceivedEventHandler {
    std::atomic<ULONG> m_ref{1};
public:
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --m_ref; if (r == 0) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override { *ppv = this; AddRef(); return S_OK; }
    HRESULT STDMETHODCALLTYPE Invoke(ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) override {
        LPWSTR raw = nullptr;
        if (SUCCEEDED(args->get_WebMessageAsJson(&raw)) && raw) {
            HandleWebMessage(WideToUtf8(raw));
            CoTaskMemFree(raw);
        }
        return S_OK;
    }
};

class CtrlHandler final : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
    std::atomic<ULONG> m_ref{1};
public:
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --m_ref; if (r == 0) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override { *ppv = this; AddRef(); return S_OK; }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Controller* ctrl) override {
        if (FAILED(hr) || !ctrl) return S_OK;
        g_wvCtrl = ctrl;
        g_wvCtrl->AddRef();
        g_wvCtrl->get_CoreWebView2(&g_wv);
        RECT rc{}; GetClientRect(g_hwnd, &rc);
        g_wvCtrl->put_Bounds(rc);
        if (g_wv) {
            ICoreWebView2Settings* st = nullptr;
            if (SUCCEEDED(g_wv->get_Settings(&st)) && st) {
                st->put_AreDefaultContextMenusEnabled(FALSE);
                st->put_AreDevToolsEnabled(FALSE);
                st->put_IsStatusBarEnabled(FALSE);
                st->Release();
            }
            EventRegistrationToken tok{};
            g_wv->add_WebMessageReceived(new MsgHandler(), &tok);
            std::wstring htmlW = Utf8ToWide(GetLauncherUiHtml());
            g_wv->NavigateToString(htmlW.c_str());
        }
        return S_OK;
    }
};

class EnvHandler final : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
    std::atomic<ULONG> m_ref{1};
public:
    ULONG STDMETHODCALLTYPE AddRef() override { return ++m_ref; }
    ULONG STDMETHODCALLTYPE Release() override { ULONG r = --m_ref; if (r == 0) delete this; return r; }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void** ppv) override { *ppv = this; AddRef(); return S_OK; }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT hr, ICoreWebView2Environment* env) override {
        if (SUCCEEDED(hr) && env) {
            env->CreateCoreWebView2Controller(g_hwnd, new CtrlHandler());
        }
        return S_OK;
    }
};

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_SIZE:
            if (g_wvCtrl) { RECT rc{}; GetClientRect(hwnd, &rc); g_wvCtrl->put_Bounds(rc); }
            return 0;
        case WM_TIMER:
            if (g_wv) PushStateToUi();
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    g_exeDir = exePath;
    size_t sl = g_exeDir.find_last_of("\\/");
    if (sl != std::string::npos) g_exeDir.resize(sl);

    LoadSettings();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wc.hIconSm = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = CreateSolidBrush(RGB(15, 20, 28));
    wc.lpszClassName = L"GeneralsCoopWebViewLauncher";
    RegisterClassExW(&wc);

    int sx = (GetSystemMetrics(SM_CXSCREEN) - kWinW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - kWinH) / 2;
    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"C&C: Generals Co-op Launcher",
                             WS_POPUP | WS_VISIBLE | WS_MINIMIZEBOX | WS_MAXIMIZEBOX,
                             sx, sy, kWinW, kWinH, nullptr, nullptr, hInst, nullptr);
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    using FnCreateWv2 = HRESULT(STDAPICALLTYPE*)(PCWSTR, PCWSTR, ICoreWebView2EnvironmentOptions*,
                                                 ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler*);
    HMODULE hLoader = LoadLibraryA((g_exeDir + "\\WebView2Loader.dll").c_str());
    if (!hLoader) hLoader = LoadLibraryA("WebView2Loader.dll");
    auto fnCreate = hLoader ? reinterpret_cast<FnCreateWv2>(GetProcAddress(hLoader, "CreateCoreWebView2EnvironmentWithOptions")) : nullptr;

    if (!fnCreate) {
        MessageBoxW(g_hwnd, L"Не найден WebView2Loader.dll рядом с лаунчером!", L"Generals Co-op Launcher", MB_OK | MB_ICONERROR);
        return 1;
    }

    std::wstring userData = Utf8ToWide(GetLauncherDataDir() + "\\webview2_cache");
    fnCreate(nullptr, userData.c_str(), nullptr, new EnvHandler());
    SetTimer(g_hwnd, 1, 2500, nullptr);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(g_hwnd, 1);
    if (g_wv) g_wv->Release();
    if (g_wvCtrl) g_wvCtrl->Release();
    CoUninitialize();
    return 0;
}
