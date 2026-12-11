#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <MinHook.h>
#include <windows.h>
#include <mmsystem.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

bool CoopLauncher_IsBriefingPlaying();
bool CoopLauncher_IsTacticalHudVisible();
bool InitSteamCoop();
bool SteamNet_IsActive();
void TestHarness_TryAttachDeviceVtbl();
void CoopQol_TickCameraPan();

namespace {

using FnVoidThis = void(__thiscall*)(void*);
using FnBoolThis = bool(__thiscall*)(void*);
using FnScrollBy = void(__thiscall*)(void*, const float*);
using FnSetBoolThis = void(__thiscall*)(void*, bool);
using FnSetScrollAmt = void(__thiscall*)(void*, float, float);

FnVoidThis g_origGameEngineUpdate = nullptr;
FnVoidThis g_origGameLogicUpdate = nullptr;

bool g_timerPeriodActive = false;
LARGE_INTEGER g_qpcFreq{};
LONGLONG g_nextRenderTick = 0;
LONGLONG g_nextLogicTick = 0;
LONGLONG g_lastRenderTick = 0;

// Live FPS / Logic Hz telemetry
LONGLONG g_statsWindowStart = 0;
int g_renderFramesInWin = 0;
int g_presentFramesInWin = 0;
int g_presentFramesTotal = 0;
int g_logicTicksInWin = 0;
float g_measuredRenderFps = 0.0f;
float g_measuredPresentFps = 0.0f;
float g_measuredLogicHz = 0.0f;
int g_telemetryLogCount = 0;

// Camera drag-pan state (supports both RMB drag with UseAlternateMouse=yes and MMB drag)
struct CameraDragState {
    bool rmbDown = false;
    bool rmbDragging = false;
    bool mmbDown = false;
    bool mmbDragging = false;
    int anchorX = 0;
    int anchorY = 0;
    int curX = 0;
    int curY = 0;
    WPARAM savedRDownW = 0;
    LPARAM savedRDownL = 0;
    WPARAM savedMDownW = 0;
    LPARAM savedMDownL = 0;
    HWND hwnd = nullptr;
    bool replaying = false;
    bool loggedScrollOnce = false;
};

CameraDragState g_cam;

bool IsInGameUiInputEnabled() {
    void* ui = *reinterpret_cast<void**>(gen108::kPtr_TheInGameUI);
    if (!ui) return false;
    void** vtbl = *reinterpret_cast<void***>(ui);
    if (!vtbl) return false;
    // Exact check used by LookAtTranslator (0x005DBF7E): TheInGameUI->getInputEnabled()
    auto fnGetInputEnabled = reinterpret_cast<FnBoolThis>(vtbl[0xFC / 4]);
    return fnGetInputEnabled ? fnGetInputEnabled(ui) : false;
}

bool IsShellVisible() {
    void* sh = *reinterpret_cast<void**>(0x0096D8B8);
    if (!sh) return false;
    int cnt = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(sh) + 0x48);
    if (cnt <= 0 || cnt > 16) return false;
    // Verified at 0x0059A110 & 0x004DE0C5: top WindowLayout* at sh + cnt*4 + 4, m_hidden at +0x14
    void* topLayout = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(sh) + cnt * 4 + 4);
    if (!topLayout) return false;
    uint8_t hidden = *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(topLayout) + 0x14);
    return hidden == 0;
}

bool IsInActiveGameplay() {
    if (CoopLauncher_IsBriefingPlaying()) return false;
    if (IsShellVisible()) return false;
    if (!IsInGameUiInputEnabled()) return false;
    void* gl = *reinterpret_cast<void**>(gen108::kPtr_TheGameLogic);
    void* view = *reinterpret_cast<void**>(gen108::kPtr_TheTacticalView);
    if (!gl || !view) return false;
    uint32_t glFrame = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gl) + gen108::kOff_GameLogic_Frame);
    if (glFrame == 0) return false;
    uint8_t paused = *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(gl) + 0xA4);
    if (paused != 0) return false;
    return true;
}

