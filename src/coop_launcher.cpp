#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <windows.h>
#include <shlobj.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

bool CoopSideband_SendToAll(const void* data, int len);
bool SteamNet_IsActive();
bool SteamNet_IsLobbyHost();
uint64_t SteamNet_GetLobbyId();
int SteamNet_GetMemberCount();
bool IsCoopMatchActive();
const char* CoopCampaign_GetCurrentIntroMovie();
const char* CoopCampaign_GetMissionLabel(int idx);
int CoopCampaign_GetCurrentMissionIndex();
void CoopCampaign_BroadcastConfig();
void CoopSaveLoad_ScheduleAutoContinue();

namespace {

constexpr uint32_t kCoopSidebandMagic = 0x434F4F50u; // "COOP"
constexpr uint8_t kPktType_LobbyBeacon   = 6;
constexpr uint8_t kPktType_LobbyJoin     = 7;
constexpr uint8_t kPktType_LaunchMatch   = 8;
constexpr uint8_t kPktType_LobbyAccepted = 9;

#pragma pack(push, 1)
struct LobbyBeaconPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint8_t memberCount;
    uint8_t reserved;
    uint32_t lobbyToken;
    char hostName[32];
    char missionLabel[64];
};

struct LobbyJoinPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t reserved;
    uint32_t lobbyToken;
    char guestName[32];
};

struct LaunchMatchPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint8_t autoContinueSave;
    uint8_t playBriefing;
    uint32_t launchId;
    uint32_t expectedPlayers;
};

struct LobbyAcceptedPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t reserved;
    uint32_t launchId;
    uint32_t guestTag;
};
#pragma pack(pop)

enum class HubRole {
    None = 0,
    Host = 1,
    Guest = 2,
};

enum class LaunchStage {
    Idle = 0,
    PlayingBriefing,
    ClickMultiplayer,
    ClickNetwork,
    HostClickCreate,
    HostWaitGuests,
    HostClickStart,
    GuestWaitGameList,
    GuestClickJoin,
    GuestClickAccept,
    GuestWaitStart,
};

struct SquadMember {
    uint32_t ipHost = 0;
    std::string name;
    DWORD lastSeenTick = 0;
    bool acceptedLaunch = false;
};

HubRole g_role = HubRole::None;
uint32_t g_lobbyToken = 0;
std::string g_localDisplayName;
std::vector<SquadMember> g_squadMembers;

// Discovered LAN/Radmin host lobby (for guests before joining)
bool g_discoveredValid = false;
uint32_t g_discoveredHostIp = 0;
uint32_t g_discoveredToken = 0;
int g_discoveredCount = 0;
std::string g_discoveredHostName;
std::string g_discoveredMission;
DWORD g_discoveredTick = 0;

// Auto-launch state machine
LaunchStage g_stage = LaunchStage::Idle;
uint32_t g_launchId = 0;
uint32_t g_expectedPlayers = 1;
bool g_launchAutoContinue = false;
bool g_launchPlayBriefing = false;
DWORD g_stageTick = 0;
DWORD g_lastBeaconTick = 0;
DWORD g_lastJoinPingTick = 0;
DWORD g_lastLaunchBroadcastTick = 0;
DWORD g_lastAcceptedPingTick = 0;
std::wstring g_launchStatusRu = L"";
bool g_prevEsc = false;
bool g_prevSpace = false;

// Automated hub launch test state
bool g_testHubStarted = false;
bool g_testHubLaunched = false;

// 3-step spaced mouse click (Move -> +70ms Down -> +140ms Up) so Generals' mouse poll catches every click reliably
struct PendingClick {
    bool active = false;
    HWND hwnd = nullptr;
    int x = 0;
    int y = 0;
    DWORD startTick = 0;
    bool sentMove = false;
    bool sentDown = false;
};
PendingClick g_pendingClick;

