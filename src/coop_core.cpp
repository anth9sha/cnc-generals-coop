#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <MinHook.h>
#include <windows.h>
#include <cstring>
#include <unordered_map>

// Implemented in coop_campaign_flow.cpp, coop_ai_scaling.cpp & coop_saveload.cpp
void CoopCampaign_OnVictory();
void CoopCampaign_OnDefeat();
void CoopCampaign_OnGameStart();
void CoopCampaign_PumpSideband();
void CoopCampaign_OnLogicFrame(uint32_t curFrame);
void CoopAi_ResetForNewGame();
void CoopAi_OnLogicFrame(uint32_t curFrame);
bool CoopSaveLoad_IsLoading();
void CoopSaveLoad_ResetForNewGame();
void CoopSaveLoad_OnLogicFrame(void* gameLogic, uint32_t curFrame);

namespace {

// Calling conventions for Generals.exe (x86 MSVC6)
using FnVoidThis = void(__thiscall*)(void*);
using FnStartNewGame = void(__thiscall*)(void* gameLogic, uint8_t saveGame);
using FnClearGameData = void(__thiscall*)(void* gameLogic, uint8_t showSysMsg);
using FnProcessCmdList = void(__thiscall*)(void* gameLogic, void* cmdList);
using FnDispatch = void(__thiscall*)(void* gameLogic, void* gameMsg, void* userData);
using FnConstructMsg = void*(__thiscall*)(void* netGameCmdMsg);
using FnFindPlayerByKey = void*(__thiscall*)(void* playerList, uint32_t nameKey);
using FnGetNthPlayer = void*(__thiscall*)(void* playerList, int idx);
using FnAddSideOrTeam = void(__thiscall*)(void* sidesList, void* dict);
using FnStaticNameKey = uint32_t(__thiscall*)(void* staticNameKey);
using FnDictGetBool = uint8_t(__thiscall*)(void* dict, uint32_t key, uint8_t* exists);
using FnDictSetBool = void(__thiscall*)(void* dict, uint32_t key, uint8_t val);
using FnAsciiAssign = void(__thiscall*)(void* asciiStr, const char* cstr);
using FnGameMsgGetArg = void*(__thiscall*)(void* gameMsg, int idx);
using FnNetCmdGetPlayerId = int(__thiscall*)(void* netCmdMsg);
using FnIsPlayerConnected = uint8_t(__thiscall*)(void* net, int slot);
using FnGetLocalPlayerId = int(__thiscall*)(void* net);
using FnNotifyCRCError = void(__thiscall*)(void* net);

FnStartNewGame g_origStartNewGame = nullptr;
FnVoidThis g_origPrepareMP = nullptr;
FnAddSideOrTeam g_origAddSide = nullptr;
FnAddSideOrTeam g_origAddTeam = nullptr;
FnVoidThis g_origVictoryUpdate = nullptr;
FnVoidThis g_origDoVictory = nullptr;
FnVoidThis g_origDoDefeat = nullptr;
FnConstructMsg g_origConstructMsg = nullptr;
FnFindPlayerByKey g_origFindByNameKey = nullptr;
FnDispatch g_origDispatch = nullptr;
FnProcessCmdList g_origProcessCmdList = nullptr;
FnClearGameData g_origClearGameData = nullptr;

using FnRegOpenKeyExA = LONG(WINAPI*)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
using FnRegQueryValueExA = LONG(WINAPI*)(HKEY, LPCSTR, LPDWORD, LPDWORD, LPBYTE, LPDWORD);
using FnRegCloseKey = LONG(WINAPI*)(HKEY);
FnRegOpenKeyExA g_origRegOpenKeyExA = nullptr;
FnRegQueryValueExA g_origRegQueryValueExA = nullptr;
FnRegCloseKey g_origRegCloseKey = nullptr;
HKEY g_trackedErgcKey = nullptr;
static const HKEY kFakeErgcKey = reinterpret_cast<HKEY>(static_cast<uintptr_t>(0x7E57E6C1u));

static LONG WINAPI Hook_RegOpenKeyExA(HKEY hKey, LPCSTR lpSubKey, DWORD ulOptions, REGSAM samDesired, PHKEY phkResult) {
    LONG rc = g_origRegOpenKeyExA(hKey, lpSubKey, ulOptions, samDesired, phkResult);
    if (g_coopConfig.enabled && lpSubKey && phkResult) {
        // Case-insensitive check for "ergc"
        for (const char* p = lpSubKey; *p; ++p) {
            if ((p[0] == 'e' || p[0] == 'E') && (p[1] == 'r' || p[1] == 'R') &&
                (p[2] == 'g' || p[2] == 'G') && (p[3] == 'c' || p[3] == 'C')) {
                if (rc == ERROR_SUCCESS) {
                    g_trackedErgcKey = *phkResult;
                } else {
                    *phkResult = kFakeErgcKey;
                    g_trackedErgcKey = kFakeErgcKey;
                    rc = ERROR_SUCCESS;
                }
                CoopLog("CoopCore: Intercepted ergc registry key (%s) -> handle=%p", lpSubKey, *phkResult);
                break;
            }
        }
    }
    return rc;
}

static LONG WINAPI Hook_RegQueryValueExA(HKEY hKey, LPCSTR lpValueName, LPDWORD lpReserved, LPDWORD lpType, LPBYTE lpData, LPDWORD lpcbData) {
    if (g_coopConfig.enabled && hKey != nullptr &&
        (hKey == g_trackedErgcKey || hKey == kFakeErgcKey)) {
        char serial[32];
        uint32_t salt = g_coopConfig.virtualLocalIp ? g_coopConfig.virtualLocalIp : GetCurrentProcessId();
        std::snprintf(serial, sizeof(serial), "100000000000%010u", salt);
        DWORD need = static_cast<DWORD>(std::strlen(serial) + 1);
        if (lpType) *lpType = REG_SZ;
        if (lpcbData) {
            if (lpData && *lpcbData >= need) {
                std::memcpy(lpData, serial, need);
                *lpcbData = need;
                CoopLog("CoopCore: Provided unique session serial=%s", serial);
                return ERROR_SUCCESS;
            }
            *lpcbData = need;
            return lpData ? ERROR_MORE_DATA : ERROR_SUCCESS;
        }
        return ERROR_SUCCESS;
    }
    return g_origRegQueryValueExA(hKey, lpValueName, lpReserved, lpType, lpData, lpcbData);
}

static LONG WINAPI Hook_RegCloseKey(HKEY hKey) {
    if (hKey == g_trackedErgcKey) g_trackedErgcKey = nullptr;
    if (hKey == kFakeErgcKey) return ERROR_SUCCESS;
    return g_origRegCloseKey(hKey);
}

bool g_inCoopStartNewGame = false;
bool g_coopMatchActive = false;
int g_constructingSlot = -1;
int g_localSlot = 0;

struct SlotSelectionBlock {
    void* raw[11]; // Player+0x398: m_playerTeam[10] + m_currentSelection (44 bytes)
};

SlotSelectionBlock g_slotSelections[8] = {};
bool g_slotAllocated[8] = {};
std::unordered_map<void*, int> g_msgSlotMap;
CRITICAL_SECTION g_coreCs;
bool g_coreCsInit = false;

uint32_t g_slotCrc[8] = {};
bool g_slotCrcSeen[8] = {};
bool g_shouldValidateCoopCrc = false;
uint32_t g_lastCrcLogFrame = 0;
int g_orderLogCount = 0;
bool g_botOrderSent = false;

using FnMemPoolAlloc = void*(__thiscall*)(void* pool);
using FnMemPoolFree = void(__thiscall*)(void* pool, void* block);
using FnSquadDtor = void(__thiscall*)(void* squad, int flags);
using FnSquadGetPool = void*(__thiscall*)(void* squad);
using FnFindObjNode = void*(__thiscall*)(void* objMap, const uint32_t* id);
using FnGetObjPlayer = void*(__thiscall*)(void* obj);
using FnAppendMsg = void*(__thiscall*)(void* msgStream, int msgType);
using FnAppendObjId = void(__thiscall*)(void* gameMsg, uint32_t objId);
using FnAppendLoc = void(__thiscall*)(void* gameMsg, const float* coord3d);

static void* GetLocalPlayer();

static void* AllocateSquad() {
    void* pool = *reinterpret_cast<void**>(gen108::kPtr_SquadMemoryPool);
    if (!pool) return nullptr;
    auto fnAlloc = reinterpret_cast<FnMemPoolAlloc>(gen108::kFn_MemPool_Alloc);
    void* mem = fnAlloc(pool);
    if (!mem) return nullptr;
    std::memset(mem, 0, 0x20);
    *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(mem) + 0x00) = gen108::kVtbl_Squad;
    *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(mem) + 0x04) = gen108::kVtbl_SquadSnapshot;
    return mem;
}

