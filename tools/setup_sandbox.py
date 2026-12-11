"""Backup original C&C Generals user data and create an isolated hardlink sandbox."""
import argparse
import hashlib
import os
import shutil
import sys

SRC_GAME = r"F:\CCGenerals\Command and Conquer Generals"
BACKUP_ROOT = r"F:\CCGenerals\_coop_work\backup"
SANDBOX_DIR = r"F:\CCGenerals\_coop_work\testinstall\generals"
EXPECTED_EXE_SHA256 = "1c96366ff6a99f40863f6bbcfa8bf7622e8df1f80a474201e0e95e37c6416255"

HARDLINK_EXTS = {".big", ".bik"}


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest().lower()


def get_documents_dir() -> str:
    import ctypes
    from ctypes import wintypes

    buf = ctypes.create_unicode_buffer(wintypes.MAX_PATH)
    # CSIDL_PERSONAL = 5
    ctypes.windll.shell32.SHGetFolderPathW(None, 5, None, 0, buf)
    return os.path.join(buf.value, "Command and Conquer Generals Data")


def backup_userdata(force: bool = False) -> None:
    user_data = get_documents_dir()
    dest = os.path.join(BACKUP_ROOT, "userdata_initial")
    if os.path.exists(dest) and not force:
        print(f"[backup] UserData backup already exists at {dest}")
    elif os.path.exists(user_data):
        if os.path.exists(dest):
            shutil.rmtree(dest)
        shutil.copytree(user_data, dest)
        print(f"[backup] Copied UserData ({user_data}) -> {dest}")
    else:
        print(f"[backup] UserData not found at {user_data}, skipping")

    orig_backup = os.path.join(BACKUP_ROOT, "game_originals")
    os.makedirs(orig_backup, exist_ok=True)
    for fn in ("Generals.exe", "Game.dat", "d3d8.dll", "d3d8.cfg"):
        src = os.path.join(SRC_GAME, fn)
        dst = os.path.join(orig_backup, fn)
        if os.path.exists(src) and (force or not os.path.exists(dst)):
            shutil.copy2(src, dst)
    exe_hash = sha256_file(os.path.join(SRC_GAME, "Generals.exe"))
    assert exe_hash == EXPECTED_EXE_SHA256, f"Unexpected Generals.exe SHA256: {exe_hash}"
    print(f"[backup] Verified original Generals.exe SHA-256: {exe_hash}")


def create_sandbox(clean: bool = False) -> None:
    if clean and os.path.exists(SANDBOX_DIR):
        shutil.rmtree(SANDBOX_DIR)
    os.makedirs(SANDBOX_DIR, exist_ok=True)

    linked = 0
    copied = 0
    for root, dirs, files in os.walk(SRC_GAME):
        rel = os.path.relpath(root, SRC_GAME)
        dst_root = SANDBOX_DIR if rel == "." else os.path.join(SANDBOX_DIR, rel)
        os.makedirs(dst_root, exist_ok=True)
        for fn in files:
            src_file = os.path.join(root, fn)
            dst_file = os.path.join(dst_root, fn)
            if os.path.exists(dst_file):
                continue
            ext = os.path.splitext(fn)[1].lower()
            if ext in HARDLINK_EXTS:
                os.link(src_file, dst_file)
                linked += 1
            else:
                shutil.copy2(src_file, dst_file)
                copied += 1
    print(f"[sandbox] Ready at {SANDBOX_DIR} (hardlinked={linked}, copied={copied})")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("--clean", action="store_true")
    p.add_argument("--force-backup", action="store_true")
    args = p.parse_args()
    backup_userdata(force=args.force_backup)
    create_sandbox(clean=args.clean)
