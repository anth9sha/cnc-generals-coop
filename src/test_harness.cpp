#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <MinHook.h>
#include <windows.h>
#include <shlobj.h>
#include <d3d8.h>
#include <cstdio>
#include <cstring>
#include <vector>

void CoopOverlay_Draw(IDirect3DDevice8* dev);
void CoopOverlay_OnDeviceReset();
void CoopCampaign_PumpSideband();
void CoopLauncher_Tick(HWND hwnd);
bool InitSteamCoop();
bool SteamNet_IsActive();
bool CoopQol_GetCameraPos(float& x, float& y, float& z);
bool CoopQol_IsInActiveGameplay();
void CoopQol_OnPresent();

namespace {

BOOL(WINAPI* g_origSHGetSpecialFolderPathA)(HWND, LPSTR, int, BOOL) = nullptr;
BOOL(WINAPI* g_origIsIconic)(HWND) = nullptr;
BOOL(WINAPI* g_origSetForegroundWindow)(HWND) = nullptr;
BOOL(WINAPI* g_origClipCursor)(const RECT*) = nullptr;
HWND(WINAPI* g_origGetForegroundWindow)() = nullptr;
HANDLE(WINAPI* g_origCreateMutexA)(LPSECURITY_ATTRIBUTES, BOOL, LPCSTR) = nullptr;

IDirect3D8*(WINAPI* g_origDirect3DCreate8)(UINT) = nullptr;
HRESULT(STDMETHODCALLTYPE* g_origCreateDevice)(IDirect3D8*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice8**) = nullptr;
HRESULT(STDMETHODCALLTYPE* g_origPresent)(IDirect3DDevice8*, const RECT*, const RECT*, HWND, const RGNDATA*) = nullptr;
HRESULT(STDMETHODCALLTYPE* g_origReset)(IDirect3DDevice8*, D3DPRESENT_PARAMETERS*) = nullptr;

HWND g_gameHwnd = nullptr;
DWORD g_lastShotTick = 0;
int g_shotSeq = 0;
bool g_deviceHooked = false;

static void SaveSurfaceAsBmp(IDirect3DDevice8* dev, const char* path) {
    IDirect3DSurface8* back = nullptr;
    HRESULT hr1 = dev->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &back);
    if (FAILED(hr1) || !back) {
        CoopLog("SaveSurfaceAsBmp: GetBackBuffer failed hr=0x%08lX", hr1);
        return;
    }

    D3DSURFACE_DESC desc{};
    if (FAILED(back->GetDesc(&desc)) || desc.Width == 0 || desc.Height == 0) {
        back->Release();
        return;
    }

    IDirect3DSurface8* sysSurf = nullptr;
    HRESULT hr2 = dev->CreateImageSurface(desc.Width, desc.Height, desc.Format, &sysSurf);
    if (FAILED(hr2) || !sysSurf) {
        CoopLog("SaveSurfaceAsBmp: CreateImageSurface failed hr=0x%08lX fmt=%u", hr2, (UINT)desc.Format);
        back->Release();
        return;
    }

