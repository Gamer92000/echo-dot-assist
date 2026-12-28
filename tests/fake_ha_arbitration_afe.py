#!/usr/bin/env python3
"""Wake word arbitration (tests/arbecho.py) with the front end's score read off the capture thread (issue #77): two
Echos in one network, the kitchen one with a stand-in front end (HASSMIC_FAKE_AFE, audio_file.c) that answers after
250 ms, then after 900 ms.  The capture goes on meanwhile (on an Echo Show 5 it stood still and lost what was said),
the claim carries the front end's score once it is in, the mic stream's after 500 ms without it, a reading left
behind ends the front end's utterance state again, and with arbitration off it is still read, for the talker's beam
(issue #22), but not waited for.  An Echo playing music has its own sound taken out of its score (scorebias.h, issue
#395): it answers where its music cost it the round."""
import asyncio, os, re
from arbecho import LEAD_IN, Echo, HA, check, until, start, run

key = os.urandom(32)
a, b = Echo("Echo Kitchen", 16961, 500, net=(2, key)), Echo("Echo Living Room", 16962, 900, net=(2, key))
a.env["HASSMIC_FAKE_AFE"] = "250:1000000:9999"       # 1000 * log10(1000001 / 10000) = 2000


async def main():
    ha = HA([a, b])
    await start((a, b), ha)
    ok = await until(lambda: a.st("arbitration_peers") == 1 and b.st("arbitration_peers") == 1, 10)
    check(ok, "started in one network")

    # the front end answers in time: its score goes, and the capture went on while it was read
    await asyncio.sleep(1)
    a.wake(); b.wake()
    await until(lambda: a.starts or b.starts, 3); await asyncio.sleep(1)
    check(len(a.starts) == 1 and not b.starts, f"the front end's 2000 beats 900 (the mic stream's 500 would not): {len(a.starts)} / {len(b.starts)}")
    check("score 2000 from the front end (500 from the mic stream)" in a.text(), "the claim waited for the front end's score")
    # sent from the ring: the 128 ms of SIGUSR1's lag, then what the capture took while the front end was read (250 ms,
    # 250 short of AFE_WAIT_MS: five 50 ms blocks, three at least on a busy runner), up to the next live block.  On the capture
    # thread the reading held all of it up, and the ring had only the lag and a block at most (2048 + 0..800 samples).
    # The request's 800 ms of silence comes first (main.c lead_in)
    ahead = sum(a.chunks[:a.chunks.index(1600)]) - LEAD_IN if 1600 in a.chunks else None
    check(ahead is not None and 4096 + 3 * 1600 <= ahead <= 4096 + 12 * 1600, f"the capture went on while the front end was read: {ahead} bytes ahead of the live stream")
    a.end_pipeline(); await asyncio.sleep(0.5)

    # arbitration off: no round, yet the front end is read: only that reading makes libasp report the talker's beam,
    # which turns the listening ring (issue #22).  Not waited for: the claim, a log line, goes before its 250 ms are up
    await a.arbitrate(False)
    na, at = len(a.starts), len(a.text())
    a.wake()
    ok = await until(lambda: len(a.starts) == na + 1 and "front end: voice energy" in a.text()[at:], 3)
    t = a.text()[at:]
    check(ok and 0 <= t.find("arbitration off") < t.find("front end: voice energy"), "arbitration off: answered at once, the front end read beside it")
    a.end_pipeline()
    ok = await until(lambda: "front end: stream stopped" in a.text()[at:], 2)
    check(ok, "  its utterance state ended with the run")
    await asyncio.sleep(0.5)
    await a.arbitrate(True)
    ok = await until(lambda: b.st("arbitration_peers") == 1, 5)
    check(ok, "arbitration on again")

    # the front end too slow: the claim goes with the mic stream's score, and the late reading is ended again
    try: await a.cli.disconnect()
    except Exception: pass
    a.proc.terminate(); a.proc.wait()
    a.env["HASSMIC_FAKE_AFE"] = "900:1000000:9999"
    a.start(); await asyncio.sleep(0.5); await a.connect(ha)
    ok = await until(lambda: a.st("arbitration_peers") == 1, 10)
    check(ok, "the kitchen Echo back in the network")
    await asyncio.sleep(1)
    na, nb, at = len(a.starts), len(b.starts), len(a.text())     # the log goes on from the first run
    a.wake(); b.wake()
    await until(lambda: "front end: stream stopped" in a.text()[at:], 3)
    t = a.text()[at:]
    check("no score from the front end within 500 ms" in t and len(a.starts) == na and len(b.starts) == nb + 1,
          f"no score within 500 ms: claimed with 500, the living room's 900 answers: {len(a.starts) - na} / {len(b.starts) - nb}")
    check(0 <= t.find("another Echo answers") < t.find("front end: stream stopped"),
          "the reading that came after the round lost: the front end's utterance state ended again")
    b.end_pipeline(); await asyncio.sleep(0.5)

    # this Echo's own music taken out of its score (scorebias.h, issue #395).  Its quiet room learnt before (the front
    # end's ambient 9999 = 40.0 dB); now the room before the word reads 99999, 90000 of it the music's, and so does the
    # voice: heard 1037, under the living room's 1500.  Without music that is the room: it loses, and learns a little.
    # With it, 19 dB are left of the voice over the quiet room: the cap's 6 dB more (SB_CAP)
    try: await a.cli.disconnect()
    except Exception: pass
    a.proc.terminate(); a.proc.wait()
    open(os.path.join(a.state, "score_quiet"), "w").write("afe 4000 5\n")
    a.env["HASSMIC_FAKE_AFE"] = "250:1090000:99999"; a.env["HASSMIC_FAKE_SOURCE"] = os.path.join(a.state, "music")
    b.env["HASSMIC_TEST_SCORE"] = "1500"
    try: await b.cli.disconnect()
    except Exception: pass
    b.proc.terminate(); b.proc.wait()
    a.start(); b.start(); await asyncio.sleep(0.5); await a.connect(ha); await b.connect(ha)
    ok = await until(lambda: a.st("arbitration_peers") == 1 and b.st("arbitration_peers") == 1, 10)
    check(ok, "both back, the living room at 1500")
    await asyncio.sleep(1.5)
    na, nb, at = len(a.starts), len(b.starts), len(a.text())
    a.wake(); b.wake()
    await until(lambda: len(a.starts) > na or len(b.starts) > nb, 3); await asyncio.sleep(1)
    check(len(b.starts) == nb + 1 and len(a.starts) == na and "own sound taken out" not in a.text()[at:],
          f"no music: the kitchen's 1037 as heard, the living room answers: {len(a.starts) - na} / {len(b.starts) - nb}")
    b.end_pipeline(); await asyncio.sleep(1.5)
    open(os.path.join(a.state, "music"), "w").write("play\n")
    check(await until(lambda: "fake source: plays" in a.text(), 2), "the kitchen plays music")
    na, nb, at = len(a.starts), len(b.starts), len(a.text())
    a.wake(); b.wake()
    await until(lambda: len(a.starts) > na or len(b.starts) > nb, 3); await asyncio.sleep(1)
    m = re.search(r"score (\d+) with this Echo's own sound taken out \((\d+) as heard\)", a.text()[at:])
    check(m and int(m[2]) == 1037 and int(m[1]) == 1037 + 600 and len(a.starts) == na + 1 and len(b.starts) == nb,
          f"music: the kitchen's score with its music taken out ({m and m[1]} from {m and m[2]}) beats 1500: it answers")
    a.end_pipeline(); open(os.path.join(a.state, "music"), "w").write("\n"); await asyncio.sleep(0.5)

run(main, (a, b))
