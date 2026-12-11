# C&C: Generals Campaign Map Audit

Total missions in `Campaign.ini`: **22**

| Campaign | Mission | Map | Next | IntroMovie | Human Side(s) | AI Sides | `<Local Player>` refs |
|---|---|---|---|---|---|---|---|
| TRAINING | Mission01 | `Maps\Training01\Training01.map` | - | TrainingCampaign | `USASpecForces` (FactionAmericaSpecialForces), `ShroudClearNeutral` (FactionAmerica), `ShrouldClearPlayer` (FactionAmerica) | 4 (GLAScum, Neutralguys, Victims, ComanchePlayer) | 0 |
| USA | Mission01 | `Maps\USA01\USA01.map` | Mission02 | USACampaign1 | `Player` (FactionAmericaTankCommand), `ShroudClearer` (FactionAmerica) | 5 (Iraqi, PlyrCivilian, RaptorPlayer, ChinookPlayer...) | 0 |
| USA | Mission02 | `Maps\USA02\USA02.map` | Mission03 | USACampaign2 | `Player` (FactionAmericaTankCommand), `PlayerPilots` (FactionAmericaAirForce), `INTRO_Comanche_Player` (FactionAmericaChooseAGeneral), `INTRO_Stinger_Player` (FactionAmericaAirForce), `INTRO_GLA_Infantry_Player` (FactionAmericaAirForce) | 6 (PlyrCivilian, Old_GLA, GLA_1, Pilots...) | 0 |
| USA | Mission03 | `Maps\USA03\USA03.map` | Mission04 | USACampaign3 | `Player` (FactionAmericaAirForce) | 3 (PlyrCivilian, 5th_Division, GLA_Pursuit) | 0 |
| USA | Mission04 | `Maps\USA04\USA04.map` | Mission05 | USACampaign4 | `ThePlayer` (FactionAmericaChooseAGeneral), `PlyrCivilian` (FactionCivilian), `PlyrChinaRedArmy` (FactionChinaRedArmy), `GLA_WarFactory` (FactionGLAWarlordCommand), `Raptors` (FactionAmericaAirForce), `StingerSites` (FactionGLAChooseAGeneral), `Bombers` (FactionAmericaAirForce) | 4 (HillBase, GLA_LowLevel, TransportInfantry, TankTrapTeam) | 0 |
| USA | Mission05 | `Maps\USA06\USA06.map` | Mission06 | USACampaign5 | `PlyrAmericaAirForce` (FactionAmerica) | 7 (PlyrCivilian, GLA_1, PlyrChinaRedArmy, GLA_2...) | 1 |
| USA | Mission06 | `Maps\USA07\USA07.map` | Mission07 | USACampaign6 | `ThePlayer` (FactionAmerica), `PlyrChina` (FactionChina), `INTRO_tanks` (FactionAmerica), `INTRO_SOLDIERS` (FactionAmerica), `INTRO_MISSILETRUCKS` (FactionGLA), `INTRO_missiletrucks` (FactionGLA) | 8 (GLABaddies, PlyrCivilian, GLABaddies2, GLABaddies3...) | 0 |
| USA | Mission07 | `Maps\USA08\USA08.map` | - | USACampaign7 | `Player` (FactionAmericaChooseAGeneral), `INTRO_America_01` (FactionAmerica), `INTRO_GLA_01` (FactionGLA) | 4 (Civie01, BG01, BG02, BG03) | 0 |
| GLA | Mission01 | `Maps\GLA01\GLA01.map` | Mission02 | GLACampaign1 | `Player` (FactionGLABiowarCommand), `EastSideForces` (FactionGLA) | 4 (Civilians, Chinese, SecretArmsDealer, GLAOpening) | 0 |
| GLA | Mission02 | `Maps\GLA02\GLA02.map` | Mission04 | GLACampaign2 | `Player` (FactionGLA) | 8 (Civie01, Civie02, BG01, BG02...) | 0 |
| GLA | Mission04 | `Maps\GLA04\GLA04.map` | Mission05 | GLACampaign4 | `PlyrGLAChooseAGeneral` (FactionGLAChooseAGeneral) | 5 (PlyrAmericaSpecialForces, PlyrChinaSecretPolice, PlyrCivilian, Civ_Cars...) | 0 |
| GLA | Mission05 | `Maps\GLA05\GLA05.map` | Mission06 | GLACampaign5 | `PLAYER` (FactionGLAChooseAGeneral), `PlyrChinaRedArmy` (FactionChinaRedArmy) | 2 (PlyrCivilian, American_Air_Force) | 2 |
| GLA | Mission06 | `Maps\GLA06\GLA06.map` | Mission07 | GLACampaign6 | `Player` (FactionGLA) | 6 (Civie01, Americans01, Americans02, FauxPlayer...) | 0 |
| GLA | Mission07 | `Maps\GLA07\GLA07.map` | Mission08 | GLACampaign7 | `Player` (FactionGLA), `Badguy02_51` (FactionGLA) | 7 (Civies, Badguy01, Badguy02, Badguy02_5...) | 0 |
| GLA | Mission08 | `Maps\GLA08\GLA08.map` | - | GLACampaign8 | `PLAYER` (FactionGLA), `INTRO_CIV` (FactionCivilian), `INTRO_GLA` (FactionGLA), `INTRO_China` (FactionChina), `INTRO_CivGray` (FactionCivilian), `ENDING_GLA` (FactionGLA), `ENDING_CIV` (FactionCivilian) | 3 (PlyrAmericaSpecialForces, PlyrCivilian, plyrChina) | 4 |
| China | Mission01 | `Maps\CHI01\CHI01.map` | Mission02 | ChinaCampaign1 | `Player` (FactionChinaChooseAGeneral), `PlyrAmericaAirForce` (FactionAmericaAirForce) | 5 (PlyrCivilian, GLA_1, NukePlayer, The_Nuke...) | 0 |
| China | Mission02 | `Maps\CHI02\CHI02.map` | Mission03 | ChinaCampaign2 | `PlyrChinaChooseAGeneral` (FactionChina) | 10 (PlyrCivilian, PlyrGLATerrorCell, SurplusChinaBase, GLAToxinBase...) | 0 |
| China | Mission03 | `Maps\CHI03\CHI03.map` | Mission04 | ChinaCampaign3 | `UserChina` (FactionChinaChooseAGeneral) | 7 (PlyrCivilian, PlyrAmericaAirForce, GLAMainForce, ChinaOutpost...) | 0 |
| China | Mission04 | `Maps\CHI04\CHI04.map` | Mission05 | ChinaCampaign4 | `PlyrChinaRedArmy` (FactionChina) | 4 (GLA_Main, PlyrCivilian, BarrelOwner, PlyrAmerica) | 0 |
| China | Mission05 | `Maps\CHI05\CHI05.map` | Mission06 | ChinaCampaign5 | `PlyrChina` (FactionChina) | 10 (PlyrGLA, PlyrCivilian, GLA_NE, GLA_SO...) | 0 |
| China | Mission06 | `Maps\CHI06\CHI06.map` | Mission07 | ChinaCampaign6 | `PlyrChinaRedArmy` (FactionChinaRedArmy), `TargetableCivilian` (FactionCivilian), `Intro01` (FactionCivilian), `End_CineTrain01` (FactionCivilian) | 5 (PlyrCivilian, TheGLA, SoccerMob, FearfulCivilians...) | 6 |
| China | Mission07 | `Maps\CHI07\CHI07.map` | - | ChinaCampaign7 | `PlyrChina` (FactionChina), `Ending` (FactionCivilian), `TargetableCivilian` (FactionCivilian) | 4 (PlyrGLA, PlyrCivilian, GLAOutpost, GLACityBase) | 0 |