static void EnsureSlotSelectionInitialized(int slot) {
    if (slot < 0 || slot >= 8 || slot == g_localSlot || g_slotAllocated[slot]) return;
    bool ok = true;
    for (int i = 0; i < 11; ++i) {
        g_slotSelections[slot].raw[i] = AllocateSquad();
        if (!g_slotSelections[slot].raw[i]) ok = false;
    }
    g_slotAllocated[slot] = ok;
    if (ok) {
        CoopLog("CoopCore: Allocated 11 isolated Squads for remote slot %d (curSel=%p)",
                slot, g_slotSelections[slot].raw[10]);
    }
}

static void FreeSlotSelections() {
    auto fnFree = reinterpret_cast<FnMemPoolFree>(gen108::kFn_MemPool_Free);
    for (int s = 0; s < 8; ++s) {
        if (!g_slotAllocated[s]) continue;
        for (int i = 0; i < 11; ++i) {
            void* sq = g_slotSelections[s].raw[i];
            if (sq) {
                void** vtbl = *reinterpret_cast<void***>(sq);
                void* pool = reinterpret_cast<FnSquadGetPool>(vtbl[1])(sq);
                reinterpret_cast<FnSquadDtor>(vtbl[0])(sq, 0);
                if (pool) fnFree(pool, sq);
            }
        }
        g_slotAllocated[s] = false;
    }
    std::memset(g_slotSelections, 0, sizeof(g_slotSelections));
}

