#pragma once
#include <cstdint>
#include <string>

enum class CoopNetMode {
    LanOrRadmin = 0,
    SteamSpacewar = 1,
    LocalTestShim = 2,
};

enum class CoopAiPreset {
    Vanilla = 0,
    Balanced = 1,
    Hardcore = 2,
    Custom = 3,
};

struct CoopAiScalingConfig {
    CoopAiPreset preset = CoopAiPreset::Balanced;
    float enemyBuildTimeMult = 0.70f; // < 1.0 => faster enemy production
    float enemyCostMult = 0.80f;      // < 1.0 => cheaper enemy units/buildings
    int periodicCashAmount = 250;     // periodic stipend for poor enemy AIs
    int periodicCashIntervalFrames = 300; // every ~10 seconds at 30 fps
    float enemyTeamTimerMult = 0.65f; // faster AIPlayer attack waves
    float enemyScriptTimerMult = 0.75f; // scale script timers > 15s
};

struct CoopConfig {
    bool enabled = true;
    CoopNetMode netMode = CoopNetMode::LanOrRadmin;
    int difficulty = 1; // 0=Easy, 1=Normal, 2=Hard (Brutal)
    std::string campaignName = "USA";
    std::string missionName = "Mission01";
    std::string mapPath = "Maps\\USA01\\USA01.map";
    std::string pendingSaveFile;

    // Test harness / multi-instance options (from env or coop_config.ini)
    std::string customHomeDir;
    bool headlessInput = false;
    bool dumpScreenshots = false;
    std::string screenshotDir;
    uint32_t virtualLocalIp = 0; // host-order IPv4, e.g. 127.0.0.1 or 10.48.0.1
    uint32_t peerIps[8] = {};
    int peerCount = 0;

    CoopAiScalingConfig ai;
};

extern CoopConfig g_coopConfig;

void LoadCoopConfig(const char* gameDir);
void SaveCoopConfig(const char* gameDir);
void ApplyCoopAiPreset(CoopAiPreset preset, CoopAiScalingConfig& ai);
