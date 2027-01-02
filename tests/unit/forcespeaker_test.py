#!/usr/bin/env python3
"""main.sh's forcespeaker block (issue #473): root's force_speaker and spk_mount, cut out of the script and run with
stand-ins for mount, umount, audio_manager_get_prop and the mixer service.  bash stands in for the Echo's mksh."""
import os, re, subprocess, sys, tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
fails = 0


def check(what, ok, extra=""):
    global fails
    print(("ok   " if ok else "FAIL ") + what + ("" if ok else f"\n     {extra}"))
    fails += 0 if ok else 1


text = open(ROOT + "/scripts/system/main.sh").read()
block = text[text.index("# >>> forcespeaker"):text.index("# <<< forcespeaker")]
cfg = next(l for l in text.splitlines() if l.startswith("cfg() {")) + "\n"

STUBS = r'''
T=$T; D=$T; SPK_ZERO=$T/hm-noplug
SPK_H2W=$T/h2w; SPK_ACC=$T/plugged
mount() {
    [ "$1 $2" = "-o bind" ] || return 1
    [ -f "$3" ] && [ -e "$4" ] || return 1
    echo "$3 on $4 type none rw" >> $T/mounts
    echo "mount $4" >> $T/calls
}
umount() { grep -v " $1 " $T/mounts > $T/mounts.new; mv $T/mounts.new $T/mounts; echo "umount $1" >> $T/calls; }
stop() { echo "stop $1" >> $T/calls; }
start() { echo "start $1" >> $T/calls; }
sleep() { [ "$1" = 10 ] && exit 0; :; }
audio_manager_get_prop() { cat $T/out 2>/dev/null; }
cfg() { echo $T/config; }
'''
class Echo:
    def __init__(self, tmp):
        self.t = tmp
        open(tmp + "/h2w", "w").write("1\n")
        open(tmp + "/plugged", "w").write("1\n")
        open(tmp + "/config", "w").close()
        open(tmp + "/out", "w").write("SPEAKER##\n"); open(tmp + "/mounts", "w").close(); open(tmp + "/calls", "w").close()

    def config(self, s): open(self.t + "/config", "w").write(s)
    def out(self, s): open(self.t + "/out", "w").write(s + "\n")
    def mounts(self): return open(self.t + "/mounts").read()
    def calls(self): return open(self.t + "/calls").read().splitlines() if os.path.exists(self.t + "/calls") else []

    def run(self, what):
        open(self.t + "/calls", "w").close()
        b = block.replace("/proc/mounts", self.t + "/mounts").replace("/dev/hm-noplug", self.t + "/hm-noplug").replace("/sys/devices/virtual/switch/h2w/state", self.t + "/h2w").replace("/sys/bus/platform/drivers/Accdet_Driver/accdet_plugged", self.t + "/plugged").replace("/system/bin/audio_manager_get_prop", "audio_manager_get_prop")
        sh = cfg + b + STUBS + "\n" + what
        r = subprocess.run(["bash", "-c", sh], env=dict(os.environ, T=self.t), text=True, capture_output=True)
        if r.returncode: print(r.stdout, r.stderr, file=sys.stderr)
        return r.stdout


