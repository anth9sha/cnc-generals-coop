; Command & Conquer: Generals — Co-op Mod Installer (Inno Setup 6)
#define MyAppName "C&C Generals Co-op Mod"
#define MyShortcutName "Generals Co-op Mod"
#define MyAppVersion "1.0.3"
#define MyAppPublisher "anth9sha"
#define MyAppURL "https://github.com/anth9sha/cnc-generals-coop"
#define MyAppExeName "GeneralsCoopLauncher.exe"

[Setup]
AppId={{7E8E6F2D-4C2B-4B98-A8D1-5C6D4F8E2A19}
AppName={#MyAppName}
AppVersion={#MyAppVersion}
AppPublisher={#MyAppPublisher}
AppPublisherURL={#MyAppURL}
AppSupportURL={#MyAppURL}
DefaultDirName={code:GetDetectedGeneralsDir}
DirExistsWarning=no
DisableProgramGroupPage=yes
OutputDir=F:\CCGenerals\_coop_work\generals-coop\dist_installer
OutputBaseFilename=GeneralsCoopSetup-v1.0.3
SetupIconFile=F:\CCGenerals\_coop_work\generals-coop\assets\brand\generals_coop.ico
UninstallDisplayIcon={app}\{#MyAppExeName}
Compression=lzma2/max
SolidCompression=yes
WizardStyle=modern
PrivilegesRequired=admin
CloseApplications=yes
ArchitecturesAllowed=x86compatible x64compatible

[Languages]
Name: "russian"; MessagesFile: "compiler:Languages\Russian.isl"
Name: "english"; MessagesFile: "compiler:Default.isl"

[Tasks]
Name: "desktopicon"; Description: "Создать ярлык на Рабочем столе"; GroupDescription: "Ярлыки:"
Name: "startmenuicon"; Description: "Создать ярлык в меню «Пуск»"; GroupDescription: "Ярлыки:"

[Dirs]
Name: "{app}"; Permissions: users-modify
Name: "{app}\Window\Menus"; Permissions: users-modify

[Files]
Source: "F:\CCGenerals\_coop_work\generals-coop\build\GeneralsCoopLauncher.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\_tools\webview2\build\native\x86\WebView2Loader.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\_coop_work\GeneralsGameCode\build\mingw32\Generals\GeneralsCoop.exe"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\Command and Conquer Generals\d3d8.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\Command and Conquer Generals\steam_api.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\Command and Conquer Generals\steam_appid.txt"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\Command and Conquer Generals\libgcc_s_dw2-1.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\Command and Conquer Generals\libwinpthread-1.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\Command and Conquer Generals\libstdc++-6.dll"; DestDir: "{app}"; Flags: ignoreversion
Source: "F:\CCGenerals\Command and Conquer Generals\Window\Menus\CoopLobbyMenu.wnd"; DestDir: "{app}\Window\Menus"; Flags: ignoreversion

[Icons]
Name: "{autoprograms}\{#MyShortcutName}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppExeName}"; Tasks: startmenuicon
Name: "{autodesktop}\{#MyShortcutName}"; Filename: "{app}\{#MyAppExeName}"; WorkingDir: "{app}"; IconFilename: "{app}\{#MyAppExeName}"; Tasks: desktopicon

[Run]
Filename: "{app}\{#MyAppExeName}"; Description: "Запустить лаунчер {#MyAppName}"; Flags: nowait postinstall skipifsilent

[Code]
function CheckGeneralsDir(const Dir: string): Boolean;
begin
  Result := FileExists(AddBackslash(Dir) + 'Generals.exe');
end;

function GetDetectedGeneralsDir(Param: string): string;
var
  RegDir: string;
  Drives: array[0..8] of string;
  SubPaths: array[0..7] of string;
  I, J: Integer;
  Candidate: string;
begin
  // 1. Check EA / Origin / Steam Registry keys
  if RegQueryStringValue(HKLM32, 'SOFTWARE\EA Games\Generals', 'InstallPath', RegDir) and CheckGeneralsDir(RegDir) then
  begin
    Result := RemoveBackslashUnlessRoot(RegDir);
    Exit;
  end;
  if RegQueryStringValue(HKLM32, 'SOFTWARE\Electronic Arts\EA Games\Generals', 'InstallPath', RegDir) and CheckGeneralsDir(RegDir) then
  begin
    Result := RemoveBackslashUnlessRoot(RegDir);
    Exit;
  end;

  // 2. Scan common paths across drives C..K
  Drives[0] := 'C:'; Drives[1] := 'D:'; Drives[2] := 'E:';
  Drives[3] := 'F:'; Drives[4] := 'G:'; Drives[5] := 'H:';
  Drives[6] := 'I:'; Drives[7] := 'J:'; Drives[8] := 'K:';

  SubPaths[0] := '\Program Files (x86)\Steam\steamapps\common\Command & Conquer Generals';
  SubPaths[1] := '\SteamLibrary\steamapps\common\Command & Conquer Generals';
  SubPaths[2] := '\Program Files (x86)\EA Games\Command & Conquer Generals';
  SubPaths[3] := '\Program Files\EA Games\Command & Conquer Generals';
  SubPaths[4] := '\Games\Command and Conquer Generals';
  SubPaths[5] := '\CCGenerals\Command and Conquer Generals';
  SubPaths[6] := '\Command and Conquer Generals';
  SubPaths[7] := '\Games\Command & Conquer Generals';

  for I := 0 to 8 do
  begin
    for J := 0 to 7 do
    begin
      Candidate := Drives[I] + SubPaths[J];
      if CheckGeneralsDir(Candidate) then
      begin
        Result := Candidate;
        Exit;
      end;
    end;
  end;

  Result := ExpandConstant('{pf}\EA Games\Command & Conquer Generals');
end;

function NextButtonClick(CurPageID: Integer): Boolean;
begin
  Result := True;
  if CurPageID = wpSelectDir then
  begin
    if not CheckGeneralsDir(WizardDirValue) then
    begin
      if MsgBox('В выбранной папке не найден файл Generals.exe.' + #13#10 +
                'Убедитесь, что выбрана корневая папка игры Command & Conquer: Generals.' + #13#10#13#10 +
                'Всё равно продолжить установку в эту папку?',
                mbConfirmation, MB_YESNO) = IDNO then
      begin
        Result := False;
      end;
    end;
  end;
end;