bool IsAlternateMouseEnabled() {
    void* gd = *reinterpret_cast<void**>(gen108::kPtr_TheGlobalData);
    if (!gd) return false;
    return *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(gd) + gen108::kOff_GlobalData_UseAltMouse) != 0;
}

void SetInGameUIScrolling(bool active) {
    void* ui = *reinterpret_cast<void**>(gen108::kPtr_TheInGameUI);
    if (!ui) return;
    void** vtbl = *reinterpret_cast<void***>(ui);
    if (!vtbl) return;
    auto fnSetScroll = reinterpret_cast<FnSetBoolThis>(vtbl[gen108::kVtblOff_InGameUI_SetScrolling / 4]);
    if (fnSetScroll) fnSetScroll(ui, active);
    if (!active) {
        auto fnSetAmt = reinterpret_cast<FnSetScrollAmt>(vtbl[gen108::kVtblOff_InGameUI_SetScrollAmt / 4]);
        if (fnSetAmt) fnSetAmt(ui, 0.0f, 0.0f);
    }
}

void CancelCameraDrag() {
    bool wasDragging = g_cam.rmbDragging || g_cam.mmbDragging;
    if ((g_cam.rmbDown || g_cam.mmbDown) && g_cam.hwnd && GetCapture() == g_cam.hwnd) {
        ReleaseCapture();
    }
    g_cam.rmbDown = false;
    g_cam.rmbDragging = false;
    g_cam.mmbDown = false;
    g_cam.mmbDragging = false;
    if (wasDragging) {
        SetInGameUIScrolling(false);
    }
}

void ApplyCameraScrollStep(float dtSec) {
    if (!g_cam.rmbDragging && !g_cam.mmbDragging) return;
    if (!IsInActiveGameplay()) {
        CancelCameraDrag();
        return;
    }

    void* view = *reinterpret_cast<void**>(gen108::kPtr_TheTacticalView);
    void* gd = *reinterpret_cast<void**>(gen108::kPtr_TheGlobalData);
    if (!view || !gd) return;

    // Poll current cursor position in client coords so scrolling stays live even if mouse stops moving
    if (g_cam.hwnd && !g_coopConfig.headlessInput) {
        POINT pt{};
        if (GetCursorPos(&pt) && ScreenToClient(g_cam.hwnd, &pt)) {
            g_cam.curX = pt.x;
            g_cam.curY = pt.y;
        }
    }

    int rawDx = g_cam.curX - g_cam.anchorX;
    int rawDy = g_cam.curY - g_cam.anchorY;
    if (rawDx == 0 && rawDy == 0) return;

    float horizFac = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(gd) + gen108::kOff_GlobalData_HorizScrollFac);
    float vertFac  = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(gd) + gen108::kOff_GlobalData_VertScrollFac);
    float scrollFac = *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(gd) + gen108::kOff_GlobalData_ScrollFactor);

    if (!std::isfinite(horizFac) || horizFac <= 0.0f || horizFac > 5.0f) horizFac = 0.01f;
    if (!std::isfinite(vertFac)  || vertFac  <= 0.0f || vertFac  > 5.0f) vertFac  = 0.01f;
    if (!std::isfinite(scrollFac) || scrollFac < 0.0f || scrollFac > 10.0f) scrollFac = 0.5f;

    // Normalize screen resolution relative to 1024x768 so high-DPI (e.g. 2560x1440) has comfortable sensitivity
    float resScaleX = 1.0f;
    float resScaleY = 1.0f;
    if (g_cam.hwnd) {
        RECT rc{};
        if (GetClientRect(g_cam.hwnd, &rc) && rc.right > 320 && rc.bottom > 240) {
            resScaleX = 1024.0f / static_cast<float>(rc.right);
            resScaleY = 768.0f / static_cast<float>(rc.bottom);
        }
    }

    // Exact Generals LookAtTranslator continuous anchor scroll formula, framerate-independent!
    float dx = static_cast<float>(rawDx) * resScaleX * horizFac;
    float dy = static_cast<float>(rawDy) * resScaleY * vertFac;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len > 1e-5f) {
        float nx = dx / len;
        float ny = dy / len;
        float boost = scrollFac * scrollFac;
        dx += nx * boost * horizFac;
        dy += ny * boost * vertFac;
    }

    // Scale relative to vanilla 30Hz tick so 60 FPS scrolling has exact natural speed
    // Calibrated (0.32f) so 120px deflection pans ~1.5 screens/sec smoothly at any resolution
    if (dtSec < 0.001f) dtSec = 0.001f;
    if (dtSec > 0.066f) dtSec = 0.066f;
    float dtScale = dtSec * 30.0f * 0.32f;

    float delta[2] = { dx * dtScale, dy * dtScale };

    void* ui = *reinterpret_cast<void**>(gen108::kPtr_TheInGameUI);
    if (ui) {
        void** uiVtbl = *reinterpret_cast<void***>(ui);
        auto fnSetAmt = reinterpret_cast<FnSetScrollAmt>(uiVtbl[gen108::kVtblOff_InGameUI_SetScrollAmt / 4]);
        if (fnSetAmt) fnSetAmt(ui, delta[0], delta[1]);
    }

    void** viewVtbl = *reinterpret_cast<void***>(view);
    auto fnScrollBy = reinterpret_cast<FnScrollBy>(viewVtbl[gen108::kVtblOff_View_ScrollBy / 4]);
    if (fnScrollBy) {
        fnScrollBy(view, delta);
        if (!g_cam.loggedScrollOnce) {
            g_cam.loggedScrollOnce = true;
            CoopLog("CoopQoL: Camera drag scroll active (mode=%s raw=%d,%d hFac=%.5f vFac=%.5f sFac=%.3f delta=%.4f,%.4f)",
                    g_cam.rmbDragging ? "RMB" : "MMB", rawDx, rawDy, horizFac, vertFac, scrollFac, delta[0], delta[1]);
        }
    }
}

