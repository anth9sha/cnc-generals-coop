#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <MinHook.h>
#include <algorithm>
#include <cmath>

bool IsCoopMatchActive();

namespace {

using FnCalcTime = int(__thiscall*)(void* thingTemplate, void* player);
using FnCalcCost = int(__thiscall*)(void* thingTemplate, void* player);
using FnGetRel = int(__thiscall*)(void* player, void* team);
using FnMoneyDeposit = void(__thiscall*)(void* money, uint32_t amount, uint8_t playSound);

FnCalcTime g_origCalcTime = nullptr;
FnCalcCost g_origCalcCost = nullptr;
bool g_aiTimersInitialized = false;
int g_stipendGrantCount = 0;
int g_scaledCostHits = 0;
int g_scaledTimeHits = 0;

static bool IsEnemyAiPlayer(void* player) {
    if (!player) return false;
    int pType = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(player) + gen108::kOff_Player_Type);
    if (pType != 1) return false; // 1 = PLAYER_COMPUTER

    void* pl = *reinterpret_cast<void**>(gen108::kPtr_ThePlayerList);
    if (!pl) return false;
    void* local = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(pl) + gen108::kOff_PlayerList_LocalPlayer);
    if (!local || local == player) return false;

    void* localTeam = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(local) + gen108::kOff_Player_DefaultTeam);
    if (!localTeam) return false;

    auto fnRel = reinterpret_cast<FnGetRel>(gen108::kFn_Player_GetRelationship);
    int rel = fnRel(player, localTeam);
    return rel == 0; // ENEMIES == 0, NEUTRAL == 1, ALLIES == 2
}

static int __fastcall Hook_CalcTimeToBuild(void* thingTemplate, void*, void* player) {
    int baseFrames = g_origCalcTime(thingTemplate, player);
    if (IsCoopMatchActive() && g_coopConfig.ai.preset != CoopAiPreset::Vanilla && IsEnemyAiPlayer(player)) {
        float m = std::clamp(g_coopConfig.ai.enemyBuildTimeMult, 0.20f, 2.0f);
        int scaled = static_cast<int>(std::lround(baseFrames * m));
        g_scaledTimeHits++;
        return std::max(1, scaled);
    }
    return baseFrames;
}

static int __fastcall Hook_CalcCostToBuild(void* thingTemplate, void*, void* player) {
    int baseCost = g_origCalcCost(thingTemplate, player);
    if (IsCoopMatchActive() && g_coopConfig.ai.preset != CoopAiPreset::Vanilla && IsEnemyAiPlayer(player)) {
        float m = std::clamp(g_coopConfig.ai.enemyCostMult, 0.25f, 2.0f);
        int scaled = static_cast<int>(std::lround(baseCost * m));
        g_scaledCostHits++;
        return std::max(0, scaled);
    }
    return baseCost;
}

} // namespace

void CoopAi_ResetForNewGame() {
    g_aiTimersInitialized = false;
    g_stipendGrantCount = 0;
    g_scaledCostHits = 0;
    g_scaledTimeHits = 0;
    CoopLog("CoopAI: reset (preset=%d, diff=%d, buildTimeMult=%.2f, costMult=%.2f, stipend=%d/%df, teamTimerMult=%.2f)",
            static_cast<int>(g_coopConfig.ai.preset),
            g_coopConfig.difficulty,
            g_coopConfig.ai.enemyBuildTimeMult,
            g_coopConfig.ai.enemyCostMult,
            g_coopConfig.ai.periodicCashAmount,
            g_coopConfig.ai.periodicCashIntervalFrames,
            g_coopConfig.ai.enemyTeamTimerMult);
}