static void RunCoopBotOrderTestIfEnabled(void* gameLogic) {
    static int botMode = -1;
    if (botMode < 0) {
        const char* e = std::getenv("GENERALS_COOP_BOT_TEST");
        botMode = (e && e[0] == '1') ? 1 : 0;
    }
    if (botMode != 1 || g_botOrderSent || !gameLogic) return;
    uint32_t curFrame = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_Frame);
    uint32_t targetFrame = static_cast<uint32_t>(130 + g_localSlot * 30);
    if (curFrame < targetFrame) return;

    void* localPlayer = GetLocalPlayer();
    void* msgStream = *reinterpret_cast<void**>(gen108::kPtr_TheMessageStream);
    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    if (!localPlayer || !msgStream || !net) return;
    void* connMgr = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(net) + 8);
    if (!connMgr) return;

    // Collect distinct objects owned by localPlayer
    uint32_t ownedIds[8] = {};
    float ownedPos[8][3] = {};
    int ownedCount = 0;
    void* objMap = reinterpret_cast<uint8_t*>(gameLogic) + 0x6C;
    auto fnFind = reinterpret_cast<FnFindObjNode>(gen108::kFn_GameLogic_FindObjNode);
    auto fnOwner = reinterpret_cast<FnGetObjPlayer>(gen108::kFn_Object_GetPlayer);
    for (uint32_t id = 1; id < 1024 && ownedCount < 8; ++id) {
        void* node = fnFind(objMap, &id);
        if (!node) continue;
        void* obj = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(node) + 8);
        if (!obj) continue;
        if (fnOwner(obj) == localPlayer) {
            ownedIds[ownedCount] = id;
            const float* pos = reinterpret_cast<const float*>(reinterpret_cast<uint8_t*>(obj) + 0x38);
            ownedPos[ownedCount][0] = pos[0];
            ownedPos[ownedCount][1] = pos[1];
            ownedPos[ownedCount][2] = pos[2];
            ownedCount++;
        }
    }
    if (ownedCount == 0) return;

    int pickIdx = g_localSlot % ownedCount;
    uint32_t pickId = ownedIds[pickIdx];
    int teamIdx = g_localSlot % 10;

    void** msVtbl = *reinterpret_cast<void***>(msgStream);
    auto fnAppendMsg = reinterpret_cast<FnAppendMsg>(msVtbl[0x28 / 4]);
    auto fnAppendObj = reinterpret_cast<FnAppendObjId>(gen108::kFn_GameMessage_AppendObjId);
    auto fnAppendLoc = reinterpret_cast<FnAppendLoc>(gen108::kFn_GameMessage_AppendLoc);

    void** netVtbl = *reinterpret_cast<void***>(net);
    using FnGetExecFrame = uint32_t(__thiscall*)(void* net);
    using FnSendLocalMsg = void(__thiscall*)(void* connMgr, void* gameMsg, uint32_t execFrame);
    uint32_t execFrame = reinterpret_cast<FnGetExecFrame>(netVtbl[0xB4 / 4])(net);
    auto fnSendLocal = reinterpret_cast<FnSendLocalMsg>(0x005AF450);

    void* mCreate = fnAppendMsg(msgStream, gen108::kMsg_CreateTeam0 + teamIdx);
    if (mCreate) {
        fnAppendObj(mCreate, pickId);
        fnSendLocal(connMgr, mCreate, execFrame);
    }

    void* mSelect = fnAppendMsg(msgStream, gen108::kMsg_SelectTeam0 + teamIdx);
    if (mSelect) {
        fnSendLocal(connMgr, mSelect, execFrame);
    }

    if (g_localSlot > 0) {
        void* mMove = fnAppendMsg(msgStream, gen108::kMsg_DoMoveTo);
        if (mMove) {
            float dst[3] = {
                ownedPos[pickIdx][0] + 20.0f * g_localSlot,
                ownedPos[pickIdx][1] + 20.0f,
                ownedPos[pickIdx][2]
            };
            fnAppendLoc(mMove, dst);
            fnSendLocal(connMgr, mMove, execFrame);
        }
    }

    g_botOrderSent = true;
    CoopLog("CoopBotTest: slot=%d @frame=%u sent CreateTeam%d(objId=%u) + SelectTeam%d%s (found %d owned objs)",
            g_localSlot, curFrame, teamIdx, pickId, teamIdx,
            g_localSlot > 0 ? " + DoMoveTo" : "", ownedCount);
}

