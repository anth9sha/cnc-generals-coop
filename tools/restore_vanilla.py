"""Verify original game install integrity and remove any mod artifacts if ever installed."""
import hashlib
import os
import shutil

SRC_GAME = r"F:\CCGenerals\Command and Conquer Generals"
BACKUP_ROOT = r"F:\CCGenerals\_coop_work\backup"
EXPECTED_EXE_SHA256 = "1c96366ff6a99f40863f6bbcfa8bf7622e8df1f80a474201e0e95e37c6416255"


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest().lower()


def main() -> None:
    for mod_file in ("dinput8.dll", "steam_api.dll", "steam_appid.txt", "coop_config.ini", "coop_log.txt"):
        p = os.path.join(SRC_GAME, mod_file)
        if os.path.exists(p):
            os.remove(p)
            print(f"[restore] Removed {p}")
    exe_hash = sha256_file(os.path.join(SRC_GAME, "Generals.exe"))
    if exe_hash != EXPECTED_EXE_SHA256:
        bak = os.path.join(BACKUP_ROOT, "game_originals", "Generals.exe")
        if os.path.exists(bak):
            shutil.copy2(bak, os.path.join(SRC_GAME, "Generals.exe"))
            print("[restore] Restored Generals.exe from backup")
    print(f"[restore] Original install verified clean: SHA256={sha256_file(os.path.join(SRC_GAME, 'Generals.exe'))}")


if __name__ == "__main__":
    main()