void PaceRenderFrame(LONGLONG now) {
    // Let D3D8 / GenTool finish initial device setup cleanly before lifting FPS cap
    if (g_presentFramesTotal < 3) return;
    int targetFps = g_coopConfig.targetFps;
    void* ge = *reinterpret_cast<void**>(gen108::kPtr_TheGameEngine);
    void* gd = *reinterpret_cast<void**>(gen108::kPtr_TheGlobalData);

    if (targetFps <= 30) {
        // Restore vanilla 30 FPS limiter cleanly
        if (ge) *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ge) + gen108::kOff_GameEngine_MaxFPS) = 30;
        if (gd) *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(gd) + gen108::kOff_GlobalData_UseFpsLimit) = 1;
        g_nextRenderTick = 0;
        return;
    }

    // Lift Generals.exe internal 30 FPS cap & replace its coarse timeGetTime() busy-wait with exact QPC pacer
    if (ge) *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ge) + gen108::kOff_GameEngine_MaxFPS) = targetFps;
    if (gd) *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(gd) + gen108::kOff_GlobalData_UseFpsLimit) = 0;

    if (g_qpcFreq.QuadPart <= 0) return;
    LONGLONG frameStep = g_qpcFreq.QuadPart / targetFps;
    if (g_nextRenderTick == 0 || now > g_nextRenderTick + frameStep * 4) {
        g_nextRenderTick = now + frameStep;
        return;
    }

    // Sleep cleanly until deadline without burning 100% CPU
    LARGE_INTEGER cur{};
    QueryPerformanceCounter(&cur);
    LONGLONG twoMs = g_qpcFreq.QuadPart / 500;
    while (cur.QuadPart < g_nextRenderTick) {
        LONGLONG rem = g_nextRenderTick - cur.QuadPart;
        if (rem > twoMs) {
            Sleep(1);
        } else {
            Sleep(0);
        }
        QueryPerformanceCounter(&cur);
    }

    g_nextRenderTick += frameStep;
    if (cur.QuadPart > g_nextRenderTick + frameStep * 2) {
        g_nextRenderTick = cur.QuadPart + frameStep;
    }
}