void PumpPendingClick() {
    if (!g_pendingClick.active || !g_pendingClick.hwnd) return;
    DWORD dt = GetTickCount() - g_pendingClick.startTick;
    LPARAM lp = MAKELPARAM(g_pendingClick.x, g_pendingClick.y);
    if (!g_pendingClick.sentMove) {
        PostMessageA(g_pendingClick.hwnd, WM_MOUSEMOVE, 0, lp);
        g_pendingClick.sentMove = true;
    }
    if (!g_pendingClick.sentDown && dt >= 70) {
        PostMessageA(g_pendingClick.hwnd, WM_LBUTTONDOWN, MK_LBUTTON, lp);
        g_pendingClick.sentDown = true;
    }
    if (g_pendingClick.sentDown && dt >= 140) {
        PostMessageA(g_pendingClick.hwnd, WM_LBUTTONUP, 0, lp);
        g_pendingClick.active = false;
    }
}

std::string GetLocalPlayerName() {
    if (!g_localDisplayName.empty()) return g_localDisplayName;
    if (const char* envName = std::getenv("GENERALS_COOP_PLAYER_NAME")) {
        if (envName[0]) {
            g_localDisplayName = envName;
            return g_localDisplayName;
        }
    }
    char buf[64] = {};
    DWORD sz = sizeof(buf);
    if (GetUserNameA(buf, &sz) && buf[0]) {
        g_localDisplayName = buf;
    } else {
        g_localDisplayName = "Commander";
    }
    return g_localDisplayName;
}

void* FindGameWindowByName(const char* name) {
    void* winMgr = *reinterpret_cast<void**>(gen108::kPtr_TheWindowManager);
    void* nkg = *reinterpret_cast<void**>(gen108::kPtr_TheNameKeyGenerator);
    if (!winMgr || !nkg || !name) return nullptr;

    using FnNameToKey = uint32_t(__thiscall*)(void*, const char*);
    using FnGetWin = void*(__thiscall*)(void*, void*, int);

    int key = static_cast<int>(reinterpret_cast<FnNameToKey>(gen108::kFn_NameKeyGen_NameToKey)(nkg, name));
    void** vtbl = *reinterpret_cast<void***>(winMgr);
    auto fnGetWin = reinterpret_cast<FnGetWin>(vtbl[0x128 / 4]);
    return fnGetWin(winMgr, nullptr, key);
}

bool IsGameWindowVisible(void* win) {
    if (!win) return false;
    void* cur = win;
    for (int depth = 0; depth < 16 && cur; ++depth) {
        uint32_t st = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(cur) + gen108::kOff_GameWindow_Status);
        if ((st & 0x10u) != 0) return false; // WIN_STATUS_HIDDEN
        cur = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cur) + gen108::kOff_GameWindow_Parent);
    }
    return true;
}

bool GetGameWindowRect(void* win, int& outX, int& outY, int& outW, int& outH) {
    if (!win) return false;
    int x = 0;
    int y = 0;
    void* cur = win;
    for (int depth = 0; depth < 16 && cur; ++depth) {
        x += *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(cur) + gen108::kOff_GameWindow_RelX);
        y += *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(cur) + gen108::kOff_GameWindow_RelY);
        cur = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(cur) + gen108::kOff_GameWindow_Parent);
    }
    outX = x;
    outY = y;
    outW = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(win) + gen108::kOff_GameWindow_Width);
    outH = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(win) + gen108::kOff_GameWindow_Height);
    return outW > 0 && outH > 0;
}

bool ClickGameWindowCenter(HWND hwnd, const char* winName, int relX = -1, int relY = -1) {
    if (!hwnd || g_pendingClick.active) return false;
    void* win = FindGameWindowByName(winName);
    if (!win || !IsGameWindowVisible(win)) return false;
    int x = 0, y = 0, w = 0, h = 0;
    if (!GetGameWindowRect(win, x, y, w, h)) return false;

    int cx = (relX >= 0) ? (x + relX) : (x + w / 2);
    int cy = (relY >= 0) ? (y + relY) : (y + h / 2);
    g_pendingClick = {true, hwnd, cx, cy, GetTickCount(), false, false};
    PumpPendingClick();
    CoopLog("CoopLauncher: Queued click native '%s' at (%d,%d) [rect=%d,%d %dx%d]", winName, cx, cy, x, y, w, h);
    return true;
}

