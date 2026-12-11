#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

bool CoopSideband_SendToAll(const void* data, int len);
bool CoopSideband_Poll(std::vector<uint8_t>& outPacket, uint32_t& outSenderIpHost);
bool SteamNet_IsActive();
bool SteamNet_IsLobbyHost();
int CoopCore_GetLocalSlot();
bool IsCoopMatchActive();
void CoopSaveLoad_HandlePacket(const uint8_t* data, int len, uint32_t senderIpHost);
void CoopLauncher_HandlePacket(const uint8_t* data, int len, uint32_t senderIpHost);
bool CoopLauncher_IsLobbyHost();
bool CoopLauncher_IsLobbyGuest();

namespace {

constexpr uint32_t kCoopSidebandMagic = 0x434F4F50u; // "COOP"
constexpr uint8_t kPktType_Meta = 1;

#pragma pack(push, 1)
struct CoopMetaPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint8_t autoScaleByPlayers;
    uint8_t playBriefings;
    uint32_t missionSeq;
    int32_t difficulty;
    int32_t aiPreset;
    int32_t waveTier;
    int32_t prodTier;
    int32_t econTier;
    int32_t combatBonusPct;
    char campaignName[32];
    char missionName[32];
    char mapPath[128];
};
#pragma pack(pop)

struct MissionEntry {
    const char* campaign;
    const char* mission;
    const char* labelEn;
    const wchar_t* labelRu;
    const char* mapPath;
    const char* nextMission;
    const char* introMovie;
};

static const MissionEntry kGeneralsMissions[] = {
    {"TRAINING", "Mission01", "Training 1: Basic Training",    L"Обучение: Базовый курс",             "Maps\\Training01\\Training01.map", nullptr,     "TrainingCampaign"},
    {"USA",      "Mission01", "USA 1: Final Justice",          L"США 1: Последнее правосудие",        "Maps\\USA01\\USA01.map",           "Mission02", "USACampaign1"},
    {"USA",      "Mission02", "USA 2: Storm in the Desert",    L"США 2: Буря в пустыне",              "Maps\\USA02\\USA02.map",           "Mission03", "USACampaign2"},
    {"USA",      "Mission03", "USA 3: Guardians of Freedom",   L"США 3: Стражи свободы",              "Maps\\USA03\\USA03.map",           "Mission04", "USACampaign3"},
    {"USA",      "Mission04", "USA 4: Operation Black Sheep",  L"США 4: Операция «Паршивая овца»",    "Maps\\USA04\\USA04.map",           "Mission05", "USACampaign4"},
    {"USA",      "Mission05", "USA 5: Blue Eagle",             L"США 5: Голубой орёл",                "Maps\\USA06\\USA06.map",           "Mission06", "USACampaign5"},
    {"USA",      "Mission06", "USA 6: Desperate Union",        L"США 6: Отчаянный союз",              "Maps\\USA07\\USA07.map",           "Mission07", "USACampaign6"},
    {"USA",      "Mission07", "USA 7: Last Call",              L"США 7: Последний звонок",            "Maps\\USA08\\USA08.map",           nullptr,     "USACampaign7"},
    {"GLA",      "Mission01", "GLA 1: Operation Black Rain",   L"ГАО 1: Операция «Чёрный дождь»",     "Maps\\GLA01\\GLA01.map",           "Mission02", "GLACampaign1"},
    {"GLA",      "Mission02", "GLA 2: Convoy Raid",            L"ГАО 2: Налёт на конвой",             "Maps\\GLA02\\GLA02.map",           "Mission04", "GLACampaign2"},
    {"GLA",      "Mission04", "GLA 3: Dam Destruction",        L"ГАО 3: Разрушение дамбы",            "Maps\\GLA04\\GLA04.map",           "Mission05", "GLACampaign4"},
    {"GLA",      "Mission05", "GLA 4: Toxic River",            L"ГАО 4: Ядовитая река",               "Maps\\GLA05\\GLA05.map",           "Mission06", "GLACampaign5"},
    {"GLA",      "Mission06", "GLA 5: Splinter Cell",          L"ГАО 5: Раскол",                      "Maps\\GLA06\\GLA06.map",           "Mission07", "GLACampaign6"},
    {"GLA",      "Mission07", "GLA 6: Rogue General",          L"ГАО 6: Мятежный генерал",            "Maps\\GLA07\\GLA07.map",           "Mission08", "GLACampaign7"},
    {"GLA",      "Mission08", "GLA 7: Baikonur Assault",       L"ГАО 7: Штурм Байконура",             "Maps\\GLA08\\GLA08.map",           nullptr,     "GLACampaign8"},
    {"China",    "Mission01", "China 1: Dragon's Gate",        L"Китай 1: Врата дракона",             "Maps\\CHI01\\CHI01.map",           "Mission02", "ChinaCampaign1"},
    {"China",    "Mission02", "China 2: Hong Kong",            L"Китай 2: Гонконг",                   "Maps\\CHI02\\CHI02.map",           "Mission03", "ChinaCampaign2"},
    {"China",    "Mission03", "China 3: Three Gorges Dam",     L"Китай 3: Дамба «Три ущелья»",        "Maps\\CHI03\\CHI03.map",           "Mission04", "ChinaCampaign3"},
    {"China",    "Mission04", "China 4: Bridge Assault",       L"Китай 4: Штурм моста",               "Maps\\CHI04\\CHI04.map",           "Mission05", "ChinaCampaign4"},
    {"China",    "Mission05", "China 5: Scorched Earth",       L"Китай 5: Выжженная земля",           "Maps\\CHI05\\CHI05.map",           "Mission06", "ChinaCampaign5"},
    {"China",    "Mission06", "China 6: Dead in Their Tracks", L"Китай 6: Внезапный удар",            "Maps\\CHI06\\CHI06.map",           "Mission07", "ChinaCampaign6"},
    {"China",    "Mission07", "China 7: Nuclear Winter",       L"Китай 7: Ядерная зима",              "Maps\\CHI07\\CHI07.map",           nullptr,     "ChinaCampaign7"},
};

