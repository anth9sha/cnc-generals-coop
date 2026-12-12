#include "coop_config.h"
#include "coop_log.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <string>
#include <vector>

// Steamworks Flat C API runtime bridge for AppID 480 (Spacewar)
// Uses Steamworks.NET Standalone 2025.164.1 Windows-x86/steam_api.dll

namespace {

#pragma pack(push, 8)
struct CallbackMsg_t {
    int32_t m_hSteamUser;
    int32_t m_iCallback;
    uint8_t* m_pubParam;
    int32_t m_cubParam;
};

struct SteamAPICallCompleted_t {
    uint64_t m_hAsyncCall;
    int32_t m_iCallback;
    uint32_t m_cubParam;
};

struct LobbyCreated_t {
    int32_t m_eResult;
    uint64_t m_ulSteamIDLobby;
};

struct LobbyEnter_t {
    uint64_t m_ulSteamIDLobby;
    uint32_t m_rgfChatPermissions;
    bool m_bLocked;
    uint32_t m_EChatRoomEnterResponse;
};

struct LobbyChatUpdate_t {
    uint64_t m_ulSteamIDLobby;
    uint64_t m_ulSteamIDUserChanged;
    uint64_t m_ulSteamIDMakingChange;
    uint32_t m_rgfChatMemberStateChange;
};

struct GameLobbyJoinRequested_t {
    uint64_t m_steamIDLobby;
    uint64_t m_steamIDFriend;
};
#pragma pack(pop)

struct SteamNetIdentityBuf {
    uint8_t data[160];
};

// UDP envelope carried inside SteamNetworkingMessages channel 0
#pragma pack(push, 1)
struct UdpTunnelHeader {
    uint8_t magic;      // 0x47 ('G')
    uint8_t kind;       // 1 = udp packet, 2 = keepalive
    uint16_t srcPort;
    uint16_t dstPort;
    uint16_t payloadLen;
};
#pragma pack(pop)

struct QueuedUdpPacket {
    uint32_t srcIpHost;
    uint16_t srcPortHost;
    uint16_t dstPortHost;
    std::vector<uint8_t> data;
};

HMODULE g_steamDll = nullptr;
bool g_steamActive = false;
int32_t g_pipe = 0;

void* g_iUser = nullptr;
void* g_iMatchmaking = nullptr;
void* g_iFriends = nullptr;
void* g_iNetMsg = nullptr;
void* g_iNetUtils = nullptr;

uint64_t g_mySteamId = 0;
uint64_t g_lobbyId = 0;
uint64_t g_hostSteamId = 0;

struct SteamPeer {
    uint64_t steamId = 0;
    uint32_t virtIpHost = 0; // 10.48.0.1 .. 10.48.0.4
    DWORD lastRecvTick = 0;
};

std::vector<SteamPeer> g_peers;
std::deque<QueuedUdpPacket> g_udpRxQueue;
std::deque<std::vector<uint8_t>> g_metaRxQueue;
CRITICAL_SECTION g_steamCs;
bool g_steamCsInit = false;
DWORD g_lastPumpTick = 0;
DWORD g_lastKeepAliveTick = 0;
DWORD g_lastAcceptTick = 0;
int g_detectedSenderOffset = 0;

// Flat API function pointers
int(__cdecl* fn_InitFlat)(char* errMsg) = nullptr;
void(__cdecl* fn_Shutdown)() = nullptr;
int32_t(__cdecl* fn_GetHSteamPipe)() = nullptr;
void(__cdecl* fn_ManualDispatch_Init)() = nullptr;
void(__cdecl* fn_ManualDispatch_RunFrame)(int32_t pipe) = nullptr;
bool(__cdecl* fn_ManualDispatch_GetNextCallback)(int32_t pipe, CallbackMsg_t* msg) = nullptr;
void(__cdecl* fn_ManualDispatch_FreeLastCallback)(int32_t pipe) = nullptr;
bool(__cdecl* fn_ManualDispatch_GetAPICallResult)(int32_t pipe, uint64_t hCall, void* pCallback, int cubCallback, int iCallbackExpected, bool* pbFailed) = nullptr;

void*(__cdecl* fn_SteamUser_v023)() = nullptr;
void*(__cdecl* fn_SteamMatchmaking_v009)() = nullptr;
void*(__cdecl* fn_SteamFriends_v018)() = nullptr;
void*(__cdecl* fn_SteamNetMsg_v002)() = nullptr;
void*(__cdecl* fn_SteamNetUtils_v004)() = nullptr;

uint64_t(__cdecl* fn_ISteamUser_GetSteamID)(void* self) = nullptr;
uint64_t(__cdecl* fn_MM_CreateLobby)(void* self, int eLobbyType, int cMaxMembers) = nullptr;
uint64_t(__cdecl* fn_MM_JoinLobby)(void* self, uint64_t steamIDLobby) = nullptr;
void(__cdecl* fn_MM_LeaveLobby)(void* self, uint64_t steamIDLobby) = nullptr;
bool(__cdecl* fn_MM_SetLobbyData)(void* self, uint64_t steamIDLobby, const char* key, const char* val) = nullptr;
uint64_t(__cdecl* fn_MM_GetLobbyOwner)(void* self, uint64_t steamIDLobby) = nullptr;
int(__cdecl* fn_MM_GetNumLobbyMembers)(void* self, uint64_t steamIDLobby) = nullptr;
uint64_t(__cdecl* fn_MM_GetLobbyMemberByIndex)(void* self, uint64_t steamIDLobby, int idx) = nullptr;
bool(__cdecl* fn_MM_InviteUserToLobby)(void* self, uint64_t steamIDLobby, uint64_t steamIDInvitee) = nullptr;

void(__cdecl* fn_Friends_ActivateInvite)(void* self, uint64_t steamIDLobby) = nullptr;
bool(__cdecl* fn_Friends_SetRichPresence)(void* self, const char* key, const char* val) = nullptr;

void(__cdecl* fn_NetId_SetSteamID64)(void* ident, uint64_t steamID) = nullptr;
uint64_t(__cdecl* fn_NetId_GetSteamID64)(const void* ident) = nullptr;
int(__cdecl* fn_NetMsg_Send)(void* self, const void* ident, const void* pubData, uint32_t cubData, int nSendFlags, int nChannel) = nullptr;
int(__cdecl* fn_NetMsg_Recv)(void* self, int nChannel, void** ppOutMessages, int nMaxMessages) = nullptr;
bool(__cdecl* fn_NetMsg_Accept)(void* self, const void* ident) = nullptr;
void(__cdecl* fn_NetMsg_Release)(void* msg) = nullptr;
bool(__cdecl* fn_NetUtils_SetInt32)(void* self, int eConfig, int32_t val) = nullptr;

void RefreshLobbyMembersLocked() {
    if (!g_lobbyId || !g_iMatchmaking || !fn_MM_GetNumLobbyMembers) return;
    g_hostSteamId = fn_MM_GetLobbyOwner(g_iMatchmaking, g_lobbyId);
    int n = fn_MM_GetNumLobbyMembers(g_iMatchmaking, g_lobbyId);
    std::vector<uint64_t> members;
    for (int i = 0; i < n; ++i) {
        uint64_t sid = fn_MM_GetLobbyMemberByIndex(g_iMatchmaking, g_lobbyId, i);
        if (sid != 0) members.push_back(sid);
    }
    // Host is always 10.48.0.1; remaining members sorted by SteamID get 10.48.0.2..4
    std::vector<uint64_t> nonHost;
    for (uint64_t sid : members) {
        if (sid != g_hostSteamId) nonHost.push_back(sid);
    }
    for (size_t i = 0; i < nonHost.size(); ++i) {
        for (size_t j = i + 1; j < nonHost.size(); ++j) {
            if (nonHost[j] < nonHost[i]) std::swap(nonHost[i], nonHost[j]);
        }
    }
    g_peers.clear();
    if (g_hostSteamId != 0) {
        g_peers.push_back({g_hostSteamId, 0x0A300001u, GetTickCount()}); // 10.48.0.1
    }
    for (size_t i = 0; i < nonHost.size() && i < 7; ++i) {
        g_peers.push_back({nonHost[i], static_cast<uint32_t>(0x0A300002u + i), GetTickCount()});
    }
}

uint32_t FindPeerIpLocked(uint64_t steamId) {
    for (const auto& p : g_peers) {
        if (p.steamId == steamId) return p.virtIpHost;
    }
    return 0;
}

uint64_t DecodeSenderSteamId(const uint8_t* msgPtr) {
    // 32-bit steam_api.dll puts m_identityPeer at offset 12 (headers suggest 16).
    // Probe 12 and 16 and keep whichever yields a valid non-zero SteamID64.
    if (g_detectedSenderOffset != 0) {
        uint64_t sid = fn_NetId_GetSteamID64(msgPtr + g_detectedSenderOffset);
        if (sid != 0) return sid;
    }
    uint64_t sid12 = fn_NetId_GetSteamID64(msgPtr + 12);
    if (sid12 != 0) {
        g_detectedSenderOffset = 12;
        CoopLog("SteamNet: detected SteamNetworkingMessage_t sender identity at offset 12");
        return sid12;
    }
    uint64_t sid16 = fn_NetId_GetSteamID64(msgPtr + 16);
    if (sid16 != 0) {
        g_detectedSenderOffset = 16;
        CoopLog("SteamNet: detected SteamNetworkingMessage_t sender identity at offset 16");
        return sid16;
    }
    return 0;
}

void HandleCallbackLocked(int32_t cbId, const uint8_t* param) {
    if (!param) return;
    if (cbId == 513) { // LobbyCreated_t
        const auto* ev = reinterpret_cast<const LobbyCreated_t*>(param);
        if (ev->m_eResult == 1 && ev->m_ulSteamIDLobby != 0) {
            if (g_lobbyId != ev->m_ulSteamIDLobby) {
                g_lobbyId = ev->m_ulSteamIDLobby;
                fn_MM_SetLobbyData(g_iMatchmaking, g_lobbyId, "coop_game", "cnc_generals");
                char conn[64];
                std::snprintf(conn, sizeof(conn), "+connect_lobby %llu", static_cast<unsigned long long>(g_lobbyId));
                if (fn_Friends_SetRichPresence && g_iFriends) {
                    fn_Friends_SetRichPresence(g_iFriends, "connect", conn);
                }
                RefreshLobbyMembersLocked();
                CoopLog("SteamNet: LobbyCreated id=%llu (members=%zu)",
                        static_cast<unsigned long long>(g_lobbyId), g_peers.size());
            }
        }
    } else if (cbId == 504) { // LobbyEnter_t
        const auto* ev = reinterpret_cast<const LobbyEnter_t*>(param);
        if (ev->m_EChatRoomEnterResponse == 1) {
            g_lobbyId = ev->m_ulSteamIDLobby;
            RefreshLobbyMembersLocked();
            CoopLog("SteamNet: Entered lobby %llu (members=%zu)",
                    static_cast<unsigned long long>(g_lobbyId), g_peers.size());
        }
    } else if (cbId == 506) { // LobbyChatUpdate_t
        RefreshLobbyMembersLocked();
        CoopLog("SteamNet: LobbyChatUpdate (members=%zu)", g_peers.size());
    } else if (cbId == 333) { // GameLobbyJoinRequested_t
        const auto* ev = reinterpret_cast<const GameLobbyJoinRequested_t*>(param);
        CoopLog("SteamNet: Join requested for lobby %llu", static_cast<unsigned long long>(ev->m_steamIDLobby));
        if (fn_MM_JoinLobby && g_iMatchmaking) {
            fn_MM_JoinLobby(g_iMatchmaking, ev->m_steamIDLobby);
        }
    } else if (cbId == 1251) { // SteamNetworkingMessagesSessionRequest_t (starts with SteamNetworkingIdentity)
        uint64_t sid = fn_NetId_GetSteamID64(param);
        if (sid != 0 && fn_NetMsg_Accept && g_iNetMsg) {
            fn_NetMsg_Accept(g_iNetMsg, param);
            CoopLog("SteamNet: Accepted session from %llu", static_cast<unsigned long long>(sid));
        }
    }
}

void PumpSteamLocked() {
    if (!g_steamActive) return;
    DWORD now = GetTickCount();

    if (fn_ManualDispatch_RunFrame) {
        fn_ManualDispatch_RunFrame(g_pipe);
        CallbackMsg_t msg{};
        while (fn_ManualDispatch_GetNextCallback(g_pipe, &msg)) {
            if (msg.m_iCallback == 703 && msg.m_pubParam) { // SteamAPICallCompleted_t
                const auto* done = reinterpret_cast<const SteamAPICallCompleted_t*>(msg.m_pubParam);
                std::vector<uint8_t> buf(done->m_cubParam ? done->m_cubParam : 64);
                bool failed = false;
                if (fn_ManualDispatch_GetAPICallResult(g_pipe, done->m_hAsyncCall, buf.data(),
                                                       static_cast<int>(buf.size()), done->m_iCallback, &failed) &&
                    !failed) {
                    HandleCallbackLocked(done->m_iCallback, buf.data());
                }
            } else {
                HandleCallbackLocked(msg.m_iCallback, msg.m_pubParam);
            }
            fn_ManualDispatch_FreeLastCallback(g_pipe);
        }
    }

    // Periodically accept sessions & refresh members (Steam callback 1251 can miss in some setups)
    if (now - g_lastAcceptTick > 1500) {
        g_lastAcceptTick = now;
        RefreshLobbyMembersLocked();
        for (const auto& p : g_peers) {
            if (p.steamId == g_mySteamId) continue;
            SteamNetIdentityBuf id{};
            fn_NetId_SetSteamID64(id.data, p.steamId);
            fn_NetMsg_Accept(g_iNetMsg, id.data);
        }
    }

    // Receive UDP tunnel packets on channel 0
    void* msgs[32];
    int count = fn_NetMsg_Recv(g_iNetMsg, 0, msgs, 32);
    for (int i = 0; i < count; ++i) {
        auto* m = reinterpret_cast<const uint8_t*>(msgs[i]);
        const void* payload = *reinterpret_cast<const void* const*>(m + 0);
        int size = *reinterpret_cast<const int*>(m + 4);
        uint64_t senderSid = DecodeSenderSteamId(m);
        if (payload && size >= static_cast<int>(sizeof(UdpTunnelHeader))) {
            const auto* hdr = reinterpret_cast<const UdpTunnelHeader*>(payload);
            if (hdr->magic == 'G' && hdr->kind == 1 &&
                size >= static_cast<int>(sizeof(UdpTunnelHeader) + hdr->payloadLen)) {
                uint32_t srcIp = FindPeerIpLocked(senderSid);
                if (srcIp != 0) {
                    QueuedUdpPacket pkt;
                    pkt.srcIpHost = srcIp;
                    pkt.srcPortHost = hdr->srcPort;
                    pkt.dstPortHost = hdr->dstPort;
                    const auto* pbytes = reinterpret_cast<const uint8_t*>(payload) + sizeof(UdpTunnelHeader);
                    pkt.data.assign(pbytes, pbytes + hdr->payloadLen);
                    g_udpRxQueue.push_back(std::move(pkt));
                }
            }
        }
        fn_NetMsg_Release(msgs[i]);
    }

    // Receive Co-op metadata / .sav transfer packets on channel 2
    int metaCount = fn_NetMsg_Recv(g_iNetMsg, 2, msgs, 16);
    for (int i = 0; i < metaCount; ++i) {
        auto* m = reinterpret_cast<const uint8_t*>(msgs[i]);
        const auto* payload = *reinterpret_cast<const uint8_t* const*>(m + 0);
        int size = *reinterpret_cast<const int*>(m + 4);
        if (payload && size > 0) {
            g_metaRxQueue.emplace_back(payload, payload + size);
        }
        fn_NetMsg_Release(msgs[i]);
    }

    // Keep-alive every 1 second so peers stay awake before game data flows
    if (g_lobbyId != 0 && now - g_lastKeepAliveTick > 1000) {
        g_lastKeepAliveTick = now;
        UdpTunnelHeader ka{'G', 2, 8086, 8086, 0};
        for (const auto& p : g_peers) {
            if (p.steamId == g_mySteamId) continue;
            SteamNetIdentityBuf id{};
            fn_NetId_SetSteamID64(id.data, p.steamId);
            fn_NetMsg_Send(g_iNetMsg, id.data, &ka, sizeof(ka), 1 /*NoNagle*/, 0);
        }
    }
}

} // namespace