void EnsureLanMapSupports4Players() {
    char docs[MAX_PATH] = {};
    if (!SHGetSpecialFolderPathA(nullptr, docs, CSIDL_PERSONAL, TRUE)) return;
    std::string dir = std::string(docs) + "\\Command and Conquer Generals Data";
    CreateDirectoryA(dir.c_str(), nullptr);
    std::string iniPath = dir + "\\Network.ini";

    // Read existing Network.ini lines, replace Map= with 8-player Twilight Flame so 3-4 players always fit
    std::vector<std::string> lines;
    bool hasMap = false;
    bool hasUser = false;
    if (FILE* f = std::fopen(iniPath.c_str(), "r")) {
        char line[512];
        while (std::fgets(line, sizeof(line), f)) {
            std::string s(line);
            while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
            if (s.rfind("Map =", 0) == 0 || s.rfind("Map=", 0) == 0) {
                lines.push_back("Map = maps_5Ctwilight_20flame_5Ctwilight_20flame_2Emap");
                hasMap = true;
            } else {
                if (s.rfind("UserName", 0) == 0) hasUser = true;
                lines.push_back(s);
            }
        }
        std::fclose(f);
    }
    if (!hasMap) {
        lines.push_back("Map = maps_5Ctwilight_20flame_5Ctwilight_20flame_2Emap");
    }
    if (!hasUser) {
        std::string pname = GetLocalPlayerName();
        std::string enc;
        for (char c : pname) {
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
                enc.push_back(c);
                enc += "_00";
            }
        }
        if (enc.empty()) enc = "P_00l_00a_00y_00e_00r_00";
        lines.push_back("Color = -1");
        lines.push_back("PlayerTemplate = -1");
        lines.push_back("UserName = " + enc);
    }
    if (FILE* f = std::fopen(iniPath.c_str(), "w")) {
        for (const auto& l : lines) {
            std::fprintf(f, "%s\n", l.c_str());
        }
        std::fclose(f);
    }
}

void SendLaunchPacket() {
    LaunchMatchPacket pkt{};
    pkt.magic = kCoopSidebandMagic;
    pkt.version = 1;
    pkt.type = kPktType_LaunchMatch;
    pkt.autoContinueSave = g_launchAutoContinue ? 1 : 0;
    pkt.playBriefing = g_launchPlayBriefing ? 1 : 0;
    pkt.launchId = g_launchId;
    pkt.expectedPlayers = g_expectedPlayers;
    CoopSideband_SendToAll(&pkt, static_cast<int>(sizeof(pkt)));
}

void SendAcceptedPacket() {
    LobbyAcceptedPacket pkt{};
    pkt.magic = kCoopSidebandMagic;
    pkt.version = 1;
    pkt.type = kPktType_LobbyAccepted;
    pkt.launchId = g_launchId;
    pkt.guestTag = g_coopConfig.virtualLocalIp ? g_coopConfig.virtualLocalIp : GetCurrentProcessId();
    CoopSideband_SendToAll(&pkt, static_cast<int>(sizeof(pkt)));
}

int CountAcceptedGuests() {
    int n = 0;
    for (const auto& m : g_squadMembers) {
        if (m.acceptedLaunch) n++;
    }
    return n;
}

void BeginLaunchFlow(bool asHost, bool autoContinue, bool playBriefing, uint32_t expectedPlayers) {
    EnsureLanMapSupports4Players();
    g_launchAutoContinue = autoContinue;
    g_launchPlayBriefing = playBriefing;
    g_expectedPlayers = expectedPlayers > 0 ? expectedPlayers : 1;
    g_stageTick = GetTickCount();

    if (asHost && autoContinue) {
        CoopSaveLoad_ScheduleAutoContinue();
    }

    if (playBriefing && !g_coopConfig.headlessInput && !autoContinue) {
        const char* movie = CoopCampaign_GetCurrentIntroMovie();
        if (movie && movie[0]) {
            void* disp = *reinterpret_cast<void**>(gen108::kPtr_TheDisplayMovie);
            if (disp) {
                using FnAsciiAssign = void(__thiscall*)(void*, const char*);
                using FnPlayMovie = void(__thiscall*)(void*, void*);
                void* movAscii = nullptr;
                reinterpret_cast<FnAsciiAssign>(gen108::kFn_AsciiString_Assign)(&movAscii, movie);
                void** vtbl = *reinterpret_cast<void***>(disp);
                reinterpret_cast<FnPlayMovie>(vtbl[0xA0 / 4])(disp, movAscii);
                g_stage = LaunchStage::PlayingBriefing;
                g_launchStatusRu = L"Брифинг миссии... (Esc / Пробел — пропустить)";
                CoopLog("CoopLauncher: Playing .bik briefing '%s'", movie);
                return;
            }
        }
    }

    g_stage = LaunchStage::ClickMultiplayer;
    g_launchStatusRu = asHost ? L"Создание сетевой сессии отряда..." : L"Подключение к отряду хоста...";
    CoopLog("CoopLauncher: BeginLaunchFlow(host=%d, continue=%d, expected=%u)",
            asHost ? 1 : 0, autoContinue ? 1 : 0, g_expectedPlayers);
}

} // namespace