constexpr int kMissionCount = static_cast<int>(sizeof(kGeneralsMissions) / sizeof(kGeneralsMissions[0]));

uint32_t g_localMissionSeq = 1;
uint32_t g_lastSyncedSeq = 0;
bool g_localEditedConfig = false;
DWORD g_lastBroadcastTick = 0;
bool g_testVictoryFired = false;

const MissionEntry* FindMissionByName(const char* campaign, const char* mission) {
    for (int i = 0; i < kMissionCount; ++i) {
        if (_stricmp(kGeneralsMissions[i].campaign, campaign) == 0 &&
            _stricmp(kGeneralsMissions[i].mission, mission) == 0) {
            return &kGeneralsMissions[i];
        }
    }
    return nullptr;
}

int FindMissionIndexByMap(const char* mapPath) {
    for (int i = 0; i < kMissionCount; ++i) {
        if (_stricmp(kGeneralsMissions[i].mapPath, mapPath) == 0) {
            return i;
        }
    }
    return -1;
}

bool IsAuthoritativeHost() {
    static int roleOverride = -1;
    if (roleOverride < 0) {
        const char* e = std::getenv("GENERALS_COOP_ROLE");
        if (e && _stricmp(e, "host") == 0) roleOverride = 1;
        else if (e && _stricmp(e, "guest") == 0) roleOverride = 2;
        else roleOverride = 0;
    }
    if (roleOverride == 1) return true;
    if (roleOverride == 2) return false;

    if (CoopLauncher_IsLobbyGuest()) return false;
    if (CoopLauncher_IsLobbyHost()) return true;

    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    if (net) {
        return CoopCore_GetLocalSlot() == 0;
    }
    if (g_coopConfig.netMode == CoopNetMode::SteamSpacewar && SteamNet_IsActive()) {
        return SteamNet_IsLobbyHost();
    }
    if (g_coopConfig.netMode == CoopNetMode::LocalTestShim && g_coopConfig.peerCount > 0) {
        return g_coopConfig.virtualLocalIp == g_coopConfig.peerIps[0];
    }
    return g_localEditedConfig;
}

void SaveConfigNextToExe() {
    char gameDir[MAX_PATH];
    GetModuleFileNameA(nullptr, gameDir, MAX_PATH);
    if (char* s = std::strrchr(gameDir, '\\')) *s = '\0';
    SaveCoopConfig(gameDir);
}

