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
constexpr wchar_t kUserAgent[] = L"GeneralsCoopLauncher/1.0";

HWND g_hwnd = nullptr;
HWND g_statusLbl = nullptr;
HWND g_subLbl = nullptr;
HWND g_prog = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontBody = nullptr;
HBRUSH g_bgBrush = nullptr;
std::string g_gameDir;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring out(n - 1, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, out.data(), n);
    return out;
}

void SetStatus(const wchar_t* mainText, const wchar_t* subText = L"", int pct = -1) {
    if (g_statusLbl && mainText) SetWindowTextW(g_statusLbl, mainText);
    if (g_subLbl && subText) SetWindowTextW(g_subLbl, subText);
    if (g_prog && pct >= 0) SendMessageW(g_prog, PBM_SETPOS, static_cast<WPARAM>(pct), 0);
    MSG msg{};
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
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
                                        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                        WINHTTP_FLAG_SECURE);
    if (!hReq) { WinHttpCloseHandle(hConn); WinHttpCloseHandle(hSess); return false; }

    WinHttpAddRequestHeaders(hReq, L"Accept: application/vnd.github+json\r\n", -1L, WINHTTP_ADDREQ_FLAG_ADD);

    bool ok = false;
    if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(hReq, nullptr)) {
        DWORD statusCode = 0;
        DWORD scSize = sizeof(statusCode);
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
    wchar_t hostBuf[256] = {};
    wchar_t pathBuf[2048] = {};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) return false;

    HINTERNET hSess = WinHttpOpen(kUserAgent, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                  WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSess) return false;
    WinHttpSetTimeouts(hSess, 6000, 6000, 15000, 20000);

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
        DWORD statusCode = 0;
        DWORD scSize = sizeof(statusCode);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
        DWORD totalLen = 0;
        DWORD tlSize = sizeof(totalLen);
        WinHttpQueryHeaders(hReq, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &totalLen, &tlSize, WINHTTP_NO_HEADER_INDEX);

        if (statusCode == 200) {
            HANDLE hFile = CreateFileA(dstPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                       CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hFile != INVALID_HANDLE_VALUE) {
                char buf[16384];
                DWORD downloaded = 0;
                DWORD avail = 0;
                ok = true;
                while (WinHttpQueryDataAvailable(hReq, &avail) && avail > 0) {
                    DWORD toRead = (avail < sizeof(buf)) ? avail : sizeof(buf);
                    DWORD read = 0;
                    if (!WinHttpReadData(hReq, buf, toRead, &read) || read == 0) break;
                    DWORD written = 0;
                    if (!WriteFile(hFile, buf, read, &written, nullptr) || written != read) {
                        ok = false;
                        break;
                    }
                    downloaded += read;
                    if (totalLen > 0) {
                        int pct = 25 + static_cast<int>((static_cast<uint64_t>(downloaded) * 55) / totalLen);
                        wchar_t sub[128];
                        std::swprintf(sub, 128, L"Загрузка обновления: %lu / %lu КБ",
                                      downloaded / 1024, totalLen / 1024);
                        SetStatus(L"Скачивание обновления...", sub, pct);
                    }
                }
                CloseHandle(hFile);
                if (downloaded < 10000) ok = false;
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
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
}

bool RunHiddenProcess(const std::string& cmdLine, const std::string& workDir) {
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::string mutableCmd = cmdLine;
    if (!CreateProcessA(nullptr, mutableCmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NO_WINDOW, nullptr, workDir.c_str(), &si, &pi)) {
        return false;
    }
    WaitForSingleObject(pi.hProcess, 30000);
    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return exitCode == 0;
}

bool ExtractUpdateZip(const std::string& zipPath) {
    std::string tmpDir = g_gameDir + "\\_coop_update_tmp";
    CreateDirectoryA(tmpDir.c_str(), nullptr);

    // Extract with Windows built-in bsdtar (Windows 10/11), fallback to PowerShell Expand-Archive
    std::string tarCmd = "tar.exe -xf \"" + zipPath + "\" -C \"" + tmpDir + "\"";
    bool ok = RunHiddenProcess(tarCmd, g_gameDir);
    if (!ok) {
        std::string psCmd = "powershell.exe -NoProfile -Command \"Expand-Archive -LiteralPath '" +
                            zipPath + "' -DestinationPath '" + tmpDir + "' -Force\"";
        ok = RunHiddenProcess(psCmd, g_gameDir);
    }
    if (!ok) return false;

    // Copy updated files into game dir, preserving user's existing coop_config.ini
    const char* alwaysCopy[] = {
        "dinput8.dll",
        "steam_api.dll",
        "steam_appid.txt",
        "\xD0\xA7\xD0\x98\xD0\xA2\xD0\x90\xD0\x99_\xD0\x9C\xD0\x95\xD0\x9D\xD0\xAF.txt",
        "\xD0\xA3\xD0\xB4\xD0\xB0\xD0\xBB\xD0\xB8\xD1\x82\xD1\x8C_\xD0\x9A\xD0\xBE\xD0\xBE\xD0\xBF.bat",
    };
    for (const char* name : alwaysCopy) {
        std::string src = tmpDir + "\\" + name;
        std::string dst = g_gameDir + "\\" + name;
        if (GetFileAttributesA(src.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileA(src.c_str(), dst.c_str(), FALSE);
        }
    }
    // Only copy coop_config.ini if user doesn't have one yet
    std::string cfgSrc = tmpDir + "\\coop_config.ini";
    std::string cfgDst = g_gameDir + "\\coop_config.ini";
    if (GetFileAttributesA(cfgDst.c_str()) == INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(cfgSrc.c_str()) != INVALID_FILE_ATTRIBUTES) {
        CopyFileA(cfgSrc.c_str(), cfgDst.c_str(), FALSE);
    }
    // Self-update launcher if newer binary is inside archive
    std::string selfSrc = tmpDir + "\\GeneralsCoopLauncher.exe";
    std::string selfDst = g_gameDir + "\\GeneralsCoopLauncher.exe";
    std::string selfOld = g_gameDir + "\\GeneralsCoopLauncher.exe.old";
    if (GetFileAttributesA(selfSrc.c_str()) != INVALID_FILE_ATTRIBUTES) {
        MoveFileExA(selfDst.c_str(), selfOld.c_str(), MOVEFILE_REPLACE_EXISTING);
        if (!CopyFileA(selfSrc.c_str(), selfDst.c_str(), FALSE)) {
            MoveFileExA(selfOld.c_str(), selfDst.c_str(), MOVEFILE_REPLACE_EXISTING);
        }
    }

    // Cleanup temp dir & zip
    RunHiddenProcess("cmd.exe /c rmdir /s /q \"" + tmpDir + "\"", g_gameDir);
    DeleteFileA(zipPath.c_str());
    return true;
}

void CheckAndUpdate() {
    // Clean up leftover .old from previous self-update
    DeleteFileA((g_gameDir + "\\GeneralsCoopLauncher.exe.old").c_str());

    SetStatus(L"Проверка обновлений...", L"Подключение к GitHub (anth9sha/cnc-generals-coop)", 15);
    std::string json;
    if (!HttpGetToString(kApiHost, kApiPath, json)) {
        SetStatus(L"Нет связи с GitHub", L"Запуск текущей установленной версии...", 100);
        Sleep(400);
        return;
    }

    size_t assetPos = json.find("GeneralsCoop-v1.0.zip");
    if (assetPos == std::string::npos) {
        SetStatus(L"Актуальная версия", L"Запуск игры...", 100);
        Sleep(250);
        return;
    }

    std::string remoteStamp = ExtractJsonStringAfter(json, assetPos, "updated_at");
    std::string downloadUrl = ExtractJsonStringAfter(json, assetPos, "browser_download_url");
    std::string verFile = g_gameDir + "\\coop_version.txt";
    std::string localStamp = ReadSmallFile(verFile);
    bool hasDll = GetFileAttributesA((g_gameDir + "\\dinput8.dll").c_str()) != INVALID_FILE_ATTRIBUTES;

    if (!remoteStamp.empty() && remoteStamp == localStamp && hasDll) {
        SetStatus(L"Установлена последняя версия!", L"Обновление не требуется — запуск игры...", 100);
        Sleep(350);
        return;
    }

    if (downloadUrl.empty()) {
        SetStatus(L"Запуск игры...", L"", 100);
        return;
    }

    SetStatus(L"Найдено обновление!", L"Скачивание GeneralsCoop-v1.0.zip...", 25);
    std::string zipPath = g_gameDir + "\\_coop_update.zip";
    if (!HttpDownloadUrlToFile(downloadUrl, zipPath)) {
        SetStatus(L"Не удалось скачать обновление", L"Запуск текущей версии...", 100);
        Sleep(600);
        return;
    }

    SetStatus(L"Установка обновления...", L"Распаковка файлов мода...", 85);
    if (ExtractUpdateZip(zipPath)) {
        WriteSmallFile(verFile, remoteStamp);
        SetStatus(L"Обновление установлено!", L"Запуск C&C: Generals Co-op...", 100);
        Sleep(450);
    } else {
        DeleteFileA(zipPath.c_str());
        SetStatus(L"Ошибка распаковки", L"Запуск текущей версии...", 100);
        Sleep(600);
    }
}

bool LaunchGenerals() {
    std::string exePath = g_gameDir + "\\Generals.exe";
    if (GetFileAttributesA(exePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxW(g_hwnd,
                    L"Файл Generals.exe не найден в этой папке!\n\n"
                    L"Помести GeneralsCoopLauncher.exe в папку с установленной игрой (рядом с Generals.exe).",
                    L"C&C Generals Co-op Launcher", MB_OK | MB_ICONERROR);
        return false;
    }

    std::string cmd = "\"" + exePath + "\" -win";
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessA(exePath.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        0, nullptr, g_gameDir.c_str(), &si, &pi)) {
        MessageBoxW(g_hwnd, L"Не удалось запустить Generals.exe!", L"C&C Generals Co-op Launcher", MB_OK | MB_ICONERROR);
        return false;
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return true;
}

LRESULT CALLBACK LauncherWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wParam);
            HWND ctrl = reinterpret_cast<HWND>(lParam);
            SetBkColor(hdc, RGB(14, 16, 20));
            SetTextColor(hdc, (ctrl == g_subLbl) ? RGB(175, 182, 192) : RGB(240, 198, 92));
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

    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_PROGRESS_CLASS};
    InitCommonControlsEx(&icc);

    g_bgBrush = CreateSolidBrush(RGB(14, 16, 20));
    g_fontTitle = CreateFontW(20, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                              RUSSIAN_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                              CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    g_fontBody = CreateFontW(15, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                             RUSSIAN_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = LauncherWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorA(nullptr, IDC_ARROW);
    wc.hbrBackground = g_bgBrush;
    wc.lpszClassName = L"GeneralsCoopLauncherWnd";
    RegisterClassExW(&wc);

    int w = 440, h = 155;
    int sx = (GetSystemMetrics(SM_CXSCREEN) - w) / 2;
    int sy = (GetSystemMetrics(SM_CYSCREEN) - h) / 2;

    g_hwnd = CreateWindowExW(WS_EX_APPWINDOW, wc.lpszClassName, L"C&C: Generals Co-op",
                             WS_POPUP | WS_VISIBLE, sx, sy, w, h, nullptr, nullptr, hInst, nullptr);

    HWND titleLbl = CreateWindowExW(0, L"STATIC", L"C&C: GENERALS — CO-OP LAUNCHER",
                                    WS_CHILD | WS_VISIBLE | SS_CENTER,
                                    16, 16, w - 32, 26, g_hwnd, nullptr, hInst, nullptr);
    SendMessageW(titleLbl, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontTitle), TRUE);

    g_statusLbl = CreateWindowExW(0, L"STATIC", L"Запуск...",
                                  WS_CHILD | WS_VISIBLE | SS_CENTER,
                                  16, 52, w - 32, 22, g_hwnd, nullptr, hInst, nullptr);
    SendMessageW(g_statusLbl, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);

    g_subLbl = CreateWindowExW(0, L"STATIC", L"",
                               WS_CHILD | WS_VISIBLE | SS_CENTER,
                               16, 76, w - 32, 20, g_hwnd, nullptr, hInst, nullptr);
    SendMessageW(g_subLbl, WM_SETFONT, reinterpret_cast<WPARAM>(g_fontBody), TRUE);

    g_prog = CreateWindowExW(0, PROGRESS_CLASSW, nullptr,
                             WS_CHILD | WS_VISIBLE | PBS_SMOOTH,
                             24, 108, w - 48, 18, g_hwnd, nullptr, hInst, nullptr);
    SendMessageW(g_prog, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    ShowWindow(g_hwnd, SW_SHOW);
    UpdateWindow(g_hwnd);

    CheckAndUpdate();
    LaunchGenerals();

    DestroyWindow(g_hwnd);
    DeleteObject(g_fontTitle);
    DeleteObject(g_fontBody);
    DeleteObject(g_bgBrush);
    return 0;
}
