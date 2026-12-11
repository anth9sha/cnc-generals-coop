# Command & Conquer: Generals — Co-op Campaign Working Notes

Started: 2026-12-09
Methodology: `cranebeaker/coop-anything` (`AGENTS.md`, C&C3 SAGE prototype notes + EA GPL source `electronicarts/CnC_Generals_Zero_Hour`).

## 0. Game Identity (Observed)

| Field | C&C: Generals (Target 1) | C&C: Generals – Zero Hour (Target 2) |
|---|---|---|
| Install dir | `F:\CCGenerals\Command and Conquer Generals` | `F:\CCGenerals\Command and Conquer Generals Zero Hour` |
| Main exe | `Generals.exe` (`6,101,040` bytes) | `Generals.exe` (`6,883,376` bytes), plus `generalszh.exe` (`6,340,686` bytes, `GeneralsGameCode` / `GeneralsOnline`, PE `2026-10-09`) |
| SHA-256 | `1C96366FF6A99F40863F6BBCFA8BF7622E8DF1F80A474201E0E95E37C6416255` | `F37A4929F8D697104E99C2BCF46F8D833122C943AFCD87FD077DF641D344495B` (`Generals.exe`) / `ED307575...` (`generalszh.exe`) |
| PE format | PE32 x86, timestamp `2005-11-10 18:44:53Z`, sections `.text .rdata .data .data1 .rsrc` | PE32 x86 |
| Imports | `DINPUT8.dll`, `WSOCK32.dll`, `d3d8.dll` (occupied by GenTool 1.0.0.0), `binkw32.dll`, `mss32.dll` | same |
| UserData | `V:\Documents\Command and Conquer Generals Data` | — |
| Installed mods | `00Russian.big`, `0!Russian.big`, `311_ExpandedLANLobbyMenu.big`, `341_ControlBarPro.big`, `401_ControlBarHD.big`, `!HotkeysLeikezeIndicators.big`, GenTool `d3d8.dll` | — |

## 1. Existing Co-op Research (2026-12-09)

- Checked `cranebeaker/coop-anything` `DIRECTORY.md`, `games/`, issues/PRs: no C&C Generals entry; `games/command-and-conquer-3` has a working SAGE-engine campaign co-op prototype (`dinput8.dll` proxy) referencing EA's GPL release `electronicarts/CnC_Generals_Zero_Hour`.
- Checked GitHub & web: `TheSuperHackers/GeneralsGameCode` modernizes the engine; only custom multiplayer co-op maps exist on ModDB/GameReplays; no official campaign co-op mod found.

## 2. Engine Seams from EA GPL Source (`Generals/Code/...`)

- `GameLogic::startNewGame(Bool saveGame)`:
  - When `TheNetwork != NULL`, `TheGameInfo = TheLAN->GetMyGame()`.
  - Calls `TheSidesList->prepareForMP_or_Skirmish()` and creates `player0..player7` sides from `GameSlot`.
  - When `numTeams > 1`, loads `Data\Scripts\MultiplayerScripts.scb` into `SideInfo(0)->getScriptList()`.
- `NetGameCommandMsg::constructGameMessage()`:
  - Formats `"player%d"` from `msg->getPlayerID()` (slot index `0..7`), looks up `Player*` via `ThePlayerList->findPlayerWithNameKey(nameToKey(name))`, calls `retval->friend_setPlayerIndex(...)`.
- `GameLogic::logicMessageDispatcher(GameMessage *msg, void *userData)`:
  - Reads `thisPlayer = ThePlayerList->getNthPlayer(msg->getPlayerIndex())`.
  - Reads `thisPlayer->getCurrentSelectionAsAIGroup(currentlySelectedGroup)` and strips objects not owned by `thisPlayer`.
  - `MSG_LOGIC_CRC`: searches `MAX_SLOTS` comparing `TheNetwork->getPlayerName(i) == thisPlayer->getPlayerDisplayName()`. Must be hooked for multi-slot shared control so every slot's CRC is validated.
- `VictoryConditions::update()`:
  - Eliminates players via `hasSinglePlayerBeenDefeated()` (`NOUNITS`/`NOBUILDINGS`). Must be suppressed in co-op so mission scripts control win/loss (`ScriptActions::doVictory`, `doDefeat`, `doQuickVictory`).
- `CampaignManager` + `Data\INI\Campaign.ini`:
  - 22 campaign maps (`Training01`, `USA01..04/06..08`, `GLA01..02/04..08`, `CHI01..07`).
  - Fields: `Map`, `NextMission`, `IntroMovie`, `ObjectiveLine0..4`, `BriefingVoice`, `UnitNames0..2`, `LocationNameLabel`, `VoiceLength`, `FinalVictoryMovie`.
- `LANAPI` + `Transport` + `UDP`:
  - `lobbyPort = 8086`, `NETWORK_BASE_PORT_NUMBER` (game traffic), `m_localIP`, `INADDR_BROADCAST`.
- `AIPlayer` + `ProductionUpdate`:
  - `m_buildDelay`, `m_teamDelay`, `m_teamTimer`, `m_teamSeconds`, `calcCostToBuild`, `calcTimeToBuild`, `Money::deposit`, `ScriptEngine` timers -> deterministic Co-op AI Scaling hooks.

## 3. Session Log

- **2026-12-09:** Phase 0–2 setup started. Portable tools placed strictly on `F:\CCGenerals\_tools\`. Hardlink sandbox + backups initialized.
