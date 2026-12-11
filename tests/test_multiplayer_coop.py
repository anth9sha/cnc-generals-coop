import re
import time
from conftest import launch_instance, prep_instance, read_log, terminate_all


HOST_CLICKS = "2500:634,174;4200:644,173;6200:134,525;22000:181,527"
GUEST_CLICKS = "2500:634,174;4200:644,173;9500:350,141;11200:313,525;15500:181,527"
HOST_CLICKS_2P = "2500:634,174;4200:644,173;6200:134,525;17500:181,527"
GUEST_CLICKS_2P = "2500:634,174;4200:644,173;9000:350,141;10500:313,525;14000:181,527"


def _extract_crcs(log_text: str) -> dict[int, str]:
    out = {}
    for m in re.finditer(r"CRC sync OK @frame=(\d+).*?\[([^\]]+)\]", log_text):
        out[int(m.group(1))] = m.group(2)
    return out


def test_4_client_orders_and_selection_sync():
    """Verify 4 simultaneous players (Host + 3 Guests) join a LAN co-op campaign match,
    issue isolated CreateTeam/SelectTeam/DoMoveTo orders on the shared faction,
    and maintain bit-identical lockstep CRC across all 4 slots.
    """
    ips = ["127.0.0.10", "127.0.0.11", "127.0.0.12", "127.0.0.13"]
    peers = ",".join(ips)
    names = ["HostP1", "GuestP2", "GuestP3", "GuestP4"]
    procs = []
    logs = []

    for i, (ip, name) in enumerate(zip(ips, names)):
        home, log_path = prep_instance(f"4p_{i}", ip=ip, player_name=name)
        clicks = HOST_CLICKS if i == 0 else GUEST_CLICKS
        # Slight stagger for guest clicks so all 3 join the lobby cleanly
        if i > 1:
            delay = (i - 1) * 1400
            clicks = (
                f"2500:634,174;4200:644,173;{9500+delay}:350,141;"
                f"{11200+delay}:313,525;{15500+delay}:181,527"
            )
        p = launch_instance(
            home=home,
            log_path=log_path,
            auto_clicks=clicks,
            map_path=r"Maps\USA01\USA01.map",
            local_ip=ip,
            peers=peers,
            extra_env={"GENERALS_COOP_BOT_TEST": "1"},
        )
        procs.append(p)
        logs.append(log_path)
        time.sleep(0.4)

    time.sleep(54)
    alives = [p.poll() is None for p in procs]
    terminate_all(procs)

    assert all(alives), f"Not all 4 clients stayed alive: {alives}"
    texts = [read_log(lp) for lp in logs]

    # Verify all 4 connected and sent orders
    for idx, txt in enumerate(texts):
        assert "conn=4" in txt, f"Client {idx} did not reach conn=4"
        assert f"CoopBotTest: slot={idx}" in txt, f"Client {idx} did not send bot orders"
        assert "Allocated 11 isolated Squads for remote slot" in txt, (
            f"Client {idx} did not allocate isolated remote squads"
        )
        assert "SYNC ERROR DETECTED" not in txt, f"Client {idx} had a sync error"

    # Verify post-order CRC agreement at frame >= 211 across all 4 clients
    crc_maps = [_extract_crcs(t) for t in texts]
    common_post_frames = sorted(
        f for f in set.intersection(*(set(m.keys()) for m in crc_maps)) if f >= 211
    )
    assert common_post_frames, f"No shared post-order CRC frames >= 211: {crc_maps}"
    last_f = common_post_frames[-1]
    ref = crc_maps[0][last_f]
    for idx in range(1, 4):
        assert crc_maps[idx][last_f] == ref, (
            f"CRC mismatch at frame {last_f} on client {idx}: {crc_maps[idx][last_f]} vs {ref}"
        )


