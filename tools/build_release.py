"""Package a friend-friendly drop-in release archive GeneralsCoop-v1.0.zip.

Contains everything a friend needs — just unzip into the folder with Generals.exe:
  - dinput8.dll        (co-op proxy mod)
  - steam_api.dll      (x86 Steam Spacewar AppID 480 relay bridge)
  - steam_appid.txt    (480)
  - coop_config.ini    (balanced default config)
  - Удалить_Кооп.bat   (1-click full uninstall back to vanilla)
  - ЧИТАЙ_МЕНЯ.txt     (quick 5-line Russian/English cheat sheet)
"""

import argparse
import os
import zipfile

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD_NATIVE_EXE = r"F:\CCGenerals\_coop_work\GeneralsGameCode\build\mingw32\Generals\GeneralsCoop.exe"
BUILD_LAUNCHER = os.path.join(REPO_ROOT, "build", "GeneralsCoopLauncher.exe")
D3D8TO9_DLL = r"F:\CCGenerals\_tools\d3d8to9\d3d8.dll"
WEBVIEW2_DLL = r"F:\CCGenerals\_tools\webview2\build\native\x86\WebView2Loader.dll"
COOP_WND = os.path.join(REPO_ROOT, "assets", "Window", "Menus", "CoopLobbyMenu.wnd")
MINGW_BIN = r"F:\CCGenerals\_tools\mingw32\bin"
STEAM_DLL = r"F:\CCGenerals\_tools\steamworks\Windows-x86\steam_api.dll"
DEFAULT_OUT = r"F:\CCGenerals\_coop_work\release\GeneralsCoop-v1.0.zip"

DEFAULT_INI = """[coop]
enabled=1
; 0 = LAN / Radmin VPN, 1 = Steam Spacewar (AppID 480)
net_mode=1
; 0 = Easy, 1 = Normal, 2 = Hard
difficulty=1
play_briefings=1
campaign=USA
mission=Mission01
map=Maps\\USA01\\USA01.map

[ai]
; 0 = Classic, 1 = Coop-Balanced, 2 = Hardcore, 3 = Coop-Tough, 4 = Custom
preset=1
auto_scale_players=1
wave_tier=1
prod_tier=1
econ_tier=1
combat_bonus_pct=0

[qol]
; 60 FPS render + 30Hz logic (1.0x exact game speed)
target_fps=60
logic_hz=30
; Smooth RMB/MMB camera drag panning
camera_drag_pan=1
; True borderless fullscreen (D3D9 + Shift+Tab Steam Overlay + 0 Alt+Tab crashes)
borderless_fullscreen=1
"""

UNINSTALL_BAT = """@echo off
chcp 65001 >nul
echo Removing C&C Generals Campaign Co-op files...
if exist "GeneralsCoop.exe" del /f /q "GeneralsCoop.exe"
if exist "GeneralsCoopLauncher.exe" del /f /q "GeneralsCoopLauncher.exe"
if exist "GeneralsCoopLauncher.exe.old" del /f /q "GeneralsCoopLauncher.exe.old"
if exist "dinput8.dll" del /f /q "dinput8.dll"
if exist "d3d8.dll" del /f /q "d3d8.dll"
if exist "d3d8.dll.bak" ren "d3d8.dll.bak" "d3d8.dll"
if exist "libgcc_s_dw2-1.dll" del /f /q "libgcc_s_dw2-1.dll"
if exist "libwinpthread-1.dll" del /f /q "libwinpthread-1.dll"
if exist "libstdc++-6.dll" del /f /q "libstdc++-6.dll"
if exist "steam_api.dll" del /f /q "steam_api.dll"
if exist "steam_appid.txt" del /f /q "steam_appid.txt"
if exist "coop_config.ini" del /f /q "coop_config.ini"
if exist "coop_native.log" del /f /q "coop_native.log"
if exist "coop_version.txt" del /f /q "coop_version.txt"
echo Done! Game restored to vanilla state.
pause
"""

