#!/usr/bin/env python3
"""-w remote: a run Home Assistant ends with an error before any wake word (its wake word engine gone: "no_wake_word" at
once) is asked for again after a wait, doubling up to a bound, not at once: on 2026-11-16 an Echo Dot 2 asked 510 times
a second until Home Assistant's core gave up (PR #195).  Here the wait is 1 s doubling to 4 s (HASSMIC_REMOTE_RETRY;
the Echo's own 1 s to 30 s).  A run that gets past the wake word brings the next at once and the wait back to its
first; a failure after a run longer than the bound starts with the first wait again and shows the ring again.  The
error ring shows once for failures in a row, and not in do not disturb; a request that fails after its wake word shows
it always and the next run starts at once.  Home Assistant's RUN_END after an ERROR (nothing said, a failure) ends no
new run: one start each, not two as before.  Muted, no run is asked for, also not the one a wait was for; unmuted, one is, and
it ends the wait: once it has ended, the next starts at once (until a review of PR #195: not before the wait was over).
"""
import asyncio, os, signal, subprocess, sys, tempfile, time
from aioesphomeapi import APIClient, VoiceAssistantEventType as Ev

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tests"))
from esphome_common import check, until, sync, port_open

PORT = int(os.environ.get("HASSMIC_TEST_PORT", "16999"))
FIRST, MAX = 1.0, 4.0
NO_WAKE = {"code": "no_wake_word", "message": "No wake word detected"}


def near(g, want):      # the run after a wait starts on the 200 ms tick of volume_led_thread: late, never early
    return g is not None and want - 0.15 <= g <= want + 0.6


