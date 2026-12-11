#pragma once
#include <cstdint>

// Verified against F:\CCGenerals\Command and Conquer Generals\Generals.exe
// Size: 6,101,040 bytes, PE timestamp: 2005-11-10 18:44:53Z (v1.08)
// SHA-256: 1c96366ff6a99f40863f6bbcfa8bf7622e8df1f80a474201e0e95e37c6416255

namespace gen108 {

constexpr const char* kExpectedExeSha256 =
    "1c96366ff6a99f40863f6bbcfa8bf7622e8df1f80a474201e0e95e37c6416255";

// Global singleton pointers
constexpr uintptr_t kPtr_TheGameEngine          = 0x0096AE98;
constexpr uintptr_t kPtr_TheGlobalData          = 0x0096B5BC;
constexpr uintptr_t kPtr_TheMessageStream       = 0x0096B9E8;
constexpr uintptr_t kPtr_TheCommandList         = 0x0096B9EC;
constexpr uintptr_t kPtr_TheTerrainLogic        = 0x0096C9A0;
constexpr uintptr_t kPtr_TheTacticalView        = 0x0096C9A4;
constexpr uintptr_t kPtr_TheScriptEngine        = 0x0096C988;
constexpr uintptr_t kPtr_ThePlayerList          = 0x0096C9B0;
constexpr uintptr_t kPtr_TheNameKeyGenerator    = 0x0096CC3C;
constexpr uintptr_t kPtr_TheNetwork             = 0x0096CC40;
constexpr uintptr_t kPtr_TheRecorder            = 0x0096CCD0;
constexpr uintptr_t kPtr_TheGameState           = 0x0096CCE0;
constexpr uintptr_t kPtr_TheGameStateMap        = 0x0096CCE4;
constexpr uintptr_t kPtr_TheGameLogic           = 0x0096CECC;
constexpr uintptr_t kPtr_TheAI                  = 0x0096CED4;
constexpr uintptr_t kPtr_ThePlayerTemplateStore = 0x0096D0E4;
constexpr uintptr_t kPtr_TheSidesList           = 0x0096D12C;
constexpr uintptr_t kPtr_TheMultiplayerSettings = 0x0096D148;
constexpr uintptr_t kPtr_TheWindowManager       = 0x0096D1E4;
constexpr uintptr_t kPtr_TheInGameUI            = 0x0096D378;
constexpr uintptr_t kPtr_TheCampaignManager     = 0x0096D38C;
constexpr uintptr_t kPtr_TheDisplayMovie          = 0x0096B9F0; // Display* (vtbl+0xA0 playMovie, +0xA4 stopMovie, +0xA8 isMoviePlaying)
constexpr uintptr_t kPtr_TheDisplay               = 0x0096AE80;
constexpr uintptr_t kPtr_TheShell               = 0x00970560;
constexpr uintptr_t kPtr_ApplicationHWnd          = 0x00968E28;
constexpr uintptr_t kPtr_DX8_D3DDevice            = 0x0097C1B4;

// StaticNameKey globals (call kFn_StaticNameKey_Key with ecx = addr)
constexpr uintptr_t kKey_playerName             = 0x00973630;
constexpr uintptr_t kKey_multiplayerIsLocal     = 0x009738D8;
constexpr uintptr_t kKey_playerIsHuman          = 0x00973950;

// Struct field offsets (verified from disassembly + EA source)
constexpr uintptr_t kOff_GameEngine_MaxFPS          = 0x08;   // Int m_maxFPS
constexpr uintptr_t kOff_GlobalData_MapName         = 0x08;   // AsciiString
constexpr uintptr_t kOff_GlobalData_UseFpsLimit     = 0x13;   // Bool m_useFpsLimit
constexpr uintptr_t kOff_GlobalData_UseAltMouse     = 0x4C;   // Bool m_useAlternateMouse
constexpr uintptr_t kOff_GlobalData_HorizScrollFac  = 0x7D8;  // Real m_horizontalScrollSpeedFactor
constexpr uintptr_t kOff_GlobalData_VertScrollFac   = 0x7DC;  // Real m_verticalScrollSpeedFactor
constexpr uintptr_t kOff_GlobalData_ScrollFactor    = 0x820;  // Real m_keyboardScrollFactor / ScrollFactor
constexpr uintptr_t kOff_SidesList_NumSides         = 0x0C;   // Int
constexpr uintptr_t kOff_SidesList_SidesBase        = 0x10;   // SideInfo[16], stride 0x0C, Dict at +0x04
constexpr uintptr_t kStride_SideInfo                = 0x0C;
constexpr uintptr_t kOff_SideInfo_Dict              = 0x04;
constexpr uintptr_t kOff_GameLogic_Frame            = 0x3C;   // UnsignedInt
constexpr uintptr_t kOff_GameLogic_CachedCRCs       = 0x44;   // std::map<Int, UnsignedInt> (size at +0x48)
constexpr uintptr_t kOff_GameLogic_ShouldValidateCRC= 0x50;   // Bool
constexpr uintptr_t kOff_GameLogic_GameMode         = 0x98;   // Int (0=SP, 1=LAN, 5=SKIRMISH, 6=REPLAY)
constexpr uintptr_t kOff_GameMessage_Type           = 0x10;   // GameMessage::Type (Int)
constexpr uintptr_t kOff_GameMessage_PlayerIndex    = 0x14;   // Int
constexpr uintptr_t kOff_GameMessage_ArgCount       = 0x18;   // UnsignedByte
constexpr uintptr_t kOff_Player_NameKey             = 0x20;   // NameKeyType
constexpr uintptr_t kOff_Player_Index               = 0x24;   // Int
constexpr uintptr_t kOff_Player_Type                = 0x2C;   // PlayerType (0=HUMAN, 1=COMPUTER)
constexpr uintptr_t kOff_Player_Money               = 0x30;   // Money struct
constexpr uintptr_t kOff_Player_MoneyAmount         = 0x34;   // UnsignedInt m_money
constexpr uintptr_t kOff_Player_AI                  = 0x13C;  // AIPlayer*
constexpr uintptr_t kOff_Player_DefaultTeam         = 0x14C;  // Team*
constexpr uintptr_t kOff_Player_TeamsArray          = 0x398;  // Squad*[10]
constexpr uintptr_t kOff_Player_CurrentSelection    = 0x3C0;  // Squad*
constexpr uintptr_t kOff_PlayerList_LocalPlayer     = 0x0C;   // Player*
constexpr uintptr_t kOff_PlayerList_Count           = 0x10;   // Int
constexpr uintptr_t kOff_PlayerList_PlayersArray    = 0x14;   // Player*[16]
constexpr uintptr_t kOff_AIPlayer_TeamSeconds       = 0x20;   // Int m_teamSeconds
constexpr uintptr_t kOff_AIPlayer_TeamTimer         = 0x24;   // Int m_teamTimer
constexpr uintptr_t kOff_AIPlayer_StructureTimer    = 0x28;   // Int m_structureTimer
constexpr uintptr_t kOff_AIPlayer_Difficulty        = 0x30;   // GameDifficulty
constexpr uintptr_t kOff_ScriptEngine_Difficulty    = 0xEAD8; // GameDifficulty
constexpr uintptr_t kOff_CampaignMgr_IsVictorious   = 0x10;   // Bool
constexpr uintptr_t kOff_CampaignMgr_Difficulty     = 0x18;   // GameDifficulty
constexpr uintptr_t kOff_Network_ConnMgr            = 0x08;   // ConnectionManager*
constexpr uintptr_t kOff_Network_LastFrame          = 0x0C;   // UnsignedInt
constexpr uintptr_t kOff_Network_RunAhead           = 0x14;   // Int
constexpr uintptr_t kOff_Network_FrameRate          = 0x18;   // Int m_frameRate
constexpr uintptr_t kOff_Network_LastExecFrame      = 0x1C;   // UnsignedInt
constexpr uintptr_t kOff_GameWindow_Status          = 0x04;   // UnsignedInt (bit 0x10 = HIDDEN)
constexpr uintptr_t kOff_GameWindow_Width           = 0x08;   // Int
constexpr uintptr_t kOff_GameWindow_Height          = 0x0C;   // Int
constexpr uintptr_t kOff_GameWindow_RelX            = 0x10;   // Int
constexpr uintptr_t kOff_GameWindow_RelY            = 0x14;   // Int
constexpr uintptr_t kOff_GameWindow_Parent          = 0x1F0;  // GameWindow*

// GameMessage::Type constants (verified from GameLogic::dispatch 0x005C7CC0)
constexpr int kMsg_CreateTeam0                = 0x3EE;
constexpr int kMsg_SelectTeam0                = 0x3F8;
constexpr int kMsg_AddTeam0                   = 0x402;
constexpr int kMsg_DoStop                     = 0x41E;
constexpr int kMsg_DoMoveTo                   = 0x420;
constexpr int kMsg_SetReplayCamera            = 0x444;
constexpr int kMsg_LogicCRC                   = 0x447;
constexpr int kMsg_EndNetworkMessages         = 0x7CF;

// Squad memory pool & vtables (from Player::init 0x0044D342)
constexpr uintptr_t kPtr_SquadMemoryPool            = 0x0098ED38;
constexpr uintptr_t kVtbl_Squad                     = 0x00899198;
constexpr uintptr_t kVtbl_SquadSnapshot             = 0x008991A0;

// Hook & call targets (virtual addresses in Generals.exe)
constexpr uintptr_t kFn_MemPool_Alloc               = 0x00411AF0;
constexpr uintptr_t kFn_MemPool_Free                = 0x00411B20;
constexpr uintptr_t kFn_AsciiString_Assign          = 0x00412D10;
constexpr uintptr_t kFn_AsciiString_Copy            = 0x00412AC0;
constexpr uintptr_t kFn_AsciiString_Free            = 0x00412C80;
constexpr uintptr_t kFn_AsciiString_Format          = 0x00413310;
constexpr uintptr_t kFn_GameMessage_GetArg          = 0x0041DEF0;
constexpr uintptr_t kFn_GameMessage_AppendInt       = 0x0041E090;
constexpr uintptr_t kFn_GameMessage_AppendObjId     = 0x0041E0F0;
constexpr uintptr_t kFn_GameMessage_AppendLoc       = 0x0041E150;
constexpr uintptr_t kFn_GameLogic_FindObjNode       = 0x00454450;
constexpr uintptr_t kFn_Object_GetPlayer            = 0x0053F2C0;
constexpr uintptr_t kFn_Money_Deposit               = 0x00566D00;
constexpr uintptr_t kFn_NameKeyGen_NameToKey        = 0x0046E4E0;
constexpr uintptr_t kFn_StaticNameKey_Key           = 0x0046E600;
constexpr uintptr_t kFn_Dict_GetBool                = 0x005663B0;
constexpr uintptr_t kFn_Dict_GetAsciiString         = 0x00566510;
constexpr uintptr_t kFn_Dict_SetBool                = 0x005666C0;
constexpr uintptr_t kFn_Player_GetRelationship      = 0x0044B680;
constexpr uintptr_t kFn_Player_IsLocalPlayer        = 0x0044E190;
constexpr uintptr_t kFn_Player_AddSkillPoints       = 0x0044F3B0;
constexpr uintptr_t kFn_PlayerList_GetNthPlayer     = 0x004547D0;
constexpr uintptr_t kFn_PlayerList_FindByNameKey    = 0x004547F0;
constexpr uintptr_t kFn_NetGameCmd_ConstructMsg     = 0x005B3A30;
constexpr uintptr_t kFn_NetCmd_PlayerLeft           = 0x0046EF30;
constexpr uintptr_t kFn_NetCommandMsg_GetPlayerID   = 0x00787C10;
constexpr uintptr_t kFn_GameState_SaveGame          = 0x00483A40;
constexpr uintptr_t kFn_GameState_LoadGame          = 0x00483E90;
constexpr uintptr_t kFn_CampaignMgr_GotoNextMission = 0x00515050;
constexpr uintptr_t kFn_CampaignMgr_SetCampMission  = 0x00515070;
constexpr uintptr_t kFn_ConnMgr_ZeroFrames          = 0x005AD0C0;
constexpr uintptr_t kFn_ConnMgr_DestroyFrames       = 0x005AD0F0;
constexpr uintptr_t kFn_ConnMgr_SendLocalMsg        = 0x005AF450;
constexpr uintptr_t kFn_VictoryConditions_Update    = 0x00488550;
constexpr uintptr_t kFn_GameLogic_StartNewGame      = 0x00491880;
constexpr uintptr_t kFn_GameLogic_ClearGameData     = 0x005C7A40;
constexpr uintptr_t kFn_GameLogic_ProcessCmdList    = 0x00494750;
constexpr uintptr_t kFn_GameLogic_Dispatch          = 0x005C7CC0;
constexpr uintptr_t kFn_SidesList_PrepareMP         = 0x004C23D0;
constexpr uintptr_t kFn_SidesList_AddSide           = 0x004C2CF0;
constexpr uintptr_t kFn_SidesList_AddTeam           = 0x004C2D80;
constexpr uintptr_t kFn_SidesList_ValidateSides     = 0x004C3270;
constexpr uintptr_t kFn_ScriptActions_DoVictory     = 0x00523870;
constexpr uintptr_t kFn_ScriptActions_DoDefeat      = 0x00523970;
constexpr uintptr_t kFn_ThingTemplate_CalcTime      = 0x0049C5A0;
constexpr uintptr_t kFn_ThingTemplate_CalcCost      = 0x0049C5C0;
constexpr uintptr_t kFn_ActiveBody_AttemptDamage    = 0x00638A40;
constexpr uintptr_t kFn_AI_DestroyGroup             = 0x00498DD0;
constexpr uintptr_t kFn_GameEngine_Update           = 0x0040B5C0;
constexpr uintptr_t kFn_GameLogic_Update            = 0x00494BE0;
constexpr uintptr_t kFn_DX8_ResetDevice             = 0x00788FE0;
constexpr uintptr_t kFn_DX8_EndScene                = 0x0078AA80;

// Vtable byte offsets
constexpr uintptr_t kVtblOff_View_ScrollBy          = 0x54;
constexpr uintptr_t kVtblOff_InGameUI_SetScrolling  = 0x7C;
constexpr uintptr_t kVtblOff_InGameUI_SetScrollAmt  = 0x8C;

// Mid-function patch sites inside GameLogic::startNewGame (0x00491880)
constexpr uintptr_t kPatch_StartNewGame_PrepareMP   = 0x00492295; // call 0x4c23d0
constexpr uintptr_t kPatch_StartNewGame_MPScripts_J = 0x00492BD1; // 0F 8E A1 01 00 00 (jle 0x492d78)
constexpr uintptr_t kPatch_Dispatch_CRC_Start       = 0x005CA04E; // case MSG_LOGIC_CRC

// IAT entries in Generals.exe
constexpr uintptr_t kIAT_DirectInput8Create         = 0x00896068;
constexpr uintptr_t kIAT_SHGetSpecialFolderPathA    = 0x008964AC;
constexpr uintptr_t kIAT_GetCursorPos               = 0x008964B8;
constexpr uintptr_t kIAT_IsIconic                   = 0x008964DC;
constexpr uintptr_t kIAT_SetForegroundWindow        = 0x00896528;
constexpr uintptr_t kIAT_ClipCursor                 = 0x00896538;
constexpr uintptr_t kIAT_WS_sendto                  = 0x00896580;
constexpr uintptr_t kIAT_WS_ioctlsocket             = 0x00896588;
constexpr uintptr_t kIAT_WS_bind                    = 0x00896590;
constexpr uintptr_t kIAT_WS_select                  = 0x00896594;
constexpr uintptr_t kIAT_WS_recv                    = 0x0089659C;
constexpr uintptr_t kIAT_WS_recvfrom                = 0x008965B0;
constexpr uintptr_t kIAT_WS_gethostbyname           = 0x008965B4;
constexpr uintptr_t kIAT_WS_send                    = 0x008965C0;
constexpr uintptr_t kIAT_WS_closesocket             = 0x008965C4;
constexpr uintptr_t kIAT_WS_socket                  = 0x008965D4;
constexpr uintptr_t kIAT_WS_gethostname             = 0x008965E0;
constexpr uintptr_t kIAT_Direct3DCreate8            = 0x00896618;

} // namespace gen108
