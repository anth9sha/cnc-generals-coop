#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kApiHost[]   = L"api.github.com";
constexpr wchar_t kApiPath[]   = L"/repos/anth9sha/cnc-generals-coop/releases/tags/v1.0";
constexpr wchar_t kUserAgent[] = L"GeneralsCoopLauncher/2.1";
constexpr int kWinW = 840;
constexpr int kWinH = 540;

// Palette: Dark Obsidian + Tactical Generals Gold + Military Emerald
constexpr COLORREF kBgMain     = RGB(11, 14, 20);
constexpr COLORREF kBgSide     = RGB(15, 19, 28);
constexpr COLORREF kBgCard     = RGB(20, 26, 38);
constexpr COLORREF kBgCardHi   = RGB(28, 36, 52);
constexpr COLORREF kBgPillOff  = RGB(28, 34, 46);
constexpr COLORREF kGold       = RGB(236, 188, 72);
constexpr COLORREF kGoldBright = RGB(255, 222, 128);
constexpr COLORREF kGoldDim    = RGB(130, 102, 40);
constexpr COLORREF kBorder     = RGB(42, 52, 70);
constexpr COLORREF kTextMain   = RGB(236, 240, 248);
constexpr COLORREF kTextMuted  = RGB(144, 156, 176);
constexpr COLORREF kGreen      = RGB(46, 184, 102);
constexpr COLORREF kGreenDark  = RGB(24, 96, 56);
constexpr COLORREF kGreenHi    = RGB(34, 126, 74);
constexpr COLORREF kAmber      = RGB(235, 160, 48);
constexpr COLORREF kRedHi      = RGB(196, 54, 54);

enum ActionId : int {
    kActNone = 0,
    kActMinimize,
    kActClose,
    kActTabGenerals,
    kActTabZeroHour,
    kActOpenFolder,
    kActOpenGithub,
    kActToggleBorderless,
    kActToggleCamDrag,
    kActToggleBriefings,
    kActFps30,
    kActFps60,
    kActFps120,
    kActFps144,
    kActHz60,
    kActHz30,
    kActAi0,
    kActAi1,
    kActAi3,
    kActAi2,
    kActCheckUpdate,
    kActPlay,
};

struct HitBox {
    RECT rc;
    int action;
};

struct LauncherSettings {
    bool borderless = true;
    bool camDrag = true;
    bool briefings = true;
    int targetFps = 60;
    int logicHz = 60;
    int aiPreset = 1; // 0=Vanilla, 1=Balanced, 3=Tough, 2=Hardcore
};

HWND g_hwnd = nullptr;
std::string g_gameDir;
LauncherSettings g_cfg;
int g_selectedGame = 0; // 0=Generals, 1=ZeroHour
int g_hoverAction = kActNone;
bool g_busy = false;
bool g_steamRunning = false;
int g_progressPct = 0;
std::wstring g_statusMain = L"Готов к запуску";
std::wstring g_statusSub  = L"Проверка обновлений...";
std::vector<HitBox> g_hitBoxes;

HFONT g_fHero = nullptr;
HFONT g_fTitle = nullptr;
HFONT g_fSection = nullptr;
HFONT g_fBold = nullptr;
HFONT g_fBody = nullptr;
HFONT g_fSmall = nullptr;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