bool CoopLauncher_GetMainMenuExitRect(int& x, int& y, int& w, int& h) {
    if (IsCoopMatchActive()) return false;
    void* btnExit = FindGameWindowByName("MainMenu.wnd:ButtonExit");
    void* btnMulti = FindGameWindowByName("MainMenu.wnd:ButtonMultiplayer");
    if (!btnExit || !btnMulti) return false;
    if (!IsGameWindowVisible(btnExit) || !IsGameWindowVisible(btnMulti)) return false;
    return GetGameWindowRect(btnExit, x, y, w, h);
}

bool CoopLauncher_IsBriefingPlaying() {
    void* disp = *reinterpret_cast<void**>(gen108::kPtr_TheDisplayMovie);
    if (!disp) return false;
    void** vtbl = *reinterpret_cast<void***>(disp);
    using FnIsPlaying = uint8_t(__thiscall*)(void*);
    return reinterpret_cast<FnIsPlaying>(vtbl[0xA8 / 4])(disp) != 0;
}

void CoopLauncher_StopBriefing() {
    void* disp = *reinterpret_cast<void**>(gen108::kPtr_TheDisplayMovie);
    if (!disp) return;
    void** vtbl = *reinterpret_cast<void***>(disp);
    using FnStop = void(__thiscall*)(void*);
    reinterpret_cast<FnStop>(vtbl[0xA4 / 4])(disp);
}

bool CoopLauncher_PlayCurrentBriefing() {
    const char* movie = CoopCampaign_GetCurrentIntroMovie();
    void* disp = *reinterpret_cast<void**>(gen108::kPtr_TheDisplayMovie);
    if (!movie || !movie[0] || !disp) return false;
    using FnAsciiAssign = void(__thiscall*)(void*, const char*);
    using FnPlayMovie = void(__thiscall*)(void*, void*);
    void* movAscii = nullptr;
    reinterpret_cast<FnAsciiAssign>(gen108::kFn_AsciiString_Assign)(&movAscii, movie);
    void** vtbl = *reinterpret_cast<void***>(disp);
    reinterpret_cast<FnPlayMovie>(vtbl[0xA0 / 4])(disp, movAscii);
    CoopLog("CoopLauncher: Playing manual .bik briefing '%s'", movie);
    return true;
}

bool CoopLauncher_IsLobbyHost() {
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive() && SteamNet_GetLobbyId() != 0) {
        return SteamNet_IsLobbyHost();
    }
    return g_role == HubRole::Host;
}

bool CoopLauncher_IsLobbyGuest() {
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive() && SteamNet_GetLobbyId() != 0) {
        return !SteamNet_IsLobbyHost();
    }
    return g_role == HubRole::Guest;
}

int CoopLauncher_GetSquadCount() {
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive() && SteamNet_GetLobbyId() != 0) {
        int n = SteamNet_GetMemberCount();
        return n > 0 ? n : 1;
    }
    if (g_role == HubRole::Host) {
        return 1 + static_cast<int>(g_squadMembers.size());
    }
    if (g_role == HubRole::Guest) {
        return g_discoveredCount > 1 ? g_discoveredCount : 2;
    }
    return 1;
}

bool CoopLauncher_HasDiscoveredLanLobby(std::string& outHostName, std::string& outMission, int& outCount) {
    if (!g_discoveredValid || (GetTickCount() - g_discoveredTick > 5000)) {
        g_discoveredValid = false;
        return false;
    }
    outHostName = g_discoveredHostName;
    outMission = g_discoveredMission;
    outCount = g_discoveredCount;
    return true;
}

