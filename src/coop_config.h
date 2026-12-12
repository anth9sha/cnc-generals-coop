#pragma once
#include <cstdint>
#include <string>

enum class CoopNetMode {
    LanOrRadmin = 0,
    SteamSpacewar = 1,
    LocalTestShim = 2,
};

enum class CoopAiPreset {
    Vanilla = 0,   // Классика (1.0x)
    Balanced = 1,  // Кооп-Баланс (рекомендуется)
    Hardcore = 2,  // Хардкор (preserves preset=2 for QA compatibility)
    Tough = 3,     // Кооп-Тяжело
    Custom = 4,    // Свои настройки
};

struct CoopAiScalingConfig {
    CoopAiPreset preset = CoopAiPreset::Balanced;
    bool autoScaleByPlayers = true; // Auto-scale intensity for 2 vs 3 vs 4 connected players

    // 4 configurable AI tiers (5th axis is g_coopConfig.difficulty = Script Difficulty)
    int waveTier = 1;       // 0=100%, 1=75%, 2=60%, 3=45%
    int prodTier = 1;       // 0=100%, 1=80%, 2=65%, 3=50%
    int econTier = 1;       // 0=Vanilla, 1=Moderate (-15% / +250$/12s), 2=Strong (-25% / +400$/10s), 3=Max (-35% / +600$/7s)
    int combatBonusPct = 0; // 0, 10, 20, 30 (% extra enemy unit durability via damage resistance)

    // Derived concrete multipliers (recomputed from tiers by SyncAiMultipliersFromTiers)
    float enemyBuildTimeMult = 0.80f;
    float enemyCostMult = 0.85f;
    int periodicCashAmount = 250;
    int periodicCashIntervalFrames = 360;
    float enemyTeamTimerMult = 0.75f;
    float enemyScriptTimerMult = 0.80f;
};

struct CoopConfig {
    bool enabled = true;
    CoopNetMode netMode = CoopNetMode::LanOrRadmin;
    int difficulty = 1; // 0=Easy, 1=Normal, 2=Hard (Brutal)
    bool playBriefings = true;
    std::string campaignName = "USA";
    std::string missionName = "Mission01";
    std::string mapPath = "Maps\\USA01\\USA01.map";
    std::string pendingSaveFile;

    // Test harness / multi-instance options (from env or coop_config.ini)
    std::string customHomeDir;
    bool headlessInput = false;
    bool dumpScreenshots = false;
    std::string screenshotDir;
    uint32_t virtualLocalIp = 0; // host-order IPv4, e.g. 127.0.0.10 or 10.48.0.1
    uint32_t peerIps[8] = {};
    int peerCount = 0;

    // Quality-of-life (60 FPS render / 30Hz logic, borderless fullscreen, smooth RMB/MMB camera drag)
    int targetFps = 60;
    bool cameraDragPan = true;
    bool borderlessFullscreen = true;

    CoopAiScalingConfig ai;
};

extern CoopConfig g_coopConfig;

void LoadCoopConfig(const char* gameDir);
void SaveCoopConfig(const char* gameDir);
void SyncAiMultipliersFromTiers(CoopAiScalingConfig& ai);
void ApplyCoopAiPreset(CoopAiPreset preset, CoopAiScalingConfig& ai, int* outDifficulty = nullptr);