void __fastcall Hook_GameEngine_Update(void* thisPtr, void* /*edx*/) {
    static bool steamBootTried = false;
    if (!steamBootTried) {
        steamBootTried = true;
        if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && !SteamNet_IsActive()) {
            InitSteamCoop();
        }
    }
    TestHarness_TryAttachDeviceVtbl();

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);

    float dtSec = 1.0f / 60.0f;
    if (g_lastRenderTick > 0 && g_qpcFreq.QuadPart > 0) {
        dtSec = static_cast<float>(now.QuadPart - g_lastRenderTick) / static_cast<float>(g_qpcFreq.QuadPart);
    }
    g_lastRenderTick = now.QuadPart;

    // Apply smooth 60 FPS camera drag before GameClient renders the frame
    ApplyCameraScrollStep(dtSec);

    // Run native GameEngine::update (Radar, Audio, Mouse, MsgStream, Network, GameClient/Render, GameLogic)
    g_origGameEngineUpdate(thisPtr);

    // Update FPS / Logic Hz telemetry
    g_renderFramesInWin++;
    if (g_statsWindowStart == 0) {
        g_statsWindowStart = now.QuadPart;
    } else if (g_qpcFreq.QuadPart > 0 && (now.QuadPart - g_statsWindowStart) >= g_qpcFreq.QuadPart) {
        double secs = static_cast<double>(now.QuadPart - g_statsWindowStart) / static_cast<double>(g_qpcFreq.QuadPart);
        g_measuredRenderFps = static_cast<float>(g_renderFramesInWin / secs);
        g_measuredPresentFps = static_cast<float>(g_presentFramesInWin / secs);
        g_measuredLogicHz = static_cast<float>(g_logicTicksInWin / secs);
        g_renderFramesInWin = 0;
        g_presentFramesInWin = 0;
        g_logicTicksInWin = 0;
        g_statsWindowStart = now.QuadPart;

        static int logFpsEnv = -1;
        if (logFpsEnv < 0) {
            const char* e = std::getenv("GENERALS_COOP_TEST_FPS");
            logFpsEnv = (e && e[0] == '1') ? 1 : 0;
        }
        if (logFpsEnv == 1 || g_telemetryLogCount < 4) {
            void* gl = *reinterpret_cast<void**>(gen108::kPtr_TheGameLogic);
            void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
            uint32_t glFrame = gl ? *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gl) + gen108::kOff_GameLogic_Frame) : 0;
            int netRate = net ? *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(net) + gen108::kOff_Network_FrameRate) : 0;
            CoopLog("CoopQoL: Telemetry presentFps=%.1f renderFps=%.1f logicHz=%.1f targetFps=%d glFrame=%u net=%p netRate=%d",
                    g_measuredPresentFps, g_measuredRenderFps, g_measuredLogicHz, g_coopConfig.targetFps, glFrame, net, netRate);
            g_telemetryLogCount++;
        }
    }

    // Pace the outer render loop to targetFps (60 FPS default)
    LARGE_INTEGER after{};
    QueryPerformanceCounter(&after);
    PaceRenderFrame(after.QuadPart);
}

void __fastcall Hook_GameLogic_Update(void* thisPtr, void* /*edx*/) {
    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);

    // In Multiplayer / Co-op (TheNetwork != nullptr), Network::isTimeForNewFrame() ALREADY paces
    // GameLogic::update() to 30Hz (m_frameRate) lockstep. Never delay or drop networked logic ticks!
    if (net == nullptr && g_coopConfig.targetFps > 30 && g_qpcFreq.QuadPart > 0) {
        uint32_t glFrame = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(thisPtr) + gen108::kOff_GameLogic_Frame);
        // Gate active SP/Skirmish (and shell background map) simulation to exact 30Hz (1.0x normal speed) while rendering at 60 FPS!
        // Leave initial frames 0..4 unthrottled so startup/D3D8 device init finishes cleanly.
        if (glFrame >= 5) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            LONGLONG logicStep = g_qpcFreq.QuadPart / 30;
            if (g_nextLogicTick == 0 || now.QuadPart > g_nextLogicTick + logicStep * 4) {
                g_nextLogicTick = now.QuadPart;
            }
            if (now.QuadPart < g_nextLogicTick) {
                return;
            }
            g_nextLogicTick += logicStep;
        } else {
            g_nextLogicTick = 0;
        }
    } else {
        g_nextLogicTick = 0;
    }

    g_logicTicksInWin++;
    g_origGameLogicUpdate(thisPtr);
}

} // namespace

