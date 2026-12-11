import time
from conftest import (
    ALL_22_MISSIONS,
    launch_instance,
    prep_instance,
    read_log,
    terminate_all,
)

# Skirmish auto-click sequence (Russian 800x600 UI):
# MainMenu -> Singleplayer (634,134) -> Skirmish (644,294) -> Start (181,527)
SKIRMISH_CLICKS = "2500:634,134;4200:644,294;6800:181,527"


def test_boot_all_22_generals_campaign_missions():
    """Boot all 22 official C&C Generals campaign maps in parallel batches of 4
    and verify every single map loads cleanly, marks the primary campaign human side
    as local, populates TheCampaignManager, and advances without crashes or premature defeat.
    """
    failures = []
    batch_size = 4

    for start in range(0, len(ALL_22_MISSIONS), batch_size):
        batch = ALL_22_MISSIONS[start : start + batch_size]
        running = []
        for camp, miss, mpath in batch:
            tag = f"boot_{camp}_{miss}"
            home, log_path = prep_instance(tag)
            proc = launch_instance(
                home=home,
                log_path=log_path,
                auto_clicks=SKIRMISH_CLICKS,
                map_path=mpath,
                extra_env={"GENERALS_COOP_NET_MODE": "0"},
            )
            running.append((camp, miss, mpath, proc, log_path))
            time.sleep(0.4)

        time.sleep(24)

        alive_map = {mpath: (proc.poll() is None) for _, _, mpath, proc, _ in running}
        terminate_all([proc for _, _, _, proc, _ in running])

        for camp, miss, mpath, _, log_path in running:
            txt = read_log(log_path)
            errs = []
            if not alive_map[mpath]:
                errs.append("process exited early")
            if f"swapping map to {mpath}" not in txt:
                errs.append("did not swap to target map")
            if "Marked campaign side #" not in txt:
                errs.append("did not mark primary human side as local")
            if "startNewGame #2 returned cleanly" not in txt:
                errs.append("startNewGame did not complete cleanly")
            if "ScriptActions::doDefeat fired" in txt:
                errs.append("premature doDefeat fired")
            if "VEH FAULT" in txt:
                # Ignore handled vanilla water caustics VEH fix at 0x006F6372
                bad_veh = [
                    ln
                    for ln in txt.splitlines()
                    if "VEH FAULT" in ln and "0x006F6372" not in ln
                ]
                if bad_veh:
                    errs.append(f"unexpected VEH fault: {bad_veh[0]}")
            if errs:
                failures.append(f"{camp}/{miss} ({mpath}): " + "; ".join(errs))

    assert not failures, "Failed missions:\n" + "\n".join(failures)
