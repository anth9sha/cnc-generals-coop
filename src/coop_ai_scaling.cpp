#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <MinHook.h>
#include <windows.h>
#include <cstdint>
#include <cstring>

bool IsCoopMatchActive();

namespace {

using FnCalcInt = int(__thiscall*)(const void* thingTemplate, const void* player);
using FnGetRel = int(__thiscall*)(const void* player, const void* team);
using FnMoneyDeposit = void(__thiscall*)(void* money, uint32_t amount, uint8_t playSound);
using FnAttemptDamage = void(__thiscall*)(void* bodyInterface, void* damageInfo);
using FnGetObjPlayer = void*(__thiscall*)(void* obj);
using FnIsPlayerConnected = uint8_t(__thiscall*)(void* net, int slot);

FnCalcInt g_origCalcTime = nullptr;
FnCalcInt g_origCalcCost = nullptr;
FnAttemptDamage g_origAttemptDamage = nullptr;

bool g_aiPlayersTuned = false;
uint32_t g_lastStipendFrame = 0;
int g_stipendCount = 0;
int g_costScaleHits = 0;
int g_timeScaleHits = 0;
int g_damageScaleHits = 0;
int g_cachedConnectedHumans = 2;

// Cached effective per-match values (deterministic across all peers)
float g_effBuildTimeMult = 1.0f;
float g_effCostMult = 1.0f;
float g_effTeamTimerMult = 1.0f;
int g_effCashAmount = 0;
int g_effCashInterval = 300;
int g_effCombatBonusPct = 0;
bool g_isNoBaseMission = false;

static bool IsNoBaseCampaignMap(const std::string& mapPath) {
    // Commando / convoy / training missions without player base-building:
    // soften combat durability & stipends automatically so scripted encounters stay balanced
    auto has = [&](const char* needle) {
        for (size_t i = 0; i < mapPath.size(); ++i) {
            if (_strnicmp(mapPath.c_str() + i, needle, std::strlen(needle)) == 0) return true;
        }
        return false;
    };
    return has("Training01") || has("USA03") || has("GLA02") || has("CHI04");
}

static int CountConnectedHumanPlayers() {
    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    if (!net) return 1;
    void** vtbl = *reinterpret_cast<void***>(net);
    auto fnIsConn = reinterpret_cast<FnIsPlayerConnected>(vtbl[0xA8 / 4]);
    int n = 0;
    for (int i = 0; i < 8; ++i) {
        if (fnIsConn(net, i)) n++;
    }
    return n > 0 ? n : 1;
}

static void RecomputeEffectiveMultipliers() {
    g_cachedConnectedHumans = CountConnectedHumanPlayers();
    g_isNoBaseMission = IsNoBaseCampaignMap(g_coopConfig.mapPath);

    // Extra intensity for 3 or 4 human players when autoScaleByPlayers is ON
    // (0% extra for 1-2P, +14% for 3P, +26% for 4P)
    float playerStep = 0.0f;
    if (g_coopConfig.ai.autoScaleByPlayers &&
        g_coopConfig.ai.preset != CoopAiPreset::Vanilla &&
        g_cachedConnectedHumans > 2) {
        int extra = g_cachedConnectedHumans - 2;
        if (extra > 2) extra = 2;
        playerStep = (extra == 1) ? 0.14f : 0.26f;
    }

    auto scaleDown = [&](float baseMult, float floorVal) -> float {
        if (baseMult >= 0.999f && playerStep <= 0.0f) return 1.0f;
        float v = baseMult * (1.0f - playerStep);
        return v < floorVal ? floorVal : v;
    };

    g_effBuildTimeMult = scaleDown(g_coopConfig.ai.enemyBuildTimeMult, 0.35f);
    g_effCostMult      = scaleDown(g_coopConfig.ai.enemyCostMult, 0.50f);
    g_effTeamTimerMult = scaleDown(g_coopConfig.ai.enemyTeamTimerMult, 0.35f);

    int cash = g_coopConfig.ai.periodicCashAmount;
    if (cash > 0 && playerStep > 0.0f) {
        cash = static_cast<int>(cash * (1.0f + playerStep * 1.5f));
    }
    if (g_isNoBaseMission) {
        cash /= 2; // Gentle economy on no-base / commando maps
    }
    g_effCashAmount = cash;
    g_effCashInterval = g_coopConfig.ai.periodicCashIntervalFrames;

    int combat = g_coopConfig.ai.combatBonusPct;
    if (combat > 0 && playerStep > 0.0f) {
        combat += (g_cachedConnectedHumans >= 4) ? 8 : 5;
    }
    if (g_isNoBaseMission) {
        combat /= 2; // Keep commando missions fair & faithful
    }
    if (combat > 35) combat = 35;
    g_effCombatBonusPct = combat;
}

static bool IsHostileAiPlayer(const void* player) {
    if (!player) return false;
    int pType = *reinterpret_cast<const int*>(reinterpret_cast<const uint8_t*>(player) + gen108::kOff_Player_Type);
    if (pType != 1) return false; // 1 == PLAYER_COMPUTER

    void* pl = *reinterpret_cast<void**>(gen108::kPtr_ThePlayerList);
    if (!pl) return false;
    void* local = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(pl) + gen108::kOff_PlayerList_LocalPlayer);
    if (!local || local == player) return false;