    HRESULT hr3 = dev->CopyRects(back, nullptr, 0, sysSurf, nullptr);
    if (FAILED(hr3)) {
        CoopLog("SaveSurfaceAsBmp: CopyRects failed hr=0x%08lX", hr3);
    }
    if (SUCCEEDED(hr3)) {
        D3DLOCKED_RECT lr{};
        if (SUCCEEDED(sysSurf->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            int w = static_cast<int>(desc.Width);
            int h = static_cast<int>(desc.Height);
            int bpp = (desc.Format == D3DFMT_R5G6B5 || desc.Format == D3DFMT_X1R5G5B5) ? 2 : 4;
            int rowStride = ((w * 3 + 3) & ~3);
            std::vector<uint8_t> rgb(static_cast<size_t>(rowStride) * h);

            for (int y = 0; y < h; ++y) {
                const uint8_t* srcRow = static_cast<const uint8_t*>(lr.pBits) + y * lr.Pitch;
                uint8_t* dstRow = rgb.data() + static_cast<size_t>(h - 1 - y) * rowStride;
                for (int x = 0; x < w; ++x) {
                    if (bpp == 4) {
                        dstRow[x * 3 + 0] = srcRow[x * 4 + 0];
                        dstRow[x * 3 + 1] = srcRow[x * 4 + 1];
                        dstRow[x * 3 + 2] = srcRow[x * 4 + 2];
                    } else {
                        uint16_t p = *reinterpret_cast<const uint16_t*>(srcRow + x * 2);
                        dstRow[x * 3 + 0] = static_cast<uint8_t>((p & 0x1F) << 3);
                        dstRow[x * 3 + 1] = static_cast<uint8_t>(((p >> 5) & 0x3F) << 2);
                        dstRow[x * 3 + 2] = static_cast<uint8_t>(((p >> 11) & 0x1F) << 3);
                    }
                }
            }
            sysSurf->UnlockRect();

            BITMAPFILEHEADER bfh{};
            BITMAPINFOHEADER bih{};
            bfh.bfType = 0x4D42;
            bfh.bfOffBits = sizeof(bfh) + sizeof(bih);
            bfh.bfSize = bfh.bfOffBits + static_cast<DWORD>(rgb.size());
            bih.biSize = sizeof(bih);
            bih.biWidth = w;
            bih.biHeight = h;
            bih.biPlanes = 1;
            bih.biBitCount = 24;
            bih.biCompression = BI_RGB;

            FILE* f = std::fopen(path, "wb");
            if (f) {
                std::fwrite(&bfh, 1, sizeof(bfh), f);
                std::fwrite(&bih, 1, sizeof(bih), f);
                std::fwrite(rgb.data(), 1, rgb.size(), f);
                std::fclose(f);
            }
        }
    }
    sysSurf->Release();
    back->Release();
}

struct AutoAction {
    DWORD triggerMs = 0;
    bool isKey = false;
    bool isRight = false;
    int x = 0;
    int y = 0;
    UINT vk = 0;
    bool sentMove = false;
    bool sentDown = false;
    bool sentUp = false;
};
std::vector<AutoAction> g_autoActions;
bool g_autoParsed = false;
DWORD g_firstPresentTick = 0;

static void ParseAutoClicksIfNeeded() {
    if (g_autoParsed) return;
    g_autoParsed = true;
    const char* env = std::getenv("GENERALS_COOP_AUTO_CLICKS");
    if (!env || !env[0]) return;
    char buf[1024];
    std::snprintf(buf, sizeof(buf), "%s", env);
    char* tok = std::strtok(buf, ";");
    while (tok) {
        unsigned int ms = 0, a = 0, b = 0;
        if (std::sscanf(tok, "%u:KEY:%u", &ms, &a) == 2) {
            AutoAction act{};
            act.triggerMs = ms;
            act.isKey = true;
            act.vk = a;
            g_autoActions.push_back(act);
        } else if (std::sscanf(tok, "%u:R:%u,%u", &ms, &a, &b) == 3) {
            AutoAction act{};
            act.triggerMs = ms;
            act.isRight = true;
            act.x = static_cast<int>(a);
            act.y = static_cast<int>(b);
            g_autoActions.push_back(act);
        } else if (std::sscanf(tok, "%u:%u,%u", &ms, &a, &b) == 3) {
            AutoAction act{};
            act.triggerMs = ms;
            act.x = static_cast<int>(a);
            act.y = static_cast<int>(b);
            g_autoActions.push_back(act);
        }
        tok = std::strtok(nullptr, ";");
    }
    CoopLog("TestHarness: parsed %zu auto-actions", g_autoActions.size());
}

static HRESULT STDMETHODCALLTYPE Hook_Present(
    IDirect3DDevice8* dev, const RECT* src, const RECT* dst, HWND wndOverride, const RGNDATA* dirty) {
    static bool firstPresent = false;
    static int frameIdx = 0;
    frameIdx++;
    CoopQol_OnPresent();
    if (!firstPresent) {
        firstPresent = true;
        g_firstPresentTick = GetTickCount();
        ParseAutoClicksIfNeeded();
        CoopLog("TestHarness: FIRST Present() called! hwnd=%p", g_gameHwnd);
        if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && !SteamNet_IsActive()) {
            InitSteamCoop();
        }
        if (g_coopConfig.headlessInput && g_gameHwnd) {
            PostMessageA(g_gameHwnd, WM_ACTIVATEAPP, TRUE, 0);
            PostMessageA(g_gameHwnd, WM_ACTIVATE, WA_ACTIVE, 0);
            PostMessageA(g_gameHwnd, WM_SETFOCUS, 0, 0);
        }
    }
    if (g_coopConfig.headlessInput && g_gameHwnd && (frameIdx == 15 || frameIdx == 30 || frameIdx == 45)) {
        PostMessageA(g_gameHwnd, WM_MOUSEMOVE, 0, MAKELPARAM(100 + frameIdx * 8, 100 + frameIdx * 4));
        if (frameIdx == 30) {
            PostMessageA(g_gameHwnd, WM_KEYDOWN, VK_SPACE, 0);
            PostMessageA(g_gameHwnd, WM_KEYUP, VK_SPACE, 0);
        }
    }
    if (g_coopConfig.headlessInput && g_gameHwnd && !g_autoActions.empty()) {
        DWORD elapsed = GetTickCount() - g_firstPresentTick;
        for (auto& act : g_autoActions) {
            if (act.sentUp) continue;
            if (act.isKey) {
                if (elapsed >= act.triggerMs && !act.sentDown) {
                    PostMessageA(g_gameHwnd, WM_KEYDOWN, act.vk, 0);
                    act.sentDown = true;
                }
                if (elapsed >= act.triggerMs + 50 && act.sentDown) {
                    PostMessageA(g_gameHwnd, WM_KEYUP, act.vk, 0);
                    act.sentUp = true;
                    CoopLog("TestHarness: AutoKey vk=0x%X at +%lums", act.vk, elapsed);
                }
            } else {
                LPARAM lp = MAKELPARAM(act.x, act.y);
                if (elapsed >= act.triggerMs && !act.sentMove) {
                    PostMessageA(g_gameHwnd, WM_MOUSEMOVE, 0, lp);
                    act.sentMove = true;
                }
                if (elapsed >= act.triggerMs + 60 && !act.sentDown) {
                    PostMessageA(g_gameHwnd, act.isRight ? WM_RBUTTONDOWN : WM_LBUTTONDOWN,
                                 act.isRight ? MK_RBUTTON : MK_LBUTTON, lp);
                    act.sentDown = true;
                }
                if (elapsed >= act.triggerMs + 120 && act.sentDown) {
                    PostMessageA(g_gameHwnd, act.isRight ? WM_RBUTTONUP : WM_LBUTTONUP, 0, lp);
                    act.sentUp = true;
                    CoopLog("TestHarness: AutoClick%s(%d, %d) at +%lums",
                            act.isRight ? "Right" : "", act.x, act.y, elapsed);
                }
            }
        }
    }
    CoopCampaign_PumpSideband();
    CoopLauncher_Tick(g_gameHwnd);
    CoopOverlay_Draw(dev);

