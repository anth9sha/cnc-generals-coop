# C&C Generals v1.08 Campaign Co-op — Engineering Notes

## Target Binary
- `Generals.exe` v1.08: `6,101,040` bytes, PE timestamp `2005-11-10 18:44:53Z`
- SHA-256: `1c96366ff6a99f40863f6bbcfa8bf7622e8df1f80a474201e0e95e37c6416255`
- Entry mechanism: `dinput8.dll` proxy (compatible with vanilla `d3d8.dll`, GenTool `d3d8.dll`, and DXVK in headless sandbox).

## Architecture Overview
- **Archon Shared Control (`src/coop_core.cpp`):**
  - Hooks `GameLogic::startNewGame` (`0x00491880`) to swap `TheGlobalData->m_mapName` to the selected campaign `.map`, propagate `GameDifficulty` into `TheScriptEngine+0xEAD8`, skip `SidesList::prepareForMP_or_Skirmish` (`0x004C23D0`), mark the primary campaign human side `multiplayerIsLocal=1`, keep `ReplayObserver` while suppressing extra `player0..7` sides, and skip loading `MultiplayerScripts.scb` (`0x00492BD1`).
  - Hooks `NetGameCommandMsg::constructGameMessage` (`0x005B3A30`) and `PlayerList::findPlayerWithNameKey` (`0x004547F0`) to map all connected slots (`0..3`) onto the shared campaign `LocalPlayer`, while tagging every `GameMessage*` with its originating slot.
  - Hooks `GameLogic::dispatch` (`0x005C7CC0`) to swap per-slot `m_playerTeam[10] + m_currentSelection` (11 real `Squad*` instances lazily allocated from pool `0x0098ED38` with vtables `0x00899198` / `0x008991A0`) so all 2–4 players have isolated selections and control groups `0–9`.
  - Hooks `GameLogic::processCommandList` (`0x00494750`) for per-slot `MSG_LOGIC_CRC` (`0x447`) validation across all connected players (`TheNetwork` vtable `+0xA8` / `+0xA4` / `+0x84`).
  - Hooks `RegOpenKeyExA`/`RegQueryValueExA`/`RegCloseKey` for `ergc` to supply a unique per-session serial so players sharing a game install image are never rejected by LAN duplicate-CD-key checks.
  - Suppresses multiplayer `VictoryConditions::update` (`0x00488550`) so campaign scripts (`ScriptActions::doVictory` `0x00523870`, `doDefeat` `0x00523970`) control mission end conditions.
- **Deterministic Enemy AI Scaling (`src/coop_ai_scaling.cpp`):**
  - Hooks `ThingTemplate::calcTimeToBuild` (`0x0049C5A0`) and `ThingTemplate::calcCostToBuild` (`0x0049C5C0`) for computer players hostile to `LocalPlayer`.
  - On deterministic logic frames (`CoopAi_OnLogicFrame`), tunes enemy `AIPlayer::m_teamSeconds` (`+0x20`) & `m_difficulty` (`+0x30`), accelerates `m_teamTimer` (`+0x24`) & `m_structureTimer` (`+0x28`), and deposits periodic cash stipends via `Money::deposit` (`0x00566D00`).
  - Presets: `Vanilla`, `Co-op Balanced`, `Co-op Hardcore`, `Custom`.
- **Campaign Flow & Host->Guest Sync (`src/coop_campaign_flow.cpp`):**
  - Sideband control channel (`CoopSideband_SendToAll`/`Poll` in `src/net_wsock_shim.cpp`): Steam channel 2 in Steam Spacewar mode, or UDP port `8091` (broadcast + tracked peer unicast) in LAN/Radmin/LocalTestShim.
  - Host broadcasts `CoopMetaPacket` (`campaign`, `mission`, `mapPath`, `difficulty`, AI preset & multipliers, `missionSeq`); Guests auto-apply before `startNewGame`.
  - Populates `TheCampaignManager` (`0x0096D38C`) via `setCampaignAndMission` (`0x00515070`) and advances to `NextMission` on `doVictory`.
- **Synchronized Co-op Save/Load (`src/coop_saveload.cpp`):**
  - Host calls `GameState::saveGame` (`0x00483A40`) with temporary `m_gameMode = 0` so `.sav` records SinglePlayer load screen (avoids `MultiplayerLoadScreen` dereferencing `TheGameInfo`).
  - Transfers `coop_sync.sav` in 1024-byte chunks over sideband with CRC32 verification and `READY` ACKs, then broadcasts `ExecLoad(targetFrame)`.
  - All peers call `GameState::loadGame` (`0x00483E90`) at the exact same lockstep frame while preserving `TheNetwork` (`0x0096CC40`) and `TheGameInfo` (`0x0096D8AC`), restoring lockstep continuity seamlessly (supports both in-session quickload and cross-session resume via `ConnectionManager::destroyAllFrames`/`zeroFrames`).
- **Steam Spacewar & F9 Overlay (`src/net_steam.cpp`, `src/coop_overlay.cpp`):**
  - Deferred `SteamAPI_InitFlat` (AppID 480) on first `Present()` outside Windows Loader Lock.
  - Winsock shim tunnels Generals ports `8086`/`8088` over `ISteamNetworkingMessages` channel 0 (`select`, `bind`, `sendto`, `recvfrom`, `gethostbyname`) without touching Steam's own ephemeral sockets.
  - GDI-to-D3D8 `D3DPOOL_MANAGED` textured `F9` interactive overlay with `WndProc` click-guard, `F10` compact badge hide/show, keyboard & mouse controls, and `Ctrl+F5`/`Ctrl+F9` hotkeys.
- **Vanilla Bugfix (`src/test_harness.cpp`):**
  - VEH fix at `0x006F6372` (`WaterRenderObjClass` caustics out-of-bounds read at `x=0`).

## Verification Matrix (All Automated via `pytest`)
1. `tests/test_boot_all_missions.py`: All 22 official *Generals* campaign maps boot cleanly with zero crashes or premature defeats.
2. `tests/test_multiplayer_coop.py::test_4_client_orders_and_selection_sync`: 4 simultaneous clients (`conn=4`), remote `Squad*` isolation, `CreateTeam`/`SelectTeam`/`DoMoveTo` orders, bit-identical 4-way CRC sync.
3. `tests/test_multiplayer_coop.py::test_ai_scaling_determinism_and_negative_desync`: `Hardcore` AI scaling determinism across Host/Guest + negative desync check (`GENERALS_COOP_FORCE_DESYNC=1` triggers `SYNC ERROR DETECTED @frame=111`).
4. `tests/test_multiplayer_coop.py::test_meta_sync_saveload_and_victory_flow`: Host->Guest meta sync, 4 MB `.sav` save/transfer/load preserving `TheNetwork`, post-load CRC sync, and `doVictory` `NextMission` auto-advance.
5. Live Steam Spacewar (AppID 480) initialization + `LobbyCreated` callback + visual inspection of `F9` overlay screenshot under DXVK.
