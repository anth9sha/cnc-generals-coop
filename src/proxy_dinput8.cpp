#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <MinHook.h>
#include <windows.h>
#include <unknwn.h>
#include <wincrypt.h>
#include <cstdio>
#include <cstring>
#include <string>

// Subsystem initializers implemented in sibling .cpp files
bool InstallTestHarnessHooks();
bool InstallWinsockShim();
bool InitSteamCoop();
void ShutdownSteamCoop();
bool InstallCoopCoreHooks();
bool InstallAiScalingHooks();
bool InstallCampaignFlowHooks();
bool InstallOverlayHooks();
bool InstallQolHooks();
void ShutdownQolHooks();

static HMODULE g_realDInput8 = nullptr;

using PFN_DirectInput8Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, LPUNKNOWN);
using PFN_DllCanUnloadNow = HRESULT(WINAPI*)();
using PFN_DllGetClassObject = HRESULT(WINAPI*)(REFCLSID, REFIID, LPVOID*);
using PFN_DllRegisterServer = HRESULT(WINAPI*)();
using PFN_DllUnregisterServer = HRESULT(WINAPI*)();

static PFN_DirectInput8Create g_pDirectInput8Create = nullptr;
static PFN_DllCanUnloadNow g_pDllCanUnloadNow = nullptr;
static PFN_DllGetClassObject g_pDllGetClassObject = nullptr;
static PFN_DllRegisterServer g_pDllRegisterServer = nullptr;
static PFN_DllUnregisterServer g_pDllUnregisterServer = nullptr;

static bool LoadSystemDInput8() {
    if (g_realDInput8) return true;
    char sysPath[MAX_PATH];
    GetSystemDirectoryA(sysPath, MAX_PATH);
    std::strcat(sysPath, "\\dinput8.dll");
    g_realDInput8 = LoadLibraryA(sysPath);
    if (!g_realDInput8) {
        CoopLog("ERROR: Failed to load system %s (err=%lu)", sysPath, GetLastError());
        return false;
    }
    g_pDirectInput8Create = reinterpret_cast<PFN_DirectInput8Create>(GetProcAddress(g_realDInput8, "DirectInput8Create"));
    g_pDllCanUnloadNow = reinterpret_cast<PFN_DllCanUnloadNow>(GetProcAddress(g_realDInput8, "DllCanUnloadNow"));
    g_pDllGetClassObject = reinterpret_cast<PFN_DllGetClassObject>(GetProcAddress(g_realDInput8, "DllGetClassObject"));
    g_pDllRegisterServer = reinterpret_cast<PFN_DllRegisterServer>(GetProcAddress(g_realDInput8, "DllRegisterServer"));
    g_pDllUnregisterServer = reinterpret_cast<PFN_DllUnregisterServer>(GetProcAddress(g_realDInput8, "DllUnregisterServer"));
    return g_pDirectInput8Create != nullptr;
}

static std::string ComputeFileSha256(const char* path) {
    HANDLE hFile = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return "";
    HCRYPTPROV hProv = 0;
    HCRYPTHASH hHash = 0;
    std::string out;
    if (CryptAcquireContextA(&hProv, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT)) {
        if (CryptCreateHash(hProv, CALG_SHA_256, 0, 0, &hHash)) {
            BYTE buf[65536];
            DWORD read = 0;
            while (ReadFile(hFile, buf, sizeof(buf), &read, nullptr) && read > 0) {
                CryptHashData(hHash, buf, read, 0);
            }
            BYTE hash[32];
            DWORD hashLen = sizeof(hash);
            if (CryptGetHashParam(hHash, HP_HASHVAL, hash, &hashLen, 0)) {
                char hex[65];
                for (DWORD i = 0; i < hashLen; ++i) {
                    std::snprintf(hex + i * 2, 3, "%02x", hash[i]);
                }
                hex[64] = '\0';
                out = hex;
            }
            CryptDestroyHash(hHash);
        }
        CryptReleaseContext(hProv, 0);
    }
    CloseHandle(hFile);
    return out;
}

static void InitializeCoopMod() {
    char exePath[MAX_PATH];
    GetModuleFileNameA(nullptr, exePath, MAX_PATH);
    char gameDir[MAX_PATH];
    std::snprintf(gameDir, sizeof(gameDir), "%s", exePath);
    if (char* slash = std::strrchr(gameDir, '\\')) *slash = '\0';

    CoopLog("proxy_dinput8 attached to %s", exePath);
    LoadCoopConfig(gameDir);

    std::string sha = ComputeFileSha256(exePath);
    CoopLog("Executable SHA-256: %s", sha.c_str());
    if (sha != gen108::kExpectedExeSha256) {
        CoopLog("WARNING: Executable SHA-256 mismatch (expected %s). Co-op hooks disabled for safety.",
                gen108::kExpectedExeSha256);
        return;
    }

    if (MH_Initialize() != MH_OK) {
        CoopLog("ERROR: MH_Initialize failed");
        return;
    }

    InstallTestHarnessHooks();
    InstallWinsockShim();
    InstallCoopCoreHooks();
    InstallAiScalingHooks();
    InstallCampaignFlowHooks();
    InstallOverlayHooks();
    InstallQolHooks();

    if (MH_EnableHook(MH_ALL_HOOKS) != MH_OK) {
        CoopLog("ERROR: MH_EnableHook(MH_ALL_HOOKS) failed");
    } else {
        CoopLog("All co-op hooks enabled successfully.");
    }
}

extern "C" HRESULT WINAPI DirectInput8Create(
    HINSTANCE hinst, DWORD dwVersion, REFIID riidltf, LPVOID* ppvOut, LPUNKNOWN punkOuter) {
    if (!LoadSystemDInput8()) return E_FAIL;
    return g_pDirectInput8Create(hinst, dwVersion, riidltf, ppvOut, punkOuter);
}

extern "C" HRESULT WINAPI DllCanUnloadNow() {
    if (!LoadSystemDInput8() || !g_pDllCanUnloadNow) return S_FALSE;
    return g_pDllCanUnloadNow();
}

extern "C" HRESULT WINAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, LPVOID* ppv) {
    if (!LoadSystemDInput8() || !g_pDllGetClassObject) return CLASS_E_CLASSNOTAVAILABLE;
    return g_pDllGetClassObject(rclsid, riid, ppv);
}

extern "C" HRESULT WINAPI DllRegisterServer() {
    if (!LoadSystemDInput8() || !g_pDllRegisterServer) return E_FAIL;
    return g_pDllRegisterServer();
}

extern "C" HRESULT WINAPI DllUnregisterServer() {
    if (!LoadSystemDInput8() || !g_pDllUnregisterServer) return E_FAIL;
    return g_pDllUnregisterServer();
}

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID lpvReserved) {
    (void)lpvReserved;
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);
        LoadSystemDInput8();
        InitializeCoopMod();
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        ShutdownQolHooks();
        ShutdownSteamCoop();
        MH_Uninitialize();
    }
    return TRUE;
}