bool IsSteamRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32 pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32First(snap, &pe)) {
        do {
            if (_stricmp(pe.szExeFile, "steam.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32Next(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

void LoadSettings() {
    std::string ini = g_gameDir + "\\coop_config.ini";
    g_cfg.borderless = GetPrivateProfileIntA("qol", "borderless_fullscreen", 1, ini.c_str()) != 0;
    g_cfg.camDrag    = GetPrivateProfileIntA("qol", "camera_drag_pan", 1, ini.c_str()) != 0;
    g_cfg.briefings  = GetPrivateProfileIntA("coop", "play_briefings", 1, ini.c_str()) != 0;
    g_cfg.targetFps  = GetPrivateProfileIntA("qol", "target_fps", 60, ini.c_str());
    g_cfg.logicHz    = GetPrivateProfileIntA("qol", "logic_hz", 60, ini.c_str());
    g_cfg.aiPreset   = GetPrivateProfileIntA("ai", "preset", 1, ini.c_str());
}

void SaveSettings() {
    std::string ini = g_gameDir + "\\coop_config.ini";
    char num[16];
    WritePrivateProfileStringA("coop", "enabled", "1", ini.c_str());
    WritePrivateProfileStringA("coop", "net_mode", "1", ini.c_str());
    WritePrivateProfileStringA("coop", "play_briefings", g_cfg.briefings ? "1" : "0", ini.c_str());
    WritePrivateProfileStringA("qol", "borderless_fullscreen", g_cfg.borderless ? "1" : "0", ini.c_str());
    WritePrivateProfileStringA("qol", "camera_drag_pan", g_cfg.camDrag ? "1" : "0", ini.c_str());
    std::snprintf(num, sizeof(num), "%d", g_cfg.targetFps);
    WritePrivateProfileStringA("qol", "target_fps", num, ini.c_str());
    std::snprintf(num, sizeof(num), "%d", g_cfg.logicHz);
    WritePrivateProfileStringA("qol", "logic_hz", num, ini.c_str());
    std::snprintf(num, sizeof(num), "%d", g_cfg.aiPreset);
    WritePrivateProfileStringA("ai", "preset", num, ini.c_str());
}

void RedrawNow() {
    if (!g_hwnd) return;
    InvalidateRect(g_hwnd, nullptr, FALSE);
    UpdateWindow(g_hwnd);
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void SetStatus(const wchar_t* mainText, const wchar_t* subText, int pct) {
    if (mainText) g_statusMain = mainText;
    if (subText) g_statusSub = subText;
    if (pct >= 0) g_progressPct = pct;
    RedrawNow();
}

// ---- WinHTTP Auto-Updater ----
bool HttpGetToString(const std::wstring& host, const std::wstring& path, std::string& out) {
    out.clear();
    HINTERNET hSess = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 5000, 5000, 8000, 10000);
    HINTERNET hConn = WinHttpConnect(hSess, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return false; }
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", path.c_str(), nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }
    WinHttpAddRequestHeaders(hReq, L"Accept: application/vnd.github+json\r\n", -1L, WINHTTP_ADDREQ_FLAG_ADD);

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD statusCode = 0, scSize = sizeof(statusCode);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
        if (statusCode == 200) {
            char buf[8192];
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                DWORD toRead = (avail < sizeof(buf)) ? avail : sizeof(buf);
                DWORD read = 0;
                if (!WinHttpReadData(hReq, buf, toRead, &read) || read == 0) break;
                out.append(buf, read);
            }
            ok = !out.empty();
        }
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return ok;
}

bool HttpDownloadUrlToFile(const std::string& urlUtf8, const std::string& dstPath) {
    std::wstring wurl = Utf8ToWide(urlUtf8);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256] = {}, pathBuf[2048] = {};
    uc.lpszHostName = hostBuf; uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;  uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) return false;

    HINTERNET hSess = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 6000, 6000, 15000, 25000);
    HINTERNET hConn = WinHttpConnect(hSess, uc.lpszHostName, uc.nPort, 0);
    if (!hConn) { WinHttpCloseHandle(hSess); return false; }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hReq = WinHttpOpenRequest(hConn, L"GET", uc.lpszUrlPath, nullptr,
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }
    DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD statusCode = 0, scSize = sizeof(statusCode);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
        DWORD totalLen = 0, tlSize = sizeof(totalLen);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &totalLen, &tlSize, WINHTTP_NO_HEADER_INDEX);
        if (statusCode == 200) {
            HANDLE hFile = CreateFileA(dstPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile != INVALID_HANDLE_VALUE) {
                char buf[32768];
                DWORD downloaded = 0, avail = 0;
                DWORD lastDraw = 0;
                ok = true;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    DWORD toRead = (avail < sizeof(buf)) ? avail : sizeof(buf);
                    DWORD read = 0;
                    if (!WinHttpReadData(hReq, buf, toRead, &read) || read == 0) break;
                    DWORD written = 0;
                    if (!WriteFile(hFile, buf, read, &written, nullptr) || written != read) { ok = false; break; }
                    downloaded += read;
                    DWORD now = GetTickCount();
                    if (totalLen > 0 && (now - lastDraw >= 80 || downloaded >= totalLen)) {
                        lastDraw = now;
                        int pct = 15 + static_cast<int>((static_cast<uint64_t>(downloaded) * 70) / totalLen);
                        wchar_t sub[128];
                        std::swprintf(sub, 128, L"Скачивание: %.1f / %.1f МБ",
                                      downloaded / 1048576.0, totalLen / 1048576.0);
                        SetStatus(L"Загрузка обновления с GitHub...", sub, pct);
                    }
                }
                CloseHandle(hFile);
                if (downloaded < 50000) ok = false;
            }
        }
    }
    WinHttpCloseHandle(hReq);
    WinHttpCloseHandle(hConn);
    WinHttpCloseHandle(hSess);
    return ok;
}

