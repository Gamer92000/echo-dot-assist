#!/usr/bin/env python3
"""Night mode (settings.c night_tick, issue #237) against build/hassmic-host, as Home Assistant and the settings page, with
the clock in a file (HASSMIC_NIGHT_CLOCK): over midnight, the changes of summer time, a clock not set yet, restarts in
the night, what somebody changes meanwhile, its own settings changed while it runs, volumes (timers ring by the day's;
separate ones; a Bluetooth speaker), an export and a copy at night, the Show's screen."""
import asyncio, datetime, os, re, sys, threading, traceback
from http.server import ThreadingHTTPServer
from zoneinfo import ZoneInfo
os.environ["TZ"] = "Europe/Berlin"
import fake_ha_volumes as fv
from fake_ha_volumes import Echo, KEY_VOLUMEDOWN, Tm, check, g, near, out, until
from aioesphomeapi import BinarySensorState, MediaPlayerEntityState, MediaPlayerInfo, SelectState, SwitchState

ZONE = ZoneInfo("Europe/Berlin")
fv.PORT = 17300


class Night(Echo):
    """an Echo with the clock in a file; the time as (hour, minute) of 10 June 2026, or a datetime"""
    def __init__(self, part, config, at, again=None, **env):
        self.clock = again.clock if again else f"/tmp/night-{os.getpid()}-{part}"
        self.set_clock(at)
        old = dict(os.environ); os.environ.update(env, HASSMIC_NIGHT_CLOCK=self.clock)
        try: super().__init__(part, config, again)
        finally: os.environ.clear(); os.environ.update(old)

    def set_clock(self, at):
        t = datetime.datetime(2026, 6, 10, *at, tzinfo=ZONE) if isinstance(at, tuple) else at
        with open(self.clock + ".new", "w") as f: f.write(f"{int(t.timestamp())}\n")
        os.replace(self.clock + ".new", self.clock)

    def last(self, name, kind):
        e = next((e for e in self.ents if e.object_id == name), None)
        return ([x for x in self.states if e and isinstance(x, kind) and x.key == e.key] or [None])[-1]
    @property
    def active(self): s = self.last("night_mode_active", BinarySensorState); return s and s.state
    @property
    def dnd(self): return self.last("do_not_disturb", SwitchState).state
    @property
    def wake(self): return self.last("wake_sound", SelectState).state
    @property
    def vol(self): return round([x for x in self.states if isinstance(x, MediaPlayerEntityState)][-1].volume * 100)
    @property
    def now(self): return (self.active, self.dnd, self.wake, self.vol)
    def gain(self, what): return float((re.findall(rf"audio: {what} gain ([0-9.]+)", self.text()) or ["1"])[-1])
    @property
    def player(self): return next(x.key for x in self.ents if isinstance(x, MediaPlayerInfo))
    def key_of(self, name): return next(e.key for e in self.ents if e.object_id == name)

    async def at(self, when, active):
        self.set_clock(when); await until(lambda: self.active is active); await asyncio.sleep(0.2)
    async def steady(self, when):                      # nothing should come of it: past the next look at the clock
        self.set_clock(when); await asyncio.sleep(1.5)
    async def is_(self, want, what):
        await until(lambda: self.now == want); check(self.now == want, f"{what} ({self.now})")


ON = "night_mode=on\n"
DAY, NIGHT = (False, False, "On", 40), (True, True, "Off", 20)


async def part_night(url):
    e = Night(0, ON, (21, 59))
    try:
        c = await e.connect(); await asyncio.sleep(1.2)
        check(e.now == DAY, f"a minute before the night: as by day ({e.now})")
        e.set_clock((22, 0)); await e.is_(NIGHT, "22:00: do not disturb, no wake sound, volume 20, \"Night mode active\"")
        check(open(os.path.join(e.state, "night")).read().count("\n") >= 4, "the values by day kept in state/night")
        await until(lambda: near(e.gain("music"), g(20, 40)))
        check(e.prop("MainVolume") == 40 and near(e.gain("music"), g(20, 40)), f"timers still ring at 40: the mixer there, the rest turned down under it ({e.prop('MainVolume')}, {e.gain('music'):.3f})")
        await e.steady((23, 59)); await e.steady(datetime.datetime(2026, 6, 11, 0, 0, tzinfo=ZONE))
        check(e.now == NIGHT, "over midnight")
        await until(lambda: e.music_file() == "20")
        await c.disconnect()
    finally: e.stop()
    e = Night(0, None, datetime.datetime(2026, 6, 11, 3, 0, tzinfo=ZONE), again=e)
    try:
        c = await e.connect(); await e.is_(NIGHT, "restarted at 3:00: still the night's")
        b = e.page()
        check("wake_sound=on\n" in b.call("GET", "/api/export")[2].decode(), "... and it knows the day's")
        c.switch_command(e.key_of("do_not_disturb"), False)
        c.media_player_command(e.player, volume=0.5)
        await e.is_((True, False, "Off", 50), "changed from Home Assistant meanwhile")
        await until(lambda: e.prop("MainVolume") == 50 and e.config().get("do_not_disturb") == "off")
        check(e.prop("MainVolume") == 50, "... the volume is that for timers too")
        await c.disconnect()
    finally: e.stop()
    e = Night(0, None, datetime.datetime(2026, 6, 11, 4, 0, tzinfo=ZONE), again=e)
    try:
        c = await e.connect(); await asyncio.sleep(1.2)
        check(e.now == (True, False, "Off", 50), f"restarted after that: what was changed is not turned back ({e.now})")
        e.set_clock(datetime.datetime(2026, 6, 11, 7, 0, tzinfo=ZONE))
        await e.is_((False, False, "On", 50), "7:00: the wake sound back, what was changed at night stays")
        await until(lambda: not os.path.exists(os.path.join(e.state, "night")))
        check(not os.path.exists(os.path.join(e.state, "night")), "state/night gone")
        await c.disconnect()
    finally: e.stop()