    // Optional automated camera drag-pan verification (when GENERALS_COOP_TEST_CAMERA=1)
    {
        static int testCam = -1;
        static int camStage = 0;
        static DWORD camStageTick = 0;
        if (testCam < 0) {
            const char* e = std::getenv("GENERALS_COOP_TEST_CAMERA");
            testCam = (e && e[0] == '1') ? 1 : 0;
        }
        if (testCam == 1 && g_gameHwnd) {
            static bool seenShellFrames = false;
            static bool seenMatchStart = false;
            void* gl = *reinterpret_cast<void**>(gen108::kPtr_TheGameLogic);
            uint32_t glFrame = gl ? *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gl) + gen108::kOff_GameLogic_Frame) : 0;
            if (glFrame > 50) seenShellFrames = true;
            if (seenShellFrames && !seenMatchStart && glFrame >= 1 && glFrame <= 20) {
                seenMatchStart = true;
            }
            DWORD now = GetTickCount();
            if (camStage == 0 && seenMatchStart && CoopQol_IsInActiveGameplay() && glFrame >= 40) {
                // Force UseAlternateMouse = 1 so we test the exact user configuration!
                void* gd = *reinterpret_cast<void**>(gen108::kPtr_TheGlobalData);
                if (gd) *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(gd) + gen108::kOff_GlobalData_UseAltMouse) = 1;
                float cx = 0, cy = 0, cz = 0;
                CoopQol_GetCameraPos(cx, cy, cz);
                CoopLog("TestCamera: RMB_START pos=(%.2f, %.2f, %.2f) glFrame=%u", cx, cy, cz, glFrame);
                PostMessageA(g_gameHwnd, WM_RBUTTONDOWN, MK_RBUTTON, MAKELPARAM(400, 300));
                PostMessageA(g_gameHwnd, WM_MOUSEMOVE, MK_RBUTTON, MAKELPARAM(520, 340));
                camStage = 1;
                camStageTick = now;
            } else if (camStage == 1 && (now - camStageTick) >= 500) {
                PostMessageA(g_gameHwnd, WM_RBUTTONUP, 0, MAKELPARAM(520, 340));
                float cx = 0, cy = 0, cz = 0;
                CoopQol_GetCameraPos(cx, cy, cz);
                CoopLog("TestCamera: RMB_END pos=(%.2f, %.2f, %.2f)", cx, cy, cz);
                camStage = 2;
                camStageTick = now;
            } else if (camStage == 2 && (now - camStageTick) >= 250) {
                float cx = 0, cy = 0, cz = 0;
                CoopQol_GetCameraPos(cx, cy, cz);
                CoopLog("TestCamera: MMB_START pos=(%.2f, %.2f, %.2f)", cx, cy, cz);
                PostMessageA(g_gameHwnd, WM_MBUTTONDOWN, MK_MBUTTON, MAKELPARAM(400, 300));
                PostMessageA(g_gameHwnd, WM_MOUSEMOVE, MK_MBUTTON, MAKELPARAM(280, 260));
                camStage = 3;
                camStageTick = now;
            } else if (camStage == 3 && (now - camStageTick) >= 500) {
                PostMessageA(g_gameHwnd, WM_MBUTTONUP, 0, MAKELPARAM(280, 260));
                float cx = 0, cy = 0, cz = 0;
                CoopQol_GetCameraPos(cx, cy, cz);
                CoopLog("TestCamera: MMB_END pos=(%.2f, %.2f, %.2f)", cx, cy, cz);
                camStage = 4;
            }
        }
    }

    if (g_coopConfig.dumpScreenshots && !g_coopConfig.screenshotDir.empty()) {
        DWORD now = GetTickCount();
        if (now - g_lastShotTick >= 2000) {
            g_lastShotTick = now;
            CreateDirectoryA(g_coopConfig.screenshotDir.c_str(), nullptr);
            char path[MAX_PATH];
            std::snprintf(path, sizeof(path), "%s\\shot_%04d.bmp", g_coopConfig.screenshotDir.c_str(), ++g_shotSeq);
            SaveSurfaceAsBmp(dev, path);
            void* sh = *reinterpret_cast<void**>(0x0096D8B8);
            void* gl = *reinterpret_cast<void**>(gen108::kPtr_TheGameLogic);
            void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
            void* btnSP = *reinterpret_cast<void**>(0x0096D8CC);
            uint8_t anim = *reinterpret_cast<uint8_t*>(0x0096D9FD);
            uint8_t isAnim = *reinterpret_cast<uint8_t*>(0x0096D9FE);
            int dropDown = *reinterpret_cast<int*>(0x0094225C);
            int shCnt = sh ? *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(sh) + 0x48) : -1;
            int glMode = gl ? *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(gl) + gen108::kOff_GameLogic_GameMode) : -1;
            uint32_t glFrame = gl ? *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gl) + gen108::kOff_GameLogic_Frame) : 0;
            CoopLog("TestHarness: Saved %s (f=%d Shell=%p cnt=%d btnSP=%p anim=%u isAnim=%u drop=%d GL_mode=%d glFrame=%u net=%p)",
                    path, frameIdx, sh, shCnt, btnSP, anim, isAnim, dropDown, glMode, glFrame, net);
        }
    }
    return g_origPresent(dev, src, dst, wndOverride, dirty);
}

