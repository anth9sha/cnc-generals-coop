#include "coop_config.h"
#include "coop_log.h"
#include <d3d8.h>
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// Campaign / SaveLoad / Steam / Launcher APIs
int CoopCampaign_GetMissionCount();
const wchar_t* CoopCampaign_GetMissionLabelRu(int idx);
int CoopCampaign_GetCurrentMissionIndex();
void CoopCampaign_SelectMission(int idx, bool saveAndBroadcast);
void CoopCampaign_SelectCampaignFirst(const char* campaignName);
void CoopCampaign_NotifyConfigChanged();

void CoopSaveLoad_RequestSave();
void CoopSaveLoad_RequestLoad();
const char* CoopSaveLoad_GetStatusText();
bool CoopSaveLoad_HasSyncSave();
bool CoopSaveLoad_GetLastSaveInfo(std::wstring& outSummary);

bool InitSteamCoop();
bool SteamNet_IsActive();
void SteamNet_CreateFriendsLobby();
void SteamNet_JoinLobbyById(uint64_t lobbyId);
void SteamNet_OpenInviteOverlay();
uint64_t SteamNet_GetLobbyId();
int SteamNet_GetMemberCount();
bool IsCoopMatchActive();
int CoopCore_GetLocalSlot();

bool CoopLauncher_GetMainMenuExitRect(int& x, int& y, int& w, int& h);
bool CoopLauncher_IsBriefingPlaying();
bool CoopLauncher_PlayCurrentBriefing();
bool CoopLauncher_IsLobbyHost();
bool CoopLauncher_IsLobbyGuest();
int CoopLauncher_GetSquadCount();
bool CoopLauncher_HasDiscoveredLanLobby(std::string& outHostName, std::string& outMission, int& outCount);
void CoopLauncher_CreateLanLobby();
void CoopLauncher_JoinLanLobby();
void CoopLauncher_LeaveLobby();
bool CoopLauncher_IsLaunching();
const wchar_t* CoopLauncher_GetLaunchStatusRu();
void CoopLauncher_CancelLaunch();
void CoopLauncher_RequestStartMatch(bool autoContinueSave);
bool CoopQol_HandleWndMsg(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, WNDPROC origWndProc,
                          bool overlayInteractive, LRESULT& outResult);
void CoopQol_GetMeasuredFps(float& renderFps, float& logicHz);

namespace {

// Authentic C&C: Generals palette sampled directly from MainMenu.wnd & LanGameOptionsMenu.wnd
constexpr COLORREF kColBgPanel       = RGB(9, 10, 12);     // Deep military charcoal
constexpr COLORREF kColBgInset       = RGB(14, 15, 17);    // Slightly lifted section box
constexpr COLORREF kColBgBtn         = RGB(12, 12, 13);    // Native MainMenu button fill
constexpr COLORREF kColBgBtnHover    = RGB(42, 28, 8);     // Warm amber glow on hover
constexpr COLORREF kColBgBtnActive   = RGB(66, 44, 10);    // Selected tab / toggle fill
constexpr COLORREF kColBgBtnPrimary  = RGB(54, 34, 8);     // Primary action button fill
constexpr COLORREF kColGoldBorder    = RGB(218, 168, 28);  // Signature Generals gold 1px line
constexpr COLORREF kColGoldDim       = RGB(128, 96, 18);   // Subtle inner border / divider
constexpr COLORREF kColGoldBright    = RGB(255, 224, 72);  // Highlight / active border & text
constexpr COLORREF kColOrangeText    = RGB(226, 94, 24);   // Signature Generals orange-red menu text
constexpr COLORREF kColAmberText     = RGB(236, 188, 72);  // Section headers & mission name
constexpr COLORREF kColMutedText     = RGB(178, 164, 132); // Warm khaki secondary text
constexpr COLORREF kColTickRed       = RGB(164, 62, 16);   // Perimeter tactical ruler ticks

constexpr int kHubW = 636;
constexpr int kHubH = 484;
constexpr int kLaunchW = 472;
constexpr int kLaunchH = 148;
constexpr int kBadgeW = 286;
constexpr int kBadgeH = 24;

enum class DrawMode {
    None = 0,
    MainMenuButton,
    CompactBadge,
    LaunchingBanner,
    CoopHub,
};

struct QuadVertex {
    float x, y, z, rhw;
    float u, v;
};
constexpr DWORD kQuadFvf = D3DFVF_XYZRHW | D3DFVF_TEX1;

bool g_hubOpen = false;
bool g_badgeHidden = false;
bool g_prevF9 = false;
bool g_prevF10 = false;
bool g_prevF5 = false;
bool g_prevEsc = false;
bool g_prevLBtn = false;

std::wstring g_toastMsg;
DWORD g_toastUntil = 0;

IDirect3DTexture8* g_tex = nullptr;
int g_texW = 0;
int g_texH = 0;
HDC g_memDc = nullptr;
HBITMAP g_dib = nullptr;
uint32_t* g_dibBits = nullptr;
HFONT g_fontMenuBtn = nullptr;  // Matches native "ВЫХОД ИЗ ИГРЫ"
HFONT g_fontTitle = nullptr;    // Hub title
HFONT g_fontBtnBig = nullptr;   // Primary buttons
HFONT g_fontBody = nullptr;     // Regular buttons & mission
HFONT g_fontSmall = nullptr;    // Compact labels
DWORD g_lastRedrawTick = 0;
bool g_dirty = true;
HWND g_cachedHwnd = nullptr;
WNDPROC g_origWndProc = nullptr;

DrawMode g_curMode = DrawMode::None;
int g_lastX = 0;
int g_lastY = 0;
int g_lastW = 0;
int g_lastH = 0;
int g_hoverAction = 0;

struct ClickRect {
    int x0, y0, x1, y1;
    int actionId;
};
ClickRect g_clickRects[40];
int g_clickRectCount = 0;

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return L"";
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    if (n <= 1) return L"";
    std::wstring w(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}

void SetToast(const wchar_t* msg, DWORD ms = 2600) {
    g_toastMsg = msg ? msg : L"";
    g_toastUntil = GetTickCount() + ms;
    g_dirty = true;
}

void CopyTextToClipboard(const char* text) {
    if (!text || !OpenClipboard(nullptr)) return;
    EmptyClipboard();
    size_t len = std::strlen(text) + 1;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, len);
    if (hMem) {
        void* p = GlobalLock(hMem);
        if (p) {
            std::memcpy(p, text, len);
            GlobalUnlock(hMem);
            SetClipboardData(CF_TEXT, hMem);
        }
    }
    CloseClipboard();
}

