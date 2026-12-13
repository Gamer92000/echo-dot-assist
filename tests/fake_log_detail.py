#!/usr/bin/env python3
"""The log's detail goes off again by itself (settings.c settings_log_tick, issue #363): build/hassmic-host without
HASSMIC_LOG_TOPICS (the topics as the owner set them), a detail switch on in state/config and state/log_until as each
case needs it; the tick looks 1.4 s after the start, then every 10 s.

  armed:    switched on, no deadline written: one is written, this boot's, a day (HASSMIC_LOG_DETAIL_MS) ahead
  past:     this boot's deadline passed: off at the first look, the file gone, state/config says off, the log says so
  ahead:    another boot's, its wall time ahead, the clock set: stays on
  wall0:    another boot's with no wall time (the clock never came while it ran): a day of this boot
  wallpast: another boot's, its wall time passed: off
  noclock:  another boot's, wall time ahead, the clock never set here, and this boot up longer than the detail's
            time (the PC's uptime): off all the same, never on for good; within it: on
  noboot:   no boot id readable: a deadline armed later in uptime is another boot's, one before it a restart's
What a line keeps with the words off: tests/unit/logread_test.c."""
import os, socket, subprocess, sys, tempfile, time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PORT = 16997
DAY_MS = 24 * 3600 * 1000


def check(cond, what):
    print(("ok   " if cond else "FAIL ") + what)
    if not cond: check.failed = True
check.failed = False


def boottime_ms(): return int(time.clock_gettime(time.CLOCK_BOOTTIME) * 1000)


def run(config, until=None, boot="boot-1", wait=2.6, **extra):
    """hassmic-host on a fresh state for WAIT s (past the tick's first look); (log, config, log_until or None)"""
    state = tempfile.mkdtemp()
    with open(os.path.join(state, "config"), "w") as f: f.write(config)
    if until is not None:
        with open(os.path.join(state, "log_until"), "w") as f: f.write(until)
    bootid = os.path.join(state, "boot_id")
    with open(bootid, "w") as f: f.write(boot + "\n")
    logpath = os.path.join(state, "log"); open(logpath, "w").close()
    env = {k: v for k, v in os.environ.items() if k != "HASSMIC_LOG_TOPICS"}
    env.update(HASSMIC_STATE=state, HASSMIC_BOOT_ID=bootid, HASSMIC_ARB_ADDR="127.255.255.255",
               HASSMIC_MODELS=os.path.join(state, "models"), HASSMIC_MDNS_FILE=os.path.join(state, "mdns"), HASSMIC_LOG=logpath)
    env.update(extra)
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(PORT), "-n", "Echo Dot"], env=env,
                            stderr=open(logpath, "a"))
    try:
        for _ in range(100):
            try: socket.create_connection(("127.0.0.1", PORT), 0.2).close(); break
            except OSError: time.sleep(0.05)
        time.sleep(wait)
    finally:
        proc.terminate(); proc.wait(5)
    time.sleep(0.2)                                     # (the log's reader writes its last lines as hassmic ends)
    u = os.path.join(state, "log_until")
    return open(logpath).read(), open(os.path.join(state, "config")).read(), open(u).read() if os.path.exists(u) else None


OFF = "log: detail switched off again"


def is_on(config, name="log_music"): return f"{name}=on" in config.split("\n")