static void RefreshLocalSlotFromNetwork() {
    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    if (!net) {
        g_localSlot = 0;
        return;
    }
    void** vtbl = *reinterpret_cast<void***>(net);
    auto fnGetLocal = reinterpret_cast<FnGetLocalPlayerId>(vtbl[0x84 / 4]);
    int id = fnGetLocal(net);
    if (id >= 0 && id < 8) {
        g_localSlot = id;
    }
}

static void PatchBytes(uintptr_t addr, const uint8_t* bytes, size_t len) {
    DWORD oldProt = 0;
    VirtualProtect(reinterpret_cast<void*>(addr), len, PAGE_EXECUTE_READWRITE, &oldProt);
    std::memcpy(reinterpret_cast<void*>(addr), bytes, len);
    VirtualProtect(reinterpret_cast<void*>(addr), len, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<void*>(addr), len);
}

static void* GetLocalPlayer() {
    void* pl = *reinterpret_cast<void**>(gen108::kPtr_ThePlayerList);
    if (!pl) return nullptr;
    return *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(pl) + gen108::kOff_PlayerList_LocalPlayer);
}

static void MarkCampaignLocalSide() {
    void* sidesList = *reinterpret_cast<void**>(gen108::kPtr_TheSidesList);
    if (!sidesList) return;
    int numSides = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(sidesList) + gen108::kOff_SidesList_NumSides);

    auto fnKey = reinterpret_cast<FnStaticNameKey>(gen108::kFn_StaticNameKey_Key);
    auto fnGetBool = reinterpret_cast<FnDictGetBool>(gen108::kFn_Dict_GetBool);
    auto fnSetBool = reinterpret_cast<FnDictSetBool>(gen108::kFn_Dict_SetBool);

    uint32_t keyIsHuman = fnKey(reinterpret_cast<void*>(gen108::kKey_playerIsHuman));
    uint32_t keyMpLocal = fnKey(reinterpret_cast<void*>(gen108::kKey_multiplayerIsLocal));

    bool foundPrimary = false;
    for (int i = 0; i < numSides; ++i) {
        void* dict = reinterpret_cast<uint8_t*>(sidesList) + gen108::kOff_SidesList_SidesBase +
                     i * gen108::kStride_SideInfo + gen108::kOff_SideInfo_Dict;
        uint8_t exists = 0;
        uint8_t isHuman = fnGetBool(dict, keyIsHuman, &exists);
        if (isHuman && !foundPrimary) {
            fnSetBool(dict, keyMpLocal, 1);
            foundPrimary = true;
            CoopLog("CoopCore: Marked campaign side #%d as multiplayerIsLocal=1", i);
        } else {
            // Ensure secondary dummy human sides (e.g. ShroudClearer / USA04 GLA_WarFactory) are NOT local
            fnSetBool(dict, keyMpLocal, 0);
        }
    }
}

