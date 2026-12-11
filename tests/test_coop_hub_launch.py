import re
import time
from conftest import launch_instance, prep_instance, read_log, terminate_all


def _extract_crcs(log_text: str) -> dict[int, str]:
    out = {}
    for m in re.finditer(r"CRC sync OK @frame=(\d+).*?\[([^\]]+)\]", log_text):
        out[int(m.group(1))] = m.group(2)
    return out


def test_1click_coop_hub_seamless_launch_and_combat_scaling():
    """Verify the full modern Co-op Hub 1-click flow with ZERO manual LAN menu clicks:
    - Host creates LAN Co-op Hub lobby (broadcasts LobbyBeacon)
    - Guest discovers Host lobby automatically, joins squad, receives Host's Hardcore (+20% combat durability) config
    - Host clicks 'Start Game' -> both clients seamlessly drive native GameWindow* controls into the match
    - Both clients boot Maps\\USA02\\USA02.map with combat=+20% ActiveBody damage scaling and match CRC bit-for-bit!
    """
    peers = "127.0.0.10,127.0.0.11"
    h1, l1 = prep_instance("hub_p1", "127.0.0.10", "HostHub")
    h2, l2 = prep_instance("hub_p2", "127.0.0.11", "GuestHub")

    # Notice auto_clicks="" — ZERO hardcoded UI clicks! CoopLauncher drives everything via GameWindow*!
    p1 = launch_instance(
        h1,
        l1,
        auto_clicks="",
        map_path=r"Maps\USA02\USA02.map",
        local_ip="127.0.0.10",
        peers=peers,
        extra_env={
            "GENERALS_COOP_TEST_HUB_LAUNCH": "1",
            "GENERALS_COOP_AI_PRESET": "2",  # Hardcore (+20% combat durability)
            "GENERALS_COOP_DIFF": "2",
            "GENERALS_COOP_PLAYER_NAME": "HostHub",
        },
    )
    time.sleep(0.4)
    p2 = launch_instance(
        h2,
        l2,
        auto_clicks="",
        map_path=r"Maps\USA01\USA01.map",  # Guest starts on different map — must auto-sync USA02 from Host!
        local_ip="127.0.0.11",
        peers=peers,
        extra_env={
            "GENERALS_COOP_TEST_HUB_LAUNCH": "1",
            "GENERALS_COOP_AI_PRESET": "1",
            "GENERALS_COOP_DIFF": "1",
            "GENERALS_COOP_PLAYER_NAME": "GuestHub",
        },
    )

    time.sleep(52)
    alive1, alive2 = p1.poll() is None, p2.poll() is None
    terminate_all([p1, p2])

    t1, t2 = read_log(l1), read_log(l2)
    assert alive1 and alive2, f"Process died early: alive1={alive1} alive2={alive2}"
    assert "Created LAN/Radmin co-op lobby" in t1
    assert "Joining LAN/Radmin co-op lobby" in t2
    assert "Guest 'GuestHub'" in t1 and "joined Co-op Hub squad" in t1
    assert "Synced config from Host" in t2 and "Maps\\USA02\\USA02.map" in t2
    assert "Seamless launch completed" in t1, f"Host did not finish seamless launch:\n{t1[-1500:]}"
    assert "Seamless launch completed" in t2, f"Guest did not finish seamless launch:\n{t2[-1500:]}"
    assert "combat=+20%" in t1 and "combat=+20%" in t2
    assert "SYNC ERROR DETECTED" not in t1 and "SYNC ERROR DETECTED" not in t2

    c1, c2 = _extract_crcs(t1), _extract_crcs(t2)
    shared = sorted(set(c1.keys()) & set(c2.keys()))
    assert len(shared) >= 2, f"Expected >=2 synced CRC frames after seamless hub launch: c1={c1}, c2={c2}"
    for f in shared:
        assert c1[f] == c2[f], f"CRC mismatch at frame {f}: {c1[f]} vs {c2[f]}"