void SyncEngineCampaignManager() {
    void* cm = *reinterpret_cast<void**>(gen108::kPtr_TheCampaignManager);
    if (!cm) return;

    int idx = FindMissionIndexByMap(g_coopConfig.mapPath.c_str());
    if (idx >= 0) {
        g_coopConfig.campaignName = kGeneralsMissions[idx].campaign;
        g_coopConfig.missionName = kGeneralsMissions[idx].mission;
    }

    using FnAsciiAssign = void(__thiscall*)(void* asciiStr, const char* cstr);
    using FnSetCampMission = void(__thiscall*)(void* campMgr, void* campData, void* missData);

    void* campAscii = nullptr;
    void* missAscii = nullptr;
    auto fnAssign = reinterpret_cast<FnAsciiAssign>(gen108::kFn_AsciiString_Assign);
    fnAssign(&campAscii, g_coopConfig.campaignName.c_str());
    fnAssign(&missAscii, g_coopConfig.missionName.c_str());

    reinterpret_cast<FnSetCampMission>(gen108::kFn_CampaignMgr_SetCampMission)(cm, campAscii, missAscii);
    *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(cm) + gen108::kOff_CampaignMgr_Difficulty) = g_coopConfig.difficulty;
    *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(cm) + gen108::kOff_CampaignMgr_IsVictorious) = 0;

    CoopLog("CampaignFlow: Set TheCampaignManager -> %s / %s (diff=%d)",
            g_coopConfig.campaignName.c_str(), g_coopConfig.missionName.c_str(), g_coopConfig.difficulty);
}

} // namespace

int CoopCampaign_GetMissionCount() {
    return kMissionCount;
}

const char* CoopCampaign_GetMissionLabel(int idx) {
    if (idx < 0 || idx >= kMissionCount) return "";
    return kGeneralsMissions[idx].labelEn;
}

const wchar_t* CoopCampaign_GetMissionLabelRu(int idx) {
    if (idx < 0 || idx >= kMissionCount) return L"";
    return kGeneralsMissions[idx].labelRu;
}

const char* CoopCampaign_GetCurrentIntroMovie() {
    int idx = FindMissionIndexByMap(g_coopConfig.mapPath.c_str());
    if (idx >= 0 && kGeneralsMissions[idx].introMovie) {
        return kGeneralsMissions[idx].introMovie;
    }
    return nullptr;
}

int CoopCampaign_GetCurrentMissionIndex() {
    int idx = FindMissionIndexByMap(g_coopConfig.mapPath.c_str());
    if (idx >= 0) return idx;
    for (int i = 0; i < kMissionCount; ++i) {
        if (_stricmp(kGeneralsMissions[i].campaign, g_coopConfig.campaignName.c_str()) == 0 &&
            _stricmp(kGeneralsMissions[i].mission, g_coopConfig.missionName.c_str()) == 0) {
            return i;
        }
    }
    return 1;
}

void CoopCampaign_BroadcastConfig() {
    CoopMetaPacket pkt{};
    pkt.magic = kCoopSidebandMagic;
    pkt.version = 2;
    pkt.type = kPktType_Meta;
    pkt.autoScaleByPlayers = g_coopConfig.ai.autoScaleByPlayers ? 1 : 0;
    pkt.playBriefings = g_coopConfig.playBriefings ? 1 : 0;
    pkt.missionSeq = g_localMissionSeq;
    pkt.difficulty = g_coopConfig.difficulty;
    pkt.aiPreset = static_cast<int32_t>(g_coopConfig.ai.preset);
    pkt.waveTier = g_coopConfig.ai.waveTier;
    pkt.prodTier = g_coopConfig.ai.prodTier;
    pkt.econTier = g_coopConfig.ai.econTier;
    pkt.combatBonusPct = g_coopConfig.ai.combatBonusPct;
    std::snprintf(pkt.campaignName, sizeof(pkt.campaignName), "%s", g_coopConfig.campaignName.c_str());
    std::snprintf(pkt.missionName, sizeof(pkt.missionName), "%s", g_coopConfig.missionName.c_str());
    std::snprintf(pkt.mapPath, sizeof(pkt.mapPath), "%s", g_coopConfig.mapPath.c_str());

    CoopSideband_SendToAll(&pkt, static_cast<int>(sizeof(pkt)));
}