static void __fastcall Hook_StartNewGame(void* self, void*, uint8_t saveGame) {
    CoopCampaign_PumpSideband();
    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    int gameMode = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(self) + gen108::kOff_GameLogic_GameMode);
    bool isNetworkOrSkirmish = (net != nullptr) || (gameMode == 1 || gameMode == 2 || gameMode == 5);

    if (g_coopConfig.enabled && isNetworkOrSkirmish && !saveGame && !g_coopConfig.mapPath.empty()) {
        CoopLog("CoopCore: startNewGame(save=%d, mode=%d, net=%p) -> swapping map to %s",
                saveGame, gameMode, net, g_coopConfig.mapPath.c_str());

        void* globalData = *reinterpret_cast<void**>(gen108::kPtr_TheGlobalData);
        if (globalData) {
            void* mapAscii = reinterpret_cast<uint8_t*>(globalData) + gen108::kOff_GlobalData_MapName;
            reinterpret_cast<FnAsciiAssign>(gen108::kFn_AsciiString_Assign)(mapAscii, g_coopConfig.mapPath.c_str());
        }
        void* scriptEng = *reinterpret_cast<void**>(gen108::kPtr_TheScriptEngine);
        if (scriptEng) {
            *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(scriptEng) + gen108::kOff_ScriptEngine_Difficulty) = g_coopConfig.difficulty;
        }

        FreeSlotSelections();
        g_botOrderSent = false;
        g_orderLogCount = 0;
        EnterCriticalSection(&g_coreCs);
        g_msgSlotMap.clear();
        LeaveCriticalSection(&g_coreCs);
        CoopAi_ResetForNewGame();
        CoopSaveLoad_ResetForNewGame();

        g_inCoopStartNewGame = true;
        g_coopMatchActive = true;

        // Skip loading Data\Scripts\MultiplayerScripts.scb (patch jle -> nop; jmp)
        static const uint8_t kNopJmp[2] = {0x90, 0xE9};
        PatchBytes(gen108::kPatch_StartNewGame_MPScripts_J, kNopJmp, 2);

        CoopLog("CoopCore: calling origStartNewGame (inCoop=%d)...", g_inCoopStartNewGame ? 1 : 0);
        g_origStartNewGame(self, saveGame);

        static const uint8_t kOrigJle[2] = {0x0F, 0x8E};
        PatchBytes(gen108::kPatch_StartNewGame_MPScripts_J, kOrigJle, 2);

        g_inCoopStartNewGame = false;
        RefreshLocalSlotFromNetwork();
        CoopCampaign_OnGameStart();
        CoopLog("CoopCore: startNewGame #2 returned cleanly (frame=%u localSlot=%d).",
                *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(self) + gen108::kOff_GameLogic_Frame),
                g_localSlot);
        return;
    }

    if (!isNetworkOrSkirmish && !CoopSaveLoad_IsLoading()) {
        g_coopMatchActive = false;
    }
    g_origStartNewGame(self, saveGame);
}

static void __fastcall Hook_PrepareForMP(void* sidesList, void*) {
    if (g_inCoopStartNewGame) {
        CoopLog("CoopCore: Skipping SidesList::prepareForMP_or_Skirmish to preserve campaign sides");
        MarkCampaignLocalSide();
        return;
    }
    g_origPrepareMP(sidesList);
}

static void __fastcall Hook_AddSide(void* sidesList, void*, void* dict) {
    if (g_inCoopStartNewGame) {
        uintptr_t ra = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
        // 0x00492A60 is the ReplayObserver addSide callsite; 0x00492766 is player0..7
        if (ra >= 0x00492900 && ra <= 0x00492B50) {
            CoopLog("CoopCore: Keeping ReplayObserver side (ra=0x%08X)", (unsigned)ra);
            g_origAddSide(sidesList, dict);
        }
        return;
    }
    g_origAddSide(sidesList, dict);
}

static void __fastcall Hook_AddTeam(void* sidesList, void*, void* dict) {
    if (g_inCoopStartNewGame) {
        uintptr_t ra = reinterpret_cast<uintptr_t>(__builtin_return_address(0));
        // 0x00492B0F is the ReplayObserver default team addTeam callsite
        if (ra >= 0x00492900 && ra <= 0x00492B50) {
            CoopLog("CoopCore: Keeping ReplayObserver team (ra=0x%08X)", (unsigned)ra);
            g_origAddTeam(sidesList, dict);
        }
        return;
    }
    g_origAddTeam(sidesList, dict);
}

static void __fastcall Hook_VictoryConditionsUpdate(void* vc, void*) {
    if (g_coopMatchActive) {
        return; // Campaign scripts drive win/loss via doVictory / doDefeat / doQuickVictory
    }
    g_origVictoryUpdate(vc);
}

