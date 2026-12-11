import os
import subprocess
import time

SANDBOX_DIR = r"F:\CCGenerals\_coop_work\testinstall\generals"
SANDBOX_EXE = os.path.join(SANDBOX_DIR, "Generals.exe")
QA_LOCAL_ROOT = r"F:\CCGenerals\_coop_work\local\qa_runs"

ALL_22_MISSIONS = [
    ("TRAINING", "Mission01", r"Maps\Training01\Training01.map"),
    ("USA", "Mission01", r"Maps\USA01\USA01.map"),
    ("USA", "Mission02", r"Maps\USA02\USA02.map"),
    ("USA", "Mission03", r"Maps\USA03\USA03.map"),
    ("USA", "Mission04", r"Maps\USA04\USA04.map"),
    ("USA", "Mission05", r"Maps\USA06\USA06.map"),
    ("USA", "Mission06", r"Maps\USA07\USA07.map"),
    ("USA", "Mission07", r"Maps\USA08\USA08.map"),
    ("GLA", "Mission01", r"Maps\GLA01\GLA01.map"),
    ("GLA", "Mission02", r"Maps\GLA02\GLA02.map"),
    ("GLA", "Mission04", r"Maps\GLA04\GLA04.map"),
    ("GLA", "Mission05", r"Maps\GLA05\GLA05.map"),
    ("GLA", "Mission06", r"Maps\GLA06\GLA06.map"),
    ("GLA", "Mission07", r"Maps\GLA07\GLA07.map"),
    ("GLA", "Mission08", r"Maps\GLA08\GLA08.map"),
    ("China", "Mission01", r"Maps\CHI01\CHI01.map"),
    ("China", "Mission02", r"Maps\CHI02\CHI02.map"),
    ("China", "Mission03", r"Maps\CHI03\CHI03.map"),
    ("China", "Mission04", r"Maps\CHI04\CHI04.map"),
    ("China", "Mission05", r"Maps\CHI05\CHI05.map"),
    ("China", "Mission06", r"Maps\CHI06\CHI06.map"),
    ("China", "Mission07", r"Maps\CHI07\CHI07.map"),
]


def encode_ea_unicode(name: str) -> str:
    return "".join(f"{ch}_00" for ch in name)


def prep_instance(tag: str, ip: str | None = None, player_name: str = "Player1"):
    home = os.path.join(QA_LOCAL_ROOT, f"home_{tag}")
    udata = os.path.join(home, "Command and Conquer Generals Data")
    os.makedirs(udata, exist_ok=True)
    opts = [
        "Resolution = 800 600",
        "Windowed = yes",
        "MusicVolume = 0",
        "SFXVolume = 0",
        "VoiceVolume = 0",
        "StaticGameLOD = Low",
        "IdealStaticGameLOD = Low",
    ]
    if ip:
        opts.append(f"GameSpyIPAddress = {ip}")
        opts.append(f"IPAddress = {ip}")
    with open(os.path.join(udata, "Options.ini"), "w", encoding="ascii") as f:
        f.write("\n".join(opts) + "\n")
    with open(os.path.join(udata, "Network.ini"), "w", encoding="ascii") as f:
        f.write(
            "Color = -1\n"
            "Map = maps_5Ctwilight_20flame_5Ctwilight_20flame_2Emap\n"
            "PlayerTemplate = -1\n"
            f"UserName = {encode_ea_unicode(player_name)}\n"
        )
    log_path = os.path.join(home, "coop.log")
    if os.path.exists(log_path):
        os.remove(log_path)
    sav_path = os.path.join(udata, "Save", "coop_sync.sav")
    if os.path.exists(sav_path):
        os.remove(sav_path)
    return home, log_path


def launch_instance(
    home: str,
    log_path: str,
    auto_clicks: str,
    map_path: str | None = None,
    local_ip: str | None = None,
    peers: str | None = None,
    extra_env: dict[str, str] | None = None,
):
    env = os.environ.copy()
    env["GENERALS_COOP_HOME"] = home
    env["GENERALS_COOP_HEADLESS"] = "1"
    env["GENERALS_COOP_LOG"] = log_path
    env["GENERALS_COOP_AUTO_CLICKS"] = auto_clicks
    env["GENERALS_COOP_ENABLED"] = "1"
    if map_path:
        env["GENERALS_COOP_MAP"] = map_path
    if local_ip:
        env["GENERALS_COOP_LOCAL_IP"] = local_ip
    if peers:
        env["GENERALS_COOP_PEERS"] = peers
    if extra_env:
        env.update(extra_env)
    return subprocess.Popen(
        [
            SANDBOX_EXE,
            "-win",
            "-xres",
            "800",
            "-yres",
            "600",
            "-noshellmap",
            "-noaudio",
            "-quickstart",
        ],
        cwd=SANDBOX_DIR,
        env=env,
    )


def terminate_all(procs):
    for p in procs:
        if p.poll() is None:
            p.terminate()
    for p in procs:
        try:
            p.wait(timeout=3)
        except subprocess.TimeoutExpired:
            p.kill()


def read_log(log_path: str) -> str:
    if not os.path.exists(log_path):
        return ""
    with open(log_path, "r", encoding="utf-8", errors="replace") as f:
        return f.read()
