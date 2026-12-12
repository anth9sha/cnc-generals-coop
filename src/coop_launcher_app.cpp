#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <commctrl.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr wchar_t kApiHost[] = L"api.github.com";
constexpr wchar_t kApiPath[] = L"/repos/anth9sha/cnc-generals-coop/releases/tags/v1.0";
constexpr wchar_t kUserAgent[] = L"GeneralsCoopLauncher/2.0";

enum CtrlId : int {
    kIdTabGenerals   = 101,
    kIdTabZeroHour   = 102,
    kIdChkBorderless = 201,
    kIdChkCamDrag    = 202,
    kIdChkBriefings  = 203,
    kIdCmbFps        = 204,
    kIdCmbLogicHz    = 205,
    kIdBtnUpdate     = 301,
    kIdBtnPlay       = 302,
};

HWND g_hwnd = nullptr;
HWND g_statusLbl = nullptr;
HWND g_subLbl = nullptr;
HWND g_prog = nullptr;
HWND g_chkBorderless = nullptr;
HWND g_chkCamDrag = nullptr;
HWND g_chkBriefings = nullptr;
HWND g_cmbFps = nullptr;
HWND g_cmbLogicHz = nullptr;
HWND g_btnPlay = nullptr;
HWND g_btnUpdate = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontBold = nullptr;
HFONT g_fontBody = nullptr;
HBRUSH g_bgBrush = nullptr;
std::string g_gameDir;
int g_selectedGame = 0; // 0 = Generals, 1 = Zero Hour (coming soon)
bool g_busy = false;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