static void __fastcall Hook_DoVictory(void* self, void*) {
    g_origDoVictory(self);
    if (g_coopMatchActive) {
        CoopLog("CoopCore: ScriptActions::doVictory fired in co-op!");
        CoopCampaign_OnVictory();
    }
}

static void __fastcall Hook_DoDefeat(void* self, void*) {
    g_origDoDefeat(self);
    if (g_coopMatchActive) {
        CoopLog("CoopCore: ScriptActions::doDefeat fired in co-op!");
        CoopCampaign_OnDefeat();
    }
}

static void* __fastcall Hook_FindPlayerWithNameKey(void* playerList, void*, uint32_t nameKey) {
    if (g_coopMatchActive && g_constructingSlot >= 0) {
        void* local = GetLocalPlayer();
        if (local) return local;
    }
    void* res = g_origFindByNameKey(playerList, nameKey);
    if (g_inCoopStartNewGame && !res) {
        void* local = GetLocalPlayer();
        if (local) {
            CoopLog("CoopCore: FindPlayerWithNameKey(0x%X) -> mapped missing MP slot to LocalPlayer %p", nameKey, local);
            return local;
        }
    }
    return res;
}

static void* __fastcall Hook_ConstructGameMessage(void* netGameCmdMsg, void*) {
    if (!g_coopMatchActive) {
        return g_origConstructMsg(netGameCmdMsg);
    }
    int slot = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(netGameCmdMsg) + 0x0C);
    g_constructingSlot = slot;
    void* gmsg = g_origConstructMsg(netGameCmdMsg);
    g_constructingSlot = -1;

    if (gmsg && slot >= 0 && slot < 8) {
        EnterCriticalSection(&g_coreCs);
        g_msgSlotMap[gmsg] = slot;
        LeaveCriticalSection(&g_coreCs);
    }
    return gmsg;
}

static void __fastcall Hook_ClearGameData(void* gameLogic, void*, uint8_t showSysMsg) {
    if (!CoopSaveLoad_IsLoading()) {
        g_coopMatchActive = false;
    }
    g_botOrderSent = false;
    g_orderLogCount = 0;
    FreeSlotSelections();
    EnterCriticalSection(&g_coreCs);
    g_msgSlotMap.clear();
    LeaveCriticalSection(&g_coreCs);
    g_origClearGameData(gameLogic, showSysMsg);
}

static void __fastcall Hook_ProcessCommandList(void* gameLogic, void*, void* cmdList) {
    if (!g_coopMatchActive) {
        g_origProcessCmdList(gameLogic, cmdList);
        return;
    }
    std::memset(g_slotCrc, 0, sizeof(g_slotCrc));
    std::memset(g_slotCrcSeen, 0, sizeof(g_slotCrcSeen));
    g_shouldValidateCoopCrc = false;

    g_origProcessCmdList(gameLogic, cmdList);
    uint32_t curFrameNow = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_Frame);
    CoopCampaign_PumpSideband();
    CoopAi_OnLogicFrame(curFrameNow);
    CoopCampaign_OnLogicFrame(curFrameNow);
    CoopSaveLoad_OnLogicFrame(gameLogic, curFrameNow);
    RunCoopBotOrderTestIfEnabled(gameLogic);

    // Check if any CRCs arrived this frame and verify all connected slots match
    if (g_shouldValidateCoopCrc) {
        g_shouldValidateCoopCrc = false;
        RefreshLocalSlotFromNetwork();
        void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
        if (net) {
            void** vtbl = *reinterpret_cast<void***>(net);
            auto fnIsConn = reinterpret_cast<FnIsPlayerConnected>(vtbl[0xA8 / 4]);
            bool firstSet = false;
            uint32_t refCrc = 0;
            bool mismatch = false;
            int seenCount = 0;
            int connCount = 0;
            char summary[160] = {};
            int pos = 0;
            for (int i = 0; i < 8; ++i) {
                if (fnIsConn(net, i)) {
                    connCount++;
                    if (g_slotCrcSeen[i]) {
                        seenCount++;
                        pos += std::snprintf(summary + pos, sizeof(summary) - pos,
                                             "%s%d:%08X", pos ? "," : "", i, g_slotCrc[i]);
                        if (!firstSet) {
                            refCrc = g_slotCrc[i];
                            firstSet = true;
                        } else if (g_slotCrc[i] != refCrc) {
                            mismatch = true;
                        }
                    }
                }
            }
            uint32_t curFrame = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_Frame);
            if (mismatch || (connCount > 1 && seenCount > 0 && seenCount < connCount)) {
                CoopLog("SYNC ERROR DETECTED @frame=%u: mismatch=%d seen=%d conn=%d [%s]",
                        curFrame, mismatch ? 1 : 0, seenCount, connCount, summary);
                auto fnNotifyMismatch = reinterpret_cast<FnNotifyCRCError>(vtbl[0xA4 / 4]);
                fnNotifyMismatch(net);
            } else if (seenCount > 0 && (curFrame == 0 || curFrame - g_lastCrcLogFrame >= 60)) {
                g_lastCrcLogFrame = curFrame;
                CoopLog("CoopCore: CRC sync OK @frame=%u localSlot=%d conn=%d [%s]",
                        curFrame, g_localSlot, connCount, summary);
            }
        }
    }
}