    void* defaultTeam = *reinterpret_cast<void* const*>(reinterpret_cast<const uint8_t*>(player) + gen108::kOff_Player_DefaultTeam);
    if (!defaultTeam) return false;

    auto fnRel = reinterpret_cast<FnGetRel>(gen108::kFn_Player_GetRelationship);
    return fnRel(local, defaultTeam) == 0; // 0 == ENEMIES
}

static int __fastcall Hook_CalcTimeToBuild(const void* thingTemplate, void*, const void* player) {
    int base = g_origCalcTime(thingTemplate, player);
    if (!IsCoopMatchActive() || !g_coopConfig.enabled) {
        return base;
    }
    if (g_effBuildTimeMult < 0.999f && base > 1 && IsHostileAiPlayer(player)) {
        g_timeScaleHits++;
        int scaled = static_cast<int>(base * g_effBuildTimeMult);
        return scaled < 1 ? 1 : scaled;
    }
    return base;
}

static int __fastcall Hook_CalcCostToBuild(const void* thingTemplate, void*, const void* player) {
    int base = g_origCalcCost(thingTemplate, player);
    if (!IsCoopMatchActive() || !g_coopConfig.enabled) {
        return base;
    }
    if (g_effCostMult < 0.999f && base > 0 && IsHostileAiPlayer(player)) {
        g_costScaleHits++;
        int scaled = static_cast<int>(base * g_effCostMult);
        return scaled < 1 ? 1 : scaled;
    }
    return base;
}

static void __fastcall Hook_ActiveBodyAttemptDamage(void* bodyInterface, void*, void* damageInfo) {
    if (!IsCoopMatchActive() || !g_coopConfig.enabled || g_effCombatBonusPct <= 0 || !bodyInterface || !damageInfo) {
        g_origAttemptDamage(bodyInterface, damageInfo);
        return;
    }
    // DamageInfo+0x10 = DamageType (0x0A=HEALING, 0x0B=UNRESISTABLE), +0x18 = Real m_amount
    int dmgType = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(damageInfo) + 0x10);
    float* amtPtr = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(damageInfo) + 0x18);
    float origAmt = *amtPtr;

    // Never touch healing, unresistable damage, or scripted one-shot kills (>= 9000)
    if (dmgType != 0x0A && dmgType != 0x0B && origAmt > 0.0f && origAmt < 9000.0f) {
        void* obj = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(bodyInterface) - 0x08);
        if (obj) {
            void* owner = reinterpret_cast<FnGetObjPlayer>(gen108::kFn_Object_GetPlayer)(obj);
            if (IsHostileAiPlayer(owner)) {
                float div = 1.0f + static_cast<float>(g_effCombatBonusPct) * 0.01f;
                *amtPtr = origAmt / div;
                g_damageScaleHits++;
                g_origAttemptDamage(bodyInterface, damageInfo);
                *amtPtr = origAmt;
                return;
            }
        }
    }
    g_origAttemptDamage(bodyInterface, damageInfo);
}

} // namespace

void CoopAi_ResetForNewGame() {
    g_aiPlayersTuned = false;
    g_lastStipendFrame = 0;
    g_stipendCount = 0;
    g_costScaleHits = 0;
    g_timeScaleHits = 0;
    g_damageScaleHits = 0;
    RecomputeEffectiveMultipliers();
    CoopLog("CoopAI: reset (preset=%d, diff=%d, players=%d, autoScale=%d, noBase=%d, build=%.2f, cost=%.2f, stipend=%d/%df, waves=%.2f, combat=+%d%%)",
            static_cast<int>(g_coopConfig.ai.preset),
            g_coopConfig.difficulty,
            g_cachedConnectedHumans,
            g_coopConfig.ai.autoScaleByPlayers ? 1 : 0,
            g_isNoBaseMission ? 1 : 0,
            g_effBuildTimeMult,
            g_effCostMult,
            g_effCashAmount,
            g_effCashInterval,
            g_effTeamTimerMult,
            g_effCombatBonusPct);
}

