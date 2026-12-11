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

void ApplyCoopAiPreset(CoopAiPreset preset, CoopAiScalingConfig& ai) {
    ai.preset = preset;
    if (preset == CoopAiPreset::Vanilla) {
        ai.enemyBuildTimeMult = 1.0f;
        ai.enemyCostMult = 1.0f;
        ai.periodicCashAmount = 0;
        ai.periodicCashIntervalFrames = 300;
        ai.enemyTeamTimerMult = 1.0f;
        ai.enemyScriptTimerMult = 1.0f;
    } else if (preset == CoopAiPreset::Balanced) {
        ai.enemyBuildTimeMult = 0.70f;
        ai.enemyCostMult = 0.80f;
        ai.periodicCashAmount = 300;
        ai.periodicCashIntervalFrames = 300;
        ai.enemyTeamTimerMult = 0.65f;
        ai.enemyScriptTimerMult = 0.80f;
    } else if (preset == CoopAiPreset::Hardcore) {
        ai.enemyBuildTimeMult = 0.50f;
        ai.enemyCostMult = 0.65f;
        ai.periodicCashAmount = 600;
        ai.periodicCashIntervalFrames = 210;
        ai.enemyTeamTimerMult = 0.45f;
        ai.enemyScriptTimerMult = 0.65f;
    }
}

void LoadCoopConfig(const char* gameDir) {
    char iniPath[MAX_PATH];
    std::snprintf(iniPath, sizeof(iniPath), "%s\\coop_config.ini", gameDir);

    char buf[512];
    g_coopConfig.enabled = GetPrivateProfileIntA("coop", "enabled", 1, iniPath) != 0;
    g_coopConfig.netMode = static_cast<CoopNetMode>(GetPrivateProfileIntA("coop", "net_mode", 0, iniPath));
    g_coopConfig.difficulty = GetPrivateProfileIntA("coop", "difficulty", 1, iniPath);

    GetPrivateProfileStringA("coop", "campaign", "USA", buf, sizeof(buf), iniPath);
    g_coopConfig.campaignName = buf;
    GetPrivateProfileStringA("coop", "mission", "Mission01", buf, sizeof(buf), iniPath);
    g_coopConfig.missionName = buf;
    GetPrivateProfileStringA("coop", "map", "Maps\\USA01\\USA01.map", buf, sizeof(buf), iniPath);
    g_coopConfig.mapPath = buf;

    int presetInt = GetPrivateProfileIntA("ai", "preset", 1, iniPath);
    ApplyCoopAiPreset(static_cast<CoopAiPreset>(presetInt), g_coopConfig.ai);
    if (presetInt == static_cast<int>(CoopAiPreset::Custom)) {
        GetPrivateProfileStringA("ai", "build_time_mult", "0.70", buf, sizeof(buf), iniPath);
        g_coopConfig.ai.enemyBuildTimeMult = static_cast<float>(std::atof(buf));
        GetPrivateProfileStringA("ai", "cost_mult", "0.80", buf, sizeof(buf), iniPath);
        g_coopConfig.ai.enemyCostMult = static_cast<float>(std::atof(buf));
        g_coopConfig.ai.periodicCashAmount = GetPrivateProfileIntA("ai", "periodic_cash", 300, iniPath);
        g_coopConfig.ai.periodicCashIntervalFrames = GetPrivateProfileIntA("ai", "periodic_cash_frames", 300, iniPath);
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
        if (p >= 0 && p <= 3) {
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

    CoopLog("Config loaded: enabled=%d netMode=%d map=%s diff=%d aiPreset=%d localIP=0x%08X peers=%d",
            g_coopConfig.enabled ? 1 : 0,
            static_cast<int>(g_coopConfig.netMode),
            g_coopConfig.mapPath.c_str(),
            g_coopConfig.difficulty,
            static_cast<int>(g_coopConfig.ai.preset),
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
    WritePrivateProfileStringA("coop", "campaign", g_coopConfig.campaignName.c_str(), iniPath);
    WritePrivateProfileStringA("coop", "mission", g_coopConfig.missionName.c_str(), iniPath);
    WritePrivateProfileStringA("coop", "map", g_coopConfig.mapPath.c_str(), iniPath);
    std::snprintf(num, sizeof(num), "%d", static_cast<int>(g_coopConfig.ai.preset));
    WritePrivateProfileStringA("ai", "preset", num, iniPath);
}
