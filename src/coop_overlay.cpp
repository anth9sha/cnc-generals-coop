#include "coop_config.h"
#include "coop_log.h"
#include <d3d8.h>
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

// Campaign / SaveLoad / Steam APIs
int CoopCampaign_GetMissionCount();
const char* CoopCampaign_GetMissionLabel(int idx);
int CoopCampaign_GetCurrentMissionIndex();
void CoopCampaign_SelectMission(int idx, bool saveAndBroadcast);
void CoopCampaign_NotifyConfigChanged();

void CoopSaveLoad_RequestSave();
void CoopSaveLoad_RequestLoad();
const char* CoopSaveLoad_GetStatusText();

bool InitSteamCoop();
bool SteamNet_IsActive();
void SteamNet_CreateFriendsLobby();
void SteamNet_JoinLobbyById(uint64_t lobbyId);
void SteamNet_OpenInviteOverlay();
uint64_t SteamNet_GetLobbyId();
int SteamNet_GetMemberCount();
bool IsCoopMatchActive();
int CoopCore_GetLocalSlot();

namespace {

constexpr int kPanelW = 480;
constexpr int kPanelH = 380;
constexpr int kBadgeW = 300;
constexpr int kBadgeH = 26;

struct QuadVertex {
    float x, y, z, rhw;
    float u, v;
};
constexpr DWORD kQuadFvf = D3DFVF_XYZRHW | D3DFVF_TEX1;

bool g_overlayOpen = false;
bool g_badgeHidden = false;
int g_selectedRow = 2; // default to Mission row
bool g_prevF9 = false;
bool g_prevF10 = false;
bool g_prevF5 = false;
bool g_prevUp = false;
bool g_prevDown = false;
bool g_prevLeft = false;
bool g_prevRight = false;
bool g_prevEnter = false;
bool g_prevLBtn = false;

WNDPROC g_origWndProc = nullptr;
int g_lastPanelX = 0;
int g_lastPanelY = 0;
int g_lastPanelW = 0;
int g_lastPanelH = 0;

std::string g_toastMsg;
DWORD g_toastUntil = 0;

// GDI offscreen rasterizer -> D3D8 managed texture
IDirect3DTexture8* g_tex = nullptr;
int g_texW = 0;
int g_texH = 0;
HDC g_memDc = nullptr;
HBITMAP g_dib = nullptr;
uint32_t* g_dibBits = nullptr;
HFONT g_fontTitle = nullptr;
HFONT g_fontBody = nullptr;
HFONT g_fontSmall = nullptr;
DWORD g_lastRedrawTick = 0;
bool g_dirty = true;
HWND g_cachedHwnd = nullptr;

struct ClickRect {
    int x0, y0, x1, y1;
    int actionId;
};
ClickRect g_clickRects[24];
int g_clickRectCount = 0;

void SetToast(const char* msg, DWORD ms = 2500) {
    g_toastMsg = msg ? msg : "";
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
            // Skip any prefix like "+connect_lobby "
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

    if (!g_fontTitle) {
        g_fontTitle = CreateFontA(19, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    }
    if (!g_fontBody) {
        g_fontBody = CreateFontA(15, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Tahoma");
    }
    if (!g_fontSmall) {
        g_fontSmall = CreateFontA(13, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                  DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                  ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, "Consolas");
    }

    HDC screenDc = GetDC(nullptr);
    g_memDc = CreateCompatibleDC(screenDc);
    ReleaseDC(nullptr, screenDc);
    if (!g_memDc) return false;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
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

void DrawLabel(int x, int y, int w, int h, const char* txt, HFONT font, COLORREF col, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE) {
    SelectObject(g_memDc, font);
    SetTextColor(g_memDc, col);
    RECT rc{x, y, x + w, y + h};
    DrawTextA(g_memDc, txt, -1, &rc, fmt | DT_NOPREFIX);
}

void AddClickButton(int x, int y, int w, int h, const char* txt, int actionId, bool accent = false) {
    COLORREF bg = accent ? RGB(175, 125, 28) : RGB(44, 52, 64);
    COLORREF border = accent ? RGB(240, 195, 85) : RGB(95, 110, 130);
    FillRectSolid(x, y, w, h, bg);
    DrawBorderRect(x, y, w, h, border);
    DrawLabel(x + 4, y, w - 8, h, txt, g_fontBody, RGB(245, 245, 248), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    if (g_clickRectCount < 24) {
        g_clickRects[g_clickRectCount++] = {x, y, x + w, y + h, actionId};
    }
}

void ExecuteAction(int actionId) {
    switch (actionId) {
        case 1: // Toggle Co-op
            g_coopConfig.enabled = !g_coopConfig.enabled;
            CoopCampaign_NotifyConfigChanged();
            SetToast(g_coopConfig.enabled ? "Co-op ENABLED" : "Co-op DISABLED");
            break;
        case 2: // Toggle Transport
            if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar) {
                g_coopConfig.netMode = CoopNetMode::LanOrRadmin;
                SetToast("Transport: LAN / Radmin VPN");
            } else {
                g_coopConfig.netMode = CoopNetMode::SteamSpacewar;
                if (!SteamNet_IsActive()) {
                    if (InitSteamCoop()) {
                        SetToast("Steam Spacewar (480) ONLINE");
                    } else {
                        SetToast("Steam client not detected (fallback LAN)");
                    }
                } else {
                    SetToast("Transport: Steam Spacewar (480)");
                }
            }
            CoopCampaign_NotifyConfigChanged();
            break;
        case 3: // Prev mission
            {
                int n = CoopCampaign_GetMissionCount();
                int idx = (CoopCampaign_GetCurrentMissionIndex() + n - 1) % n;
                CoopCampaign_SelectMission(idx, true);
                SetToast("Mission updated & synced to guests");
            }
            break;
        case 4: // Next mission
            {
                int n = CoopCampaign_GetMissionCount();
                int idx = (CoopCampaign_GetCurrentMissionIndex() + 1) % n;
                CoopCampaign_SelectMission(idx, true);
                SetToast("Mission updated & synced to guests");
            }
            break;
        case 5: // Cycle difficulty
            g_coopConfig.difficulty = (g_coopConfig.difficulty + 1) % 3;
            CoopCampaign_NotifyConfigChanged();
            SetToast("Difficulty updated & synced");
            break;
        case 6: // Cycle AI Preset
            {
                int p = (static_cast<int>(g_coopConfig.ai.preset) + 1) % 3; // Vanilla -> Balanced -> Hardcore
                ApplyCoopAiPreset(static_cast<CoopAiPreset>(p), g_coopConfig.ai);
                CoopCampaign_NotifyConfigChanged();
                SetToast("Enemy AI Preset updated & synced");
            }
            break;
        case 7: // Steam Create Lobby
            if (!SteamNet_IsActive()) InitSteamCoop();
            if (SteamNet_IsActive()) {
                SteamNet_CreateFriendsLobby();
                SetToast("Creating Steam Friends Lobby...");
            } else {
                SetToast("Start Steam client first!");
            }
            break;
        case 8: // Steam Invite Friends
            if (SteamNet_IsActive() && SteamNet_GetLobbyId() != 0) {
                SteamNet_OpenInviteOverlay();
                SetToast("Opened Steam Invite Overlay");
            } else {
                SetToast("Create a Steam Lobby first");
            }
            break;
        case 9: // Copy Lobby ID
            if (SteamNet_GetLobbyId() != 0) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%llu", static_cast<unsigned long long>(SteamNet_GetLobbyId()));
                CopyTextToClipboard(buf);
                SetToast("Copied Steam Lobby ID to clipboard");
            } else {
                SetToast("No active Steam Lobby ID");
            }
            break;
        case 10: // Join from Clipboard
            if (!SteamNet_IsActive()) InitSteamCoop();
            if (SteamNet_IsActive()) {
                uint64_t lid = ReadLobbyIdFromClipboard();
                if (lid != 0) {
                    SteamNet_JoinLobbyById(lid);
                    SetToast("Joining Steam Lobby from clipboard...");
                } else {
                    SetToast("Clipboard has no numeric Lobby ID");
                }
            } else {
                SetToast("Start Steam client first!");
            }
            break;
        case 11: // Save Co-op
            CoopSaveLoad_RequestSave();
            SetToast("Requested Co-op Save");
            break;
        case 12: // Load Co-op
            CoopSaveLoad_RequestLoad();
            SetToast("Requested Co-op Sync Load");
            break;
        case 13: // Close
            g_overlayOpen = false;
            g_dirty = true;
            break;
        default:
            break;
    }
    g_dirty = true;
}

const char* DiffName(int d) {
    if (d == 0) return "Easy";
    if (d == 2) return "Hard (Brutal)";
    return "Normal";
}

const char* AiPresetName(CoopAiPreset p) {
    switch (p) {
        case CoopAiPreset::Vanilla:  return "Vanilla (1.0x)";
        case CoopAiPreset::Balanced: return "Co-op Balanced";
        case CoopAiPreset::Hardcore: return "Co-op Hardcore";
        default:                     return "Custom";
    }
}

void RenderOverlayToTexture(IDirect3DDevice8* dev, int w, int h) {
    if (!EnsureSurfaceResources(dev, w, h)) return;
    g_clickRectCount = 0;

    if (!g_overlayOpen) {
        // Compact status badge
        FillRectSolid(0, 0, w, h, RGB(18, 22, 28));
        DrawBorderRect(0, 0, w, h, RGB(215, 165, 45));
        char line[128];
        int midx = CoopCampaign_GetCurrentMissionIndex();
        const char* netTag = (g_coopConfig.netMode == CoopNetMode::SteamSpacewar)
                                 ? (SteamNet_IsActive() ? "STEAM" : "STEAM*")
                                 : "LAN";
        std::snprintf(line, sizeof(line), "[F9] CO-OP %s | %s | %s",
                      g_coopConfig.enabled ? "ON" : "OFF",
                      CoopCampaign_GetMissionLabel(midx),
                      netTag);
        DrawLabel(8, 0, w - 16, h, line, g_fontSmall, RGB(240, 215, 120));
    } else {
        // Full interactive F9 panel
        FillRectSolid(0, 0, w, h, RGB(16, 20, 27));
        DrawBorderRect(0, 0, w, h, RGB(215, 165, 45));
        DrawBorderRect(1, 1, w - 2, h - 2, RGB(85, 68, 25));

        // Header bar
        FillRectSolid(2, 2, w - 4, 34, RGB(34, 40, 52));
        DrawLabel(14, 2, w - 90, 34, "C&C GENERALS CO-OP CAMPAIGN [F9]", g_fontTitle, RGB(245, 200, 72));
        AddClickButton(w - 72, 7, 60, 24, "Close", 13, false);

        auto drawRowBg = [&](int rowIdx, int y, int rh) {
            if (g_selectedRow == rowIdx) {
                FillRectSolid(10, y - 2, w - 20, rh + 4, RGB(30, 42, 58));
                DrawBorderRect(10, y - 2, w - 20, rh + 4, RGB(190, 150, 50));
            }
        };

        int y = 48;
        // Row 0: Co-op Mode
        drawRowBg(0, y, 26);
        DrawLabel(18, y, 160, 26, "1. Campaign Co-op:", g_fontBody, RGB(220, 226, 235));
        AddClickButton(190, y, 270, 26, g_coopConfig.enabled ? "ENABLED (Archon Shared Control)" : "DISABLED (Vanilla)", 1, g_coopConfig.enabled);

        y += 36;
        // Row 1: Network Transport
        drawRowBg(1, y, 26);
        DrawLabel(18, y, 160, 26, "2. Transport:", g_fontBody, RGB(220, 226, 235));
        const char* trLabel = (g_coopConfig.netMode == CoopNetMode::SteamSpacewar)
                                  ? (SteamNet_IsActive() ? "Steam Spacewar 480 (ONLINE)" : "Steam Spacewar 480 (OFFLINE)")
                                  : "LAN / Radmin VPN (Direct UDP)";
        AddClickButton(190, y, 270, 26, trLabel, 2, g_coopConfig.netMode == CoopNetMode::SteamSpacewar);

        y += 36;
        // Row 2: Mission selector
        drawRowBg(2, y, 28);
        DrawLabel(18, y, 110, 28, "3. Mission:", g_fontBody, RGB(220, 226, 235));
        AddClickButton(134, y, 40, 28, "<", 3, false);
        int midx = CoopCampaign_GetCurrentMissionIndex();
        FillRectSolid(178, y, 238, 28, RGB(24, 30, 40));
        DrawBorderRect(178, y, 238, 28, RGB(95, 110, 130));
        DrawLabel(184, y, 226, 28, CoopCampaign_GetMissionLabel(midx), g_fontBody, RGB(255, 228, 120), DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        AddClickButton(420, y, 40, 28, ">", 4, false);

        y += 38;
        // Row 3: Difficulty
        drawRowBg(3, y, 26);
        DrawLabel(18, y, 160, 26, "4. Difficulty:", g_fontBody, RGB(220, 226, 235));
        AddClickButton(190, y, 270, 26, DiffName(g_coopConfig.difficulty), 5, false);

        y += 36;
        // Row 4: Enemy AI Scaling
        drawRowBg(4, y, 44);
        DrawLabel(18, y, 160, 26, "5. Enemy AI Scale:", g_fontBody, RGB(220, 226, 235));
        AddClickButton(190, y, 270, 26, AiPresetName(g_coopConfig.ai.preset), 6, g_coopConfig.ai.preset == CoopAiPreset::Hardcore);
        char aiDetail[128];
        std::snprintf(aiDetail, sizeof(aiDetail), "Build %.0f%% | Cost %.0f%% | +%d$/%ds | Waves %.0f%%",
                      g_coopConfig.ai.enemyBuildTimeMult * 100.0f,
                      g_coopConfig.ai.enemyCostMult * 100.0f,
                      g_coopConfig.ai.periodicCashAmount,
                      g_coopConfig.ai.periodicCashIntervalFrames / 30,
                      g_coopConfig.ai.enemyTeamTimerMult * 100.0f);
        DrawLabel(18, y + 26, w - 36, 18, aiDetail, g_fontSmall, RGB(155, 185, 215));

        y += 54;
        // Row 5: Steam Spacewar Lobby controls
        drawRowBg(5, y, 50);
        char steamInfo[128];
        uint64_t lid = SteamNet_GetLobbyId();
        if (lid != 0) {
            std::snprintf(steamInfo, sizeof(steamInfo), "Steam Lobby: %llu (Peers: %d)",
                          static_cast<unsigned long long>(lid), SteamNet_GetMemberCount());
        } else {
            std::snprintf(steamInfo, sizeof(steamInfo), "Steam Lobby: %s",
                          SteamNet_IsActive() ? "Ready (no lobby yet)" : "Not connected (use LAN/Radmin or start Steam)");
        }
        DrawLabel(18, y, w - 36, 18, steamInfo, g_fontSmall, RGB(180, 210, 175));
        AddClickButton(18,  y + 22, 106, 26, "Create Lobby", 7, false);
        AddClickButton(130, y + 22, 106, 26, "Invite Friend", 8, false);
        AddClickButton(242, y + 22, 102, 26, "Copy ID", 9, false);
        AddClickButton(350, y + 22, 110, 26, "Join Clipb.", 10, false);

        y += 60;
        // Row 6: Synchronized Co-op Save / Load
        drawRowBg(6, y, 50);
        char saveLine[128];
        std::snprintf(saveLine, sizeof(saveLine), "Co-op Save/Load (%s): %s",
                      IsCoopMatchActive() ? (CoopCore_GetLocalSlot() == 0 ? "HOST" : "GUEST") : "LOBBY",
                      CoopSaveLoad_GetStatusText());
        DrawLabel(18, y, w - 36, 18, saveLine, g_fontSmall, RGB(210, 200, 165));
        AddClickButton(18,  y + 22, 216, 26, "Save Co-op (Ctrl+F5)", 11, false);
        AddClickButton(244, y + 22, 216, 26, "Load Co-op (Ctrl+F9)", 12, false);

        // Footer hints / toast
        DWORD now = GetTickCount();
        const char* footer = (now < g_toastUntil && !g_toastMsg.empty())
                                 ? g_toastMsg.c_str()
                                 : "F9 Toggle | Arrows/Enter | Mouse Click | Host syncs Guests";
        COLORREF footCol = (now < g_toastUntil && !g_toastMsg.empty()) ? RGB(130, 245, 160) : RGB(150, 160, 175);
        DrawLabel(14, h - 24, w - 28, 20, footer, g_fontSmall, footCol, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    // Flush GDI and copy DIB into D3D8 A8R8G8B8 texture with crisp alpha (238 for panel, 215 for badge)
    GdiFlush();
    D3DLOCKED_RECT lr{};
    if (SUCCEEDED(g_tex->LockRect(0, &lr, nullptr, 0))) {
        uint8_t alpha = g_overlayOpen ? 238 : 215;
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

void HandleOverlayInput(int panelX, int panelY) {
    if (g_coopConfig.headlessInput) return;

    auto keyDown = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    bool ctrl = keyDown(VK_CONTROL);
    bool f9 = keyDown(VK_F9);
    bool f10 = keyDown(VK_F10);
    bool f5 = keyDown(VK_F5);

    if (f10 && !g_prevF10 && !g_overlayOpen) {
        g_badgeHidden = !g_badgeHidden;
        g_dirty = true;
    }
    if (f5 && !g_prevF5 && ctrl) {
        CoopSaveLoad_RequestSave();
        SetToast("Quick-Saving Co-op...");
    }
    if (f9 && !g_prevF9) {
        if (ctrl) {
            CoopSaveLoad_RequestLoad();
            SetToast("Quick-Loading Co-op...");
        } else {
            g_overlayOpen = !g_overlayOpen;
            g_dirty = true;
        }
    }
    g_prevF9 = f9;
    g_prevF10 = f10;
    g_prevF5 = f5;

    if (!g_overlayOpen) {
        g_prevUp = g_prevDown = g_prevLeft = g_prevRight = g_prevEnter = g_prevLBtn = false;
        return;
    }

    bool up = keyDown(VK_UP);
    bool down = keyDown(VK_DOWN);
    bool left = keyDown(VK_LEFT);
    bool right = keyDown(VK_RIGHT);
    bool enter = keyDown(VK_RETURN);
    bool lbtn = keyDown(VK_LBUTTON);

    if (up && !g_prevUp) { g_selectedRow = (g_selectedRow + 6) % 7; g_dirty = true; }
    if (down && !g_prevDown) { g_selectedRow = (g_selectedRow + 1) % 7; g_dirty = true; }

    auto triggerRow = [&](bool isLeft) {
        switch (g_selectedRow) {
            case 0: ExecuteAction(1); break;
            case 1: ExecuteAction(2); break;
            case 2: ExecuteAction(isLeft ? 3 : 4); break;
            case 3: ExecuteAction(5); break;
            case 4: ExecuteAction(6); break;
            case 5: ExecuteAction(isLeft ? 7 : 8); break;
            case 6: ExecuteAction(isLeft ? 11 : 12); break;
        }
    };
    if (left && !g_prevLeft) triggerRow(true);
    if (right && !g_prevRight) triggerRow(false);
    if (enter && !g_prevEnter) triggerRow(false);

    if (lbtn && !g_prevLBtn && g_cachedHwnd) {
        POINT pt{};
        if (GetCursorPos(&pt) && ScreenToClient(g_cachedHwnd, &pt)) {
            int lx = pt.x - panelX;
            int ly = pt.y - panelY;
            for (int i = 0; i < g_clickRectCount; ++i) {
                if (lx >= g_clickRects[i].x0 && lx <= g_clickRects[i].x1 &&
                    ly >= g_clickRects[i].y0 && ly <= g_clickRects[i].y1) {
                    ExecuteAction(g_clickRects[i].actionId);
                    break;
                }
            }
        }
    }

    g_prevUp = up;
    g_prevDown = down;
    g_prevLeft = left;
    g_prevRight = right;
    g_prevEnter = enter;
    g_prevLBtn = lbtn;
}

LRESULT CALLBACK CoopOverlayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (g_overlayOpen &&
        (msg == WM_LBUTTONDOWN || msg == WM_LBUTTONUP || msg == WM_LBUTTONDBLCLK ||
         msg == WM_RBUTTONDOWN || msg == WM_RBUTTONUP)) {
        int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
        int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
        if (mx >= g_lastPanelX && mx <= g_lastPanelX + g_lastPanelW &&
            my >= g_lastPanelY && my <= g_lastPanelY + g_lastPanelH) {
            return 0; // swallow clicks inside the F9 overlay so game UI underneath isn't triggered
        }
    }
    return CallWindowProcA(g_origWndProc, hwnd, msg, wParam, lParam);
}

} // namespace

void CoopOverlay_OnDeviceReset() {
    ReleaseSurfaceResources();
    g_dirty = true;
}

void CoopOverlay_Draw(IDirect3DDevice8* dev) {
    if (!dev) return;

    static int forceOverlay = -1;
    if (forceOverlay < 0) {
        const char* e = std::getenv("GENERALS_COOP_FORCE_OVERLAY");
        forceOverlay = (e && e[0] == '1') ? 1 : 0;
        if (forceOverlay == 1) {
            g_overlayOpen = true;
            g_dirty = true;
        }
    }

    D3DDEVICE_CREATION_PARAMETERS cp{};
    if (SUCCEEDED(dev->GetCreationParameters(&cp)) && cp.hFocusWindow) {
        if (g_cachedHwnd != cp.hFocusWindow) {
            g_cachedHwnd = cp.hFocusWindow;
            if (!g_coopConfig.headlessInput && !g_origWndProc) {
                g_origWndProc = reinterpret_cast<WNDPROC>(
                    SetWindowLongA(g_cachedHwnd, GWL_WNDPROC, reinterpret_cast<LONG>(CoopOverlayWndProc)));
            }
        }
    }

    D3DVIEWPORT8 vp{};
    if (FAILED(dev->GetViewport(&vp)) || vp.Width < 320 || vp.Height < 240) return;

    int w = g_overlayOpen ? kPanelW : kBadgeW;
    int h = g_overlayOpen ? kPanelH : kBadgeH;
    int x = g_overlayOpen ? (static_cast<int>(vp.Width) - w) / 2 : 10;
    int y = g_overlayOpen ? (static_cast<int>(vp.Height) - h) / 2 : 6;

    HandleOverlayInput(x, y);

    if (!g_overlayOpen && g_badgeHidden) return;

    // Recompute geometry in case F9 toggled state
    w = g_overlayOpen ? kPanelW : kBadgeW;
    h = g_overlayOpen ? kPanelH : kBadgeH;
    x = g_overlayOpen ? (static_cast<int>(vp.Width) - w) / 2 : 10;
    y = g_overlayOpen ? (static_cast<int>(vp.Height) - h) / 2 : 6;
    g_lastPanelX = x;
    g_lastPanelY = y;
    g_lastPanelW = w;
    g_lastPanelH = h;

    DWORD now = GetTickCount();
    if (g_dirty || !g_tex || g_texW != w || g_texH != h || (now - g_lastRedrawTick >= 250)) {
        RenderOverlayToTexture(dev, w, h);
    }
    if (!g_tex) return;

    // Save minimal D3D8 states
    DWORD sZEnable = 0, sLighting = 0, sAlpha = 0, sSrcBlend = 0, sDstBlend = 0, sCull = 0, sFvf = 0;
    DWORD sColorOp = 0, sColorArg1 = 0, sAlphaOp = 0, sAlphaArg1 = 0, sMinF = 0, sMagF = 0;
    IDirect3DBaseTexture8* prevTex = nullptr;
    dev->GetRenderState(D3DRS_ZENABLE, &sZEnable);
    dev->GetRenderState(D3DRS_LIGHTING, &sLighting);
    dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &sAlpha);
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

    if (SUCCEEDED(dev->BeginScene())) {
        dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
        dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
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
        dev->EndScene();
    }

    // Restore D3D8 states cleanly
    dev->SetTexture(0, prevTex);
    if (prevTex) prevTex->Release();
    dev->SetVertexShader(sFvf);
    dev->SetRenderState(D3DRS_ZENABLE, sZEnable);
    dev->SetRenderState(D3DRS_LIGHTING, sLighting);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, sAlpha);
    dev->SetRenderState(D3DRS_SRCBLEND, sSrcBlend);
    dev->SetRenderState(D3DRS_DESTBLEND, sDstBlend);
    dev->SetRenderState(D3DRS_CULLMODE, sCull);
    dev->SetTextureStageState(0, D3DTSS_COLOROP, sColorOp);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, sColorArg1);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, sAlphaOp);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, sAlphaArg1);
    dev->SetTextureStageState(0, D3DTSS_MINFILTER, sMinF);
    dev->SetTextureStageState(0, D3DTSS_MAGFILTER, sMagF);
}

bool InstallOverlayHooks() {
    CoopLog("OverlayHooks: initialized (F9 interactive D3D8 overlay ready)");
    return true;
}