def main():
    now_s = int(time.time())
    # armed: a deadline written for this boot, a day on (the PC's clock is set: its wall time too)
    t0 = boottime_ms()
    log, config, until = run("log_music=on\n")
    w = (until or "").split()
    check(OFF not in log and is_on(config), "armed: still on")
    check(len(w) == 3 and w[0] == "boot-1" and abs(int(w[1]) - (t0 + DAY_MS)) < 10000 and abs(int(w[2]) - (now_s + DAY_MS // 1000)) < 60,
          f"armed: this boot's deadline a day ahead, and its wall time ({until!r})")

    # past: this boot's deadline gone by
    log, config, until = run("log_music=on\nlog_bluetooth=on\n", f"boot-1 {boottime_ms() - 1000} 0\n")
    check(OFF in log, "past: the log says the detail went off")
    check(not is_on(config) and not is_on(config, "log_bluetooth"), "past: every detail switch off in state/config")
    check(until is None, "past: state/log_until gone")

    # ahead: another boot's, wall time ahead, the clock set
    log, config, until = run("log_music=on\n", f"boot-0 1 {now_s + 3600}\n", HASSMIC_LOG_DETAIL_MS=str(boottime_ms() + 3600 * 1000))
    check(OFF not in log and is_on(config) and until is not None, "ahead: another boot's deadline still ahead: on")

    # wall0: another boot's with no wall time (armed before the Echo had the time): a day of this boot
    log, config, until = run("log_music=on\n", "boot-0 1 0\n", HASSMIC_LOG_DETAIL_MS=str(boottime_ms() + 3600 * 1000))
    check(OFF not in log and is_on(config), "wall0: another boot's without a wall time: on for a day of this boot")
    log, config, until = run("log_music=on\n", "boot-0 1 0\n", HASSMIC_LOG_DETAIL_MS="3000")
    check(OFF in log and not is_on(config) and until is None, "wall0: ... and off once this boot was up that long")

    # wallpast: another boot's, passed
    log, config, until = run("log_music=on\n", f"boot-0 1 {now_s - 60}\n", HASSMIC_LOG_DETAIL_MS=str(10 * DAY_MS))
    check(OFF in log and not is_on(config), "wallpast: another boot's deadline passed: off")

    # noclock: the clock never comes here; up longer than the detail's time (this PC's uptime > 3 s): off
    up = boottime_ms()
    log, config, until = run("log_music=on\n", f"boot-0 1 {now_s + 3600}\n", HASSMIC_CLOCK_SYNCED="0", HASSMIC_LOG_DETAIL_MS="3000")
    check(up > 3000, "noclock: (this PC has been up longer than the detail's 3 s)")
    check(OFF in log and not is_on(config), "noclock: no clock, a day of this boot gone: off all the same")
    log, config, until = run("log_music=on\n", f"boot-0 1 {now_s + 3600}\n", HASSMIC_CLOCK_SYNCED="0", HASSMIC_LOG_DETAIL_MS=str(up + 3600 * 1000))
    check(OFF not in log and is_on(config), "noclock: within that day: on until the clock comes")

    # noboot: no boot id readable ("-" in every boot): a deadline armed further on in uptime than now (its CLOCK_BOOTTIME
    # a day past that, as from a boot that had been up for days) is another boot's, so the wall clock decides: passed, off
    log, config, until = run("log_music=on\n", f"- {boottime_ms() + 20 * DAY_MS} {now_s - 60}\n", boot="-", HASSMIC_LOG_DETAIL_MS=str(10 * DAY_MS),
                             HASSMIC_BOOT_ID="/nonexistent/boot_id")
    check(OFF in log and not is_on(config), "noboot: an earlier boot's deadline without a boot id: not this boot's, off")
    # ... armed before now in uptime: a restart of hassmic within this boot keeps its day (its wall time ahead)
    log, config, until = run("log_music=on\n", f"- {boottime_ms() + 5 * DAY_MS} {now_s + 3600}\n", boot="-", HASSMIC_LOG_DETAIL_MS=str(10 * DAY_MS),
                             HASSMIC_BOOT_ID="/nonexistent/boot_id")
    check(OFF not in log and is_on(config), "noboot: a restart within the boot without a boot id: still on")
    # ... and goes off by the wall clock where that passed (one that only looks this boot's: up longer than that)
    log, config, until = run("log_music=on\n", f"- {boottime_ms() + 5 * DAY_MS} {now_s - 60}\n", boot="-", HASSMIC_LOG_DETAIL_MS=str(10 * DAY_MS),
                             HASSMIC_BOOT_ID="/nonexistent/boot_id")
    check(OFF in log and not is_on(config), "noboot: armed before now in uptime, its wall time passed: off")
    # "1" is on as settings_load reads it, from the first line
    log, config, until = run("log_music=1\n", None)
    check(OFF not in log and until is not None and until.startswith("boot-1 "), "on as \"1\": armed like \"on\"")

    # the log as the owner keeps it: slim, words off
    log, config, until = run("", None, wait=1.0)
    check("log: detail switched" not in log, "slim: nothing to switch off")
    sys.exit(1 if check.failed else 0)


if __name__ == "__main__":
    main()