std::string ExtractJsonStringAfter(const std::string& json, size_t startPos, const char* key) {
    std::string needle = std::string("\"") + key + "\"";
    size_t pos = json.find(needle, startPos);
    if (pos == std::string::npos) return "";
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return "";
    pos = json.find('"', pos + 1);
    if (pos == std::string::npos) return "";
    size_t end = json.find('"', pos + 1);
    if (end == std::string::npos) return "";
    return json.substr(pos + 1, end - pos - 1);
}

std::string ReadSmallFile(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "";
    char buf[256] = {};
    size_t n = std::fread(buf, 1, sizeof(buf) - 1, f);
    std::fclose(f);
    std::string s(buf, n);
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ')) s.pop_back();
    return s;
}

void WriteSmallFile(const std::string& path, const std::string& text) {
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
    }
}

bool RunHiddenProcess(const std::string& cmdLine, const std::string& workDir) {
    STARTUPINFOA si{}; si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW; si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::string mutableCmd = cmdLine;
    if (!CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, workDir.c_str(), &si, &pi)) return false;
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess); CloseHandle(pi.hThread);
    return exitCode == 0;
}

bool ExtractUpdateZip(const std::string& zipPath) {
    std::string tmpDir = g_gameDir + "\\_coop_update_tmp";
    CreateDirectoryA(tmpDir.c_str(), nullptr);

    std::string tarCmd = "tar.exe -xf \"" + zipPath + "\" -C \"" + tmpDir + "\"";
    bool ok = RunHiddenProcess(tarCmd, g_gameDir);
    if (!ok) {
        std::string psCmd = "powershell.exe -NoProfile -Command \"Expand-Archive -LiteralPath '" +
                            zipPath + "' -DestinationPath '" + tmpDir + "' -Force\"";
        ok = RunHiddenProcess(psCmd, g_gameDir);
    }
    if (!ok) return false;

    DeleteFileA((g_gameDir + "\\dinput8.dll").c_str());

    const char* filesToCopy[] = {
        "GeneralsCoop.exe",
        "d3d8.dll",
        "steam_api.dll",
        "steam_appid.txt",
        "libgcc_s_dw2-1.dll",
        "libwinpthread-1.dll",
        "libstdc++-6.dll",
        "\xD0\xA7\xD0\x98\xD0\xA2\xD0\x90\xD0\x99_\xD0\x9C\xD0\x95\xD0\x9D\xD0\xAF.txt",
        "\xD0\xA3\xD0\xB4\xD0\xB0\xD0\xBB\xD0\xB8\xD1\x82\xD1\x8C_\xD0\x9A\xD0\xBE\xD0\xBE\xD0\xBF.bat",
    };
    for (const char* name : filesToCopy) {
        std::string src = tmpDir + "\\" + name;
        std::string dst = g_gameDir + "\\" + name;
        if (GetFileAttributesA(src.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileA(src.c_str(), dst.c_str(), FALSE);
        }
    }
    std::string cfgSrc = tmpDir + "\\coop_config.ini";
    std::string cfgDst = g_gameDir + "\\coop_config.ini";
    if (GetFileAttributesA(cfgDst.c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(cfgSrc.c_str()) != INVALID_FILE_ATTRIBUTES) {
        CopyFileA(cfgSrc.c_str(), cfgDst.c_str(), FALSE);
    }

    std::string selfSrc = tmpDir + "\\GeneralsCoopLauncher.exe";
    std::string selfDst = g_gameDir + "\\GeneralsCoopLauncher.exe";
    std::string selfOld = g_gameDir + "\\GeneralsCoopLauncher.exe.old";
    if (GetFileAttributesA(selfSrc.c_str()) != INVALID_FILE_ATTRIBUTES) {
        MoveFileExA(selfDst.c_str(), selfOld.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (!CopyFileA(selfSrc.c_str(), selfDst.c_str(), FALSE)) {
            MoveFileExA(selfOld.c_str(), selfDst.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }

    RunHiddenProcess("cmd.exe /c rmdir /s /q \"" + tmpDir + "\"", g_gameDir);
    DeleteFileA(zipPath.c_str());
    return true;
}

void DoCheckAndUpdate() {
    if (g_busy) return;
    g_busy = true;
    g_steamRunning = IsSteamRunning();
    DeleteFileA((g_gameDir + "\\GeneralsCoopLauncher.exe.old").c_str());
    SetStatus(L"Проверка обновлений...", L"Подключение к GitHub (anth9sha/cnc-generals-coop)", 12);

    std::string json;
    if (!HttpGetToString(kApiHost, kApiPath, json)) {
        SetStatus(L"Офлайн-режим", L"Нет связи с GitHub — можно запускать текущую версию", 100);
        g_busy = false;
        return;
    }

    size_t assetPos = json.find("GeneralsCoop-v1.0.zip");
    if (assetPos == std::string::npos) {
        SetStatus(L"Готов к запуску", L"Установлена актуальная сборка", 100);
        g_busy = false;
        return;
    }

    std::string remoteStamp = ExtractJsonStringAfter(json, assetPos, "updated_at");
    std::string downloadUrl = ExtractJsonStringAfter(json, assetPos, "browser_download_url");
    std::string verFile = g_gameDir + "\\coop_version.txt";
    std::string localStamp = ReadSmallFile(verFile);
    bool hasExe = GetFileAttributesA((g_gameDir + "\\GeneralsCoop.exe").c_str()) != INVALID_FILE_ATTRIBUTES &&
                  GetFileAttributesA((g_gameDir + "\\libgcc_s_dw2-1.dll").c_str()) != INVALID_FILE_ATTRIBUTES;

    if (!remoteStamp.empty() && remoteStamp == localStamp && hasExe) {
        SetStatus(L"Установлена последняя версия!", L"GeneralsCoop.exe • Direct3D 9 • Steam Spacewar • 60 FPS", 100);
    } else if (!downloadUrl.empty()) {
        std::string zipPath = g_gameDir + "\\_coop_update.zip";
        if (HttpDownloadUrlToFile(downloadUrl, zipPath)) {
            SetStatus(L"Установка обновления...", L"Распаковка GeneralsCoop.exe и библиотек...", 92);
            if (ExtractUpdateZip(zipPath)) {
                WriteSmallFile(verFile, remoteStamp);
                SetStatus(L"Обновление установлено!", L"Все файлы актуальны — нажмите «ИГРАТЬ»", 100);
            } else {
                DeleteFileA(zipPath.c_str());
                SetStatus(L"Ошибка распаковки", L"Попробуйте нажать «Проверить обновления» ещё раз", 0);
            }
        } else {
            SetStatus(L"Не удалось скачать обновление", L"Проверьте подключение к интернету", 0);
        }
    }
    g_busy = false;
    RedrawNow();
}

void DoLaunchGame() {
    if (g_busy) return;
    if (g_selectedGame == 1) {
        MessageBoxW(g_hwnd, L"Поддержка Zero Hour Co-op появится в следующем обновлении!\nСейчас выберите «C&C: Generals».",
                    L"C&C Co-op Command Center", MB_OK | MB_ICONINFORMATION);
        return;
    }

    SaveSettings();
    std::string exePath = g_gameDir + "\\GeneralsCoop.exe";
    if (GetFileAttributesA(exePath.c_str()) == INVALID_FILE_ATTRIBUTES ||
        GetFileAttributesA((g_gameDir + "\\libgcc_s_dw2-1.dll").c_str()) == INVALID_FILE_ATTRIBUTES) {
        DoCheckAndUpdate();
        if (GetFileAttributesA(exePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            MessageBoxW(g_hwnd, L"GeneralsCoop.exe не найден! Нажмите «Проверить обновления».",
                        L"C&C Co-op Command Center", MB_OK | MB_ICONERROR);
            return;
        }
    }

    std::string cmd = "\"" + exePath + "\"" + (g_cfg.borderless ? " -win" : "");
    STARTUPINFOA si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(exePath.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        0, nullptr, g_gameDir.c_str(), &si, &pi)) {
        MessageBoxW(g_hwnd, L"Не удалось запустить GeneralsCoop.exe!",
                    L"C&C Co-op Command Center", MB_OK | MB_ICONERROR);
        return;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    PostQuitMessage(0);
}

// ---- Custom Modern Tactical GDI Renderer ----
void FillRectCol(HDC dc, int x, int y, int w, int h, COLORREF c) {
    HBRUSH br = CreateSolidBrush(c);
    RECT rc{x, y, x + w, y + h};
    FillRect(dc, &rc, br);
    DeleteObject(br);
}

void DrawRoundRect(HDC dc, int x, int y, int w, int h, int rad, COLORREF fill, COLORREF border, int borderW = 1) {
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, borderW, border);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, x, y, x + w, y + h, rad, rad);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

void DrawTextBox(HDC dc, HFONT font, COLORREF col, int x, int y, int w, int h, const wchar_t* text, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SelectObject(dc, font);
    SetTextColor(dc, col);
    RECT rc{x, y, x + w, y + h};
    DrawTextW(dc, text, -1, &rc, fmt);
}

void AddHit(int x, int y, int w, int h, int act) {
    g_hitBoxes.push_back({RECT{x, y, x + w, y + h}, act});
}

void DrawToggleRow(HDC dc, int x, int y, int w, const wchar_t* label, const wchar_t* sub, bool val, int act) {
    bool hov = (g_hoverAction == act);
    DrawRoundRect(dc, x, y, w, 46, 8, hov ? kBgCardHi : kBgCard, hov ? kGoldDim : kBorder);
    DrawTextBox(dc, g_fBold, kTextMain, x + 14, y + 6, w - 90, 18, label);
    DrawTextBox(dc, g_fSmall, kTextMuted, x + 14, y + 24, w - 90, 16, sub);

    int px = x + w - 62;
    int py = y + 11;
    DrawRoundRect(dc, px, py, 48, 24, 24, val ? kGreenDark : kBgPillOff, val ? kGreen : kBorder);
    int kx = val ? (px + 26) : (px + 4);
    DrawRoundRect(dc, kx, py + 3, 18, 18, 18, val ? kGreen : RGB(130, 140, 158), val ? kGreen : RGB(130, 140, 158));
    AddHit(x, y, w, 46, act);
}

void DrawSegButton(HDC dc, int x, int y, int w, int h, const wchar_t* text, bool active, int act) {
    bool hov = (g_hoverAction == act);
    COLORREF fill = active ? RGB(52, 42, 18) : (hov ? kBgCardHi : kBgCard);
    COLORREF brd  = active ? kGold : (hov ? kGoldDim : kBorder);
    COLORREF txt  = active ? kGoldBright : (hov ? kTextMain : kTextMuted);
    DrawRoundRect(dc, x, y, w, h, 6, fill, brd, active ? 1 : 1);
    DrawTextBox(dc, active ? g_fBold : g_fBody, txt, x, y, w, h, text, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHit(x, y, w, h, act);
}

void PaintLauncher(HDC targetDc) {
    g_hitBoxes.clear();
    HDC dc = CreateCompatibleDC(targetDc);
    HBITMAP bmp = CreateCompatibleBitmap(targetDc, kWinW, kWinH);
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    SetBkMode(dc, TRANSPARENT);

    // Main background + sidebar
    FillRectCol(dc, 0, 0, kWinW, kWinH, kBgMain);
    FillRectCol(dc, 0, 0, 244, kWinH, kBgSide);
    FillRectCol(dc, 244, 0, 1, kWinH, kBorder);

    // Outer 1px tactical gold frame
    HPEN framePen = CreatePen(PS_SOLID, 1, kGoldDim);
    HGDIOBJ op = SelectObject(dc, framePen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, 0, 0, kWinW, kWinH);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(framePen);

    // Subtle top tactical ruler ticks
    for (int tx = 260; tx < kWinW - 96; tx += 8) {
        FillRectCol(dc, tx, 2, 1, (tx % 32 == 0) ? 5 : 3, RGB(95, 74, 30));
    }

    // Window control buttons (top-right)
    bool hovMin = (g_hoverAction == kActMinimize);
    bool hovCls = (g_hoverAction == kActClose);
    DrawRoundRect(dc, kWinW - 76, 10, 30, 24, 5, hovMin ? kBgCardHi : kBgMain, hovMin ? kGoldDim : kBgMain);
    DrawTextBox(dc, g_fBold, kTextMuted, kWinW - 76, 10, 30, 24, L"—", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHit(kWinW - 76, 10, 30, 24, kActMinimize);

    DrawRoundRect(dc, kWinW - 42, 10, 30, 24, 5, hovCls ? kRedHi : kBgMain, hovCls ? kRedHi : kBgMain);
    DrawTextBox(dc, g_fBold, hovCls ? RGB(255, 255, 255) : kTextMuted, kWinW - 42, 10, 30, 24, L"×", DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHit(kWinW - 42, 10, 30, 24, kActClose);

    // ---- LEFT SIDEBAR ----
    DrawTextBox(dc, g_fHero, kGold, 20, 22, 204, 28, L"GENERALS CO-OP");
    DrawTextBox(dc, g_fSmall, kTextMuted, 20, 48, 204, 16, L"COMMAND CENTER  •  v2.0 NATIVE");
    FillRectCol(dc, 20, 74, 204, 1, kBorder);

    DrawTextBox(dc, g_fSmall, kGoldDim, 20, 88, 200, 16, L"ВЫБОР ИГРЫ");

    // Game Card 1: C&C Generals
    bool genAct = (g_selectedGame == 0);
    bool genHov = (g_hoverAction == kActTabGenerals);
    DrawRoundRect(dc, 16, 110, 212, 70, 8, genAct ? RGB(30, 36, 48) : (genHov ? kBgCardHi : kBgCard),
                  genAct ? kGold : (genHov ? kGoldDim : kBorder));
    if (genAct) FillRectCol(dc, 16, 120, 4, 50, kGold);
    DrawTextBox(dc, g_fBold, genAct ? kGoldBright : kTextMain, 30, 118, 188, 20, L"C&C: Generals");
    DrawTextBox(dc, g_fSmall, kGreen, 30, 140, 188, 16, L"● Готово • 2–4P Кампания");
    DrawTextBox(dc, g_fSmall, kTextMuted, 30, 156, 188, 16, L"22 миссии • D3D9 • 60 Гц");
    AddHit(16, 110, 212, 70, kActTabGenerals);

    // Game Card 2: Zero Hour
    bool zhAct = (g_selectedGame == 1);
    bool zhHov = (g_hoverAction == kActTabZeroHour);
    DrawRoundRect(dc, 16, 190, 212, 64, 8, zhAct ? RGB(30, 36, 48) : (zhHov ? kBgCardHi : kBgCard),
                  zhAct ? kGold : (zhHov ? kGoldDim : kBorder));
    if (zhAct) FillRectCol(dc, 16, 200, 4, 44, kGold);
    DrawTextBox(dc, g_fBold, zhAct ? kGoldBright : kTextMuted, 30, 198, 188, 20, L"Generals: Zero Hour");
    DrawTextBox(dc, g_fSmall, kAmber, 30, 220, 188, 16, L"○ В разработке (скоро)");
    AddHit(16, 190, 212, 64, kActTabZeroHour);

    // System Status Card
    DrawTextBox(dc, g_fSmall, kGoldDim, 20, 276, 200, 16, L"СОСТОЯНИЕ СИСТЕМЫ");
    DrawRoundRect(dc, 16, 298, 212, 112, 8, kBgCard, kBorder);
    DrawTextBox(dc, g_fBold, g_steamRunning ? kGreen : kAmber, 28, 308, 190, 18,
                g_steamRunning ? L"● Steam запущен" : L"● Запустите Steam!");
    DrawTextBox(dc, g_fSmall, kTextMuted, 28, 326, 190, 16, L"Сеть: Spacewar (AppID 480)");
    DrawTextBox(dc, g_fBold, kGreen, 28, 350, 190, 18, L"● Direct3D 9 (d3d8to9)");
    DrawTextBox(dc, g_fSmall, kTextMuted, 28, 368, 190, 16, L"Shift+Tab + стабильный Alt+Tab");
    DrawTextBox(dc, g_fSmall, kTextMuted, 28, 386, 190, 16, L"Ингейм-лобби внутри игры");

    // Utility links at bottom of sidebar
    DrawSegButton(dc, 16, 484, 102, 34, L"Папка игры", false, kActOpenFolder);
    DrawSegButton(dc, 126, 484, 102, 34, L"GitHub", false, kActOpenGithub);

    // ---- RIGHT MAIN AREA ----
    int rx = 268;
    int rw = kWinW - rx - 24;

    DrawTextBox(dc, g_fTitle, kTextMain, rx, 22, rw - 60, 28,
                g_selectedGame == 0 ? L"Command & Conquer: Generals — Co-op" : L"Command & Conquer: Zero Hour — Co-op");
    DrawTextBox(dc, g_fSmall, kTextMuted, rx, 50, rw, 18,
                L"Нативный пересобранный движок • Без GenTool и прокси-DLL • Автообновление");
    FillRectCol(dc, rx, 74, rw, 1, kBorder);

    // Settings section: Display & Engine
    DrawTextBox(dc, g_fSection, kGold, rx, 88, rw, 20, L"НАСТРОЙКИ ГРАФИКИ И ДВИЖКА");

    DrawToggleRow(dc, rx, 114, rw,
                  L"Безрамочный полноэкранный режим (Borderless)",
                  L"Мгновенный Alt+Tab без вылетов и рабочий Steam Overlay (Shift+Tab)",
                  g_cfg.borderless, kActToggleBorderless);

    // FPS Limit segmented row
    DrawTextBox(dc, g_fSmall, kTextMuted, rx, 170, 160, 18, L"Лимит рендера (FPS):");
    int fw = (rw - 18) / 4;
    DrawSegButton(dc, rx,            190, fw, 32, L"30 FPS",  g_cfg.targetFps <= 30, kActFps30);
    DrawSegButton(dc, rx + (fw+6),   190, fw, 32, L"60 FPS ★", g_cfg.targetFps > 30 && g_cfg.targetFps <= 60, kActFps60);
    DrawSegButton(dc, rx + (fw+6)*2, 190, fw, 32, L"120 FPS", g_cfg.targetFps > 60 && g_cfg.targetFps <= 120, kActFps120);
    DrawSegButton(dc, rx + (fw+6)*3, 190, fw, 32, L"144 FPS", g_cfg.targetFps > 120, kActFps144);

    // Logic Hz segmented row
    DrawTextBox(dc, g_fSmall, kTextMuted, rx, 232, 260, 18, L"Частота игровой логики (можно менять и в лобби):");
    int hw = (rw - 8) / 2;
    DrawSegButton(dc, rx,          252, hw, 32, L"60 Гц — Плавная логика ★", g_cfg.logicHz >= 45, kActHz60);
    DrawSegButton(dc, rx + hw + 8, 252, hw, 32, L"30 Гц — Классика кампании", g_cfg.logicHz < 45,  kActHz30);

    // Controls & Campaign section
    DrawTextBox(dc, g_fSection, kGold, rx, 298, rw, 20, L"УПРАВЛЕНИЕ И КАМПАНИЯ");
    DrawToggleRow(dc, rx, 322, (rw - 8) / 2, L"Камера ПКМ / СКМ", L"Плавный скролл мышью", g_cfg.camDrag, kActToggleCamDrag);
    DrawToggleRow(dc, rx + (rw + 8) / 2, 322, (rw - 8) / 2, L"Видео-брифинги", L"Ролики .bik перед миссией", g_cfg.briefings, kActToggleBriefings);

    DrawTextBox(dc, g_fSmall, kTextMuted, rx, 378, 260, 18, L"Сложность ИИ врагов по умолчанию:");
    DrawSegButton(dc, rx,            398, fw, 30, L"Классика",  g_cfg.aiPreset == 0, kActAi0);
    DrawSegButton(dc, rx + (fw+6),   398, fw, 30, L"Баланс ★",  g_cfg.aiPreset == 1, kActAi1);
    DrawSegButton(dc, rx + (fw+6)*2, 398, fw, 30, L"Тяжело",    g_cfg.aiPreset == 3, kActAi3);
    DrawSegButton(dc, rx + (fw+6)*3, 398, fw, 30, L"Хардкор",   g_cfg.aiPreset == 2, kActAi2);

    // ---- BOTTOM DOCK: PROGRESS + PLAY ----
    FillRectCol(dc, rx, 440, rw, 1, kBorder);
    DrawTextBox(dc, g_fBold, kGoldBright, rx, 448, rw, 18, g_statusMain.c_str());
    DrawTextBox(dc, g_fSmall, kTextMuted, rx, 466, rw, 16, g_statusSub.c_str());

    // Progress bar
    DrawRoundRect(dc, rx, 486, rw, 6, 4, kBgCard, kBorder);
    if (g_progressPct > 0) {
        int pw = (rw * g_progressPct) / 100;
        if (pw < 6) pw = 6;
        DrawRoundRect(dc, rx, 486, pw, 6, 4, kGold, kGold);
    }

    // Update & Play buttons
    DrawSegButton(dc, rx, 498, 176, 32, L"↻  ОБНОВИТЬ", false, kActCheckUpdate);

    bool playHov = (g_hoverAction == kActPlay);
    COLORREF playBg  = g_busy ? kBgPillOff : (playHov ? kGreenHi : kGreenDark);
    COLORREF playBrd = g_busy ? kBorder    : kGreen;
    DrawRoundRect(dc, rx + 186, 496, rw - 186, 36, 7, playBg, playBrd);
    DrawTextBox(dc, g_fSection, g_busy ? kTextMuted : RGB(255, 255, 255),
                rx + 186, 496, rw - 186, 36,
                g_selectedGame == 0 ? L"▶   ИГРАТЬ В GENERALS CO-OP" : L"ZERO HOUR — СКОРО",
                DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    AddHit(rx + 186, 496, rw - 186, 36, kActPlay);

    BitBlt(targetDc, 0, 0, kWinW, kWinH, dc, 0, 0, SRCCOPY);
    SelectObject(dc, oldBmp);
    DeleteObject(bmp);
    DeleteDC(dc);
}

int HitTest(int mx, int my) {
    POINT pt{mx, my};
    for (auto it = g_hitBoxes.rbegin(); it != g_hitBoxes.rend(); ++it) {
        if (PtInRect(&it->rc, pt)) return it->action;
    }
    return kActNone;
}

void HandleAction(int act) {
    switch (act) {
        case kActMinimize: ShowWindow(g_hwnd, SW_MINIMIZE); break;
        case kActClose:    PostQuitMessage(0); break;
        case kActTabGenerals: g_selectedGame = 0; break;
        case kActTabZeroHour: g_selectedGame = 1; break;
        case kActOpenFolder: ShellExecuteA(nullptr, "open", g_gameDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL); break;
        case kActOpenGithub: ShellExecuteA(nullptr, "open", "https://github.com/anth9sha/cnc-generals-coop", nullptr, nullptr, SW_SHOWNORMAL); break;
        case kActToggleBorderless: g_cfg.borderless = !g_cfg.borderless; SaveSettings(); break;
        case kActToggleCamDrag:    g_cfg.camDrag    = !g_cfg.camDrag;    SaveSettings(); break;
        case kActToggleBriefings:  g_cfg.briefings  = !g_cfg.briefings;  SaveSettings(); break;
        case kActFps30:  g_cfg.targetFps = 30;  SaveSettings(); break;
        case kActFps60:  g_cfg.targetFps = 60;  SaveSettings(); break;
        case kActFps120: g_cfg.targetFps = 120; SaveSettings(); break;
        case kActFps144: g_cfg.targetFps = 144; SaveSettings(); break;
        case kActHz60:   g_cfg.logicHz = 60;    SaveSettings(); break;
        case kActHz30:   g_cfg.logicHz = 30;    SaveSettings(); break;
        case kActAi0:    g_cfg.aiPreset = 0;    SaveSettings(); break;
        case kActAi1:    g_cfg.aiPreset = 1;    SaveSettings(); break;
        case kActAi3:    g_cfg.aiPreset = 3;    SaveSettings(); break;
        case kActAi2:    g_cfg.aiPreset = 2;    SaveSettings(); break;
        case kActCheckUpdate: DoCheckAndUpdate(); break;
        case kActPlay:        DoLaunchGame(); break;
        default: break;
    }
    RedrawNow();
}

LRESULT CALLBACK LauncherWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC dc = BeginPaint(hwnd, &ps);
            PaintLauncher(dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_MOUSEMOVE: {
            int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            int nh = HitTest(mx, my);
            if (nh != g_hoverAction) {
                g_hoverAction = nh;
                SetCursor(LoadCursorA(nullptr, (nh != kActNone) ? IDC_HAND : IDC_ARROW));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
            int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
            int act = HitTest(mx, my);
            if (act != kActNone) {
                HandleAction(act);
            } else if (my < 72) {
                ReleaseCapture();
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            }
            return 0;
        }
        case WM_TIMER:
            g_steamRunning = IsSteamRunning();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_DESTROY:
            SaveSettings();
            PostQuitMessage(0);
            return 0;
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int) {
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    g_gameDir = exePath;
    size_t sl = g_gameDir.find_last_of("\\/");
    if (sl != std::string::npos) g_gameDir.resize(sl);

    LoadSettings();
    g_steamRunning = IsSteamRunning();

    g_fHero    = CreateFontW(21, 0, 0, 0, FW_BOLD,     FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fTitle   = CreateFontW(22, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fSection = CreateFontW(14, 0, 0, 0, FW_BOLD,     FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fBold    = CreateFontW(15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fBody    = CreateFontW(14, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fSmall   = CreateFontW(12, 0, 0, 0, FW_NORMAL,   FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = LauncherWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.lpszClassName = L"GeneralsCoopCommandCenter";
    RegisterClassExW(&wc);

    int sx = (GetSystemMetrics(SM_CXSCREEN) - kWinW) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - kWinH) / 2;

    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"C&C: Generals Co-op Command Center",
                             WS_POPUP | WS_VISIBLE | WS_MINIMIZEBOX,
                             sx, sy, kWinW, kWinH, nullptr, nullptr, hInst, nullptr);

    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);
    SetTimer(g_hwnd, 1, 2000, nullptr);

    DoCheckAndUpdate();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    KillTimer(g_hwnd, 1);
    DeleteObject(g_fHero);
    DeleteObject(g_fTitle);
    DeleteObject(g_fSection);
    DeleteObject(g_fBold);
    DeleteObject(g_fBody);
    DeleteObject(g_fSmall);
    return 0;
}