README_TXT = """============================================================
  C&C: GENERALS v1.08 — CAMPAIGN CO-OP (2–4 PLAYERS)
============================================================

УСТАНОВКА (30 секунд):
1. Распакуй ВСЕ файлы из этого архива в папку с Generals.exe
   (где лежат Generals.exe, Maps.big, INI.big).
2. Запускай игру через GeneralsCoopLauncher.exe (он сам проверит
   обновления с GitHub и запустит Generals.exe).
3. В главном меню под «ВЫХОД ИЗ ИГРЫ» появится кнопка «КООП КАМПАНИЯ».

КАК ИГРАТЬ С ДРУЗЬЯМИ:
- Через Steam (без VPN/Hamachi):
  Запустите Steam у всех -> «КООП КАМПАНИЯ» -> выберите «STEAM 480» ->
  Хост жмёт «СОЗДАТЬ ЛОББИ» и «ПРИГЛАСИТЬ ДРУГА» (или «КОПИРОВАТЬ ID»,
  друг жмёт «ВОЙТИ ПО ID») -> Хост выбирает миссию/сложность и жмёт
  «НОВАЯ ИГРА» или «ПРОДОЛЖИТЬ».
- Через LAN / Radmin VPN:
  Объединитесь в сети Radmin VPN -> «КООП КАМПАНИЯ» -> «LAN / RADMIN» ->
  Хост жмёт «СОЗДАТЬ КОМНАТУ» -> друзья сразу видят комнату и жмут «ВОЙТИ» ->
  Хост жмёт «НОВАЯ ИГРА» или «ПРОДОЛЖИТЬ».

ГОРЯЧИЕ КЛАВИШИ В МАТЧЕ:
  F9        — открыть/закрыть меню кооператива
  Ctrl + F5 — сохранить кооп-партию (Хост)
  Ctrl + F9 — синхронно загрузить кооп-сохранение всем игрокам (Хост)
  Esc/Space — пропустить видео-брифинг миссии
  F10       — скрыть/показать бейдж в углу

УДАЛЕНИЕ:
  Запусти «Удалить_Кооп.bat» в папке с игрой — игра вернётся в оригинал.

ВАЖНО (ЕСЛИ УСТАНОВЛЕН GENTOOL / GENPATCHER):
  Если в папке с игрой лежит файл d3d8.dll (GenTool) и при запуске
  появляется чёрный экран — временно переименуй d3d8.dll в d3d8.dll.bak.
  Наш мод сам включает безрамочный фуллскрин, 60 FPS и плавную камеру ПКМ/СКМ!
"""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=DEFAULT_OUT, help="Output ZIP file path")
    args = ap.parse_args()

    if not os.path.isfile(BUILD_NATIVE_EXE):
        raise SystemExit(f"Missing {BUILD_NATIVE_EXE} — build GeneralsCoop.exe first!")
    if not os.path.isfile(STEAM_DLL):
        raise SystemExit(f"Missing {STEAM_DLL}")

    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with zipfile.ZipFile(args.out, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        zf.write(BUILD_NATIVE_EXE, "GeneralsCoop.exe")
        if os.path.isfile(BUILD_LAUNCHER):
            zf.write(BUILD_LAUNCHER, "GeneralsCoopLauncher.exe")
        if os.path.isfile(WEBVIEW2_DLL):
            zf.write(WEBVIEW2_DLL, "WebView2Loader.dll")
        if os.path.isfile(COOP_WND):
            zf.write(COOP_WND, "Window/Menus/CoopLobbyMenu.wnd")
        if os.path.isfile(D3D8TO9_DLL):
            zf.write(D3D8TO9_DLL, "d3d8.dll")
        for rt in ("libgcc_s_dw2-1.dll", "libwinpthread-1.dll", "libstdc++-6.dll"):
            p = os.path.join(MINGW_BIN, rt)
            if os.path.isfile(p):
                zf.write(p, rt)
        zf.write(STEAM_DLL, "steam_api.dll")
        zf.writestr("steam_appid.txt", "480\n")
        zf.writestr("coop_config.ini", DEFAULT_INI)
        zf.writestr("Удалить_Кооп.bat", UNINSTALL_BAT.encode("utf-8"))
        zf.writestr("ЧИТАЙ_МЕНЯ.txt", README_TXT.encode("utf-8"))

    sz = os.path.getsize(args.out)
    print(f"Built release archive: {args.out} ({sz:,} bytes)")


if __name__ == "__main__":
    main()