static HRESULT STDMETHODCALLTYPE Hook_Reset(IDirect3DDevice8* dev, D3DPRESENT_PARAMETERS* pp) {
    CoopOverlay_OnDeviceReset();
    return g_origReset(dev, pp);
}

static HRESULT STDMETHODCALLTYPE Hook_CreateDevice(
    IDirect3D8* d3d, UINT adapter, D3DDEVTYPE type, HWND focusWnd, DWORD flags,
    D3DPRESENT_PARAMETERS* pp, IDirect3DDevice8** outDev) {
    if (focusWnd && !g_gameHwnd) g_gameHwnd = focusWnd;
    HRESULT hr = g_origCreateDevice(d3d, adapter, type, focusWnd, flags, pp, outDev);
    if (SUCCEEDED(hr) && outDev && *outDev && !g_deviceHooked) {
        void** vtbl = *reinterpret_cast<void***>(*outDev);
        // Patch IDirect3DDevice8 vtable slots directly (safe even on tiny COM thunks like DXVK)
        DWORD oldProt = 0;
        if (VirtualProtect(&vtbl[14], sizeof(void*) * 2, PAGE_READWRITE, &oldProt)) {
            g_origReset = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*, D3DPRESENT_PARAMETERS*)>(vtbl[14]);
            g_origPresent = reinterpret_cast<HRESULT(STDMETHODCALLTYPE*)(IDirect3DDevice8*, const RECT*, const RECT*, HWND, const RGNDATA*)>(vtbl[15]);
            vtbl[14] = reinterpret_cast<void*>(Hook_Reset);
            vtbl[15] = reinterpret_cast<void*>(Hook_Present);
            VirtualProtect(&vtbl[14], sizeof(void*) * 2, oldProt, &oldProt);
            g_deviceHooked = true;
            CoopLog("TestHarness: Patched IDirect3DDevice8 vtable Reset/Present (vtbl=%p origPresent=%p)", vtbl, g_origPresent);
        } else {
            CoopLog("TestHarness: VirtualProtect failed on device vtbl=%p err=%lu", vtbl, GetLastError());
        }
    }
    return hr;
}