void CoopCampaign_SelectMission(int idx, bool saveAndBroadcast) {
    if (idx < 0 || idx >= kMissionCount) return;
    g_coopConfig.campaignName = kGeneralsMissions[idx].campaign;
    g_coopConfig.missionName = kGeneralsMissions[idx].mission;
    g_coopConfig.mapPath = kGeneralsMissions[idx].mapPath;
    g_localEditedConfig = true;
    g_localMissionSeq++;
    if (saveAndBroadcast) {
        SaveConfigNextToExe();
        CoopCampaign_BroadcastConfig();
    }
    CoopLog("CampaignFlow: Selected [%d] %s (%s)", idx, kGeneralsMissions[idx].labelEn, kGeneralsMissions[idx].mapPath);
}

void CoopCampaign_SelectCampaignFirst(const char* campaignName) {
    for (int i = 0; i < kMissionCount; ++i) {
        if (_stricmp(kGeneralsMissions[i].campaign, campaignName) == 0) {
            CoopCampaign_SelectMission(i, true);
            return;
        }
    }
}

void CoopCampaign_NotifyConfigChanged() {
    g_localEditedConfig = true;
    g_localMissionSeq++;
    SaveConfigNextToExe();
    CoopCampaign_BroadcastConfig();
}

void CoopCampaign_PumpSideband() {
    if (!g_coopConfig.enabled) return;

    DWORD now = GetTickCount();
    if (IsAuthoritativeHost() && now - g_lastBroadcastTick >= 700) {
        g_lastBroadcastTick = now;
        CoopCampaign_BroadcastConfig();
    }

    std::vector<uint8_t> pkt;
    uint32_t senderIp = 0;
    for (int iter = 0; iter < 32 && CoopSideband_Poll(pkt, senderIp); ++iter) {
        if (pkt.size() < 8) continue;
        uint32_t magic = 0;
        std::memcpy(&magic, pkt.data(), 4);
        if (magic != kCoopSidebandMagic) continue;
        uint8_t pktType = pkt[5];

        if (pktType == kPktType_Meta && pkt.size() >= sizeof(CoopMetaPacket)) {
            if (IsAuthoritativeHost()) continue;
            CoopMetaPacket mp{};
            std::memcpy(&mp, pkt.data(), sizeof(mp));
            mp.campaignName[sizeof(mp.campaignName) - 1] = '\0';
            mp.missionName[sizeof(mp.missionName) - 1] = '\0';
            mp.mapPath[sizeof(mp.mapPath) - 1] = '\0';

            bool changed = (mp.missionSeq != g_lastSyncedSeq) ||
                           (_stricmp(g_coopConfig.mapPath.c_str(), mp.mapPath) != 0) ||
                           (g_coopConfig.difficulty != mp.difficulty) ||
                           (static_cast<int>(g_coopConfig.ai.preset) != mp.aiPreset) ||
                           (g_coopConfig.ai.waveTier != mp.waveTier) ||
                           (g_coopConfig.ai.prodTier != mp.prodTier) ||
                           (g_coopConfig.ai.econTier != mp.econTier) ||
                           (g_coopConfig.ai.combatBonusPct != mp.combatBonusPct) ||
                           ((g_coopConfig.ai.autoScaleByPlayers ? 1 : 0) != mp.autoScaleByPlayers) ||
                           ((g_coopConfig.playBriefings ? 1 : 0) != mp.playBriefings);
            if (changed) {
                g_lastSyncedSeq = mp.missionSeq;
                g_coopConfig.campaignName = mp.campaignName;
                g_coopConfig.missionName = mp.missionName;
                g_coopConfig.mapPath = mp.mapPath;
                g_coopConfig.difficulty = mp.difficulty;
                g_coopConfig.playBriefings = (mp.playBriefings != 0);
                g_coopConfig.ai.preset = static_cast<CoopAiPreset>(mp.aiPreset);
                g_coopConfig.ai.autoScaleByPlayers = (mp.autoScaleByPlayers != 0);
                g_coopConfig.ai.waveTier = mp.waveTier;
                g_coopConfig.ai.prodTier = mp.prodTier;
                g_coopConfig.ai.econTier = mp.econTier;
                g_coopConfig.ai.combatBonusPct = mp.combatBonusPct;
                SyncAiMultipliersFromTiers(g_coopConfig.ai);
                CoopLog("CampaignFlow: Synced config from Host (seq=%u) -> %s/%s (%s) diff=%d aiPreset=%d autoScale=%d combat=+%d%%",
                        mp.missionSeq, mp.campaignName, mp.missionName, mp.mapPath,
                        mp.difficulty, mp.aiPreset, mp.autoScaleByPlayers, mp.combatBonusPct);
            }
        } else if (pktType >= 2 && pktType <= 5) {
            CoopSaveLoad_HandlePacket(pkt.data(), static_cast<int>(pkt.size()), senderIp);
        } else if (pktType >= 6 && pktType <= 9) {
            CoopLauncher_HandlePacket(pkt.data(), static_cast<int>(pkt.size()), senderIp);
        }
    }
}