async def main():
    state = tempfile.mkdtemp()
    leds = os.path.join(state, "leds")
    env = dict(os.environ, HASSMIC_STATE=state, HASSMIC_CAP=f"{ROOT}/testdata/alexa_espeak.raw",
               HASSMIC_PLAY=os.path.join(state, "play.raw"), HASSMIC_ARB_ADDR="127.255.255.255", HASSMIC_FAKE_LED=leds,
               HASSMIC_MODELS=os.path.join(state, "models"), HASSMIC_MDNS_FILE=os.path.join(state, "mdns"),
               HASSMIC_REMOTE_RETRY=f"{int(FIRST * 1000)}:{int(MAX * 1000)}")
    proc = subprocess.Popen([f"{ROOT}/build/hassmic-host", "-P", "esphome", "-p", str(PORT), "-n", "Echo Dot", "-w", "remote"],
                            env=env, stderr=open(os.path.join(state, "log"), "w"))
    errors = lambda: open(leds).read().count("anim_start_error_short") if os.path.exists(leds) else 0
    try:
        await until(lambda: port_open(PORT))
        cli = APIClient("127.0.0.1", PORT, None)
        await cli.connect(login=True)
        es, _ = await cli.list_entities_services()
        by = {x.object_id: x for x in es}
        starts = []
        fail = {"on": True}

        def fail_now(error=NO_WAKE):    # as Home Assistant ends a run that failed: its ERROR, then its RUN_END
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, error)
            cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)

        async def handle_start(conv_id, f, settings, phrase):
            starts.append(time.monotonic())
            if fail["on"]:              # as Home Assistant without its wake word engine: the run ends at once
                cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
                fail_now()
            return 0

        async def handle_stop(abort):
            if abort: cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        async def nothing(*a): pass
        cli.subscribe_voice_assistant(handle_start=handle_start, handle_stop=handle_stop, handle_audio=nothing)
        await sync(cli)

        async def next_run(timeout):    # the next run, its gap to the one before
            k = len(starts)
            await until(lambda: len(starts) > k, timeout=timeout)
            return starts[k] - starts[k - 1] if len(starts) > k else None

        # the engine is gone: at once, then after 1, 2 and 4 s, and 4 s from then on
        await asyncio.sleep(8.4)                                        # (the 5th: at 11 s)
        n = len(starts)
        gaps = [round(b - a, 1) for a, b in zip(starts, starts[1:])]
        check(n == 4, f"engine gone: {n} runs in 8.4 s, not hundreds: gaps {gaps[:8]}")
        check(len(gaps) == 3 and all(near(g, w) for g, w in zip(gaps, (1, 2, 4))), f"the wait doubles: {gaps}")
        g = await next_run(5)
        check(near(g, MAX), f"and stays at its bound: {g}")
        check(errors() == 1, f"the error ring once for the failures in a row: {errors()}")

        # the engine is back: the next run waits for the wake word; that request ends, the next run starts at once
        fail["on"] = False
        await next_run(MAX + 1)
        k = len(starts)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": ""})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "nothing"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        t1 = time.monotonic()
        await until(lambda: len(starts) > k, timeout=3)
        await sync(cli); await asyncio.sleep(0.5)
        check(len(starts) == k + 1 and starts[k] - t1 < 0.5, f"after a request the next run waits for the wake word at once, once: {len(starts) - k} runs, {starts[k] - t1 if len(starts) > k else None}")

        # failing again: 1 s, not where the wait had got to, and the ring once more
        fail["on"] = True
        t1 = time.monotonic(); k = len(starts)
        fail_now()
        await until(lambda: len(starts) > k, timeout=3)
        g = starts[k] - t1 if len(starts) > k else None
        check(near(g, FIRST), f"a new run of failures starts with {FIRST} s again: {g}")
        g = await next_run(4)
        check(near(g, 2 * FIRST), f"and doubles: {g}")
        check(errors() == 2, f"and shows the error ring once more: {errors()}")

        # a run that waited longer than the bound and failed: a new run of failures, with its ring
        fail["on"] = False
        await next_run(5)
        await asyncio.sleep(MAX + 0.5)
        e0 = errors(); fail["on"] = True
        fail_now()
        g = await next_run(3)
        check(g is not None and near(g - (MAX + 0.5), FIRST), f"after a long wait for the wake word, {FIRST} s: {g}")
        check(errors() == e0 + 1, f"and the ring: {errors() - e0}")

        # the same in do not disturb: no ring
        fail["on"] = False
        await next_run(3)
        cli.switch_command(by["do_not_disturb"].key, True); await sync(cli)
        await asyncio.sleep(MAX + 0.5)
        e0 = errors(); fail["on"] = True
        fail_now()
        g = await next_run(3)
        check(g is not None and near(g - (MAX + 0.5), FIRST), f"in do not disturb the same wait: {g}")
        check(errors() == e0, f"and no error ring: {errors() - e0}")

        # a request that fails after its wake word: the ring, in do not disturb too, and the next run at once, once
        fail["on"] = False
        await next_run(3)
        e0 = errors(); k = len(starts)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
        await sync(cli)
        t1 = time.monotonic()
        fail_now({"code": "stt-stream-failed", "message": "Speech-to-text failed"})
        await until(lambda: len(starts) > k, timeout=3)
        await sync(cli); await asyncio.sleep(0.5)
        d = starts[k] - t1 if len(starts) > k else None
        check(len(starts) == k + 1 and d < 0.5, f"a request that failed: the next run at once, once: {len(starts) - k} runs, {d}")
        check(errors() == e0 + 1, f"and the ring, do not disturb or not: {errors() - e0}")
        cli.switch_command(by["do_not_disturb"].key, False); await sync(cli)

        # The button cancels a request while Home Assistant thinks. The cancelled run sends only RUN_END, then a
        # failure from the replacement passive run is retried and the Echo is not left streaming into an ended run.
        fail["on"] = False
        await next_run(3)
        k = len(starts)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": "turn on the light"})
        await sync(cli)
        fail["on"] = True
        os.kill(proc.pid, signal.SIGUSR2)
        await until(lambda: len(starts) > k + 1, timeout=3)
        check(len(starts) > k + 1, f"button while thinking, then a failed run: the next is asked for: {len(starts) - k - 1}")
        fail["on"] = False
        await asyncio.sleep(2 * FIRST + 0.5)
        await sync(cli)

        # muted while a wait runs: the run it was for does not start; unmuted, one does at once
        fail["on"] = True
        fail_now()
        await sync(cli)
        p = len(starts); fail["on"] = False
        cli.switch_command(by["mute"].key, True); await sync(cli)
        await asyncio.sleep(FIRST + 1)
        check(len(starts) == p, f"muted: the run the wait was for does not start: {len(starts) - p}")
        cli.switch_command(by["mute"].key, False); await sync(cli)
        await until(lambda: len(starts) > p, timeout=1)
        check(len(starts) == p + 1, f"unmuted: one run waits for the wake word again: {len(starts) - p}")

        # a run asked for during a wait (unmuting) that ends well: the next at once, not when the wait would have been over
        fail["on"] = True
        fail_now()                                                      # 1 s, then 2 s
        await next_run(3)
        await sync(cli)
        p = len(starts); fail["on"] = False
        cli.switch_command(by["mute"].key, True); await sync(cli)
        cli.switch_command(by["mute"].key, False); await sync(cli)
        await until(lambda: len(starts) > p, timeout=1)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_START, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_WAKE_WORD_END, None)
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_STT_END, {"text": ""})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_ERROR, {"code": "stt-no-text-recognized", "message": "nothing"})
        cli.send_voice_assistant_event(Ev.VOICE_ASSISTANT_RUN_END, None)
        t1 = time.monotonic()
        await until(lambda: len(starts) > p + 1, timeout=1)
        d = starts[p + 1] - t1 if len(starts) > p + 1 else None
        check(d is not None and d < 0.5, f"a run during a wait ended well: the next at once: {d}")
        await asyncio.sleep(2 * FIRST + 0.5)
        check(len(starts) == p + 2, f"and the wait starts none more: {len(starts) - p - 2}")

        # muted while a run waits for the wake word: it ends, none follows; unmuted, one starts
        p = len(starts)
        cli.switch_command(by["mute"].key, True); await sync(cli)
        await asyncio.sleep(2 * FIRST + 0.5)
        check(len(starts) == p, f"muted: no run starts: {len(starts) - p}")
        cli.switch_command(by["mute"].key, False); await sync(cli)
        await until(lambda: len(starts) > p, timeout=1)
        await asyncio.sleep(0.5)
        check(len(starts) == p + 1, f"unmuted: one run waits for the wake word again: {len(starts) - p}")
        await cli.disconnect()
    finally:
        proc.terminate(); proc.wait()
        print(open(os.path.join(state, "log")).read()[-3000:] if check.failed else "", end="")
    sys.exit(1 if check.failed else 0)


asyncio.run(main())
