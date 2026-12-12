#include "coop_config.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include "coop_log.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>

CoopConfig g_coopConfig;

static uint32_t ParseIpHostOrder(const char* s) {
    unsigned int a = 0, b = 0, c = 0, d = 0;
    if (std::sscanf(s, "%u.%u.%u.%u", &a, &b, &c, &d) == 4) {
        return ((a & 0xFF) << 24) | ((b & 0xFF) << 16) | ((c & 0xFF) << 8) | (d & 0xFF);
    }
    return 0;
}

void SyncAiMultipliersFromTiers(CoopAiScalingConfig& ai) {
    static const float kWaveMult[4] = {1.00f, 0.75f, 0.60f, 0.45f};
    static const float kProdMult[4] = {1.00f, 0.80f, 0.65f, 0.50f};
    static const float kCostMult[4] = {1.00f, 0.85f, 0.75f, 0.65f};
    static const int kCashAmt[4]    = {0,     250,   400,   600};
    static const int kCashInt[4]    = {300,   360,   300,   210};

    if (ai.waveTier < 0) ai.waveTier = 0;
    if (ai.waveTier > 3) ai.waveTier = 3;
    if (ai.prodTier < 0) ai.prodTier = 0;
    if (ai.prodTier > 3) ai.prodTier = 3;
    if (ai.econTier < 0) ai.econTier = 0;
    if (ai.econTier > 3) ai.econTier = 3;
    if (ai.combatBonusPct < 0) ai.combatBonusPct = 0;
    if (ai.combatBonusPct > 30) ai.combatBonusPct = 30;

    ai.enemyTeamTimerMult = kWaveMult[ai.waveTier];
    ai.enemyBuildTimeMult = kProdMult[ai.prodTier];
    ai.enemyCostMult = kCostMult[ai.econTier];
    ai.periodicCashAmount = kCashAmt[ai.econTier];
    ai.periodicCashIntervalFrames = kCashInt[ai.econTier];
    ai.enemyScriptTimerMult = 0.5f + 0.5f * ai.enemyTeamTimerMult;
}

void ApplyCoopAiPreset(CoopAiPreset preset, CoopAiScalingConfig& ai, int* outDifficulty) {
    ai.preset = preset;
    switch (preset) {
        case CoopAiPreset::Vanilla:
            ai.waveTier = 0;
            ai.prodTier = 0;
            ai.econTier = 0;
            ai.combatBonusPct = 0;
            if (outDifficulty) *outDifficulty = 1;
            break;
        case CoopAiPreset::Balanced:
            ai.waveTier = 1;
            ai.prodTier = 1;
            ai.econTier = 1;
            ai.combatBonusPct = 0;
            if (outDifficulty) *outDifficulty = 1;
            break;
        case CoopAiPreset::Tough:
            ai.waveTier = 2;
            ai.prodTier = 2;
            ai.econTier = 2;
            ai.combatBonusPct = 10;
            if (outDifficulty) *outDifficulty = 2;
            break;
        case CoopAiPreset::Hardcore:
            ai.waveTier = 3;
            ai.prodTier = 3;
            ai.econTier = 3;
            ai.combatBonusPct = 20;
            if (outDifficulty) *outDifficulty = 2;
            break;
        case CoopAiPreset::Custom:
        default:
            break;
    }
    SyncAiMultipliersFromTiers(ai);
}