static IDirect3D8* WINAPI Hook_Direct3DCreate8(UINT sdkVersion) {
    IDirect3D8* d3d = g_origDirect3DCreate8(sdkVersion);
    if (d3d) {
        static bool d3dHooked = false;
        if (!d3dHooked) {
            void** vtbl = *reinterpret_cast<void***>(d3d);
            // IDirect3D8::CreateDevice = vtable index 15
            if (MH_CreateHook(vtbl[15], reinterpret_cast<LPVOID>(Hook_CreateDevice), reinterpret_cast<LPVOID*>(&g_origCreateDevice)) == MH_OK) {
                MH_EnableHook(vtbl[15]);
            }
            d3dHooked = true;
            CoopLog("TestHarness: Hooked IDirect3D8::CreateDevice (vtbl=%p)", vtbl);
        }
    }
    return d3d;
}

static BOOL WINAPI Hook_SHGetSpecialFolderPathA(HWND hwnd, LPSTR pszPath, int csidl, BOOL fCreate) {
    if (!g_coopConfig.customHomeDir.empty() && (csidl == CSIDL_PERSONAL || csidl == CSIDL_MYDOCUMENTS)) {
        std::snprintf(pszPath, MAX_PATH, "%s", g_coopConfig.customHomeDir.c_str());
        if (fCreate) {
            CreateDirectoryA(pszPath, nullptr);
        }
        return TRUE;
    }
    return g_origSHGetSpecialFolderPathA(hwnd, pszPath, csidl, fCreate);
}

static BOOL WINAPI Hook_IsIconic(HWND hWnd) {
    if (g_coopConfig.headlessInput && hWnd != nullptr) {
        if (!g_gameHwnd) g_gameHwnd = hWnd;
        return FALSE;
    }
    return g_origIsIconic(hWnd);
}

static BOOL WINAPI Hook_SetForegroundWindow(HWND hWnd) {
    if (g_coopConfig.headlessInput) {
        if (!g_gameHwnd) g_gameHwnd = hWnd;
        return TRUE;
    }
    return g_origSetForegroundWindow(hWnd);
}

static BOOL WINAPI Hook_ClipCursor(const RECT* lpRect) {
    if (g_coopConfig.headlessInput) {
        return TRUE;
    }
    return g_origClipCursor(lpRect);
}

static HWND WINAPI Hook_GetForegroundWindow() {
    if (g_coopConfig.headlessInput && g_gameHwnd) {
        return g_gameHwnd;
    }
    return g_origGetForegroundWindow();
}