bool CoopQol_HandleWndMsg(
    HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam, WNDPROC origWndProc,
    bool overlayInteractive, LRESULT& outResult) {
    if (!g_coopConfig.cameraDragPan || g_cam.replaying) return false;
    if (hwnd) g_cam.hwnd = hwnd;

    if (msg == WM_KILLFOCUS || msg == WM_CAPTURECHANGED ||
        (msg == WM_ACTIVATEAPP && wParam == FALSE)) {
        CancelCameraDrag();
        return false;
    }

    if (overlayInteractive || !IsInActiveGameplay()) {
        if (g_cam.rmbDown || g_cam.mmbDown) {
            CancelCameraDrag();
        }
        return false;
    }

    int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
    int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));

    // ---- Middle Mouse Button (MMB) Drag Pan ----
    if (msg == WM_MBUTTONDOWN) {
        // Alt+MMB falls through to vanilla Generals camera rotation/tilt
        if ((GetAsyncKeyState(VK_MENU) & 0x8000) != 0) {
            return false;
        }
        g_cam.mmbDown = true;
        g_cam.mmbDragging = false;
        g_cam.anchorX = mx;
        g_cam.anchorY = my;
        g_cam.curX = mx;
        g_cam.curY = my;
        g_cam.savedMDownW = wParam;
        g_cam.savedMDownL = lParam;
        if (!g_coopConfig.headlessInput) SetCapture(hwnd);
        outResult = 0;
        return true;
    }

    if (msg == WM_MBUTTONUP && g_cam.mmbDown) {
        bool dragged = g_cam.mmbDragging;
        WPARAM sw = g_cam.savedMDownW;
        LPARAM sl = g_cam.savedMDownL;
        CancelCameraDrag();
        if (dragged) {
            outResult = 0;
            return true;
        }
        // Quick MMB click (< 5px): replay DOWN+UP so vanilla camera angle/zoom reset works
        g_cam.replaying = true;
        CallWindowProcA(origWndProc, hwnd, WM_MBUTTONDOWN, sw, sl);
        outResult = CallWindowProcA(origWndProc, hwnd, WM_MBUTTONUP, wParam, lParam);
        g_cam.replaying = false;
        return true;
    }

    // ---- Right Mouse Button (RMB) Drag Pan (when UseAlternateMouse = yes) ----
    if (msg == WM_RBUTTONDOWN && IsAlternateMouseEnabled()) {
        g_cam.rmbDown = true;
        g_cam.rmbDragging = false;
        g_cam.anchorX = mx;
        g_cam.anchorY = my;
        g_cam.curX = mx;
        g_cam.curY = my;
        g_cam.savedRDownW = wParam;
        g_cam.savedRDownL = lParam;
        if (!g_coopConfig.headlessInput) SetCapture(hwnd);
        outResult = 0;
        return true;
    }

    if (msg == WM_RBUTTONUP && g_cam.rmbDown) {
        bool dragged = g_cam.rmbDragging;
        WPARAM sw = g_cam.savedRDownW;
        LPARAM sl = g_cam.savedRDownL;
        CancelCameraDrag();
        if (dragged) {
            // Dragged to pan camera -> swallow WM_RBUTTONUP so selected units don't receive a stray move order!
            outResult = 0;
            return true;
        }
        // Short RMB click (< 6px): replay deferred WM_RBUTTONDOWN + WM_RBUTTONUP for instant unit order!
        g_cam.replaying = true;
        CallWindowProcA(origWndProc, hwnd, WM_RBUTTONDOWN, sw, sl);
        outResult = CallWindowProcA(origWndProc, hwnd, WM_RBUTTONUP, wParam, lParam);
        g_cam.replaying = false;
        return true;
    }

    // ---- Mouse Move while RMB or MMB held ----
    if (msg == WM_MOUSEMOVE && (g_cam.rmbDown || g_cam.mmbDown)) {
        g_cam.curX = mx;
        g_cam.curY = my;
        int dist = std::abs(mx - g_cam.anchorX) + std::abs(my - g_cam.anchorY);
        if (g_cam.mmbDown && !g_cam.mmbDragging && dist >= 5) {
            g_cam.mmbDragging = true;
            SetInGameUIScrolling(true);
        }
        if (g_cam.rmbDown && !g_cam.rmbDragging && dist >= 6) {
            g_cam.rmbDragging = true;
            SetInGameUIScrolling(true);
        }
        if (g_cam.rmbDragging || g_cam.mmbDragging) {
            outResult = 0;
            return true;
        }
    }

    return false;
}