void LoadCoopConfig(const char* gameDir) {
    char iniPath[MAX_PATH];
    std::snprintf(iniPath, sizeof(iniPath), "%s\\coop_config.ini", gameDir);

    char buf[512];
    g_coopConfig.enabled = GetPrivateProfileIntA("coop", "enabled", 1, iniPath) != 0;
    g_coopConfig.netMode = static_cast<CoopNetMode>(GetPrivateProfileIntA("coop", "net_mode", 0, iniPath));
    g_coopConfig.difficulty = GetPrivateProfileIntA("coop", "difficulty", 1, iniPath);
    g_coopConfig.playBriefings = GetPrivateProfileIntA("coop", "play_briefings", 1, iniPath) != 0;
    g_coopConfig.targetFps = GetPrivateProfileIntA("qol", "target_fps", 60, iniPath);
    if (g_coopConfig.targetFps != 0 && g_coopConfig.targetFps < 30) g_coopConfig.targetFps = 30;
    if (g_coopConfig.targetFps > 240) g_coopConfig.targetFps = 240;
    g_coopConfig.cameraDragPan = GetPrivateProfileIntA("qol", "camera_drag_pan", 1, iniPath) != 0;
    g_coopConfig.borderlessFullscreen = GetPrivateProfileIntA("qol", "borderless_fullscreen", 1, iniPath) != 0;

    GetPrivateProfileStringA("coop", "campaign", "USA", buf, sizeof(buf), iniPath);
    g_coopConfig.campaignName = buf;
    GetPrivateProfileStringA("coop", "mission", "Mission01", buf, sizeof(buf), iniPath);
    g_coopConfig.missionName = buf;
    GetPrivateProfileStringA("coop", "map", "Maps\\USA01\\USA01.map", buf, sizeof(buf), iniPath);
    g_coopConfig.mapPath = buf;

    int presetInt = GetPrivateProfileIntA("ai", "preset", 1, iniPath);
    g_coopConfig.ai.autoScaleByPlayers = GetPrivateProfileIntA("ai", "auto_scale_players", 1, iniPath) != 0;
    if (presetInt == static_cast<int>(CoopAiPreset::Custom)) {
        g_coopConfig.ai.preset = CoopAiPreset::Custom;
        g_coopConfig.ai.waveTier = GetPrivateProfileIntA("ai", "wave_tier", 1, iniPath);
        g_coopConfig.ai.prodTier = GetPrivateProfileIntA("ai", "prod_tier", 1, iniPath);
        g_coopConfig.ai.econTier = GetPrivateProfileIntA("ai", "econ_tier", 1, iniPath);
        g_coopConfig.ai.combatBonusPct = GetPrivateProfileIntA("ai", "combat_bonus_pct", 0, iniPath);
        SyncAiMultipliersFromTiers(g_coopConfig.ai);
    } else {
        if (presetInt < 0 || presetInt > 3) presetInt = 1;
        ApplyCoopAiPreset(static_cast<CoopAiPreset>(presetInt), g_coopConfig.ai);
    }

    // Environment overrides (used by automated QA harness)
    if (const char* envMap = std::getenv("GENERALS_COOP_MAP")) {
        if (envMap[0]) g_coopConfig.mapPath = envMap;
    }
    if (const char* envHome = std::getenv("GENERALS_COOP_HOME")) {
        if (envHome[0]) g_coopConfig.customHomeDir = envHome;
    }
    if (const char* envHeadless = std::getenv("GENERALS_COOP_HEADLESS")) {
        if (std::atoi(envHeadless) != 0) g_coopConfig.headlessInput = true;
    }
    if (const char* envShot = std::getenv("GENERALS_COOP_SHOT_DIR")) {
        if (envShot[0]) {
            g_coopConfig.dumpScreenshots = true;
            g_coopConfig.screenshotDir = envShot;
        }
    }
    if (const char* envIp = std::getenv("GENERALS_COOP_LOCAL_IP")) {
        uint32_t ip = ParseIpHostOrder(envIp);
        if (ip != 0) {
            g_coopConfig.virtualLocalIp = ip;
            g_coopConfig.netMode = CoopNetMode::LocalTestShim;
        }
    }
    if (const char* envPeers = std::getenv("GENERALS_COOP_PEERS")) {
        char tmp[512];
        std::snprintf(tmp, sizeof(tmp), "%s", envPeers);
        g_coopConfig.peerCount = 0;
        char* tok = std::strtok(tmp, ",; ");
        while (tok && g_coopConfig.peerCount < 8) {
            uint32_t ip = ParseIpHostOrder(tok);
            if (ip != 0) {
                g_coopConfig.peerIps[g_coopConfig.peerCount++] = ip;
            }
            tok = std::strtok(nullptr, ",; ");
        }
    }
    if (const char* envMode = std::getenv("GENERALS_COOP_ENABLED")) {
        g_coopConfig.enabled = std::atoi(envMode) != 0;
    }
    if (const char* envAi = std::getenv("GENERALS_COOP_AI_PRESET")) {
        int p = std::atoi(envAi);
        if (p >= 0 && p <= 4) {
            ApplyCoopAiPreset(static_cast<CoopAiPreset>(p), g_coopConfig.ai);
        }
    }
    if (const char* envDiff = std::getenv("GENERALS_COOP_DIFF")) {
        int d = std::atoi(envDiff);
        if (d >= 0 && d <= 2) g_coopConfig.difficulty = d;
    }
    if (const char* envNet = std::getenv("GENERALS_COOP_NET_MODE")) {
        int nm = std::atoi(envNet);
        if (nm >= 0 && nm <= 2) g_coopConfig.netMode = static_cast<CoopNetMode>(nm);
    }
    if (const char* envFps = std::getenv("GENERALS_COOP_FPS")) {
        int f = std::atoi(envFps);
        if (f >= 30 && f <= 240) g_coopConfig.targetFps = f;
    }
    if (const char* envCam = std::getenv("GENERALS_COOP_CAM_DRAG")) {
        g_coopConfig.cameraDragPan = std::atoi(envCam) != 0;
    }

    CoopLog("Config loaded: enabled=%d netMode=%d map=%s diff=%d aiPreset=%d autoScale=%d combat=+%d%% localIP=0x%08X peers=%d",
            g_coopConfig.enabled ? 1 : 0,
            static_cast<int>(g_coopConfig.netMode),
            g_coopConfig.mapPath.c_str(),
            g_coopConfig.difficulty,
            static_cast<int>(g_coopConfig.ai.preset),
            g_coopConfig.ai.autoScaleByPlayers ? 1 : 0,
            g_coopConfig.ai.combatBonusPct,
            g_coopConfig.virtualLocalIp,
            g_coopConfig.peerCount);
}

