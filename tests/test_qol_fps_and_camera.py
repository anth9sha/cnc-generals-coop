import math
import re
import time
from conftest import launch_instance, prep_instance, read_log, terminate_all

# Skirmish auto-click sequence (Russian 800x600 UI):
# MainMenu -> Singleplayer (634,134) -> Skirmish (644,294) -> Start (181,527)
SKIRMISH_CLICKS = "2500:634,134;4200:644,294;6800:181,527"


def _parse_pos(txt: str, label: str):
    m = re.search(rf"TestCamera: {label} pos=\(([-\d.]+), ([-\d.]+), ([-\d.]+)\)", txt)
    assert m, f"Missing {label} in log:\n{txt[-1500:]}"
    return float(m.group(1)), float(m.group(2)), float(m.group(3))


def test_60fps_render_30hz_logic_and_rmb_mmb_camera_pan():
    """Verify:
    1) Render loop runs smoothly at ~60 FPS (not capped at 25/30 FPS)
    2) GameLogic simulation stays at normal 1.0x speed (~30 Hz), not 2x
    3) Holding & dragging RMB with UseAlternateMouse=yes pans TheTacticalView smoothly
    4) Holding & dragging MMB pans TheTacticalView smoothly
    """
    home, log_path = prep_instance("qol_fps_cam")
    proc = launch_instance(
        home=home,
        log_path=log_path,
        auto_clicks=SKIRMISH_CLICKS,
        map_path=r"Maps\Twilight Flame\Twilight Flame.map",
        extra_env={
            "GENERALS_COOP_NET_MODE": "0",
            "GENERALS_COOP_TARGET_FPS": "60",
            "GENERALS_COOP_TEST_FPS": "1",
            "GENERALS_COOP_TEST_CAMERA": "1",
        },
    )
    try:
        deadline = time.time() + 35.0
        while time.time() < deadline:
            txt = read_log(log_path)
            if "TestCamera: MMB_END" in txt:
                time.sleep(2.5)  # Collect a couple more FPS telemetry windows in gameplay
                break
            assert proc.poll() is None, f"Process exited prematurely:\n{txt[-1500:]}"
            time.sleep(0.5)
    finally:
        terminate_all([proc])

    txt = read_log(log_path)
    assert "TestCamera: MMB_END" in txt, f"Camera test sequence did not finish:\n{txt[-2000:]}"

    # 1. Verify camera actually moved during BOTH RMB drag (with UseAlternateMouse=1) and MMB drag
    rx0, ry0, _ = _parse_pos(txt, "RMB_START")
    rx1, ry1, _ = _parse_pos(txt, "RMB_END")
    rmb_dist = math.hypot(rx1 - rx0, ry1 - ry0)

    mx0, my0, _ = _parse_pos(txt, "MMB_START")
    mx1, my1, _ = _parse_pos(txt, "MMB_END")
    mmb_dist = math.hypot(mx1 - mx0, my1 - my0)

    assert rmb_dist > 5.0, f"RMB drag did not move camera enough: start=({rx0},{ry0}) end=({rx1},{ry1}) dist={rmb_dist}"
    assert mmb_dist > 5.0, f"MMB drag did not move camera enough: start=({mx0},{my0}) end=({mx1},{my1}) dist={mmb_dist}"

    # 2. Verify in-game telemetry shows ~60 FPS real GPU Present() AND ~30 Hz real glFrame advancement (normal 1.0x speed)
    samples = re.findall(
        r"CoopQoL: Telemetry presentFps=([\d.]+) renderFps=([\d.]+) logicHz=([\d.]+) targetFps=(\d+) glFrame=(\d+)",
        txt,
    )
    ingame = [(float(p), float(r), float(l), int(t), int(f)) for p, r, l, t, f in samples if int(f) >= 20]
    assert len(ingame) >= 2, f"Not enough in-game FPS telemetry samples found:\n{txt[-2000:]}"

    max_present = max(p for p, _, _, _, _ in ingame)
    median_logic = sorted(l for _, _, l, _, _ in ingame)[len(ingame) // 2]
    # Verify actual glFrame delta per ~1s sample is ~30 (not 60!)
    frame_deltas = [ingame[i][4] - ingame[i - 1][4] for i in range(1, len(ingame))]
    median_fdelta = sorted(frame_deltas)[len(frame_deltas) // 2]

    assert max_present >= 52.0, f"Expected >=52 real Present() FPS, got samples={ingame}"
    assert 24.0 <= median_logic <= 35.0, f"Expected ~30 Hz logicHz, got samples={ingame}"
    assert 24 <= median_fdelta <= 36, f"Expected ~30 glFrame/sec (normal 1.0x speed), got deltas={frame_deltas} samples={ingame}"