void PumpUi() {
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void SetStatus(const wchar_t* mainText, const wchar_t* subText = L"", int pct = -1) {
    if (g_statusLbl && mainText) SetWindowTextW(g_statusLbl, mainText);
    if (g_subLbl && subText) SetWindowTextW(g_subLbl, subText);
    if (g_prog && pct >= 0) SendMessageW(g_prog, PBM_SETPOS, static_cast<WPARAM>(pct), 0);
    PumpUi();
}

void LoadSettingsToUi() {
    std::string ini = g_gameDir + "\\coop_config.ini";
    int borderless = GetPrivateProfileIntA("qol", "borderless_fullscreen", 1, ini.c_str());
    int camDrag    = GetPrivateProfileIntA("qol", "camera_drag_pan", 1, ini.c_str());
    int briefings  = GetPrivateProfileIntA("coop", "play_briefings", 1, ini.c_str());
    int fps        = GetPrivateProfileIntA("qol", "target_fps", 60, ini.c_str());
    int logicHz    = GetPrivateProfileIntA("qol", "logic_hz", 60, ini.c_str());

    SendMessageW(g_chkBorderless, BM_SETCHECK, borderless ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chkCamDrag,    BM_SETCHECK, camDrag ? BST_CHECKED : BST_UNCHECKED, 0);
    SendMessageW(g_chkBriefings,  BM_SETCHECK, briefings ? BST_CHECKED : BST_UNCHECKED, 0);

    int fpsIdx = 1; // 60
    if (fps <= 30) fpsIdx = 0;
    else if (fps <= 60) fpsIdx = 1;
    else if (fps <= 120) fpsIdx = 2;
    else fpsIdx = 3;
    SendMessageW(g_cmbFps, CB_SETCURSEL, fpsIdx, 0);
    SendMessageW(g_cmbLogicHz, CB_SETCURSEL, (logicHz >= 45) ? 0 : 1, 0);
}

void SaveSettingsFromUi() {
    std::string ini = g_gameDir + "\\coop_config.ini";
    bool borderless = SendMessageW(g_chkBorderless, BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool camDrag    = SendMessageW(g_chkCamDrag,    BM_GETCHECK, 0, 0) == BST_CHECKED;
    bool briefings  = SendMessageW(g_chkBriefings,  BM_GETCHECK, 0, 0) == BST_CHECKED;

    static constexpr int kFpsVals[4] = {30, 60, 120, 144};
    int fpsIdx = static_cast<int>(SendMessageW(g_cmbFps, CB_GETCURSEL, 0, 0));
    if (fpsIdx < 0 || fpsIdx > 3) fpsIdx = 1;
    int logicIdx = static_cast<int>(SendMessageW(g_cmbLogicHz, CB_GETCURSEL, 0, 0));
    int logicHz = (logicIdx == 1) ? 30 : 60;

    char num[16];
    WritePrivateProfileStringA("coop", "enabled", "1", ini.c_str());
    WritePrivateProfileStringA("coop", "net_mode", "1", ini.c_str());
    WritePrivateProfileStringA("coop", "play_briefings", briefings ? "1" : "0", ini.c_str());
    WritePrivateProfileStringA("qol", "borderless_fullscreen", borderless ? "1" : "0", ini.c_str());
    WritePrivateProfileStringA("qol", "camera_drag_pan", camDrag ? "1" : "0", ini.c_str());
    std::snprintf(num, sizeof(num), "%d", kFpsVals[fpsIdx]);
    WritePrivateProfileStringA("qol", "target_fps", num, ini.c_str());
    std::snprintf(num, sizeof(num), "%d", logicHz);
    WritePrivateProfileStringA("qol", "logic_hz", num, ini.c_str());
}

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
                ok = true;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    DWORD toRead = (avail < sizeof(buf)) ? avail : sizeof(buf);
                    DWORD read = 0;
                    if (!WinHttpReadData(hReq, buf, toRead, &read) || read == 0) break;
                    DWORD written = 0;
                    if (!WriteFile(hFile, buf, read, &written, nullptr) || written != read) { ok = false; break; }
                    downloaded += read;
                    if (totalLen > 0) {
                        int pct = 20 + static_cast<int>((static_cast<uint64_t>(downloaded) * 65) / totalLen);
                        wchar_t sub[128];
                        std::swprintf(sub, 128, L"Скачано: %lu / %lu КБ", downloaded / 1024, totalLen / 1024);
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

    // Remove legacy v1 proxy dinput8.dll so native GeneralsCoop.exe runs cleanly
    DeleteFileA((g_gameDir + "\\dinput8.dll").c_str());

    const char* filesToCopy[] = {
        "GeneralsCoop.exe",
        "d3d8.dll",
        "steam_api.dll",
        "steam_appid.txt",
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

    // Self-update launcher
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
    EnableWindow(g_btnPlay, FALSE);
    EnableWindow(g_btnUpdate, FALSE);

    DeleteFileA((g_gameDir + "\\GeneralsCoopLauncher.exe.old").c_str());
    SetStatus(L"Проверка обновлений...", L"GitHub: anth9sha/cnc-generals-coop", 15);

    std::string json;
    if (!HttpGetToString(kApiHost, kApiPath, json)) {
        SetStatus(L"Офлайн-режим (нет связи с GitHub)", L"Можно запускать установленную версию", 100);
        EnableWindow(g_btnPlay, TRUE);
        EnableWindow(g_btnUpdate, TRUE);
        g_busy = false;
        return;
    }

    size_t assetPos = json.find("GeneralsCoop-v1.0.zip");
    if (assetPos == std::string::npos) {
        SetStatus(L"Готов к запуску", L"", 100);
        EnableWindow(g_btnPlay, TRUE);
        EnableWindow(g_btnUpdate, TRUE);
        g_busy = false;
        return;
    }

    std::string remoteStamp = ExtractJsonStringAfter(json, assetPos, "updated_at");
    std::string downloadUrl = ExtractJsonStringAfter(json, assetPos, "browser_download_url");
    std::string verFile = g_gameDir + "\\coop_version.txt";
    std::string localStamp = ReadSmallFile(verFile);
    bool hasExe = GetFileAttributesA((g_gameDir + "\\GeneralsCoop.exe").c_str()) != INVALID_FILE_ATTRIBUTES;

    if (!remoteStamp.empty() && remoteStamp == localStamp && hasExe) {
        SetStatus(L"Установлена последняя версия!", L"GeneralsCoop.exe (Native D3D9 + Shift+Tab + 60Hz)", 100);
    } else if (!downloadUrl.empty()) {
        std::string zipPath = g_gameDir + "\\_coop_update.zip";
        if (HttpDownloadUrlToFile(downloadUrl, zipPath)) {
            SetStatus(L"Распаковка обновления...", L"Обновляем GeneralsCoop.exe и d3d8to9...", 90);
            if (ExtractUpdateZip(zipPath)) {
                WriteSmallFile(verFile, remoteStamp);
                SetStatus(L"Обновление установлено!", L"Нажмите «ИГРАТЬ» для запуска C&C: Generals Co-op", 100);
            } else {
                DeleteFileA(zipPath.c_str());
                SetStatus(L"Ошибка распаковки", L"Попробуйте ещё раз", 0);
            }
        } else {
            SetStatus(L"Не удалось скачать обновление", L"Проверьте интернет-соединение", 0);
        }
    }

    EnableWindow(g_btnPlay, TRUE);
    EnableWindow(g_btnUpdate, TRUE);
    g_busy = false;
}

void DoLaunchGame() {
    if (g_selectedGame == 1) {
        MessageBoxW(g_hwnd, L"Поддержка Zero Hour Co-op появится в следующем обновлении!",
                    L"C&C Generals Co-op Launcher", MB_OK | MB_ICONINFORMATION);
        return;
    }

    SaveSettingsFromUi();
    std::string exePath = g_gameDir + "\\GeneralsCoop.exe";
    if (GetFileAttributesA(exePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        SetStatus(L"GeneralsCoop.exe не найден — скачиваем...", L"", 10);
        DoCheckAndUpdate();
        if (GetFileAttributesA(exePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
            MessageBoxW(g_hwnd, L"Не найден GeneralsCoop.exe! Нажмите «Проверить обновления».",
                        L"C&C Generals Co-op Launcher", MB_OK | MB_ICONERROR);
            return;
        }
    }

    bool borderless = SendMessageW(g_chkBorderless, BM_GETCHECK, 0, 0) == BST_CHECKED;
    std::string cmd = "\"" + exePath + "\"" + (borderless ? " -win" : "");
    STARTUPINFOA si{}; si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(exePath.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        0, nullptr, g_gameDir.c_str(), &si, &pi)) {
        MessageBoxW(g_hwnd, L"Не удалось запустить GeneralsCoop.exe!",
                    L"C&C Generals Co-op Launcher", MB_OK | MB_ICONERROR);
        return;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    PostQuitMessage(0);
}

LRESULT CALLBACK LauncherWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == kIdTabGenerals) {
                g_selectedGame = 0;
                SetWindowTextW(g_btnPlay, L"ИГРАТЬ В C&C: GENERALS (CO-OP)");
            } else if (id == kIdTabZeroHour) {
                g_selectedGame = 1;
                SetWindowTextW(g_btnPlay, L"ZERO HOUR (СКОРО)");
            } else if (id == kIdBtnUpdate) {
                DoCheckAndUpdate();
            } else if (id == kIdBtnPlay) {
                DoLaunchGame();
            }
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkColor(hdc, RGB(14, 17, 24));
            SetTextColor(hdc, (ctrl == g_subLbl) ? RGB(165, 175, 190) : RGB(242, 200, 90));
            return reinterpret_cast<LRESULT>(g_bgBrush);
        }
        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g_bgBrush);
            HPEN pen = CreatePen(PS_SOLID, 1, RGB(196, 152, 54));
            HGDIOBJ oldPen = SelectObject(hdc, pen);
            HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(NULL_BRUSH));
            Rectangle(hdc, 2, 2, rc.right - 2, rc.bottom - 2);
            SelectObject(hdc, oldBr);
            SelectObject(hdc, oldPen);
            DeleteObject(pen);
            return 1;
        }
        case WM_DESTROY:
            SaveSettingsFromUi();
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

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&icc);

    g_bgBrush = CreateSolidBrush(RGB(14, 17, 24));
    g_fontTitle = CreateFontW(22, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontBold  = CreateFontW(15, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    g_fontBody  = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, RUSSIAN_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = LauncherWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = g_bgBrush;
    wc.lpszClassName = L"GeneralsCoopLauncherWnd2";
    RegisterClassExW(&wc);

    int w = 520, h = 420;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"C&C: Generals Co-op Launcher",
                             WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_VISIBLE,
                             sx, sy, w, h, nullptr, nullptr, hInst, nullptr);

    auto mkFont = [](HWND c, HFONT f) { SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(f), TRUE); };

    HWND lblTitle = CreateWindowExW(0, L"STATIC", L"COMMAND & CONQUER: GENERALS — CO-OP",
                                    WS_CHILD | WS_VISIBLE | SS_CENTER, 16, 14, w - 48, 28, g_hwnd, nullptr, hInst, nullptr);
    mkFont(lblTitle, g_fontTitle);

    // Game selector tabs
    HWND btnGen = CreateWindowExW(0, L"BUTTON", L"C&C: Generals (Готово)",
                                  WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 24, 52, 224, 32, g_hwnd, reinterpret_cast<HMENU>(kIdTabGenerals), hInst, nullptr);
    HWND btnZH  = CreateWindowExW(0, L"BUTTON", L"Zero Hour (Скоро)",
                                  WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 256, 52, 224, 32, g_hwnd, reinterpret_cast<HMENU>(kIdTabZeroHour), hInst, nullptr);
    mkFont(btnGen, g_fontBold); mkFont(btnZH, g_fontBody);

    // Settings
    HWND lblSet = CreateWindowExW(0, L"STATIC", L"НАСТРОЙКИ ИГРЫ И ДВИЖКА:",
                                  WS_CHILD | WS_VISIBLE, 24, 98, 440, 22, g_hwnd, nullptr, hInst, nullptr);
    mkFont(lblSet, g_fontBold);

    g_chkBorderless = CreateWindowExW(0, L"BUTTON", L"Безрамочный фуллскрин (стабильный Alt+Tab + Shift+Tab)",
                                      WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 24, 126, 460, 24, g_hwnd, reinterpret_cast<HMENU>(kIdChkBorderless), hInst, nullptr);
    g_chkCamDrag    = CreateWindowExW(0, L"BUTTON", L"Плавное перетаскивание камеры ПКМ / СКМ",
                                      WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 24, 154, 460, 24, g_hwnd, reinterpret_cast<HMENU>(kIdChkCamDrag), hInst, nullptr);
    g_chkBriefings  = CreateWindowExW(0, L"BUTTON", L"Показывать видео-брифинги миссий (.bik)",
                                      WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 24, 182, 460, 24, g_hwnd, reinterpret_cast<HMENU>(kIdChkBriefings), hInst, nullptr);
    mkFont(g_chkBorderless, g_fontBody); mkFont(g_chkCamDrag, g_fontBody); mkFont(g_chkBriefings, g_fontBody);

    HWND lblFps = CreateWindowExW(0, L"STATIC", L"Лимит кадров (FPS):", WS_CHILD | WS_VISIBLE, 24, 218, 170, 22, g_hwnd, nullptr, hInst, nullptr);
    g_cmbFps = CreateWindowExW(0, L"COMBOBOX", nullptr, WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 200, 214, 280, 140, g_hwnd, reinterpret_cast<HMENU>(kIdCmbFps), hInst, nullptr);
    SendMessageW(g_cmbFps, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"30 FPS (Классика)"));
    SendMessageW(g_cmbFps, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"60 FPS (Рекомендуется)"));
    SendMessageW(g_cmbFps, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"120 FPS"));
    SendMessageW(g_cmbFps, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"144 FPS"));
    mkFont(lblFps, g_fontBody); mkFont(g_cmbFps, g_fontBody);

    HWND lblHz = CreateWindowExW(0, L"STATIC", L"Частота логики (Hz):", WS_CHILD | WS_VISIBLE, 24, 250, 170, 22, g_hwnd, nullptr, hInst, nullptr);
    g_cmbLogicHz = CreateWindowExW(0, L"COMBOBOX", nullptr, WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST, 200, 246, 280, 100, g_hwnd, reinterpret_cast<HMENU>(kIdCmbLogicHz), hInst, nullptr);
    SendMessageW(g_cmbLogicHz, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"60 Гц (Плавная логика)"));
    SendMessageW(g_cmbLogicHz, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"30 Гц (Классика кампании)"));
    mkFont(lblHz, g_fontBody); mkFont(g_cmbLogicHz, g_fontBody);

    // Status & progress
    g_statusLbl = CreateWindowExW(0, L"STATIC", L"Готов к запуску", WS_CHILD | WS_VISIBLE | SS_CENTER, 24, 286, 456, 20, g_hwnd, nullptr, hInst, nullptr);
    g_subLbl    = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTER, 24, 306, 456, 18, g_hwnd, nullptr, hInst, nullptr);
    g_prog      = CreateWindowExW(0, PROGRESS_CLASSW, nullptr, WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 24, 328, 456, 14, g_hwnd, nullptr, hInst, nullptr);
    SendMessageW(g_prog, PBM_SETRANGE, 0, MAKELPARAM(0, 100));
    mkFont(g_statusLbl, g_fontBold); mkFont(g_subLbl, g_fontBody);

    // Action buttons
    g_btnUpdate = CreateWindowExW(0, L"BUTTON", L"Обновить", WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON, 24, 350, 126, 36, g_hwnd, reinterpret_cast<HMENU>(kIdBtnUpdate), hInst, nullptr);
    g_btnPlay   = CreateWindowExW(0, L"BUTTON", L"ИГРАТЬ В C&C: GENERALS (CO-OP)", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON, 158, 350, 322, 36, g_hwnd, reinterpret_cast<HMENU>(kIdBtnPlay), hInst, nullptr);
    mkFont(g_btnUpdate, g_fontBody); mkFont(g_btnPlay, g_fontBold);

    LoadSettingsToUi();
    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    // Auto-check updates on startup (non-blocking feel)
    DoCheckAndUpdate();

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    DeleteObject(g_fontTitle);
    DeleteObject(g_fontBold);
    DeleteObject(g_fontBody);
    DeleteObject(g_bgBrush);
    return 0;
}