uint64_t ReadLobbyIdFromClipboard() {
    uint64_t out = 0;
    if (!OpenClipboard(nullptr)) return 0;
    HANDLE h = GetClipboardData(CF_TEXT);
    if (h) {
        const char* txt = reinterpret_cast<const char*>(GlobalLock(h));
        if (txt) {
            const char* p = txt;
            while (*p && (*p < '0' || *p > '9')) ++p;
            if (*p) out = _strtoui64(p, nullptr, 10);
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return out;
}

void ReleaseSurfaceResources() {
    if (g_tex) { g_tex->Release(); g_tex = nullptr; }
    if (g_dib) { DeleteObject(g_dib); g_dib = nullptr; g_dibBits = nullptr; }
    if (g_memDc) { DeleteDC(g_memDc); g_memDc = nullptr; }
    g_texW = 0;
    g_texH = 0;
}

bool EnsureSurfaceResources(IDirect3DDevice8* dev, int w, int h) {
    if (g_tex && g_memDc && g_dibBits && g_texW == w && g_texH == h) return true;
    ReleaseSurfaceResources();

    if (!g_fontMenuBtn) {
        // Matches native MainMenu.wnd Russian buttons ("ВЫХОД ИЗ ИГРЫ")
        g_fontMenuBtn = CreateFontW(21, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                    RUSSIAN_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                    ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Arial");
    }
    if (!g_fontTitle) {
        g_fontTitle = CreateFontW(18, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  RUSSIAN_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Arial");
    }
    if (!g_fontBtnBig) {
        g_fontBtnBig = CreateFontW(16, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                   RUSSIAN_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                   ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Arial");
    }
    if (!g_fontBody) {
        g_fontBody = CreateFontW(14, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                 RUSSIAN_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Arial");
    }
    if (!g_fontSmall) {
        g_fontSmall = CreateFontW(12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  RUSSIAN_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Arial");
    }

    HDC screenDc = GetDC(nullptr);
    g_memDc = CreateCompatibleDC(screenDc);
    ReleaseDC(nullptr, screenDc);
    if (!g_memDc) return false;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    g_dib = CreateDIBSection(g_memDc, &bmi, DIB_RGB_COLORS, reinterpret_cast<void**>(&g_dibBits), nullptr, 0);
    if (!g_dib || !g_dibBits) {
        ReleaseSurfaceResources();
        return false;
    }
    SelectObject(g_memDc, g_dib);
    SetBkMode(g_memDc, TRANSPARENT);

    HRESULT hr = dev->CreateTexture(static_cast<UINT>(w), static_cast<UINT>(h), 1, 0,
                                    D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_tex);
    if (FAILED(hr) || !g_tex) {
        ReleaseSurfaceResources();
        return false;
    }
    g_texW = w;
    g_texH = h;
    return true;
}

void FillRectSolid(int x, int y, int w, int h, COLORREF rgb) {
    HBRUSH br = CreateSolidBrush(rgb);
    RECT rc{x, y, x + w, y + h};
    FillRect(g_memDc, &rc, br);
    DeleteObject(br);
}

void DrawBorderRect(int x, int y, int w, int h, COLORREF rgb) {
    HBRUSH br = CreateSolidBrush(rgb);
    RECT rc{x, y, x + w, y + h};
    FrameRect(g_memDc, &rc, br);
    DeleteObject(br);
}

// Draws signature C&C Generals tactical ruler ticks along top/bottom perimeter & corner L-brackets
void DrawGeneralsFrame(int w, int h) {
    FillRectSolid(0, 0, w, h, kColBgPanel);

    // Subtle tactical ruler tick marks on top & bottom edges (signature Generals MainMenu aesthetic)
    for (int x = 10; x < w - 10; x += 5) {
        int tickH = (x % 25 == 0) ? 5 : 3;
        FillRectSolid(x, 1, 1, tickH, kColTickRed);
        FillRectSolid(x, h - 1 - tickH, 1, tickH, kColTickRed);
    }

    // Crisp outer gold border (inset 5px like Generals screen frame)
    DrawBorderRect(0, 0, w, h, kColGoldDim);
    DrawBorderRect(5, 5, w - 10, h - 10, kColGoldBorder);

    // Bright gold corner ticks
    FillRectSolid(5, 5, 14, 2, kColGoldBright);
    FillRectSolid(5, 5, 2, 14, kColGoldBright);
    FillRectSolid(w - 19, 5, 14, 2, kColGoldBright);
    FillRectSolid(w - 7, 5, 2, 14, kColGoldBright);
    FillRectSolid(5, h - 7, 14, 2, kColGoldBright);
    FillRectSolid(5, h - 19, 2, 14, kColGoldBright);
    FillRectSolid(w - 19, h - 7, 14, 2, kColGoldBright);
    FillRectSolid(w - 7, h - 19, 2, 14, kColGoldBright);
}

void DrawSectionBox(int x, int y, int w, int h) {
    FillRectSolid(x, y, w, h, kColBgInset);
    DrawBorderRect(x, y, w, h, kColGoldDim);
    // Subtle corner highlights
    FillRectSolid(x, y, 8, 1, kColGoldBorder);
    FillRectSolid(x, y, 1, 8, kColGoldBorder);
    FillRectSolid(x + w - 8, y, 8, 1, kColGoldBorder);
    FillRectSolid(x + w - 1, y, 1, 8, kColGoldBorder);
}

void DrawLabelW(int x, int y, int w, int h, const wchar_t* txt, HFONT font, COLORREF col, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SelectObject(g_memDc, font);
    SetTextColor(g_memDc, col);
    RECT rc{x, y, x + w, y + h};
    DrawTextW(g_memDc, txt, -1, &rc, fmt | DT_NOPREFIX);
}

enum class BtnStyle {
    Normal = 0,
    Selected,
    Primary,
    Danger,
};

void AddBtnW(int x, int y, int w, int h, const wchar_t* txt, int actionId, BtnStyle style = BtnStyle::Normal, HFONT font = nullptr) {
    bool hover = (g_hoverAction == actionId && actionId != 0);
    COLORREF bg = hover ? kColBgBtnHover : kColBgBtn;
    COLORREF border = hover ? kColGoldBright : kColGoldBorder;
    COLORREF fg = hover ? kColGoldBright : kColOrangeText;

    if (style == BtnStyle::Selected) {
        bg = hover ? RGB(86, 58, 14) : kColBgBtnActive;
        border = kColGoldBright;
        fg = kColGoldBright;
    } else if (style == BtnStyle::Primary) {
        bg = hover ? RGB(92, 58, 12) : kColBgBtnPrimary;
        border = hover ? kColGoldBright : kColGoldBorder;
        fg = hover ? RGB(255, 244, 160) : kColGoldBright;
    } else if (style == BtnStyle::Danger) {
        bg = hover ? RGB(64, 18, 14) : RGB(36, 12, 10);
        border = hover ? RGB(238, 104, 52) : RGB(170, 72, 32);
        fg = hover ? RGB(255, 186, 120) : RGB(224, 102, 52);
    }

    FillRectSolid(x, y, w, h, bg);
    DrawBorderRect(x, y, w, h, border);
    if (style == BtnStyle::Primary) {
        DrawBorderRect(x + 2, y + 2, w - 4, h - 4, kColGoldDim);
    }
    DrawLabelW(x + 4, y, w - 8, h, txt, font ? font : g_fontBody, fg, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (g_clickRectCount < 40) {
        g_clickRects[g_clickRectCount++] = {x, y, x + w, y + h, actionId};
    }
}

void ExecuteAction(int actionId) {
    switch (actionId) {
        case 100: g_hubOpen = true; g_dirty = true; return;
        case 13:  g_hubOpen = false; g_dirty = true; return;
        case 14:  CoopLauncher_CancelLaunch(); SetToast(L"ЗАПУСК ОТМЕНЁН"); return;
        case 15:
            g_coopConfig.targetFps = (g_coopConfig.targetFps >= 60) ? 30 : 60;
            CoopCampaign_NotifyConfigChanged();
            SetToast(g_coopConfig.targetFps >= 60 ? L"ПЛАВНОСТЬ: 60 FPS (ЛОГИКА 30 ГЦ)" : L"ПЛАВНОСТЬ: 30 FPS (ОРИГИНАЛ)");
            break;

        case 20:
            g_coopConfig.netMode = CoopNetMode::LanOrRadmin;
            CoopCampaign_NotifyConfigChanged();
            SetToast(L"СЕТЬ: LAN / RADMIN VPN");
            break;
        case 21:
            g_coopConfig.netMode = CoopNetMode::SteamSpacewar;
            if (!SteamNet_IsActive()) {
                if (InitSteamCoop()) SetToast(L"STEAM SPACEWAR (480) ПОДКЛЮЧЁН");
                else SetToast(L"КЛИЕНТ STEAM НЕ ЗАПУЩЕН");
            } else {
                SetToast(L"СЕТЬ: STEAM SPACEWAR (480)");
            }
            CoopCampaign_NotifyConfigChanged();
            break;
        case 22:
            if (!SteamNet_IsActive()) InitSteamCoop();
            if (SteamNet_IsActive()) {
                SteamNet_CreateFriendsLobby();
                SetToast(L"СОЗДАНИЕ STEAM-ЛОББИ...");
            } else SetToast(L"СНАЧАЛА ЗАПУСТИТЕ STEAM");
            break;
        case 23:
            if (SteamNet_IsActive() && SteamNet_GetLobbyId() != 0) {
                SteamNet_OpenInviteOverlay();
                SetToast(L"ОТКРЫТО ОКНО ПРИГЛАШЕНИЯ STEAM");
            } else SetToast(L"СНАЧАЛА СОЗДАЙТЕ ЛОББИ");
            break;
        case 24:
            if (SteamNet_GetLobbyId() != 0) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(SteamNet_GetLobbyId()));
                CopyTextToClipboard(buf);
                SetToast(L"ID ЛОББИ СКОПИРОВАН В БУФЕР");
            } else SetToast(L"НЕТ АКТИВНОГО ЛОББИ");
            break;
        case 25:
            if (!SteamNet_IsActive()) InitSteamCoop();
            if (SteamNet_IsActive()) {
                uint64_t lid = ReadLobbyIdFromClipboard();
                if (lid != 0) {
                    SteamNet_JoinLobbyById(lid);
                    SetToast(L"ПОДКЛЮЧЕНИЕ К STEAM-ЛОББИ...");
                } else SetToast(L"В БУФЕРЕ НЕТ ЧИСЛОВОГО ID ЛОББИ");
            } else SetToast(L"СНАЧАЛА ЗАПУСТИТЕ STEAM");
            break;
        case 26:
            CoopLauncher_CreateLanLobby();
            SetToast(L"КОМНАТА LAN/RADMIN СОЗДАНА");
            break;
        case 27:
            CoopLauncher_JoinLanLobby();
            SetToast(L"ВХОД В ОТРЯД ХОСТА — ОЖИДАНИЕ СТАРТА");
            break;
        case 28:
            CoopLauncher_LeaveLobby();
            SetToast(L"ВЫ ПОКИНУЛИ ЛОББИ");
            break;

        case 30: CoopCampaign_SelectCampaignFirst("USA"); SetToast(L"КАМПАНИЯ: США"); break;
        case 31: CoopCampaign_SelectCampaignFirst("GLA"); SetToast(L"КАМПАНИЯ: ГАО"); break;
        case 32: CoopCampaign_SelectCampaignFirst("China"); SetToast(L"КАМПАНИЯ: КИТАЙ"); break;
        case 33: CoopCampaign_SelectCampaignFirst("TRAINING"); SetToast(L"ОБУЧЕНИЕ"); break;
        case 34:
            {
                int n = CoopCampaign_GetMissionCount();
                CoopCampaign_SelectMission((CoopCampaign_GetCurrentMissionIndex() + n - 1) % n, true);
            }
            break;
        case 35:
            {
                int n = CoopCampaign_GetMissionCount();
                CoopCampaign_SelectMission((CoopCampaign_GetCurrentMissionIndex() + 1) % n, true);
            }
            break;
        case 36:
            g_coopConfig.playBriefings = !g_coopConfig.playBriefings;
            CoopCampaign_NotifyConfigChanged();
            SetToast(g_coopConfig.playBriefings ? L"ВИДЕО-БРИФИНГИ: ВКЛ" : L"ВИДЕО-БРИФИНГИ: ВЫКЛ");
            break;
        case 37:
            if (CoopLauncher_PlayCurrentBriefing()) g_hubOpen = false;
            else SetToast(L"НЕТ РОЛИКА БРИФИНГА ДЛЯ ЭТОЙ МИССИИ");
            break;

        case 40:
            g_coopConfig.enabled = true;
            g_hubOpen = false;
            CoopLauncher_RequestStartMatch(false);
            break;
        case 41:
            g_coopConfig.enabled = true;
            g_hubOpen = false;
            CoopLauncher_RequestStartMatch(CoopSaveLoad_HasSyncSave());
            break;
        case 42: CoopSaveLoad_RequestSave(); SetToast(L"СОХРАНЕНИЕ КООП-ПАРТИИ..."); break;
        case 43: CoopSaveLoad_RequestLoad(); SetToast(L"СИНХРОННАЯ ЗАГРУЗКА..."); break;

        case 50: ApplyCoopAiPreset(CoopAiPreset::Vanilla, g_coopConfig.ai, &g_coopConfig.difficulty); CoopCampaign_NotifyConfigChanged(); SetToast(L"ПРЕСЕТ: КЛАССИКА"); break;
        case 51: ApplyCoopAiPreset(CoopAiPreset::Balanced, g_coopConfig.ai, &g_coopConfig.difficulty); CoopCampaign_NotifyConfigChanged(); SetToast(L"ПРЕСЕТ: КООП-БАЛАНС"); break;
        case 52: ApplyCoopAiPreset(CoopAiPreset::Tough, g_coopConfig.ai, &g_coopConfig.difficulty); CoopCampaign_NotifyConfigChanged(); SetToast(L"ПРЕСЕТ: КООП-ТЯЖЕЛО"); break;
        case 53: ApplyCoopAiPreset(CoopAiPreset::Hardcore, g_coopConfig.ai, &g_coopConfig.difficulty); CoopCampaign_NotifyConfigChanged(); SetToast(L"ПРЕСЕТ: ХАРДКОР"); break;
        case 54:
            g_coopConfig.ai.autoScaleByPlayers = !g_coopConfig.ai.autoScaleByPlayers;
            CoopCampaign_NotifyConfigChanged();
            SetToast(g_coopConfig.ai.autoScaleByPlayers ? L"АВТО-ПОДСТРОЙКА 2-4 ИГРОКОВ: ВКЛ" : L"АВТО-ПОДСТРОЙКА: ВЫКЛ");
            break;

        case 60:
            g_coopConfig.difficulty = (g_coopConfig.difficulty + 1) % 3;
            g_coopConfig.ai.preset = CoopAiPreset::Custom;
            CoopCampaign_NotifyConfigChanged();
            break;
        case 61:
            g_coopConfig.ai.waveTier = (g_coopConfig.ai.waveTier + 1) % 4;
            g_coopConfig.ai.preset = CoopAiPreset::Custom;
            SyncAiMultipliersFromTiers(g_coopConfig.ai);
            CoopCampaign_NotifyConfigChanged();
            break;
        case 62:
            g_coopConfig.ai.prodTier = (g_coopConfig.ai.prodTier + 1) % 4;
            g_coopConfig.ai.preset = CoopAiPreset::Custom;
            SyncAiMultipliersFromTiers(g_coopConfig.ai);
            CoopCampaign_NotifyConfigChanged();
            break;
        case 63:
            g_coopConfig.ai.econTier = (g_coopConfig.ai.econTier + 1) % 4;
            g_coopConfig.ai.preset = CoopAiPreset::Custom;
            SyncAiMultipliersFromTiers(g_coopConfig.ai);
            CoopCampaign_NotifyConfigChanged();
            break;
        case 64:
            g_coopConfig.ai.combatBonusPct = (g_coopConfig.ai.combatBonusPct + 10) % 40;
            g_coopConfig.ai.preset = CoopAiPreset::Custom;
            CoopCampaign_NotifyConfigChanged();
            break;
        default:
            break;
    }
    g_dirty = true;
}

const wchar_t* ScriptDiffRu(int d) {
    if (d == 0) return L"ЛЕГКО";
    if (d == 2) return L"ТЯЖЕЛО";
    return L"НОРМА";
}

const wchar_t* WaveTierRu(int t) {
    static const wchar_t* k[] = {L"100% (ОБЫЧНО)", L"75% (БЫСТРЕЕ)", L"60% (НАТИСК)", L"45% (ШТУРМ)"};
    return k[(t >= 0 && t < 4) ? t : 1];
}

const wchar_t* ProdTierRu(int t) {
    static const wchar_t* k[] = {L"100% (ОБЫЧНО)", L"80% (БЫСТРЕЕ)", L"65% (УСКОР.)", L"50% (X2 ТЕМП)"};
    return k[(t >= 0 && t < 4) ? t : 1];
}

const wchar_t* EconTierRu(int t) {
    static const wchar_t* k[] = {L"ОРИГИНАЛ (0$)", L"-15% / +250$", L"-25% / +400$", L"-35% / +600$"};
    return k[(t >= 0 && t < 4) ? t : 1];
}

const wchar_t* PresetNameRu(CoopAiPreset p) {
    switch (p) {
        case CoopAiPreset::Vanilla:  return L"КЛАССИКА";
        case CoopAiPreset::Balanced: return L"КООП-БАЛАНС";
        case CoopAiPreset::Tough:    return L"КООП-ТЯЖЕЛО";
        case CoopAiPreset::Hardcore: return L"ХАРДКОР";
        default:                     return L"СВОИ";
    }
}

void RenderToTexture(IDirect3DDevice8* dev, DrawMode mode, int w, int h) {
    if (!EnsureSurfaceResources(dev, w, h)) return;
    g_clickRectCount = 0;

    if (mode == DrawMode::MainMenuButton) {
        // 1-to-1 authentic C&C Generals MainMenu button (identical frame, fill & orange-red typography to "ВЫХОД ИЗ ИГРЫ")
        bool hover = (g_hoverAction == 100);
        FillRectSolid(0, 0, w, h, hover ? kColBgBtnHover : kColBgBtn);
        DrawBorderRect(0, 0, w, h, hover ? kColGoldBright : kColGoldBorder);
        DrawLabelW(4, 0, w - 8, h, L"КООП КАМПАНИЯ", g_fontMenuBtn,
                   hover ? kColGoldBright : kColOrangeText,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        g_clickRects[g_clickRectCount++] = {0, 0, w, h, 100};
    } else if (mode == DrawMode::CompactBadge) {
        FillRectSolid(0, 0, w, h, kColBgPanel);
        DrawBorderRect(0, 0, w, h, kColGoldBorder);
        wchar_t line[160];
        int midx = CoopCampaign_GetCurrentMissionIndex();
        float rFps = 0.0f, lHz = 0.0f;
        CoopQol_GetMeasuredFps(rFps, lHz);
        if (rFps > 5.0f) {
            std::swprintf(line, sizeof(line) / sizeof(line[0]), L"[F9] КООП | %ls | %.0f FPS",
                          CoopCampaign_GetMissionLabelRu(midx), rFps);
        } else {
            std::swprintf(line, sizeof(line) / sizeof(line[0]), L"[F9] КООП | %ls | %ls",
                          CoopCampaign_GetMissionLabelRu(midx), PresetNameRu(g_coopConfig.ai.preset));
        }
        DrawLabelW(8, 0, w - 16, h, line, g_fontSmall, kColAmberText);
    } else if (mode == DrawMode::LaunchingBanner) {
        DrawGeneralsFrame(w, h);
        FillRectSolid(7, 7, w - 14, 28, RGB(22, 18, 10));
        FillRectSolid(7, 35, w - 14, 1, kColGoldBorder);
        DrawLabelW(16, 7, w - 32, 28, L"ЗАПУСК КООП-КАМПАНИИ", g_fontTitle, kColGoldBright, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        int midx = CoopCampaign_GetCurrentMissionIndex();
        wchar_t mline[160];
        std::swprintf(mline, sizeof(mline) / sizeof(mline[0]), L"%ls  |  ОТРЯД: %d/4  |  %ls",
                      CoopCampaign_GetMissionLabelRu(midx), CoopLauncher_GetSquadCount(), PresetNameRu(g_coopConfig.ai.preset));
        DrawLabelW(16, 46, w - 32, 22, mline, g_fontBody, kColAmberText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        DrawLabelW(16, 74, w - 32, 22, CoopLauncher_GetLaunchStatusRu(), g_fontBody, kColOrangeText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddBtnW((w - 136) / 2, 106, 136, 26, L"ОТМЕНА", 14, BtnStyle::Danger, g_fontSmall);
    } else if (mode == DrawMode::CoopHub) {
        // Authentic C&C Generals military tactical screen (matches MainMenu.wnd / LanGameOptionsMenu.wnd)
        DrawGeneralsFrame(w, h);

        // Header bar
        FillRectSolid(7, 7, w - 14, 32, RGB(22, 18, 10));
        FillRectSolid(7, 39, w - 14, 1, kColGoldBorder);
        DrawLabelW(18, 7, w - 216, 32, L"КООПЕРАТИВНАЯ КАМПАНИЯ  (2–4 ИГРОКА)", g_fontTitle, kColGoldBright);
        AddBtnW(w - 186, 11, 82, 24, g_coopConfig.targetFps >= 60 ? L"60 FPS" : L"30 FPS", 15,
                g_coopConfig.targetFps >= 60 ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(w - 98, 11, 84, 24, L"ЗАКРЫТЬ", 13, BtnStyle::Normal, g_fontSmall);

        // ===== 1. ОТРЯД И СЕТЬ =====
        int y = 48;
        DrawSectionBox(14, y, w - 28, 84);
        bool isSteam = (g_coopConfig.netMode == CoopNetMode::SteamSpacewar);
        DrawLabelW(24, y + 6, 126, 22, L"1. ОТРЯД И СЕТЬ", g_fontBody, kColAmberText);
        AddBtnW(154, y + 5, 148, 22, L"LAN / RADMIN", 20, !isSteam ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(308, y + 5, 166, 22, SteamNet_IsActive() ? L"STEAM 480 (ОНЛАЙН)" : L"STEAM SPACEWAR", 21, isSteam ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);

        wchar_t squadTxt[96];
        const wchar_t* roleStr = CoopLauncher_IsLobbyHost() ? L"ХОСТ" : (CoopLauncher_IsLobbyGuest() ? L"ГОСТЬ" : L"ОДИН");
        std::swprintf(squadTxt, sizeof(squadTxt) / sizeof(squadTxt[0]), L"ОТРЯД: %d/4 (%ls)",
                      CoopLauncher_GetSquadCount(), roleStr);
        DrawLabelW(480, y + 6, 134, 22, squadTxt, g_fontSmall, kColGoldBright, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);

        if (isSteam) {
            wchar_t sinfo[160];
            uint64_t lid = SteamNet_GetLobbyId();
            if (lid != 0) {
                std::swprintf(sinfo, sizeof(sinfo) / sizeof(sinfo[0]),
                              L"STEAM-ЛОББИ: %llu  (ИГРОКОВ: %d)",
                              static_cast<unsigned long long>(lid), SteamNet_GetMemberCount());
            } else {
                std::swprintf(sinfo, sizeof(sinfo) / sizeof(sinfo[0]),
                              L"%ls", SteamNet_IsActive()
                                          ? L"STEAM ГОТОВ — СОЗДАЙТЕ ЛОББИ И ПРИГЛАСИТЕ ДРУГА"
                                          : L"КЛИЕНТ STEAM НЕ НАЙДЕН — ЗАПУСТИТЕ STEAM ИЛИ ВЫБЕРИТЕ LAN / RADMIN");
            }
            DrawLabelW(24, y + 32, w - 48, 18, sinfo, g_fontSmall, kColMutedText);
            AddBtnW(24,  y + 52, 140, 24, L"СОЗДАТЬ ЛОББИ", 22, BtnStyle::Normal, g_fontSmall);
            AddBtnW(170, y + 52, 144, 24, L"ПРИГЛАСИТЬ ДРУГА", 23, BtnStyle::Normal, g_fontSmall);
            AddBtnW(320, y + 52, 140, 24, L"КОПИРОВАТЬ ID", 24, BtnStyle::Normal, g_fontSmall);
            AddBtnW(466, y + 52, 146, 24, L"ВОЙТИ ПО ID", 25, BtnStyle::Normal, g_fontSmall);
        } else {
            std::string hostN, hostM;
            int hostCnt = 0;
            bool foundLan = CoopLauncher_HasDiscoveredLanLobby(hostN, hostM, hostCnt);
            if (CoopLauncher_IsLobbyHost()) {
                DrawLabelW(24, y + 32, w - 48, 18,
                           L"КОМНАТА LAN / RADMIN ОТКРЫТА — ДРУЗЬЯ УВИДЯТ ЕЁ АВТОМАТИЧЕСКИ",
                           g_fontSmall, kColGoldBright);
                AddBtnW(24, y + 52, 176, 24, L"ЗАКРЫТЬ КОМНАТУ", 28, BtnStyle::Danger, g_fontSmall);
            } else if (CoopLauncher_IsLobbyGuest()) {
                DrawLabelW(24, y + 32, w - 48, 18,
                           L"ВЫ В ОТРЯДЕ ХОСТА — МИССИЯ И СЛОЖНОСТЬ СИНХРОНИЗИРУЮТСЯ АВТОМАТИЧЕСКИ",
                           g_fontSmall, kColGoldBright);
                AddBtnW(24, y + 52, 176, 24, L"ПОКИНУТЬ ОТРЯД", 28, BtnStyle::Danger, g_fontSmall);
            } else {
                DrawLabelW(24, y + 32, w - 48, 18,
                           foundLan ? L"НАЙДЕНА КОМНАТА ДРУГА В ЛОКАЛЬНОЙ СЕТИ / RADMIN VPN:"
                                    : L"СОЗДАЙТЕ КОМНАТУ (ХОСТ) ИЛИ ДОЖДИТЕСЬ КОМНАТЫ ДРУГА В LAN / RADMIN",
                           g_fontSmall, kColMutedText);
                AddBtnW(24, y + 52, 194, 24, L"СОЗДАТЬ КОМНАТУ (ХОСТ)", 26, BtnStyle::Primary, g_fontSmall);
                if (foundLan) {
                    wchar_t joinTxt[128];
                    std::wstring wh = Utf8ToWide(hostN);
                    std::swprintf(joinTxt, sizeof(joinTxt) / sizeof(joinTxt[0]),
                                  L"ВОЙТИ К %ls (%d/4)", wh.c_str(), hostCnt);
                    AddBtnW(226, y + 52, 248, 24, joinTxt, 27, BtnStyle::Selected, g_fontSmall);
                }
            }
        }

        // ===== 2. КАМПАНИЯ И СТАРТ =====
        y = 140;
        DrawSectionBox(14, y, w - 28, 132);
        DrawLabelW(24, y + 6, 150, 22, L"2. КАМПАНИЯ", g_fontBody, kColAmberText);
        bool isUsa = _stricmp(g_coopConfig.campaignName.c_str(), "USA") == 0;
        bool isGla = _stricmp(g_coopConfig.campaignName.c_str(), "GLA") == 0;
        bool isChi = _stricmp(g_coopConfig.campaignName.c_str(), "China") == 0;
        bool isTrn = _stricmp(g_coopConfig.campaignName.c_str(), "TRAINING") == 0;
        AddBtnW(196, y + 5, 90, 22, L"США", 30, isUsa ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(292, y + 5, 90, 22, L"ГАО", 31, isGla ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(388, y + 5, 96, 22, L"КИТАЙ", 32, isChi ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(490, y + 5, 122, 22, L"ОБУЧЕНИЕ", 33, isTrn ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);

        // Mission selector + briefings
        AddBtnW(24, y + 34, 34, 26, L"<", 34, BtnStyle::Normal);
        int midx = CoopCampaign_GetCurrentMissionIndex();
        FillRectSolid(62, y + 34, 314, 26, kColBgPanel);
        DrawBorderRect(62, y + 34, 314, 26, kColGoldBorder);
        DrawLabelW(68, y + 34, 302, 26, CoopCampaign_GetMissionLabelRu(midx), g_fontBody, kColGoldBright, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddBtnW(380, y + 34, 34, 26, L">", 35, BtnStyle::Normal);

        AddBtnW(422, y + 34, 96, 26, g_coopConfig.playBriefings ? L"РОЛИКИ: ВКЛ" : L"РОЛИКИ: ВЫКЛ", 36,
                g_coopConfig.playBriefings ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(524, y + 34, 88, 26, L"БРИФИНГ", 37, BtnStyle::Normal, g_fontSmall);

        if (!IsCoopMatchActive()) {
            std::wstring saveInfo;
            bool hasSave = CoopSaveLoad_GetLastSaveInfo(saveInfo);
            AddBtnW(24, y + 70, 288, 34, L"НОВАЯ ИГРА", 40, BtnStyle::Primary, g_fontBtnBig);
            AddBtnW(324, y + 70, 288, 34, hasSave ? L"ПРОДОЛЖИТЬ (СЕЙВ)" : L"ПРОДОЛЖИТЬ КАМПАНИЮ", 41, BtnStyle::Primary, g_fontBtnBig);
            DrawLabelW(24, y + 109, w - 48, 18,
                       hasSave ? (L"СЕЙВ: " + saveInfo).c_str()
                               : L"СОХРАНЕНИЕ В МАТЧЕ: CTRL+F5   |   ЗАГРУЗКА: CTRL+F9",
                       g_fontSmall, kColMutedText);
        } else {
            AddBtnW(24, y + 70, 288, 34, L"СОХРАНИТЬ КООП (CTRL+F5)", 42, BtnStyle::Primary, g_fontBody);
            AddBtnW(324, y + 70, 288, 34, L"ЗАГРУЗИТЬ КООП (CTRL+F9)", 43, BtnStyle::Primary, g_fontBody);
            std::wstring st = L"СТАТУС: " + Utf8ToWide(CoopSaveLoad_GetStatusText());
            DrawLabelW(24, y + 109, w - 48, 18, st.c_str(), g_fontSmall, kColAmberText);
        }

        // ===== 3. БАЛАНС СЛОЖНОСТИ =====
        y = 280;
        DrawSectionBox(14, y, w - 28, 168);
        DrawLabelW(24, y + 6, 166, 22, L"3. БАЛАНС ИИ", g_fontBody, kColAmberText);
        AddBtnW(196, y + 5, 96, 22, L"КЛАССИКА",    50, g_coopConfig.ai.preset == CoopAiPreset::Vanilla  ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(298, y + 5, 108, 22, L"КООП-БАЛАНС", 51, g_coopConfig.ai.preset == CoopAiPreset::Balanced ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(412, y + 5, 104, 22, L"КООП-ТЯЖЕЛО", 52, g_coopConfig.ai.preset == CoopAiPreset::Tough    ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);
        AddBtnW(522, y + 5, 90, 22, L"ХАРДКОР",     53, g_coopConfig.ai.preset == CoopAiPreset::Hardcore ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);

        AddBtnW(24, y + 34, w - 48, 22,
                g_coopConfig.ai.autoScaleByPlayers
                    ? L"[X] АВТО-ПОДСТРОЙКА ПОД 2–4 ИГРОКОВ (3P: +14% ТЕМПА ИИ, 4P: +26%)"
                    : L"[ ] АВТО-ПОДСТРОЙКА ПОД 2–4 ИГРОКОВ (ВЫКЛ)",
                54, g_coopConfig.ai.autoScaleByPlayers ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);

        int ky = y + 64;
        DrawLabelW(26, ky, 132, 22, L"СКРИПТЫ МИССИИ:", g_fontSmall, kColMutedText);
        AddBtnW(160, ky, 144, 22, ScriptDiffRu(g_coopConfig.difficulty), 60, BtnStyle::Normal, g_fontSmall);

        DrawLabelW(318, ky, 142, 22, L"ВОЛНЫ И РЕАКЦИЯ:", g_fontSmall, kColMutedText);
        AddBtnW(464, ky, 148, 22, WaveTierRu(g_coopConfig.ai.waveTier), 61, BtnStyle::Normal, g_fontSmall);

        ky += 28;
        DrawLabelW(26, ky, 132, 22, L"ТЕМП ПОСТРОЙКИ:", g_fontSmall, kColMutedText);
        AddBtnW(160, ky, 144, 22, ProdTierRu(g_coopConfig.ai.prodTier), 62, BtnStyle::Normal, g_fontSmall);

        DrawLabelW(318, ky, 142, 22, L"ЭКОНОМИКА ВРАГА:", g_fontSmall, kColMutedText);
        AddBtnW(464, ky, 148, 22, EconTierRu(g_coopConfig.ai.econTier), 63, BtnStyle::Normal, g_fontSmall);

        ky += 28;
        DrawLabelW(26, ky, 132, 22, L"ПРОЧНОСТЬ ВРАГА:", g_fontSmall, kColMutedText);
        wchar_t combatTxt[48];
        if (g_coopConfig.ai.combatBonusPct <= 0) std::swprintf(combatTxt, 48, L"ВЫКЛ (ОРИГИНАЛ)");
        else std::swprintf(combatTxt, 48, L"+%d%% ПРОЧНОСТИ", g_coopConfig.ai.combatBonusPct);
        AddBtnW(160, ky, 144, 22, combatTxt, 64, g_coopConfig.ai.combatBonusPct > 0 ? BtnStyle::Selected : BtnStyle::Normal, g_fontSmall);

        DrawLabelW(318, ky, 294, 22, L"МИССИИ БЕЗ БАЗЫ ЗАЩИЩЕНЫ (СМЯГЧЕНИЕ X0.5)", g_fontSmall, kColMutedText);

        wchar_t sumLine[180];
        std::swprintf(sumLine, sizeof(sumLine) / sizeof(sumLine[0]),
                      L"ИТОГ (2P): ПОСТРОЙКА %.0f%% | ЦЕНА %.0f%% | +%d$/%dС | ВОЛНЫ %.0f%% | БРОНЯ +%d%%",
                      g_coopConfig.ai.enemyBuildTimeMult * 100.0f,
                      g_coopConfig.ai.enemyCostMult * 100.0f,
                      g_coopConfig.ai.periodicCashAmount,
                      g_coopConfig.ai.periodicCashIntervalFrames / 30,
                      g_coopConfig.ai.enemyTeamTimerMult * 100.0f,
                      g_coopConfig.ai.combatBonusPct);
        DrawLabelW(24, y + 144, w - 48, 20, sumLine, g_fontSmall, kColAmberText, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

        // Footer / Toast
        DWORD now = GetTickCount();
        bool showToast = (now < g_toastUntil && !g_toastMsg.empty());
        const wchar_t* footer = showToast
                                    ? g_toastMsg.c_str()
                                    : L"НАСТРОЙКИ ХОСТА СИНХРОНИЗИРУЮТСЯ ГОСТЯМ АВТОМАТИЧЕСКИ  |  F9 — МЕНЮ В МАТЧЕ";
        DrawLabelW(16, h - 30, w - 32, 20, footer, g_fontSmall,
                   showToast ? kColGoldBright : kColMutedText,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    GdiFlush();
    D3DLOCKED_RECT lr{};
    if (SUCCEEDED(g_tex->LockRect(0, &lr, nullptr, 0))) {
        uint8_t alpha = (mode == DrawMode::CoopHub) ? 242 : (mode == DrawMode::MainMenuButton ? 205 : 228);
        uint32_t alphaMask = static_cast<uint32_t>(alpha) << 24;
        for (int row = 0; row < h; ++row) {
            const uint32_t* srcRow = g_dibBits + row * w;
            uint32_t* dstRow = reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(lr.pBits) + row * lr.Pitch);
            for (int col = 0; col < w; ++col) {
                dstRow[col] = (srcRow[col] & 0x00FFFFFFu) | alphaMask;
            }
        }
        g_tex->UnlockRect(0);
    }
    g_dirty = false;
    g_lastRedrawTick = GetTickCount();
}

void HandleInput(DrawMode mode, int x, int y) {
    if (g_coopConfig.headlessInput) return;

    auto keyDown = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    bool ctrl = keyDown(VK_CONTROL);
    bool f9 = keyDown(VK_F9);
    bool f10 = keyDown(VK_F10);
    bool f5 = keyDown(VK_F5);
    bool esc = keyDown(VK_ESCAPE);
    bool lbtn = keyDown(VK_LBUTTON);

    if (f10 && !g_prevF10 && !g_hubOpen) {
        g_badgeHidden = !g_badgeHidden;
        g_dirty = true;
    }
    if (f5 && !g_prevF5 && ctrl) {
        CoopSaveLoad_RequestSave();
        SetToast(L"СОХРАНЕНИЕ КООП-ПАРТИИ...");
    }
    if (f9 && !g_prevF9) {
        if (ctrl) {
            CoopSaveLoad_RequestLoad();
            SetToast(L"ЗАГРУЗКА КООП-СОХРАНЕНИЯ...");
        } else {
            g_hubOpen = !g_hubOpen;
            g_dirty = true;
        }
    }
    if (esc && !g_prevEsc && g_hubOpen) {
        g_hubOpen = false;
        g_dirty = true;
    }

    int newHover = 0;
    if ((mode == DrawMode::CoopHub || mode == DrawMode::MainMenuButton || mode == DrawMode::LaunchingBanner) && g_cachedHwnd) {
        POINT pt{};
        if (GetCursorPos(&pt) && ScreenToClient(g_cachedHwnd, &pt)) {
            int lx = pt.x - x;
            int ly = pt.y - y;
            for (int i = 0; i < g_clickRectCount; ++i) {
                if (lx >= g_clickRects[i].x0 && lx <= g_clickRects[i].x1 &&
                    ly >= g_clickRects[i].y0 && ly <= g_clickRects[i].y1) {
                    newHover = g_clickRects[i].actionId;
                    if (lbtn && !g_prevLBtn) {
                        ExecuteAction(g_clickRects[i].actionId);
                    }
                    break;
                }
            }
        }
    }
    if (newHover != g_hoverAction) {
        g_hoverAction = newHover;
        g_dirty = true;
    }

    g_prevF9 = f9;
    g_prevF10 = f10;
    g_prevF5 = f5;
    g_prevEsc = esc;
    g_prevLBtn = lbtn;
}

LRESULT CALLBACK CoopOverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    bool interactive = (g_curMode == DrawMode::CoopHub || g_curMode == DrawMode::MainMenuButton || g_curMode == DrawMode::LaunchingBanner);
    if (interactive &&
        (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK ||
         msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP ||
         msg == WM_MBUTTONDOWN || msg == WM_MBUTTONUP)) {
        int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        if (mx >= g_lastX && mx <= g_lastX + g_lastW &&
            my >= g_lastY && my <= g_lastY + g_lastH) {
            return 0;
        }
    }
    LRESULT qolRes = 0;
    if (CoopQol_HandleWndMsg(hwnd, msg, wParam, lParam, g_origWndProc, interactive, qolRes)) {
        return qolRes;
    }
    return CallWindowProcA(g_origWndProc, hwnd, msg, wParam, lParam);
}

} // namespace

void CoopOverlay_OnDeviceReset() {
    ReleaseSurfaceResources();
    g_dirty = true;
}

void CoopOverlay_Draw(IDirect3DDevice8* dev, bool inActiveScene) {
    if (!dev) return;

    if (CoopLauncher_IsBriefingPlaying()) {
        g_curMode = DrawMode::None;
        return;
    }

    static int forceOverlay = -1;
    if (forceOverlay < 0) {
        const char* e = std::getenv("GENERALS_COOP_FORCE_OVERLAY");
        forceOverlay = (e && e[0] == '1') ? 1 : 0;
        if (forceOverlay == 1) {
            g_hubOpen = true;
            g_dirty = true;
        }
    }

    D3DDEVICE_CREATION_PARAMETERS cp{};
    if (SUCCEEDED(dev->GetCreationParameters(&cp)) && cp.hFocusWindow) {
        if (g_cachedHwnd != cp.hFocusWindow) {
            g_cachedHwnd = cp.hFocusWindow;
            const char* testCam = std::getenv("GENERALS_COOP_TEST_CAMERA");
            bool hookWndProc = !g_coopConfig.headlessInput || (testCam && testCam[0] == '1');
            if (hookWndProc && !g_origWndProc) {
                g_origWndProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongA(g_cachedHwnd, GWL_WNDPROC, reinterpret_cast<LONG>(CoopOverlayWndProc)));
            }
        }
    }

    D3DVIEWPORT8 origVp{};
    bool hasOrigVp = SUCCEEDED(dev->GetViewport(&origVp));
    D3DVIEWPORT8 fullVp = origVp;
    IDirect3DSurface8* bb = nullptr;
    if (SUCCEEDED(dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &bb)) && bb) {
        D3DSURFACE_DESC bd{};
        if (SUCCEEDED(bb->GetDesc(&bd)) && bd.Width >= 320 && bd.Height >= 240) {
            fullVp.X = 0;
            fullVp.Y = 0;
            fullVp.Width = bd.Width;
            fullVp.Height = bd.Height;
            fullVp.MinZ = 0.0f;
            fullVp.MaxZ = 1.0f;
        }
        bb->Release();
    }
    D3DVIEWPORT8 vp = fullVp;
    if (vp.Width < 320 || vp.Height < 240) return;

    DrawMode mode = DrawMode::None;
    int x = 0, y = 0, w = 0, h = 0;
    int ex = 0, ey = 0, ew = 0, eh = 0;

    auto computeLayout = [&]() {
        if (CoopLauncher_IsLaunching()) {
            mode = DrawMode::LaunchingBanner;
            w = kLaunchW; h = kLaunchH;
            x = (static_cast<int>(vp.Width) - w) / 2;
            y = (static_cast<int>(vp.Height) - h) / 2;
        } else if (g_hubOpen) {
            mode = DrawMode::CoopHub;
            w = kHubW; h = kHubH;
            x = (static_cast<int>(vp.Width) - w) / 2;
            y = (static_cast<int>(vp.Height) - h) / 2;
        } else if (CoopLauncher_GetMainMenuExitRect(ex, ey, ew, eh)) {
            mode = DrawMode::MainMenuButton;
            w = ew;
            h = eh;
            x = ex;
            y = ey + eh + 5; // Exact same vertical rhythm as ButtonCredits -> ButtonExit
        } else if (!g_badgeHidden) {
            mode = DrawMode::CompactBadge;
            w = kBadgeW; h = kBadgeH;
            x = 10; y = 6;
        } else {
            mode = DrawMode::None;
        }
    };

    computeLayout();
    HandleInput(mode, x, y);
    computeLayout();

    if (mode != g_curMode) {
        g_curMode = mode;
        g_dirty = true;
    }
    g_lastX = x; g_lastY = y; g_lastW = w; g_lastH = h;
    if (mode == DrawMode::None) return;

    DWORD now = GetTickCount();
    if (g_dirty || !g_tex || g_texW != w || g_texH != h || (now - g_lastRedrawTick >= 220)) {
        RenderToTexture(dev, mode, w, h);
    }
    if (!g_tex) return;

    DWORD sZEnable = 0, sZWrite = 0, sLighting = 0, sAlpha = 0, sAlphaTest = 0, sFog = 0, sStencil = 0;
    DWORD sSrcBlend = 0, sDstBlend = 0, sCull = 0, sFvf = 0;
    DWORD sColorOp = 0, sColorArg1 = 0, sAlphaOp = 0, sAlphaArg1 = 0, sMinF = 0, sMagF = 0;
    DWORD sColorOp1 = 0, sAlphaOp1 = 0;
    IDirect3DBaseTexture8* prevTex = nullptr;
    dev->GetRenderState(D3DRS_ZENABLE, &sZEnable);
    dev->GetRenderState(D3DRS_ZWRITEENABLE, &sZWrite);
    dev->GetRenderState(D3DRS_LIGHTING, &sLighting);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &sAlpha);
    dev->GetRenderState(D3DRS_ALPHATESTENABLE, &sAlphaTest);
    dev->GetRenderState(D3DRS_FOGENABLE, &sFog);
    dev->GetRenderState(D3DRS_STENCILENABLE, &sStencil);
    dev->GetRenderState(D3DRS_SRCBLEND, &sSrcBlend);
    dev->GetRenderState(D3DRS_DESTBLEND, &sDstBlend);
    dev->GetRenderState(D3DRS_CULLMODE, &sCull);
    dev->GetVertexShader(&sFvf);
    dev->GetTexture(0, &prevTex);
    dev->GetTextureStageState(0, D3DTSS_COLOROP, &sColorOp);
    dev->GetTextureStageState(0, D3DTSS_COLORARG1, &sColorArg1);
    dev->GetTextureStageState(0, D3DTSS_ALPHAOP, &sAlphaOp);
    dev->GetTextureStageState(0, D3DTSS_ALPHAARG1, &sAlphaArg1);
    dev->GetTextureStageState(0, D3DTSS_MINFILTER, &sMinF);
    dev->GetTextureStageState(0, D3DTSS_MAGFILTER, &sMagF);
    dev->GetTextureStageState(1, D3DTSS_COLOROP, &sColorOp1);
    dev->GetTextureStageState(1, D3DTSS_ALPHAOP, &sAlphaOp1);

    bool sceneOk = inActiveScene || SUCCEEDED(dev->BeginScene());
    if (sceneOk) {
        dev->SetViewport(&fullVp);
        dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
        dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
        dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
        dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
        dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
        dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetVertexShader(kQuadFvf);
        dev->SetTexture(0, g_tex);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_MINFILTER, D3DTEXF_POINT);
        dev->SetTextureStageState(0, D3DTSS_MAGFILTER, D3DTEXF_POINT);
        dev->SetTextureStageState(1, D3DTSS_COLOROP, D3DTOP_DISABLE);
        dev->SetTextureStageState(1, D3DTSS_ALPHAOP, D3DTOP_DISABLE);

        float x0 = static_cast<float>(x) - 0.5f;
        float y0 = static_cast<float>(y) - 0.5f;
        float x1 = x0 + static_cast<float>(w);
        float y1 = y0 + static_cast<float>(h);
        QuadVertex verts[4] = {
            {x0, y0, 0.0f, 1.0f, 0.0f, 0.0f},
            {x1, y0, 0.0f, 1.0f, 1.0f, 0.0f},
            {x0, y1, 0.0f, 1.0f, 0.0f, 1.0f},
            {x1, y1, 0.0f, 1.0f, 1.0f, 1.0f},
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, verts, sizeof(QuadVertex));
        if (!inActiveScene) {
            dev->EndScene();
        }
    }

    dev->SetTexture(0, prevTex);
    if (prevTex) prevTex->Release();
    dev->SetVertexShader(sFvf);
    dev->SetRenderState(D3DRS_ZENABLE, sZEnable);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, sZWrite);
    dev->SetRenderState(D3DRS_LIGHTING, sLighting);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, sAlpha);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, sAlphaTest);
    dev->SetRenderState(D3DRS_FOGENABLE, sFog);
    dev->SetRenderState(D3DRS_STENCILENABLE, sStencil);
    dev->SetRenderState(D3DRS_SRCBLEND, sSrcBlend);
    dev->SetRenderState(D3DRS_DESTBLEND, sDstBlend);
    dev->SetRenderState(D3DRS_CULLMODE, sCull);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, sColorOp);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, sColorArg1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, sAlphaOp);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, sAlphaArg1);
    dev->SetTextureStageState(0, D3DTSS_MINFILTER, sMinF);
    dev->SetTextureStageState(0, D3DTSS_MAGFILTER, sMagF);
    dev->SetTextureStageState(1, D3DTSS_COLOROP, sColorOp1);
    dev->SetTextureStageState(1, D3DTSS_ALPHAOP, sAlphaOp1);
    if (hasOrigVp) {
        dev->SetViewport(&origVp);
    }
}

bool InstallOverlayHooks() {
    CoopLog("OverlayHooks: initialized (authentic C&C Generals Main Menu CO-OP button + Hub)");
    return true;
}