async def part_clock(url):
    src = f"/tmp/night-{os.getpid()}-from"; open(src, "w").close()
    e = Night(1, ON, (23, 0), HASSMIC_CLOCK_FROM=src)
    try:
        c = await e.connect(); await asyncio.sleep(1.2)
        check(e.now == DAY, f"the clock not set: no night yet ({e.now})")
        with open(src, "w") as f: f.write("ha\n")
        await e.is_(NIGHT, "set: night")
        await until(lambda: e.music_file() == "20"); await c.disconnect()
    finally: e.stop()
    open(src, "w").close()                             # a power cut at night, back in the morning
    e = Night(1, None, (8, 0), again=e, HASSMIC_CLOCK_FROM=src)
    try:
        c = await e.connect(); await asyncio.sleep(1.2)
        check(e.now == NIGHT, f"after a power cut, the clock not set: as it was ({e.now})")
        with open(src, "w") as f: f.write("ha\n")
        await e.is_(DAY, "set, and it is morning: the values by day")
        await e.at((22, 30), True); await e.at((21, 0), False)
        check(e.now == DAY, f"the clock put back to before the night: by day again ({e.now})")
        await c.disconnect()
    finally: e.stop()
    os.unlink(src)


async def part_summer(url):
    e = Night(2, ON + "night_until=02:30\n", datetime.datetime(2026, 3, 29, 1, 59, tzinfo=ZONE))
    try:
        c = await e.connect(); await e.is_(NIGHT, "summer time: 1:59, night until 2:30")
        t = datetime.datetime(2026, 3, 29, 1, 0, tzinfo=datetime.timezone.utc)
        e.set_clock(t); await e.is_(DAY, "a minute later it is 3:00: over, though there was no 2:30")
        utc = lambda h, m: datetime.datetime(2026, 10, 25, h, m, tzinfo=datetime.timezone.utc)
        await e.at(utc(0, 29), True)                   # 2:29 summer time
        await e.at(utc(0, 30), False)
        check(e.now == DAY, f"winter time: over at the first 2:30 ({e.now})")
        b = e.page()
        r = [b.set(night_until=v).get("applied") for v in ("24:00", "7", "07:61", "7:00x", "-1:00")]
        check(r == [0] * 5, f"no times: refused ({r})")
        b.set(night_from="12:00", night_until="12:00"); await e.steady((12, 0))
        check(e.now == DAY and e.config().get("night_from") == "12:00", "from and until the same: never")
        await c.disconnect()
    finally: e.stop()


async def part_page(url):
    lux = f"/tmp/night-{os.getpid()}-lux"                # a light sensor: the ring has its automatic brightness
    with open(lux, "w") as f: f.write("67\n")
    e = Night(3, ON + "even_volume=on\nled_auto_brightness=on\nnight_ring=on\n", (23, 0), HASSMIC_FAKE_BACKLIGHT="1", HASSMIC_LUX=lux)
    try:
        c = await e.connect(); b = e.page(); mp = e.player
        val = lambda n: next((s["value"] for s in b.state()["settings"] if s["name"] == n), None)
        export = lambda: dict(l.split("=", 1) for l in b.call("GET", "/api/export")[2].decode().splitlines() if "=" in l)
        await e.is_(NIGHT, "night from the start")
        st = b.state()
        check(st["night"] == {"active": True, "now": 23 * 60}, f"the page has it, and the Echo's time ({st['night']})")
        check((val("led_brightness"), val("screen_brightness")) == (5, 47), "the ring at 5 %, the screen as by day until asked")
        b.set(night_screen="on", night_volume=10)
        check((val("screen_brightness"), val("volume")) == (10, 10), f"its own settings changed: at once ({val('screen_brightness')}, {val('volume')})")
        check(e.config().get("screen_brightness") == "10", "the screen's in state/config, where root reads it")
        x = export()
        check((x.get("wake_sound"), x.get("screen_brightness"), x.get("led_auto_brightness"), x.get("led_brightness")) == ("on", "47", "on", None) and x.get("night_from") == "22:00" and x.get("night_mode") == "on",
              f"an export at night has the values by day, and night mode's own ({x.get('wake_sound')}, {x.get('screen_brightness')}, {x.get('led_auto_brightness')})")
        r = b.call("POST", "/api/set", b"# hassmic settings, copied\nwake_sound=auto\nscreen_brightness=60\nled_brightness=70\n")
        await e.is_((True, True, "Off", 10), "copied from another Echo: tonight stays as it is")
        check((val("screen_brightness"), val("led_brightness")) == (10, 5), "... screen and ring too")
        x = export()
        check((x["wake_sound"], x["screen_brightness"], x["led_brightness"], x["led_auto_brightness"]) == ("auto", "60", "70", "off"), "... and it is what this Echo has by day now")
        c.media_player_command(mp, volume=0.6); await until(lambda: e.vol == 60)
        c.media_player_command(mp, volume=0.1); await until(lambda: e.vol == 10)       # as Music Assistant around an announcement
        b.set(screen_brightness=30)
        b.set(night_until="22:30")
        await e.is_((False, False, "Automatic", 40), "\"until\" moved to before now: over at once; a volume raised and put back is not a change")
        check((val("screen_brightness"), val("led_brightness")) == (30, 70), f"the screen as set by hand, the ring as copied ({val('screen_brightness')}, {val('led_brightness')})")
        b.set(night_until="07:00"); await until(lambda: e.active)
        c.switch_command(e.key_of("night_mode"), False)
        await e.is_((False, False, "Automatic", 40), "switched off in Home Assistant at night: by day again")
        check(e.config().get("night_mode") == "off" and e.last("night_mode", SwitchState).state is False, "... and saved")
        await c.disconnect()
    finally: e.stop()