static void __fastcall Hook_LogicMessageDispatcher(void* gameLogic, void*, void* gameMsg, void* userData) {
    if (!g_coopMatchActive || !gameMsg) {
        g_origDispatch(gameLogic, gameMsg, userData);
        return;
    }

    int msgType = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(gameMsg) + gen108::kOff_GameMessage_Type);
    int slot = g_localSlot;
    EnterCriticalSection(&g_coreCs);
    auto it = g_msgSlotMap.find(gameMsg);
    if (it != g_msgSlotMap.end()) {
        slot = it->second;
        g_msgSlotMap.erase(it);
    }
    LeaveCriticalSection(&g_coreCs);

    if (slot < 0 || slot >= 8) slot = 0;

    if (msgType == gen108::kMsg_LogicCRC) {
        auto fnGetArg = reinterpret_cast<FnGameMsgGetArg>(gen108::kFn_GameMessage_GetArg);
        uint32_t crcVal = *reinterpret_cast<uint32_t*>(fnGetArg(gameMsg, 0));
        static int forceDesync = -1;
        if (forceDesync < 0) {
            const char* e = std::getenv("GENERALS_COOP_FORCE_DESYNC");
            forceDesync = (e && e[0] == '1') ? 1 : 0;
        }
        if (forceDesync == 1 && slot == g_localSlot) {
            void* glPtr = *reinterpret_cast<void**>(gen108::kPtr_TheGameLogic);
            uint32_t f = glPtr ? *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(glPtr) + gen108::kOff_GameLogic_Frame) : 0;
            if (f >= 100) {
                crcVal ^= 0xBAD0C4C1u;
            }
        }
        g_slotCrc[slot] = crcVal;
        g_slotCrcSeen[slot] = true;
        g_shouldValidateCoopCrc = true;
        return;
    }

    // Isolate per-slot selection & control groups (0..9) on the shared campaign Player
    void* localPlayer = GetLocalPlayer();
    if (localPlayer && msgType >= 0x3E8 && msgType <= gen108::kMsg_EndNetworkMessages && msgType != gen108::kMsg_SetReplayCamera) {
        if (g_orderLogCount < 25) {
            g_orderLogCount++;
            CoopLog("CoopCore: Dispatch netOrder msg=0x%X from slot=%d (localSlot=%d)",
                    msgType, slot, g_localSlot);
        }
        auto* selPtr = reinterpret_cast<SlotSelectionBlock*>(reinterpret_cast<uint8_t*>(localPlayer) + gen108::kOff_Player_TeamsArray);
        g_slotSelections[g_localSlot] = *selPtr;
        if (slot != g_localSlot) {
            EnsureSlotSelectionInitialized(slot);
            if (g_slotAllocated[slot]) {
                *selPtr = g_slotSelections[slot];
            }
        }

        g_origDispatch(gameLogic, gameMsg, userData);

        if (slot != g_localSlot && g_slotAllocated[slot]) {
            g_slotSelections[slot] = *selPtr;
            *selPtr = g_slotSelections[g_localSlot];
        } else {
            g_slotSelections[g_localSlot] = *selPtr;
        }
        if (g_orderLogCount <= 25 &&
            ((msgType >= gen108::kMsg_CreateTeam0 && msgType < gen108::kMsg_CreateTeam0 + 10) ||
             (msgType >= gen108::kMsg_SelectTeam0 && msgType < gen108::kMsg_SelectTeam0 + 10) ||
             msgType == gen108::kMsg_DoMoveTo)) {
            CoopLog("CoopCore: Selection isolated msg=0x%X slot=%d -> curSel0=%p curSel1=%p localCur=%p",
                    msgType, slot, g_slotSelections[0].raw[10], g_slotSelections[1].raw[10], selPtr->raw[10]);
        }
        return;
    }

    g_origDispatch(gameLogic, gameMsg, userData);
}

} // namespace