def test_ai_scaling_determinism_and_negative_desync():
    """Verify Hardcore AI scaling stays 100% deterministic across Host & Guest,
    and verify our CRC validator catches a forced 1-bit divergence on Guest.
    """
    peers = "127.0.0.10,127.0.0.11"
    # Part 1: Hardcore AI scaling determinism
    h1, l1 = prep_instance("ai_h1", "127.0.0.10", "HostP1")
    h2, l2 = prep_instance("ai_h2", "127.0.0.11", "GuestP2")
    p1 = launch_instance(
        h1, l1, HOST_CLICKS_2P, r"Maps\USA01\USA01.map", "127.0.0.10", peers,
        {"GENERALS_COOP_AI_PRESET": "2", "GENERALS_COOP_DIFF": "2"},
    )
    time.sleep(0.4)
    p2 = launch_instance(
        h2, l2, GUEST_CLICKS_2P, r"Maps\USA01\USA01.map", "127.0.0.11", peers,
        {"GENERALS_COOP_AI_PRESET": "2", "GENERALS_COOP_DIFF": "2"},
    )
    time.sleep(46)
    alive1, alive2 = p1.poll() is None, p2.poll() is None
    terminate_all([p1, p2])
    assert alive1 and alive2

    t1, t2 = read_log(l1), read_log(l2)
    assert "Tuned enemy player#" in t1 and "Tuned enemy player#" in t2
    assert "Stipend #1 @frame=210" in t1 and "Stipend #1 @frame=210" in t2
    assert "SYNC ERROR DETECTED" not in t1 and "SYNC ERROR DETECTED" not in t2
    c1, c2 = _extract_crcs(t1), _extract_crcs(t2)
    assert 211 in c1 and 211 in c2 and c1[211] == c2[211]

    # Part 2: Negative Desync check
    h3, l3 = prep_instance("ds_h1", "127.0.0.10", "HostP1")
    h4, l4 = prep_instance("ds_h2", "127.0.0.11", "GuestP2")
    p3 = launch_instance(
        h3, l3, HOST_CLICKS_2P, r"Maps\USA01\USA01.map", "127.0.0.10", peers,
    )
    time.sleep(0.4)
    p4 = launch_instance(
        h4, l4, GUEST_CLICKS_2P, r"Maps\USA01\USA01.map", "127.0.0.11", peers,
        {"GENERALS_COOP_FORCE_DESYNC": "1"},
    )
    time.sleep(38)
    terminate_all([p3, p4])
    assert "SYNC ERROR DETECTED @frame=111" in read_log(l4)


def test_meta_sync_saveload_and_victory_flow():
    """Verify Host->Guest mission/difficulty/AI sync, synchronized Co-op Save + 4 MB transfer
    + Load preserving TheNetwork + post-load CRC sync, and Victory auto-advance to NextMission.
    """
    peers = "127.0.0.10,127.0.0.11"
    h1, l1 = prep_instance("sl_h1", "127.0.0.10", "HostP1")
    h2, l2 = prep_instance("sl_h2", "127.0.0.11", "GuestP2")

    p1 = launch_instance(
        h1, l1, HOST_CLICKS_2P, r"Maps\USA02\USA02.map", "127.0.0.10", peers,
        {
            "GENERALS_COOP_AI_PRESET": "2",
            "GENERALS_COOP_DIFF": "2",
            "GENERALS_COOP_TEST_SAVELOAD": "1",
            "GENERALS_COOP_TEST_VICTORY_FRAME": "450",
        },
    )
    time.sleep(0.4)
    p2 = launch_instance(
        h2, l2, GUEST_CLICKS_2P, r"Maps\USA01\USA01.map", "127.0.0.11", peers,
        {"GENERALS_COOP_AI_PRESET": "1", "GENERALS_COOP_DIFF": "1"},
    )
    time.sleep(60)
    alive1, alive2 = p1.poll() is None, p2.poll() is None
    terminate_all([p1, p2])
    assert alive1 and alive2

    t1, t2 = read_log(l1), read_log(l2)
    assert "Synced config from Host (seq=1) -> USA/Mission02" in t2
    assert "Host saved" in t1 and "rc=0" in t1
    assert "Synchronized load SUCCEEDED rc=0" in t1
    assert "Synchronized load SUCCEEDED rc=0" in t2
    assert "Victory! Advanced to USA / Mission03" in t1
    assert "Synced config from Host (seq=2) -> USA/Mission03" in t2
    assert "SYNC ERROR DETECTED" not in t1 and "SYNC ERROR DETECTED" not in t2

    c1, c2 = _extract_crcs(t1), _extract_crcs(t2)
    post_load_frames = [f for f in c1 if f >= 311 and f in c2]
    assert len(post_load_frames) >= 2, f"Expected >=2 post-load CRC sync frames: {c1}, {c2}"
    for f in post_load_frames:
        assert c1[f] == c2[f]
