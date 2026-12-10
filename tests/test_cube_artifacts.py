"""The shipped Cube supervisor consumes EDA's model queue, including repeated restarts."""
import os, subprocess, tempfile, unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]

@unittest.skipIf(os.name == 'nt', 'POSIX supervisor fixture')
class Artifacts(unittest.TestCase):
    def test_imports_install_and_restart_without_exhausting_crash_retries(self):
        with tempfile.TemporaryDirectory() as td:
            root = Path(td)
            (root/'current').mkdir(); (root/'state').mkdir(); (root/'models').mkdir()
            (root/'original-wake-setting').write_text('0')
            (root/'current/artifact-install.sh').write_bytes((ROOT/'scripts/device/artifact-install.sh').read_bytes())
            scripts = {
                'selinux.sh': '#!/bin/sh\nexit 0\n',
                'runas': '#!/bin/sh\nshift 4\nexec "$@"\n',
                'hassmic': '''#!/bin/sh
case " $* " in *" -S "*) echo services; exit 0;; esac
[ "$HASSMIC_AED" = "$CUBE_ASSIST_HOME/aed" ] && [ "$HASSMIC_WHISPER" = "$CUBE_ASSIST_HOME/whisper" ] || exit 1
root=$CUBE_ASSIST_HOME
n=$(cat "$root/starts" 2>/dev/null); n=$((${n:-0}+1)); echo "$n" > "$root/starts"
if [ "$n" -gt 6 ]; then touch "$root/stop"
else
 mkdir -p "$root/state/artifacts/sound"
 echo "$n" > "$root/state/artifacts/sound/pryon.manifest"
 touch "$root/state/artifacts/sound.ready"
 echo sound > "$root/state/artifacts/request"
fi
trap 'exit 0' TERM INT
while :; do /bin/sleep 0.05; done
''',
            }
            for name, text in scripts.items():
                p = root/'current'/name; p.write_text(text); p.chmod(0o700)
            helper=root/'CubeAudio'
            helper.write_text("#!/bin/sh\necho 'ready local socket=test'\ntrap 'exit 0' TERM INT\nwhile :; do /bin/sleep 0.05; done\n")
            helper.chmod(0o700)
            prolog = '''
getprop() { echo 1; }
service() { echo "Service $2: found"; }
settings() { :; }
sleep() { /bin/sleep 0.03; }
app_process() {
 [ "$3" != reset ] || return 0
 exec "$CUBE_ASSIST_HOME/CubeAudio"
}
'''
            source = (ROOT/'scripts/cube/service.sh').read_text().replace('/data/local/cube-assist', td)
            script = root/'service.sh'; script.write_text(prolog+source)
            p = subprocess.run(['sh', str(script), 'supervise', '0'], capture_output=True,
                               text=True, timeout=45, env={**os.environ, 'CUBE_ASSIST_HOME':td})
            self.assertEqual(p.returncode, 0, p.stdout+p.stderr)
            self.assertEqual((root/'starts').read_text().strip(), '7')
            self.assertEqual((root/'aed/pryon.manifest').read_text().strip(), '6')
            self.assertEqual(p.stdout.count('Artifacts installed, restarting Assist: OK sound'), 6)
            self.assertFalse((root/'state/artifacts/request').exists())
            self.assertNotIn('Repeated failures', p.stdout)

if __name__ == '__main__': unittest.main()