void CoopAi_OnLogicFrame(uint32_t curFrame) {
    if (!IsCoopMatchActive() || !g_coopConfig.enabled) return;

    void* pl = *reinterpret_cast<void**>(gen108::kPtr_ThePlayerList);
    if (!pl) return;
    int pCount = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(pl) + gen108::kOff_PlayerList_Count);
    void** players = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(pl) + gen108::kOff_PlayerList_PlayersArray);
    if (pCount <= 0 || pCount > 16) return;

    // 1. One-time deterministic tuning of hostile AIPlayer attack cadence & difficulty on frame 1
    if (!g_aiPlayersTuned && curFrame >= 1) {
        RecomputeEffectiveMultipliers();
        g_aiPlayersTuned = true;
        int tunedCount = 0;
        for (int i = 0; i < pCount; ++i) {
            void* p = players[i];
            if (!IsHostileAiPlayer(p)) continue;
            void* ai = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_AI);
            if (!ai) continue;

            int* diffPtr = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_Difficulty);
            if (g_coopConfig.difficulty >= 0 && g_coopConfig.difficulty <= 2) {
                *diffPtr = g_coopConfig.difficulty;
            }
            if (g_effTeamTimerMult < 0.999f) {
                int* teamSecPtr = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_TeamSeconds);
                int origSec = *teamSecPtr;
                if (origSec > 3) {
                    int scaled = static_cast<int>(origSec * g_effTeamTimerMult + 0.5f);
                    if (scaled < 3) scaled = 3;
                    *teamSecPtr = scaled;
                    CoopLog("CoopAI: Tuned enemy player#%d AIPlayer teamSeconds %d -> %d (diff=%d players=%d)",
                            i, origSec, scaled, *diffPtr, g_cachedConnectedHumans);
                }
            }
            tunedCount++;
        }
        CoopLog("CoopAI: Initialized scaling on %d enemy AI players @frame=%u (waves=%.2f prod=%.2f cost=%.2f combat=+%d%%)",
                tunedCount, curFrame, g_effTeamTimerMult, g_effBuildTimeMult, g_effCostMult, g_effCombatBonusPct);
    }

    // 2. Accelerate AIPlayer attack-wave & base-rebuild timers deterministically every 15 frames
    if (curFrame > 0 && (curFrame % 15 == 0) && (g_effTeamTimerMult < 0.999f || g_effBuildTimeMult < 0.999f)) {
        int extraWaveTick = static_cast<int>((1.0f / g_effTeamTimerMult - 1.0f) * 15.0f);
        int extraStructTick = static_cast<int>((1.0f / g_effBuildTimeMult - 1.0f) * 15.0f);
        if (extraWaveTick > 25) extraWaveTick = 25;
        if (extraStructTick > 25) extraStructTick = 25;
        for (int i = 0; i < pCount; ++i) {
            void* p = players[i];
            if (!IsHostileAiPlayer(p)) continue;
            void* ai = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_AI);
            if (!ai) continue;
            if (extraWaveTick > 0) {
                int* teamTimer = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_TeamTimer);
                if (*teamTimer > extraWaveTick + 5) *teamTimer -= extraWaveTick;
            }
            if (extraStructTick > 0) {
                int* structTimer = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_StructureTimer);
                if (*structTimer > extraStructTick + 5) *structTimer -= extraStructTick;
            }
        }
    }

    // 3. Deterministic periodic economic stipend for enemy AI players below 15,000 cash
    int interval = g_effCashInterval;
    int amount = g_effCashAmount;
    if (amount > 0 && interval >= 30 && curFrame >= static_cast<uint32_t>(interval) &&
        (curFrame - g_lastStipendFrame) >= static_cast<uint32_t>(interval)) {
        g_lastStipendFrame = curFrame;
        g_stipendCount++;
        auto fnDeposit = reinterpret_cast<FnMoneyDeposit>(gen108::kFn_Money_Deposit);
        int boosted = 0;
        uint32_t sampleMoney = 0;
        for (int i = 0; i < pCount; ++i) {
            void* p = players[i];
            if (!IsHostileAiPlayer(p)) continue;
            void* moneyObj = reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_Money;
            uint32_t curCash = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_MoneyAmount);
            if (curCash < 15000u) {
                fnDeposit(moneyObj, static_cast<uint32_t>(amount), 0);
                sampleMoney = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_MoneyAmount);
                boosted++;
            }
        }
        if (g_stipendCount <= 3 || (g_stipendCount % 10 == 0)) {
            CoopLog("CoopAI: Stipend #%d @frame=%u: +%d$ to %d enemy AI(s) (sampleCash=%u, costHits=%d, timeHits=%d, dmgHits=%d)",
                    g_stipendCount, curFrame, amount, boosted, sampleMoney, g_costScaleHits, g_timeScaleHits, g_damageScaleHits);
        }
    }
}

bool InstallAiScalingHooks() {
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_ThingTemplate_CalcTime),
                  reinterpret_cast<LPVOID>(Hook_CalcTimeToBuild),
                  reinterpret_cast<LPVOID*>(&g_origCalcTime));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_ThingTemplate_CalcCost),
                  reinterpret_cast<LPVOID>(Hook_CalcCostToBuild),
                  reinterpret_cast<LPVOID*>(&g_origCalcCost));
    MH_CreateHook(reinterpret_cast<LPVOID>(gen108::kFn_ActiveBody_AttemptDamage),
                  reinterpret_cast<LPVOID>(Hook_ActiveBodyAttemptDamage),
                  reinterpret_cast<LPVOID*>(&g_origAttemptDamage));
    CoopLog("CoopAI scaling hooks registered (calcTime, calcCost, attemptDamage).");
    return true;
}