void CoopLauncher_CreateLanLobby() {
    g_role = HubRole::Host;
    g_lobbyToken = GetTickCount() ^ (GetCurrentProcessId() << 12);
    g_squadMembers.clear();
    g_lastBeaconTick = 0;
    CoopCampaign_BroadcastConfig();
    CoopLog("CoopLauncher: Created LAN/Radmin co-op lobby (token=0x%08X, host=%s)",
            g_lobbyToken, GetLocalPlayerName().c_str());
}

void CoopLauncher_JoinLanLobby() {
    g_role = HubRole::Guest;
    g_lobbyToken = g_discoveredToken;
    g_lastJoinPingTick = 0;
    CoopLog("CoopLauncher: Joining LAN/Radmin co-op lobby of '%s' (token=0x%08X)",
            g_discoveredHostName.c_str(), g_lobbyToken);
}

void CoopLauncher_LeaveLobby() {
    g_role = HubRole::None;
    g_squadMembers.clear();
    g_stage = LaunchStage::Idle;
    g_launchStatusRu.clear();
}

bool CoopLauncher_IsLaunching() {
    return g_stage != LaunchStage::Idle;
}

const wchar_t* CoopLauncher_GetLaunchStatusRu() {
    return g_launchStatusRu.c_str();
}

void CoopLauncher_CancelLaunch() {
    if (g_stage == LaunchStage::PlayingBriefing) {
        CoopLauncher_StopBriefing();
    }
    g_stage = LaunchStage::Idle;
    g_launchStatusRu.clear();
}

void CoopLauncher_RequestStartMatch(bool autoContinueSave) {
    if (g_stage != LaunchStage::Idle) return;
    if (!CoopLauncher_IsLobbyHost() && g_role == HubRole::None) {
        // Solo-host start directly from Co-op Hub
        CoopLauncher_CreateLanLobby();
    }
    if (!CoopLauncher_IsLobbyHost()) return;

    g_launchId = GetTickCount() ^ 0xA55A0001u;
    for (auto& m : g_squadMembers) m.acceptedLaunch = false;

    uint32_t expected = static_cast<uint32_t>(CoopLauncher_GetSquadCount());
    g_launchAutoContinue = autoContinueSave;
    g_launchPlayBriefing = g_coopConfig.playBriefings && !autoContinueSave;
    g_expectedPlayers = expected;

    CoopCampaign_BroadcastConfig();
    for (int i = 0; i < 3; ++i) SendLaunchPacket();
    g_lastLaunchBroadcastTick = GetTickCount();

    BeginLaunchFlow(true, autoContinueSave, g_launchPlayBriefing, expected);
}