async def part_volumes(url):
    e = Night(4, ON + "separate_volumes=on\nassistant_volume=60\nsounds_volume=10\ntimer_volume=80\n", (21, 0))
    try:
        c = await e.connect(); b = e.page()
        val = lambda n: next((s["value"] for s in b.state()["settings"] if s["name"] == n), None)
        vols = lambda: [val(n) for n in ("volume", "assistant_volume", "sounds_volume", "timer_volume")]
        await e.at((22, 0), True)
        check(vols() == [20, 20, 10, 80], f"separate volumes: replies down to the night's, quieter sounds left, timers too ({vols()})")
        b.set(assistant_volume_linked="on")
        check(val("assistant_volume_offset") == 20, f"replies made to follow the music at night: by the volumes of the day ({val('assistant_volume_offset')})")
        b.set(assistant_volume_linked="off")
        check(vols() == [20, 20, 10, 80], f"... and back ({vols()})")
        c = await e.connect(); await until(lambda: e.active)                 # (its number came and went: the links closed)
        with open(e.speaker, "w") as f: f.write("absolute 70")
        await until(lambda: e.vol == 70)
        await e.at((7, 0), False)
        check(e.vol == 70, f"a Bluetooth speaker's volume is its own ({e.vol})")
        with open(e.speaker, "w") as f: f.write("none")
        await until(lambda: e.vol == 40)
        check(vols() == [40, 60, 10, 80], f"the night over meanwhile: back on the Echo, its volumes by day ({vols()})")
        await c.disconnect()
    finally: e.stop()


async def part_timer(url):
    e = Night(5, ON, (23, 0))
    try:
        c = await e.connect(); await e.is_(NIGHT, "a timer at night")
        c.send_voice_assistant_timer_event(Tm.VOICE_ASSISTANT_TIMER_FINISHED, "t1", "tea", 60, 0, False)
        ring = lambda: [int(x) for x in re.findall(r"earcon: 5760 samples @ 48000 Hz, peak (\d+)", e.text())]
        await until(lambda: len(ring()) >= 3)
        check(abs(ring()[-1] - fv.RING_PEAK) <= 3, f"rings as loud as by day ({ring()[-1]} of {fv.RING_PEAK})")
        e.key(KEY_VOLUMEDOWN); await until(lambda: e.prop("MainVolume") == 30)
        check(e.prop("MainVolume") == 30 and e.vol == 20, f"a volume key while it rings moves the ring, not the night's volume ({e.prop('MainVolume')}, {e.vol})")
        c.media_player_command(e.player, command=2)
        await e.at((7, 0), False); check(e.vol == 30, f"... and it is the volume by day ({e.vol})")
        await c.disconnect()
    finally: e.stop()


async def main():
    httpd = ThreadingHTTPServer(("127.0.0.1", fv.HTTP_PORT), fv.Handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    async def part(f):
        lines = []; out.set(lines)
        try: await f(f"http://127.0.0.1:{fv.HTTP_PORT}/silence.wav")
        except Exception: check(False, f"{f.__name__}: {traceback.format_exc()}")
        return lines
    for lines in await asyncio.gather(*(part(f) for f in (part_night, part_clock, part_summer, part_page, part_volumes, part_timer))):
        print("\n".join(lines))
    httpd.shutdown()
    print("FAIL" if check.failed else "PASS")
    sys.exit(1 if check.failed else 0)

if __name__ == "__main__": asyncio.run(main())