void CoopQol_OnPresent() {
    g_presentFramesInWin++;
    g_presentFramesTotal++;
}

void CoopQol_GetMeasuredFps(float& renderFps, float& logicHz) {
    renderFps = (g_measuredPresentFps > 1.0f) ? g_measuredPresentFps : g_measuredRenderFps;
    logicHz = g_measuredLogicHz;
}

bool CoopQol_IsInActiveGameplay() {
    return IsInActiveGameplay();
}

bool CoopQol_GetCameraPos(float& x, float& y, float& z) {
    void* view = *reinterpret_cast<void**>(gen108::kPtr_TheTacticalView);
    if (!view) return false;
    struct ViewLocation {
        uint32_t valid;
        float x, y, z;
        float angle, pitch, zoom;
    } loc{};
    void** vtbl = *reinterpret_cast<void***>(view);
    if (!vtbl) return false;
    // Verified from LookAtTranslator (0x005DC8AD): TheTacticalView->getLocation(&loc) at vtbl+0x134
    using FnGetLoc = void(__thiscall*)(void*, ViewLocation*);
    auto fnGetLoc = reinterpret_cast<FnGetLoc>(vtbl[0x134 / 4]);
    if (!fnGetLoc) return false;
    fnGetLoc(view, &loc);
    x = loc.x;
    y = loc.y;
    z = loc.z;
    return true;
}

bool InstallQolHooks() {
    QueryPerformanceFrequency(&g_qpcFreq);
    if (timeBeginPeriod(1) == TIMERR_NOERROR) {
        g_timerPeriodActive = true;
    }

    bool ok = true;
    if (MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_GameEngine_Update),
                      reinterpret_cast<LPVOID>(Hook_GameEngine_Update),
                      reinterpret_cast<LPVOID*>(&g_origGameEngineUpdate)) != MH_OK) {
        CoopLog("CoopQoL: FAILED to hook GameEngine::update (0x%08X)", gen108::kFn_GameEngine_Update);
        ok = false;
    }
    if (MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_GameLogic_Update),
                      reinterpret_cast<LPVOID>(Hook_GameLogic_Update),
                      reinterpret_cast<LPVOID*>(&g_origGameLogicUpdate)) != MH_OK) {
        CoopLog("CoopQoL: FAILED to hook GameLogic::update (0x%08X)", gen108::kFn_GameLogic_Update);
        ok = false;
    }
    CoopLog("CoopQoL: initialized (targetFps=%d, cameraDragPan=%d, timer1ms=%d, ok=%d)",
            g_coopConfig.targetFps, g_coopConfig.cameraDragPan ? 1 : 0, g_timerPeriodActive ? 1 : 0, ok ? 1 : 0);
    return ok;
}

void ShutdownQolHooks() {
    if (g_timerPeriodActive) {
        timeEndPeriod(1);
        g_timerPeriodActive = false;
    }
}