void CoopLauncher_HandlePacket(const uint8_t* data, int len, uint32_t senderIpHost) {
    if (!data || len < 8) return;
    uint8_t pktType = data[5];
    DWORD now = GetTickCount();

    if (pktType == kPktType_LobbyBeacon && len >= static_cast<int>(sizeof(LobbyBeaconPacket))) {
        if (g_role == HubRole::Host) return;
        LobbyBeaconPacket bp{};
        std::memcpy(&bp, data, sizeof(bp));
        bp.hostName[sizeof(bp.hostName) - 1] = '\0';
        bp.missionLabel[sizeof(bp.missionLabel) - 1] = '\0';
        g_discoveredValid = true;
        g_discoveredHostIp = senderIpHost;
        g_discoveredToken = bp.lobbyToken;
        g_discoveredCount = bp.memberCount;
        g_discoveredHostName = bp.hostName;
        g_discoveredMission = bp.missionLabel;
        g_discoveredTick = now;
    } else if (pktType == kPktType_LobbyJoin && len >= static_cast<int>(sizeof(LobbyJoinPacket))) {
        if (!CoopLauncher_IsLobbyHost()) return;
        LobbyJoinPacket jp{};
        std::memcpy(&jp, data, sizeof(jp));
        jp.guestName[sizeof(jp.guestName) - 1] = '\0';
        bool found = false;
        for (auto& m : g_squadMembers) {
            if ((senderIpHost != 0 && m.ipHost == senderIpHost) || m.name == jp.guestName) {
                m.lastSeenTick = now;
                found = true;
                break;
            }
        }
        if (!found && g_squadMembers.size() < 3) {
            g_squadMembers.push_back({senderIpHost, jp.guestName, now, false});
            CoopLog("CoopLauncher: Guest '%s' (ip=0x%08X) joined Co-op Hub squad (total=%d)",
                    jp.guestName, senderIpHost, CoopLauncher_GetSquadCount());
            CoopCampaign_BroadcastConfig();
        }
    } else if (pktType == kPktType_LaunchMatch && len >= static_cast<int>(sizeof(LaunchMatchPacket))) {
        if (CoopLauncher_IsLobbyHost()) return;
        LaunchMatchPacket lp{};
        std::memcpy(&lp, data, sizeof(lp));
        if (lp.launchId != 0 && lp.launchId != g_launchId) {
            g_launchId = lp.launchId;
            if (g_role == HubRole::None) g_role = HubRole::Guest;
            CoopLog("CoopLauncher: Guest received LaunchMatch(id=0x%08X, continue=%d, briefing=%d, expected=%u)",
                    lp.launchId, lp.autoContinueSave, lp.playBriefing, lp.expectedPlayers);
            BeginLaunchFlow(false, lp.autoContinueSave != 0, lp.playBriefing != 0, lp.expectedPlayers);
        }
    } else if (pktType == kPktType_LobbyAccepted && len >= static_cast<int>(sizeof(LobbyAcceptedPacket))) {
        if (!CoopLauncher_IsLobbyHost()) return;
        LobbyAcceptedPacket ap{};
        std::memcpy(&ap, data, sizeof(ap));
        if (ap.launchId == g_launchId) {
            bool matched = false;
            for (auto& m : g_squadMembers) {
                if (m.ipHost == senderIpHost || m.ipHost == ap.guestTag || !m.acceptedLaunch) {
                    if (!m.acceptedLaunch) {
                        m.acceptedLaunch = true;
                        CoopLog("CoopLauncher: Host got LAN Accept ACK from '%s' (%d/%u)",
                                m.name.c_str(), CountAcceptedGuests(), g_expectedPlayers > 0 ? g_expectedPlayers - 1 : 0);
                    }
                    matched = true;
                    break;
                }
            }
            if (!matched && g_squadMembers.size() < 3) {
                g_squadMembers.push_back({senderIpHost ? senderIpHost : ap.guestTag, "Guest", now, true});
            }
        }
    }
}