bool InitSteamCoop() {
    if (!g_steamCsInit) {
        InitializeCriticalSection(&g_steamCs);
        g_steamCsInit = true;
    }

    char gameDir[MAX_PATH];
    GetModuleFileNameA(nullptr, gameDir, MAX_PATH);
    if (char* s = std::strrchr(gameDir, '\\')) *s = '\0';

    // Ensure steam_appid.txt = 480 exists next to Generals.exe in sandbox/install
    char appIdPath[MAX_PATH];
    std::snprintf(appIdPath, sizeof(appIdPath), "%s\\steam_appid.txt", gameDir);
    if (GetFileAttributesA(appIdPath) == INVALID_FILE_ATTRIBUTES) {
        FILE* f = std::fopen(appIdPath, "w");
        if (f) {
            std::fprintf(f, "480\n");
            std::fclose(f);
        }
    }

    char dllPath[MAX_PATH];
    std::snprintf(dllPath, sizeof(dllPath), "%s\\steam_api.dll", gameDir);
    g_steamDll = LoadLibraryA(dllPath);
    if (!g_steamDll) {
        CoopLog("SteamNet: steam_api.dll not found at %s (Steam mode unavailable)", dllPath);
        return false;
    }

    #define LOAD_SYM(var, name) var = reinterpret_cast<decltype(var)>(GetProcAddress(g_steamDll, name))
    LOAD_SYM(fn_InitFlat, "SteamAPI_InitFlat");
    LOAD_SYM(fn_Shutdown, "SteamAPI_Shutdown");
    LOAD_SYM(fn_GetHSteamPipe, "SteamAPI_GetHSteamPipe");
    LOAD_SYM(fn_ManualDispatch_Init, "SteamAPI_ManualDispatch_Init");
    LOAD_SYM(fn_ManualDispatch_RunFrame, "SteamAPI_ManualDispatch_RunFrame");
    LOAD_SYM(fn_ManualDispatch_GetNextCallback, "SteamAPI_ManualDispatch_GetNextCallback");
    LOAD_SYM(fn_ManualDispatch_FreeLastCallback, "SteamAPI_ManualDispatch_FreeLastCallback");
    LOAD_SYM(fn_ManualDispatch_GetAPICallResult, "SteamAPI_ManualDispatch_GetAPICallResult");
    LOAD_SYM(fn_SteamUser_v023, "SteamAPI_SteamUser_v023");
    LOAD_SYM(fn_SteamMatchmaking_v009, "SteamAPI_SteamMatchmaking_v009");
    LOAD_SYM(fn_SteamFriends_v018, "SteamAPI_SteamFriends_v018");
    LOAD_SYM(fn_SteamNetMsg_v002, "SteamAPI_SteamNetworkingMessages_SteamAPI_v002");
    LOAD_SYM(fn_SteamNetUtils_v004, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004");
    LOAD_SYM(fn_ISteamUser_GetSteamID, "SteamAPI_ISteamUser_GetSteamID");
    LOAD_SYM(fn_MM_CreateLobby, "SteamAPI_ISteamMatchmaking_CreateLobby");
    LOAD_SYM(fn_MM_JoinLobby, "SteamAPI_ISteamMatchmaking_JoinLobby");
    LOAD_SYM(fn_MM_LeaveLobby, "SteamAPI_ISteamMatchmaking_LeaveLobby");
    LOAD_SYM(fn_MM_SetLobbyData, "SteamAPI_ISteamMatchmaking_SetLobbyData");
    LOAD_SYM(fn_MM_GetLobbyOwner, "SteamAPI_ISteamMatchmaking_GetLobbyOwner");
    LOAD_SYM(fn_MM_GetNumLobbyMembers, "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers");
    LOAD_SYM(fn_MM_GetLobbyMemberByIndex, "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex");
    LOAD_SYM(fn_MM_InviteUserToLobby, "SteamAPI_ISteamMatchmaking_InviteUserToLobby");
    LOAD_SYM(fn_Friends_ActivateInvite, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
    LOAD_SYM(fn_Friends_SetRichPresence, "SteamAPI_ISteamFriends_SetRichPresence");
    LOAD_SYM(fn_NetId_SetSteamID64, "SteamAPI_SteamNetworkingIdentity_SetSteamID64");
    LOAD_SYM(fn_NetId_GetSteamID64, "SteamAPI_SteamNetworkingIdentity_GetSteamID64");
    LOAD_SYM(fn_NetMsg_Send, "SteamAPI_ISteamNetworkingMessages_SendMessageToUser");
    LOAD_SYM(fn_NetMsg_Recv, "SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel");
    LOAD_SYM(fn_NetMsg_Accept, "SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser");
    LOAD_SYM(fn_NetMsg_Release, "SteamAPI_SteamNetworkingMessage_t_Release");
    LOAD_SYM(fn_NetUtils_SetInt32, "SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32");
    #undef LOAD_SYM

    if (!fn_InitFlat || !fn_SteamNetMsg_v002 || !fn_ManualDispatch_Init) {
        CoopLog("SteamNet: missing required flat API exports in steam_api.dll");
        return false;
    }

    char errMsg[1024] = {};
    int rc = fn_InitFlat(errMsg);
    if (rc != 0) {
        CoopLog("SteamNet: SteamAPI_InitFlat returned %d (%s). Is Steam running?", rc, errMsg);
        return false;
    }

    fn_ManualDispatch_Init();
    g_pipe = fn_GetHSteamPipe();
    g_iUser = fn_SteamUser_v023();
    g_iMatchmaking = fn_SteamMatchmaking_v009();
    g_iFriends = fn_SteamFriends_v018();
    g_iNetMsg = fn_SteamNetMsg_v002();
    g_iNetUtils = fn_SteamNetUtils_v004 ? fn_SteamNetUtils_v004() : nullptr;
    g_mySteamId = (g_iUser && fn_ISteamUser_GetSteamID) ? fn_ISteamUser_GetSteamID(g_iUser) : 0;

    // Raise buffers to 32 MB for reliable .sav transfers
    if (g_iNetUtils && fn_NetUtils_SetInt32) {
        fn_NetUtils_SetInt32(g_iNetUtils, 10 /*SendBufferSize*/, 32 * 1024 * 1024);
        fn_NetUtils_SetInt32(g_iNetUtils, 11 /*RecvBufferSize*/, 32 * 1024 * 1024);
        fn_NetUtils_SetInt32(g_iNetUtils, 12 /*RecvMaxMessageSize*/, 32 * 1024 * 1024);
    }

    g_steamActive = (g_iMatchmaking != nullptr && g_iNetMsg != nullptr && g_mySteamId != 0);
    CoopLog("SteamNet initialized: active=%d mySteamID=%llu", g_steamActive ? 1 : 0, static_cast<unsigned long long>(g_mySteamId));

    if (const char* testLobby = std::getenv("GENERALS_COOP_TEST_STEAM_LOBBY")) {
        if (testLobby[0] == '1' && g_steamActive && fn_MM_CreateLobby) {
            fn_MM_CreateLobby(g_iMatchmaking, 1 /*FriendsOnly*/, 4);
            CoopLog("SteamNet: Requested test FriendsOnly lobby creation...");
        }
    }

    // Check command line for +connect_lobby <id> or -steamjoin <id>
    const char* cmd = GetCommandLineA();
    if (const char* p = std::strstr(cmd, "+connect_lobby ")) {
        uint64_t lid = _strtoui64(p + 15, nullptr, 10);
        if (lid && fn_MM_JoinLobby) fn_MM_JoinLobby(g_iMatchmaking, lid);
    } else if (const char* q = std::strstr(cmd, "-steamjoin ")) {
        uint64_t lid = _strtoui64(q + 11, nullptr, 10);
        if (lid && fn_MM_JoinLobby) fn_MM_JoinLobby(g_iMatchmaking, lid);
    }

    return g_steamActive;
}

void ShutdownSteamCoop() {
    if (g_steamActive && fn_Shutdown) {
        if (g_lobbyId && g_iMatchmaking && fn_MM_LeaveLobby) {
            fn_MM_LeaveLobby(g_iMatchmaking, g_lobbyId);
        }
        fn_Shutdown();
        g_steamActive = false;
    }
}

void SteamNet_CreateFriendsLobby() {
    if (!g_steamActive || !fn_MM_CreateLobby) return;
    EnterCriticalSection(&g_steamCs);
    fn_MM_CreateLobby(g_iMatchmaking, 1 /*k_ELobbyTypeFriendsOnly*/, 4);
    LeaveCriticalSection(&g_steamCs);
}

void SteamNet_JoinLobbyById(uint64_t lobbyId) {
    if (!g_steamActive || !fn_MM_JoinLobby || !lobbyId) return;
    EnterCriticalSection(&g_steamCs);
    fn_MM_JoinLobby(g_iMatchmaking, lobbyId);
    LeaveCriticalSection(&g_steamCs);
}

void SteamNet_OpenInviteOverlay() {
    if (!g_steamActive || !g_lobbyId || !fn_Friends_ActivateInvite || !g_iFriends) return;
    fn_Friends_ActivateInvite(g_iFriends, g_lobbyId);
}

uint64_t SteamNet_GetLobbyId() { return g_lobbyId; }
int SteamNet_GetMemberCount() { return static_cast<int>(g_peers.size()); }
bool SteamNet_IsLobbyHost() { return g_steamActive && g_lobbyId != 0 && g_hostSteamId == g_mySteamId; }
uint64_t SteamNet_GetMySteamId() { return g_mySteamId; }

bool SteamNet_IsActive() { return g_steamActive; }

uint32_t SteamNet_GetVirtualLocalIpHostOrder() {
    if (!g_steamActive) return 0;
    EnterCriticalSection(&g_steamCs);
    PumpSteamLocked();
    uint32_t ip = FindPeerIpLocked(g_mySteamId);
    if (ip == 0) ip = 0x0A300001u; // fallback 10.48.0.1
    LeaveCriticalSection(&g_steamCs);
    return ip;
}

bool SteamNet_SendUdp(uint32_t destIpHost, uint16_t destPortHost, const char* data, int len) {
    if (!g_steamActive || !data || len <= 0 || len > 16384) return false;
    EnterCriticalSection(&g_steamCs);
    PumpSteamLocked();

    std::vector<uint8_t> pkt(sizeof(UdpTunnelHeader) + len);
    auto* hdr = reinterpret_cast<UdpTunnelHeader*>(pkt.data());
    hdr->magic = 'G';
    hdr->kind = 1;
    hdr->srcPort = destPortHost; // Generals LAN/game sockets use symmetrical port 8086/8088
    hdr->dstPort = destPortHost;
    hdr->payloadLen = static_cast<uint16_t>(len);
    std::memcpy(pkt.data() + sizeof(UdpTunnelHeader), data, len);

    bool isBcast = (destIpHost == 0xFFFFFFFFu || (destIpHost & 0xFFu) == 0xFFu);
    int sendFlags = (destPortHost == 8086) ? (8 | 1) /*Reliable+NoNagle*/ : 1 /*Unreliable+NoNagle*/;

    int sentCount = 0;
    for (const auto& p : g_peers) {
        if (p.steamId == g_mySteamId) continue;
        if (!isBcast && p.virtIpHost != destIpHost) continue;
        SteamNetIdentityBuf id{};
        fn_NetId_SetSteamID64(id.data, p.steamId);
        fn_NetMsg_Send(g_iNetMsg, id.data, pkt.data(), static_cast<uint32_t>(pkt.size()), sendFlags, 0);
        sentCount++;
    }
    // Safety fallback: if a unicast packet targeted a non-virtual IP (e.g. cached real LAN/VPN IP),
    // still deliver it to lobby peers rather than silently dropping it.
    if (!isBcast && sentCount == 0 && g_peers.size() > 1) {
        static uint32_t lastFallbackIp = 0;
        if (lastFallbackIp != destIpHost) {
            lastFallbackIp = destIpHost;
            CoopLog("SteamNet: Fallback-routing unicast UDP destIp=0x%08X port=%u to %zu lobby peer(s)",
                    destIpHost, destPortHost, g_peers.size() - 1);
        }
        for (const auto& p : g_peers) {
            if (p.steamId == g_mySteamId) continue;
            SteamNetIdentityBuf id{};
            fn_NetId_SetSteamID64(id.data, p.steamId);
            fn_NetMsg_Send(g_iNetMsg, id.data, pkt.data(), static_cast<uint32_t>(pkt.size()), sendFlags, 0);
        }
    }
    LeaveCriticalSection(&g_steamCs);
    return true;
}

bool SteamNet_HasPendingUdp(uint16_t localPortHost) {
    if (!g_steamActive) return false;
    EnterCriticalSection(&g_steamCs);
    PumpSteamLocked();
    bool found = false;
    for (const auto& pkt : g_udpRxQueue) {
        if (pkt.dstPortHost == localPortHost) {
            found = true;
            break;
        }
    }
    LeaveCriticalSection(&g_steamCs);
    return found;
}

bool SteamNet_PollUdp(uint16_t localPortHost, char* outBuf, int maxLen, int& outLen, uint32_t& outSrcIpHost, uint16_t& outSrcPortHost) {
    if (!g_steamActive) return false;
    EnterCriticalSection(&g_steamCs);
    PumpSteamLocked();
    for (auto it = g_udpRxQueue.begin(); it != g_udpRxQueue.end(); ++it) {
        if (it->dstPortHost == localPortHost) {
            int copyLen = static_cast<int>(it->data.size());
            if (copyLen > maxLen) copyLen = maxLen;
            std::memcpy(outBuf, it->data.data(), copyLen);
            outLen = copyLen;
            outSrcIpHost = it->srcIpHost;
            outSrcPortHost = it->srcPortHost;
            g_udpRxQueue.erase(it);
            LeaveCriticalSection(&g_steamCs);
            return true;
        }
    }
    LeaveCriticalSection(&g_steamCs);
    return false;
}

bool SteamNet_SendCoopMeta(const void* data, int len) {
    if (!g_steamActive || !data || len <= 0) return false;
    EnterCriticalSection(&g_steamCs);
    for (const auto& p : g_peers) {
        if (p.steamId == g_mySteamId) continue;
        SteamNetIdentityBuf id{};
        fn_NetId_SetSteamID64(id.data, p.steamId);
        fn_NetMsg_Send(g_iNetMsg, id.data, data, static_cast<uint32_t>(len), 8 | 1 /*Reliable+NoNagle*/, 2);
    }
    LeaveCriticalSection(&g_steamCs);
    return true;
}

bool SteamNet_PollCoopMeta(std::vector<uint8_t>& outPacket) {
    if (!g_steamActive) return false;
    EnterCriticalSection(&g_steamCs);
    PumpSteamLocked();
    if (!g_metaRxQueue.empty()) {
        outPacket = std::move(g_metaRxQueue.front());
        g_metaRxQueue.pop_front();
        LeaveCriticalSection(&g_steamCs);
        return true;
    }
    LeaveCriticalSection(&g_steamCs);
    return false;
}
