"""One-click installer & uninstaller for C&C Generals Co-op Campaign mod.

Usage:
  python tools/install_coop.py --target "F:\\CCGenerals\\Command and Conquer Generals"
  python tools/install_coop.py --target "F:\\CCGenerals\\Command and Conquer Generals" --uninstall
"""

import argparse
import hashlib
import os
import shutil
import sys

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD_DLL = os.path.join(REPO_ROOT, "build", "dinput8.dll")
STEAM_DLL = r"F:\CCGenerals\_tools\steamworks\Windows-x86\steam_api.dll"

SUPPORTED_EXES = {
    "1c96366ff6a99f40863f6bbcfa8bf7622e8df1f80a474201e0e95e37c6416255": "C&C Generals v1.08",
}

DEFAULT_INI = """[coop]
enabled=1
; net_mode: 0 = LAN / Radmin VPN, 1 = Steam Spacewar (AppID 480)
net_mode=1
; difficulty: 0 = Easy, 1 = Normal, 2 = Hard (Brutal)
difficulty=1
play_briefings=1
campaign=USA
mission=Mission01
map=Maps\\USA01\\USA01.map

[ai]
; preset: 0 = Classic, 1 = Coop-Balanced, 2 = Hardcore, 3 = Coop-Tough, 4 = Custom
preset=1
auto_scale_players=1
wave_tier=1
prod_tier=1
econ_tier=1
combat_bonus_pct=0
"""


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def install(target_dir: str, with_steam: bool):
    exe = os.path.join(target_dir, "Generals.exe")
    if not os.path.isfile(exe):
        sys.exit(f"ERROR: Generals.exe not found in {target_dir}")
    if not os.path.isfile(BUILD_DLL):
        sys.exit(f"ERROR: {BUILD_DLL} not found. Build the project first.")

    digest = sha256_file(exe)
    label = SUPPORTED_EXES.get(digest)
    if not label:
        print(f"WARNING: Unknown Generals.exe SHA-256 ({digest}). Mod hooks will remain inactive for safety.")
    else:
        print(f"Detected: {label} ({digest[:12]}...)")

    dst_dll = os.path.join(target_dir, "dinput8.dll")
    bak_dll = os.path.join(target_dir, "dinput8.dll.vanilla_bak")
    if os.path.isfile(dst_dll) and not os.path.isfile(bak_dll):
        shutil.copy2(dst_dll, bak_dll)
        print(f"Backed up existing dinput8.dll -> {bak_dll}")

    shutil.copy2(BUILD_DLL, dst_dll)
    print(f"Installed: {dst_dll}")

    ini_path = os.path.join(target_dir, "coop_config.ini")
    if not os.path.isfile(ini_path):
        with open(ini_path, "w", encoding="ascii") as f:
            f.write(DEFAULT_INI)
        print(f"Created default config: {ini_path}")

    if with_steam and os.path.isfile(STEAM_DLL):
        shutil.copy2(STEAM_DLL, os.path.join(target_dir, "steam_api.dll"))
        with open(os.path.join(target_dir, "steam_appid.txt"), "w", encoding="ascii") as f:
            f.write("480\n")
        print("Installed Steam Spacewar bridge (steam_api.dll + steam_appid.txt=480)")

    print("\nDone! Launch Generals.exe and press F9 to open the Co-op Campaign menu.")


def uninstall(target_dir: str):
    dst_dll = os.path.join(target_dir, "dinput8.dll")
    bak_dll = os.path.join(target_dir, "dinput8.dll.vanilla_bak")
    if os.path.isfile(dst_dll):
        os.remove(dst_dll)
        print(f"Removed: {dst_dll}")
    if os.path.isfile(bak_dll):
        shutil.move(bak_dll, dst_dll)
        print(f"Restored backup: {dst_dll}")
    for extra in ("steam_api.dll", "steam_appid.txt", "coop_config.ini"):
        p = os.path.join(target_dir, extra)
        if os.path.isfile(p):
            os.remove(p)
            print(f"Removed: {p}")
    print("\nUninstalled cleanly.")


def main():
    ap = argparse.ArgumentParser(description="Install/uninstall C&C Generals Co-op Campaign mod")
    ap.add_argument("--target", required=True, help="Path to C&C Generals installation folder")
    ap.add_argument("--uninstall", action="store_true", help="Remove mod files and restore backups")
    ap.add_argument("--no-steam", action="store_true", help="Skip installing steam_api.dll / steam_appid.txt")
    args = ap.parse_args()

    if args.uninstall:
        uninstall(args.target)
    else:
        install(args.target, with_steam=not args.no_steam)


if __name__ == "__main__":
    main()