void CoopLauncher_Tick(HWND hwnd) {
    DWORD now = GetTickCount();
    PumpPendingClick();

    // Automated Co-op Hub 1-click launch QA trigger
    static int testHubMode = -1;
    if (testHubMode < 0) {
        const char* e = std::getenv("GENERALS_COOP_TEST_HUB_LAUNCH");
        testHubMode = (e && e[0] == '1') ? 1 : 0;
    }
    if (testHubMode == 1 && !IsCoopMatchActive()) {
        int dummyX, dummyY, dummyW, dummyH;
        bool onMainMenu = CoopLauncher_GetMainMenuExitRect(dummyX, dummyY, dummyW, dummyH);
        bool isHostTest = (g_coopConfig.peerCount > 0 && g_coopConfig.virtualLocalIp == g_coopConfig.peerIps[0]);
        if (onMainMenu && !g_testHubStarted) {
            if (isHostTest) {
                g_testHubStarted = true;
                CoopLauncher_CreateLanLobby();
            } else {
                std::string hn, ml;
                int cnt = 0;
                if (CoopLauncher_HasDiscoveredLanLobby(hn, ml, cnt)) {
                    g_testHubStarted = true;
                    CoopLauncher_JoinLanLobby();
                }
            }
        }
        if (isHostTest && g_testHubStarted && !g_testHubLaunched && CoopLauncher_GetSquadCount() >= g_coopConfig.peerCount) {
            g_testHubLaunched = true;
            const char* contEnv = std::getenv("GENERALS_COOP_TEST_HUB_CONTINUE");
            bool doContinue = (contEnv && contEnv[0] == '1');
            CoopLauncher_RequestStartMatch(doContinue);
        }
    }

    // 1. Prune stale LAN guests & broadcast Host lobby beacon
    if (g_role == HubRole::Host && !IsCoopMatchActive()) {
        if (g_stage == LaunchStage::Idle) {
            for (auto it = g_squadMembers.begin(); it != g_squadMembers.end(); ) {
                if (now - it->lastSeenTick > 6000) it = g_squadMembers.erase(it);
                else ++it;
            }
        }
        if (now - g_lastBeaconTick >= 600) {
            g_lastBeaconTick = now;
            LobbyBeaconPacket bp{};
            bp.magic = kCoopSidebandMagic;
            bp.version = 1;
            bp.type = kPktType_LobbyBeacon;
            bp.memberCount = static_cast<uint8_t>(CoopLauncher_GetSquadCount());
            bp.lobbyToken = g_lobbyToken;
            std::snprintf(bp.hostName, sizeof(bp.hostName), "%s", GetLocalPlayerName().c_str());
            std::snprintf(bp.missionLabel, sizeof(bp.missionLabel), "%s",
                          CoopCampaign_GetMissionLabel(CoopCampaign_GetCurrentMissionIndex()));
            CoopSideband_SendToAll(&bp, static_cast<int>(sizeof(bp)));
        }
    } else if (g_role == HubRole::Guest && !IsCoopMatchActive() && g_stage == LaunchStage::Idle) {
        if (now - g_lastJoinPingTick >= 700) {
            g_lastJoinPingTick = now;
            LobbyJoinPacket jp{};
            jp.magic = kCoopSidebandMagic;
            jp.version = 1;
            jp.type = kPktType_LobbyJoin;
            jp.lobbyToken = g_lobbyToken;
            std::snprintf(jp.guestName, sizeof(jp.guestName), "%s", GetLocalPlayerName().c_str());
            CoopSideband_SendToAll(&jp, static_cast<int>(sizeof(jp)));
        }
    }

    // Allow skipping manual briefing with Esc/Space even when Idle
    if (!g_coopConfig.headlessInput && CoopLauncher_IsBriefingPlaying()) {
        bool esc = (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
        bool spc = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
        if ((esc && !g_prevEsc) || (spc && !g_prevSpace)) {
            CoopLauncher_StopBriefing();
        }
        g_prevEsc = esc;
        g_prevSpace = spc;
    }

    if (g_stage == LaunchStage::Idle) return;

    // Match already started! Clear launcher overlay cleanly.
    if (IsCoopMatchActive()) {
        CoopLog("CoopLauncher: Match is active! Seamless launch completed.");
        g_stage = LaunchStage::Idle;
        g_launchStatusRu.clear();
        return;
    }

    // Re-broadcast launch packet from Host so late guests catch it reliably
    if (CoopLauncher_IsLobbyHost() && now - g_lastLaunchBroadcastTick >= 700) {
        g_lastLaunchBroadcastTick = now;
        SendLaunchPacket();
    }

    DWORD elapsed = now - g_stageTick;
    bool isHost = CoopLauncher_IsLobbyHost();

    switch (g_stage) {
        case LaunchStage::PlayingBriefing:
            if (elapsed > 600 && !CoopLauncher_IsBriefingPlaying()) {
                g_stage = LaunchStage::ClickMultiplayer;
                g_stageTick = now;
                g_launchStatusRu = isHost ? L"Создание сетевой сессии отряда..." : L"Подключение к отряду хоста...";
            }
            break;

        case LaunchStage::ClickMultiplayer:
            if (elapsed >= 350) {
                if (FindGameWindowByName("LanLobbyMenu.wnd:ButtonHost") &&
                    IsGameWindowVisible(FindGameWindowByName("LanLobbyMenu.wnd:ButtonHost"))) {
                    g_stage = isHost ? LaunchStage::HostClickCreate : LaunchStage::GuestWaitGameList;
                    g_stageTick = now;
                } else if (ClickGameWindowCenter(hwnd, "MainMenu.wnd:ButtonMultiplayer")) {
                    g_stage = LaunchStage::ClickNetwork;
                    g_stageTick = now;
                }
            }
            break;

        case LaunchStage::ClickNetwork:
            if (FindGameWindowByName("LanLobbyMenu.wnd:ButtonHost") &&
                IsGameWindowVisible(FindGameWindowByName("LanLobbyMenu.wnd:ButtonHost"))) {
                g_stage = isHost ? LaunchStage::HostClickCreate : LaunchStage::GuestWaitGameList;
                g_stageTick = now;
                break;
            }
            // Wait until MainMenu dropdown animation finishes (*0x0096D9FE == 0) + 1400ms
            if (elapsed >= 1500 && *reinterpret_cast<uint8_t*>(0x0096D9FE) == 0) {
                if (ClickGameWindowCenter(hwnd, "MainMenu.wnd:ButtonNetwork")) {
                    g_stageTick = now; // retry if still not on LanLobby after 1.5s
                } else if (elapsed > 2600) {
                    ClickGameWindowCenter(hwnd, "MainMenu.wnd:ButtonMultiplayer");
                    g_stageTick = now;
                }
            }
            break;

        case LaunchStage::HostClickCreate:
            if (FindGameWindowByName("LanGameOptionsMenu.wnd:ButtonStart") &&
                IsGameWindowVisible(FindGameWindowByName("LanGameOptionsMenu.wnd:ButtonStart"))) {
                g_stage = LaunchStage::HostWaitGuests;
                g_stageTick = now;
                g_launchStatusRu = L"ОЖИДАНИЕ ПОДКЛЮЧЕНИЯ ОТРЯДА...";
                break;
            }
            if (elapsed >= 1200) {
                if (ClickGameWindowCenter(hwnd, "LanLobbyMenu.wnd:ButtonHost")) {
                    g_stageTick = now;
                }
            }
            break;

        case LaunchStage::HostWaitGuests:
            {
                int needGuests = static_cast<int>(g_expectedPlayers > 0 ? g_expectedPlayers - 1 : 0);
                int gotGuests = CountAcceptedGuests();
                void* btnStart = FindGameWindowByName("LanGameOptionsMenu.wnd:ButtonStart");
                if (btnStart && IsGameWindowVisible(btnStart)) {
                    if (needGuests == 0 && elapsed >= 1200) {
                        g_stage = LaunchStage::HostClickStart;
                        g_stageTick = now;
                    } else if (gotGuests >= needGuests && elapsed >= 1500) {
                        g_stage = LaunchStage::HostClickStart;
                        g_stageTick = now;
                        g_launchStatusRu = L"Все игроки готовы! Запуск миссии...";
                    } else if (elapsed >= 18000) {
                        // Safety fallback if ACK missed
                        g_stage = LaunchStage::HostClickStart;
                        g_stageTick = now;
                    }
                }
            }
            break;

        case LaunchStage::HostClickStart:
            if (elapsed >= 700) {
                if (ClickGameWindowCenter(hwnd, "LanGameOptionsMenu.wnd:ButtonStart")) {
                    g_launchStatusRu = L"Загрузка карты кампании...";
                    g_stageTick = now;
                }
            }
            break;

        case LaunchStage::GuestWaitGameList:
            if (elapsed >= 3200) {
                // Click first row of LanLobbyMenu.wnd:ListboxGames
                if (ClickGameWindowCenter(hwnd, "LanLobbyMenu.wnd:ListboxGames", 60, 14)) {
                    g_stage = LaunchStage::GuestClickJoin;
                    g_stageTick = now;
                }
            }
            break;

        case LaunchStage::GuestClickJoin:
            if (elapsed >= 700) {
                if (ClickGameWindowCenter(hwnd, "LanLobbyMenu.wnd:ButtonJoin")) {
                    g_stage = LaunchStage::GuestClickAccept;
                    g_stageTick = now;
                    g_launchStatusRu = L"Вход в комнату хоста...";
                }
            }
            break;

        case LaunchStage::GuestClickAccept:
            if (elapsed >= 1200) {
                if (ClickGameWindowCenter(hwnd, "LanGameOptionsMenu.wnd:ButtonStart")) {
                    g_stage = LaunchStage::GuestWaitStart;
                    g_stageTick = now;
                    g_lastAcceptedPingTick = 0;
                    g_launchStatusRu = L"Готов! Ожидание старта от хоста...";
                } else if (elapsed > 4500) {
                    // Host lobby might have appeared slightly later — retry clicking list + join
                    g_stage = LaunchStage::GuestWaitGameList;
                    g_stageTick = now - 2500;
                }
            }
            break;

        case LaunchStage::GuestWaitStart:
            if (now - g_lastAcceptedPingTick >= 400) {
                g_lastAcceptedPingTick = now;
                SendAcceptedPacket();
            }
            break;

        default:
            break;
    }
}

bool CoopLauncher_IsTacticalHudVisible() {
    void* btn = FindGameWindowByName("ControlBar.wnd:ButtonOptions");
    return btn != nullptr && IsGameWindowVisible(btn);
}