bool IsCoopMatchActive() {
    return g_coopMatchActive;
}

int CoopCore_GetLocalSlot() {
    return g_localSlot;
}

bool InstallCoopCoreHooks() {
    if (!g_coreCsInit) {
        InitializeCriticalSection(&g_coreCs);
        g_coreCsInit = true;
    }
    // Verify expected prologue bytes before hooking critical sites
    const uint8_t* startBytes = reinterpret_cast<const uint8_t*>(gen108::kFn_GameLogic_StartNewGame);
    if (startBytes[0] != 0x6A || startBytes[1] != 0xFF) {
        CoopLog("ERROR: startNewGame prologue mismatch at 0x%08X", gen108::kFn_GameLogic_StartNewGame);
        return false;
    }
    const uint8_t* mpsBytes = reinterpret_cast<const uint8_t*>(gen108::kPatch_StartNewGame_MPScripts_J);
    if (mpsBytes[0] != 0x0F || mpsBytes[1] != 0x8E) {
        CoopLog("ERROR: MultiplayerScripts jump bytes mismatch at 0x%08X", gen108::kPatch_StartNewGame_MPScripts_J);
        return false;
    }

    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_GameLogic_StartNewGame),
                  reinterpret_cast<LPVOID>(Hook_StartNewGame),
                  reinterpret_cast<LPVOID*>(&g_origStartNewGame));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_SidesList_PrepareMP),
                  reinterpret_cast<LPVOID>(Hook_PrepareForMP),
                  reinterpret_cast<LPVOID*>(&g_origPrepareMP));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_SidesList_AddSide),
                  reinterpret_cast<LPVOID>(Hook_AddSide),
                  reinterpret_cast<LPVOID*>(&g_origAddSide));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_SidesList_AddTeam),
                  reinterpret_cast<LPVOID>(Hook_AddTeam),
                  reinterpret_cast<LPVOID*>(&g_origAddTeam));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_VictoryConditions_Update),
                  reinterpret_cast<LPVOID>(Hook_VictoryConditionsUpdate),
                  reinterpret_cast<LPVOID*>(&g_origVictoryUpdate));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_ScriptActions_DoVictory),
                  reinterpret_cast<LPVOID>(Hook_DoVictory),
                  reinterpret_cast<LPVOID*>(&g_origDoVictory));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_ScriptActions_DoDefeat),
                  reinterpret_cast<LPVOID>(Hook_DoDefeat),
                  reinterpret_cast<LPVOID*>(&g_origDoDefeat));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_PlayerList_FindByNameKey),
                  reinterpret_cast<LPVOID>(Hook_FindPlayerWithNameKey),
                  reinterpret_cast<LPVOID*>(&g_origFindByNameKey));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_NetGameCmd_ConstructMsg),
                  reinterpret_cast<LPVOID>(Hook_ConstructGameMessage),
                  reinterpret_cast<LPVOID*>(&g_origConstructMsg));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_GameLogic_ClearGameData),
                  reinterpret_cast<LPVOID>(Hook_ClearGameData),
                  reinterpret_cast<LPVOID*>(&g_origClearGameData));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_GameLogic_ProcessCmdList),
                  reinterpret_cast<LPVOID>(Hook_ProcessCommandList),
                  reinterpret_cast<LPVOID*>(&g_origProcessCmdList));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_GameLogic_Dispatch),
                  reinterpret_cast<LPVOID>(Hook_LogicMessageDispatcher),
                  reinterpret_cast<LPVOID*>(&g_origDispatch));
    MH_CreateHookApi(L"advapi32.dll", "RegOpenKeyExA",
                     reinterpret_cast<LPVOID>(Hook_RegOpenKeyExA),
                     reinterpret_cast<LPVOID*>(&g_origRegOpenKeyExA));
    MH_CreateHookApi(L"advapi32.dll", "RegQueryValueExA",
                     reinterpret_cast<LPVOID>(Hook_RegQueryValueExA),
                     reinterpret_cast<LPVOID*>(&g_origRegQueryValueExA));
    MH_CreateHookApi(L"advapi32.dll", "RegCloseKey",
                     reinterpret_cast<LPVOID>(Hook_RegCloseKey),
                     reinterpret_cast<LPVOID*>(&g_origRegCloseKey));

    CoopLog("CoopCore hooks registered.");
    return true;
}