void SaveCoopConfig(const char* gameDir) {
    char iniPath[MAX_PATH];
    std::snprintf(iniPath, sizeof(iniPath), "%s\\coop_config.ini", gameDir);
    WritePrivateProfileStringA("coop", "enabled", g_coopConfig.enabled ? "1" : "0", iniPath);
    char num[32];
    std::snprintf(num, sizeof(num), "%d", static_cast<int>(g_coopConfig.netMode));
    WritePrivateProfileStringA("coop", "net_mode", num, iniPath);
    std::snprintf(num, sizeof(num), "%d", g_coopConfig.difficulty);
    WritePrivateProfileStringA("coop", "difficulty", num, iniPath);
    WritePrivateProfileStringA("coop", "play_briefings", g_coopConfig.playBriefings ? "1" : "0", iniPath);
    WritePrivateProfileStringA("coop", "campaign", g_coopConfig.campaignName.c_str(), iniPath);
    WritePrivateProfileStringA("coop", "mission", g_coopConfig.missionName.c_str(), iniPath);
    WritePrivateProfileStringA("coop", "map", g_coopConfig.mapPath.c_str(), iniPath);

    std::snprintf(num, sizeof(num), "%d", static_cast<int>(g_coopConfig.ai.preset));
    WritePrivateProfileStringA("ai", "preset", num, iniPath);
    WritePrivateProfileStringA("ai", "auto_scale_players", g_coopConfig.ai.autoScaleByPlayers ? "1" : "0", iniPath);
    std::snprintf(num, sizeof(num), "%d", g_coopConfig.ai.waveTier);
    WritePrivateProfileStringA("ai", "wave_tier", num, iniPath);
    std::snprintf(num, sizeof(num), "%d", g_coopConfig.ai.prodTier);
    WritePrivateProfileStringA("ai", "prod_tier", num, iniPath);
    std::snprintf(num, sizeof(num), "%d", g_coopConfig.ai.econTier);
    WritePrivateProfileStringA("ai", "econ_tier", num, iniPath);
    std::snprintf(num, sizeof(num), "%d", g_coopConfig.ai.combatBonusPct);
    WritePrivateProfileStringA("ai", "combat_bonus_pct", num, iniPath);
    std::snprintf(num, sizeof(num), "%d", g_coopConfig.targetFps);
    WritePrivateProfileStringA("qol", "target_fps", num, iniPath);
    WritePrivateProfileStringA("qol", "camera_drag_pan", g_coopConfig.cameraDragPan ? "1" : "0", iniPath);
    WritePrivateProfileStringA("qol", "borderless_fullscreen", g_coopConfig.borderlessFullscreen ? "1" : "0", iniPath);
}