static HANDLE WINAPI Hook_CreateMutexA(LPSECURITY_ATTRIBUTES lpMutexAttributes, BOOL bInitialOwner, LPCSTR lpName) {
    if (!g_coopConfig.customHomeDir.empty() && lpName &&
        std::strstr(lpName, "685EAFF2-3216-4265-B047-251C5F4B82F3") != nullptr) {
        char buf[128];
        std::snprintf(buf, sizeof(buf), "%s_%lu", lpName, GetCurrentProcessId());
        CoopLog("TestHarness: per-instance mutex -> %s", buf);
        return g_origCreateMutexA(lpMutexAttributes, bInitialOwner, buf);
    }
    return g_origCreateMutexA(lpMutexAttributes, bInitialOwner, lpName);
}

static bool(__cdecl* g_origDX8SetRenderDevice)(int, int, int, int, int, int, int, int) = nullptr;
static bool __cdecl Hook_DX8SetRenderDevice(int devIdx, int w, int h, int bpp, int windowed, int refresh, int resizeable, int initMode) {
    bool ok = g_origDX8SetRenderDevice(devIdx, w, h, bpp, windowed, refresh, resizeable, initMode);
    CoopLog("D3D8: DX8Wrapper::Set_Render_Device(idx=%d, %dx%d, bpp=%d, win=%d, hz=%d, res=%d, mode=%d) -> %d",
            devIdx, w, h, bpp, windowed, refresh, resizeable, initMode, ok ? 1 : 0);
    return ok;
}

static void(__cdecl* g_origFatalPrompt)(const char*, const char*) = nullptr;
static void __cdecl Hook_FatalPrompt(const char* titleKey, const char* msgKey) {
    CoopLog("D3D8: FatalPrompt('%s', '%s') called!",
            titleKey ? titleKey : "(null)", msgKey ? msgKey : "(null)");
    if (g_coopConfig.headlessInput) {
        ExitProcess(99);
    }
    g_origFatalPrompt(titleKey, msgKey);
}

static BOOL(WINAPI* g_origGetUserNameA)(LPSTR, LPDWORD) = nullptr;
static BOOL WINAPI Hook_GetUserNameA(LPSTR lpBuffer, LPDWORD pcbBuffer) {
    const char* pname = std::getenv("GENERALS_COOP_PLAYER_NAME");
    if (pname && pname[0] && lpBuffer && pcbBuffer) {
        DWORD need = static_cast<DWORD>(std::strlen(pname) + 1);
        if (*pcbBuffer >= need) {
            std::memcpy(lpBuffer, pname, need);
            *pcbBuffer = need;
            return TRUE;
        }
    }
    return g_origGetUserNameA(lpBuffer, pcbBuffer);
}

static bool(__cdecl* g_origDX8Init)(void*) = nullptr;
static bool __cdecl Hook_DX8Init(void* hwnd) {
    CoopLog("TestHarness: DX8Wrapper::Init(hwnd=%p) entered", hwnd);
    bool r = g_origDX8Init(hwnd);
    void* dev = *reinterpret_cast<void**>(0x0097C1B4);
    CoopLog("TestHarness: DX8Wrapper::Init returned %d, D3DDevice=%p", r ? 1 : 0, dev);
    return r;
}

} // namespace