with tempfile.TemporaryDirectory() as tmp:
    e = Echo(tmp)
    check("off by default: nothing mounted", e.run("force_speaker") == "" and e.mounts() == "", e.run("force_speaker"))
    e.config("force_speaker=off\n")
    check("off in state/config: nothing mounted", e.run("force_speaker") == "" and e.mounts() == "")
    e.config("force_speaker=on\n"); e.out("SPEAKER##")
    out = e.run("force_speaker")
    check("on: both jack files of the mixer read 0", "force-speaker: on, the jack reads empty for the mixer" in out
          and "0" == open(tmp + "/hm-noplug").read().strip()
          and e.mounts().count("hm-noplug") == 2 and tmp + "/h2w" in e.mounts() and tmp + "/plugged" in e.mounts(), (out, e.mounts()))
    check("on, already SPEAKER: mixer left alone", "restarted" not in out and not [c for c in e.calls() if c.startswith(("stop", "start"))], (out, e.calls()))
    out = e.run("force_speaker")
    check("on again: already mounted, not mounted twice", e.mounts().count("hm-noplug") == 2 and "restarted" not in out, (out, e.mounts()))
    e.out("AUX##")
    out = e.run("spk_fix=0; spk_n=0; force_speaker")
    check("mixer on AUX: restarted", "was on AUX, restarted (1 of 3)" in out and [c for c in e.calls() if c.startswith(("stop", "start"))] == ["stop mixer", "start mixer"], (out, e.calls()))
    e.out("AUX##")
    out = e.run("spk_fix=0; spk_n=0; force_speaker")
    check("AUX twice: restarted again", "restarted (1 of 3)" in out and [c for c in e.calls() if c.startswith(("stop", "start"))] == ["stop mixer", "start mixer"], (out, e.calls()))
    e.out("AUX##")
    out = e.run("spk_fix=3; spk_n=0; force_speaker")
    check("three restarts already: left alone", "restarted" not in out and not [c for c in e.calls() if c.startswith(("stop", "start"))], (out, e.calls()))
    e.config("force_speaker=off\n")
    out = e.run("force_speaker")
    check("off: mounts removed and mixer restarted", "force-speaker: off, the jack detector decides again" in out
          and e.mounts() == "" and [c for c in e.calls() if c.startswith(("umount", "stop", "start"))] == ["umount " + tmp + "/plugged", "umount " + tmp + "/h2w", "stop mixer", "start mixer"], (out, e.mounts(), e.calls()))
    e.config("force_speaker=off\nforce_speaker=on\n"); e.out("SPEAKER##")
    out = e.run("force_speaker")
    check("last line wins", "force-speaker: on" in out and e.mounts().count("hm-noplug") == 2, out)
    e.config(""); e.run("force_speaker")
    e.config("force_speaker=on\n"); os.remove(tmp + "/h2w"); e.out("SPEAKER##")
    out = e.run("force_speaker")
    check("one sysfs file missing (the Echo 4): the other one mounted", "force-speaker: on" in out
          and e.mounts().count("hm-noplug") == 1 and tmp + "/plugged" in e.mounts() and tmp + "/h2w" not in e.mounts(), (out, e.mounts()))
    e.config(""); e.run("force_speaker"); e.config("force_speaker=on\n"); os.remove(tmp + "/plugged"); e.out("SPEAKER##")
    out = e.run("force_speaker")
    check("neither sysfs file there: not mounted, nothing said", "force-speaker:" not in out and e.mounts() == "", out)
    e.config("force_speaker=off\n"); out = e.run("force_speaker")
    check("off with nothing mounted: no mixer restart", "force-speaker:" not in out and not [c for c in e.calls() if c.startswith(("stop", "start"))], (out, e.calls()))
    e.config("force_speaker=on\n"); open(tmp + "/h2w", "w").write("1\n"); open(tmp + "/plugged", "w").write("1\n")
    out = e.run("spk_mount; echo rc=$?")
    check("spk_mount at the firewall start mounts before the mixer", "rc=0" in out and e.mounts().count("hm-noplug") == 2, out)

# main.sh wiring: netwatch calls force_speaker every round, firewall mounts before the mixer starts
start = text.index("\nnetwatch() {\n") + 1
netwatch = text[start:text.index("\n}\n", start) + 3]
check("netwatch looks every round", re.search(r"^        force_speaker$", netwatch, re.M), netwatch[:500])
check("firewall start mounts before the mixer starts",
      re.search(r"^firewall\)\n    spk_mount\s+#", text, re.M), text[-1500:])

# every model with Amazon's mixer says so in board.c, and no other does (the setting's presence there)
for m in sorted(os.listdir(ROOT + "/devices")):
    d = f"{ROOT}/devices/{m}"
    if not os.path.isfile(f"{d}/device.mk"): continue
    mk = open(f"{d}/device.mk").read(); bc = open(f"{d}/board.c").read()
    mixer = "src/hassmic/audio_mixer.c" in mk
    check(f"{m}: board.audio_mixer matches the mixer backend", ("audio_mixer = 1" in bc) == mixer, (mk, bc))

# settings.c: the setting exists, off by default, page only, exported nowhere
st = open(ROOT + "/src/hassmic/settings.c").read()
row = re.search(r'\[FORCE_SPEAKER\]\s*=\s*\{\s*"force_speaker",\s*"Force built-in speaker",\s*"Sound",\s*NULL,\s*S_BOOL,\s*0,\s*1,\s*0,\s*0\s*\}', st)
check("setting force_speaker: Sound, bool, off by default, not exported, page only", row is not None)
check("the setting is listed only with a mixer and a jack", "case FORCE_SPEAKER: return board.audio_mixer && jack_present();" in st)
print("forcespeaker: " + ("ok" if not fails else f"{fails} failed"))
sys.exit(1 if fails else 0)