void CoopCampaign_OnGameStart() {
    g_testVictoryFired = false;
    SyncEngineCampaignManager();
    CoopLog("CampaignFlow: started %s / %s (%s) diff=%d aiPreset=%d",
            g_coopConfig.campaignName.c_str(),
            g_coopConfig.missionName.c_str(),
            g_coopConfig.mapPath.c_str(),
            g_coopConfig.difficulty,
            static_cast<int>(g_coopConfig.ai.preset));
}

void CoopCampaign_OnVictory();

void CoopCampaign_OnLogicFrame(uint32_t curFrame) {
    static int testVicFrame = -2;
    if (testVicFrame == -2) {
        const char* e = std::getenv("GENERALS_COOP_TEST_VICTORY_FRAME");
        testVicFrame = (e && e[0]) ? std::atoi(e) : -1;
    }
    if (testVicFrame > 0 && !g_testVictoryFired && static_cast<int>(curFrame) >= testVicFrame) {
        g_testVictoryFired = true;
        CoopLog("CampaignFlow: Automated test triggering victory at frame=%u", curFrame);
        CoopCampaign_OnVictory();
    }
}

void CoopCampaign_OnVictory() {
    void* cm = *reinterpret_cast<void**>(gen108::kPtr_TheCampaignManager);
    if (cm) {
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(cm) + gen108::kOff_CampaignMgr_IsVictorious) = 1;
    }

    const MissionEntry* cur = FindMissionByName(g_coopConfig.campaignName.c_str(), g_coopConfig.missionName.c_str());
    if (!cur) {
        int idx = FindMissionIndexByMap(g_coopConfig.mapPath.c_str());
        if (idx >= 0) cur = &kGeneralsMissions[idx];
    }

    if (cur && cur->nextMission) {
        const MissionEntry* nxt = FindMissionByName(cur->campaign, cur->nextMission);
        if (nxt) {
            g_coopConfig.campaignName = nxt->campaign;
            g_coopConfig.missionName = nxt->mission;
            g_coopConfig.mapPath = nxt->mapPath;

            if (IsAuthoritativeHost()) {
                g_localMissionSeq++;
                SaveConfigNextToExe();
                CoopCampaign_BroadcastConfig();
            }

            CoopLog("CampaignFlow: Victory! Advanced to %s / %s (%s) seq=%u",
                    g_coopConfig.campaignName.c_str(),
                    g_coopConfig.missionName.c_str(),
                    g_coopConfig.mapPath.c_str(),
                    g_localMissionSeq);
            return;
        }
    }
    CoopLog("CampaignFlow: Campaign %s completed!", g_coopConfig.campaignName.c_str());
}

void CoopCampaign_OnDefeat() {
    CoopLog("CampaignFlow: Defeat on %s / %s (keeping mission selected for retry)",
            g_coopConfig.campaignName.c_str(),
            g_coopConfig.missionName.c_str());
}

bool InstallCampaignFlowHooks() {
    int idx = FindMissionIndexByMap(g_coopConfig.mapPath.c_str());
    if (idx >= 0) {
        g_coopConfig.campaignName = kGeneralsMissions[idx].campaign;
        g_coopConfig.missionName = kGeneralsMissions[idx].mission;
    }
    return true;
}