void CoopAi_OnLogicFrame(uint32_t curFrame) {
    if (!IsCoopMatchActive() || curFrame == 0) return;
    if (g_coopConfig.ai.preset == CoopAiPreset::Vanilla) return;

    void* pl = *reinterpret_cast<void**>(gen108::kPtr_ThePlayerList);
    if (!pl) return;
    int count = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(pl) + gen108::kOff_PlayerList_Count);
    if (count <= 0 || count > 16) return;
    auto** players = reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(pl) + gen108::kOff_PlayerList_PlayersArray);

    // 1. One-time deterministic AIPlayer wave-interval & difficulty tuning on frame 1
    if (!g_aiTimersInitialized && curFrame >= 1) {
        g_aiTimersInitialized = true;
        float tm = std::clamp(g_coopConfig.ai.enemyTeamTimerMult, 0.25f, 2.0f);
        int tunedCount = 0;
        for (int i = 0; i < count; ++i) {
            void* p = players[i];
            if (!IsEnemyAiPlayer(p)) continue;
            void* ai = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_AI);
            if (ai) {
                int* teamSec = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_TeamSeconds);
                int oldSec = *teamSec;
                int newSec = std::max(3, static_cast<int>(std::lround(oldSec * tm)));
                *teamSec = newSec;
                *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_Difficulty) = g_coopConfig.difficulty;
                tunedCount++;
                CoopLog("CoopAI: Tuned enemy player#%d AIPlayer teamSeconds %d -> %d (diff=%d)",
                        i, oldSec, newSec, g_coopConfig.difficulty);
            }
        }
        CoopLog("CoopAI: Initialized scaling on %d enemy AI players @frame=%u", tunedCount, curFrame);
    }

    // 2. Deterministic AIPlayer attack-wave & structure build countdown acceleration (every 15 frames)
    if (curFrame % 15 == 0 && g_coopConfig.ai.enemyTeamTimerMult < 0.99f) {
        float tm = std::clamp(g_coopConfig.ai.enemyTeamTimerMult, 0.25f, 0.99f);
        int extraTicks = static_cast<int>(std::lround(15.0f * (1.0f / tm - 1.0f)));
        if (extraTicks > 0) {
            for (int i = 0; i < count; ++i) {
                void* p = players[i];
                if (!IsEnemyAiPlayer(p)) continue;
                void* ai = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_AI);
                if (!ai) continue;
                int* teamTimer = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_TeamTimer);
                int* structTimer = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(ai) + gen108::kOff_AIPlayer_StructureTimer);
                if (*teamTimer > extraTicks + 1) *teamTimer -= extraTicks;
                if (*structTimer > extraTicks + 1) *structTimer -= extraTicks;
            }
        }
    }

    // 3. Deterministic periodic cash stipend for enemy AIs below 15000 credits
    int interval = std::max(30, g_coopConfig.ai.periodicCashIntervalFrames);
    int amount = g_coopConfig.ai.periodicCashAmount;
    if (amount > 0 && (curFrame % static_cast<uint32_t>(interval) == 0)) {
        auto fnDeposit = reinterpret_cast<FnMoneyDeposit>(gen108::kFn_Money_Deposit);
        int affected = 0;
        uint32_t sampleCashAfter = 0;
        for (int i = 0; i < count; ++i) {
            void* p = players[i];
            if (!IsEnemyAiPlayer(p)) continue;
            uint32_t curCash = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_MoneyAmount);
            if (curCash < 15000u) {
                void* moneyObj = reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_Money;
                fnDeposit(moneyObj, static_cast<uint32_t>(amount), 0);
                sampleCashAfter = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(p) + gen108::kOff_Player_MoneyAmount);
                affected++;
            }
        }
        g_stipendGrantCount++;
        if (affected > 0) {
            CoopLog("CoopAI: Stipend #%d @frame=%u: +%d$ to %d enemy AI(s) (sampleCash=%u, costHits=%d, timeHits=%d)",
                    g_stipendGrantCount, curFrame, amount, affected, sampleCashAfter, g_scaledCostHits, g_scaledTimeHits);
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
    CoopLog("CoopAI scaling hooks registered.");
    return true;
}