static LONG CALLBACK CoopVehHandler(PEXCEPTION_POINTERS ep) {
    DWORD code = ep && ep->ExceptionRecord ? ep->ExceptionRecord->ExceptionCode : 0;
    if (code == EXCEPTION_ACCESS_VIOLATION && ep->ContextRecord &&
        ep->ContextRecord->Eip == 0x006F6372) {
        // Fix vanilla EA bug in WaterRenderObjClass bump-map builder reading pBits[-4] at x=0
        ep->ContextRecord->Edx = 0;
        ep->ContextRecord->Eip = 0x006F6374;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (code == EXCEPTION_ACCESS_VIOLATION || code == EXCEPTION_ILLEGAL_INSTRUCTION ||
        code == EXCEPTION_INT_DIVIDE_BY_ZERO || code == EXCEPTION_STACK_OVERFLOW) {
        uintptr_t addr = reinterpret_cast<uintptr_t>(ep->ExceptionRecord->ExceptionAddress);
        CoopLog("VEH FAULT code=0x%08lX eip=0x%08lX", code, (unsigned long)addr);
        if (ep->ContextRecord) {
            DWORD* sp = reinterpret_cast<DWORD*>(ep->ContextRecord->Esp);
            for (int i = 0; i < 24; ++i) {
                if (!IsBadReadPtr(sp + i, 4) && sp[i] >= 0x00400000 && sp[i] <= 0x00960000) {
                    CoopLog("  VEH stack[+%02X] = 0x%08lX", i * 4, sp[i]);
                }
            }
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

bool InstallTestHarnessHooks() {
    AddVectoredExceptionHandler(1, CoopVehHandler);
    if (g_coopConfig.headlessInput || g_coopConfig.dumpScreenshots) {
        MH_CreateHook(reinterpret_cast<LPVOID>(0x00788b50),
                      reinterpret_cast<LPVOID>(Hook_DX8Init),
                      reinterpret_cast<LPVOID*>(&g_origDX8Init));
        MH_CreateHook(reinterpret_cast<LPVOID>(0x00789db0),
                      reinterpret_cast<LPVOID>(Hook_DX8SetRenderDevice),
                      reinterpret_cast<LPVOID*>(&g_origDX8SetRenderDevice));
        MH_CreateHook(reinterpret_cast<LPVOID>(0x00402180),
                      reinterpret_cast<LPVOID>(Hook_FatalPrompt),
                      reinterpret_cast<LPVOID*>(&g_origFatalPrompt));
    }
    if (std::getenv("GENERALS_COOP_PLAYER_NAME")) {
        MH_CreateHookApi(L"advapi32.dll", "GetUserNameA",
                         reinterpret_cast<LPVOID>(Hook_GetUserNameA),
                         reinterpret_cast<LPVOID*>(&g_origGetUserNameA));
    }
    if (!g_coopConfig.customHomeDir.empty()) {
        if (MH_CreateHookApi(L"shell32.dll", "SHGetSpecialFolderPathA",
                             reinterpret_cast<LPVOID>(Hook_SHGetSpecialFolderPathA),
                             reinterpret_cast<LPVOID*>(&g_origSHGetSpecialFolderPathA)) == MH_OK) {
            CoopLog("TestHarness: SHGetSpecialFolderPathA redirected to %s", g_coopConfig.customHomeDir.c_str());
        }
        MH_CreateHookApi(L"kernel32.dll", "CreateMutexA",
                         reinterpret_cast<LPVOID>(Hook_CreateMutexA),
                         reinterpret_cast<LPVOID*>(&g_origCreateMutexA));
    }
    if (g_coopConfig.headlessInput) {
        MH_CreateHookApi(L"user32.dll", "IsIconic",
                         reinterpret_cast<LPVOID>(Hook_IsIconic),
                         reinterpret_cast<LPVOID*>(&g_origIsIconic));
        MH_CreateHookApi(L"user32.dll", "SetForegroundWindow",
                         reinterpret_cast<LPVOID>(Hook_SetForegroundWindow),
                         reinterpret_cast<LPVOID*>(&g_origSetForegroundWindow));
        MH_CreateHookApi(L"user32.dll", "ClipCursor",
                         reinterpret_cast<LPVOID>(Hook_ClipCursor),
                         reinterpret_cast<LPVOID*>(&g_origClipCursor));
        MH_CreateHookApi(L"user32.dll", "GetForegroundWindow",
                         reinterpret_cast<LPVOID>(Hook_GetForegroundWindow),
                         reinterpret_cast<LPVOID*>(&g_origGetForegroundWindow));
        CoopLog("TestHarness: headless background input hooks installed");
    }
    if (GetModuleHandleA("d3d8.dll") != nullptr) {
        // Patch IAT directly at 0x00896618 so we catch Generals.exe even if GenTool wraps d3d8.dll
        void** iatSlot = reinterpret_cast<void**>(gen108::kIAT_Direct3DCreate8);
        if (iatSlot && *iatSlot) {
            DWORD oldProt = 0;
            VirtualProtect(iatSlot, sizeof(void*), PAGE_READWRITE, &oldProt);
            g_origDirect3DCreate8 = reinterpret_cast<IDirect3D8*(WINAPI*)(UINT)>(*iatSlot);
            *iatSlot = reinterpret_cast<void*>(Hook_Direct3DCreate8);
            VirtualProtect(iatSlot, sizeof(void*), oldProt, &oldProt);
            CoopLog("TestHarness: Direct3DCreate8 IAT hooked (orig=%p)", g_origDirect3DCreate8);
        }
    }
    return true;
}
