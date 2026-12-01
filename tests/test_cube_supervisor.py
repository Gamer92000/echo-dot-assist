"""Execute the real supervisor with fake Android services in an isolated directory."""
import os,shlex,subprocess,tempfile,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
@unittest.skipIf(os.name=='nt','POSIX shell fixture; run in Linux/WSL')
class Supervisor(unittest.TestCase):
    def run_supervisor(self,boot='late',failures=0,lease=0,stop=False,launcher=False,policy=None):
        with tempfile.TemporaryDirectory() as td:
            root=Path(td);(root/'current').mkdir();(root/'state').mkdir()
            (root/'original-wake-setting').write_text('0');(root/'protocol').write_text('esphome')
            if stop:(root/'stop').touch()
            native=root/'current/hassmic';native.write_text('#!/bin/sh\necho native >> "$TEST_ROOT/trace"\necho services\n');native.chmod(0o700)
            if launcher:
                launch=root/'current/plugrun'
                launch.write_text('#!/bin/sh\necho launcher >> "$TEST_ROOT/trace"\n[ "$1" = -L ] && [ "$2" = -- ] || exit 1\nshift 2\nexec "$@"\n');launch.chmod(0o700)
            if policy is not None:
                (root/'current/selinux.sh').write_text('#!/bin/sh\necho policy >> "$TEST_ROOT/trace"\nexit '+str(policy)+'\n')
                wrap=root/'current/runas'
                wrap.write_text('#!/bin/sh\necho domain >> "$TEST_ROOT/trace"\n[ "$1" = -Z ] && [ "$2" = u:r:hassmic:s0 ] && [ "$3" = root ] && [ "$4" = root ] || exit 1\nshift 4\nexec "$@"\n');wrap.chmod(0o700)
            prolog=r'''getprop() {
 n=$(cat "$TEST_ROOT/polls" 2>/dev/null); n=${n:-0}; n=$((n+1)); echo "$n" > "$TEST_ROOT/polls"
 if [ "$BOOT" = ready ] || { [ "$BOOT" = late ] && [ "$n" -gt 3 ]; }; then echo 1; else echo 0; fi
}
service() { if [ "$BOOT" = missing ] && [ "$2" = audio ]; then echo 'Service audio: not found'; else echo "Service $2: found"; fi; }
sleep() { /bin/sleep 0.003; }
cut() { n=$(cat "$TEST_ROOT/polls" 2>/dev/null); echo "$((100+${n:-0}))"; }
settings() { echo settings >> "$TEST_ROOT/trace"; }
timeout() { shift; "$@"; }
app_process() {
 if [ "$3" = reset ]; then echo reset >> "$TEST_ROOT/trace"; return; fi
 n=$(cat "$TEST_ROOT/attempts" 2>/dev/null);n=${n:-0};n=$((n+1));echo "$n" > "$TEST_ROOT/attempts"
 echo "audio-$n" >> "$TEST_ROOT/trace"
 [ "$n" -gt "$FAILURES" ] || return 1
 echo 'ready local socket=test';touch "$TEST_ROOT/stop"
}
'''
            # Use the shipped script; replace its fixed installation paths only in this test copy.
            source=(ROOT/'scripts/cube/service.sh').read_text().replace('/data/local/cube-assist',td)
            script=root/'service.sh';script.write_text(prolog+source)
            env={**os.environ,'TEST_ROOT':td,'BOOT':boot,'FAILURES':str(failures),'CUBE_ASSIST_HOME':td}
            # Missing audio while boot-complete must also wait.
            if boot=='missing':script.write_text(prolog.replace('[ "$BOOT" = ready ]','[ "$BOOT" = missing ] || [ "$BOOT" = ready ]')+source)
            p=subprocess.run(['sh',str(script),'supervise',str(lease)],env=env,capture_output=True,text=True,timeout=45)
            trace=(root/'trace').read_text() if (root/'trace').exists() else ''
            attempts=int((root/'attempts').read_text()) if (root/'attempts').exists() else 0
            return p,trace,attempts
    def test_late_boot_then_transient_audio_failure_recovers(self):
        p,t,n=self.run_supervisor(failures=1);self.assertEqual(p.returncode,0,p.stdout+p.stderr);self.assertEqual(n,2);self.assertIn('Waiting for Android',p.stdout);self.assertIn('attempt 1/5',p.stdout)
    def test_launcher_wraps_native_and_exits_with_it(self):
        p,t,n=self.run_supervisor(boot='ready',launcher=True)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr);self.assertIn('launcher',t);self.assertIn('native',t)
    def test_policy_precedes_helper_and_launcher_stays_outside_daemon_domain(self):
        p,t,n=self.run_supervisor(boot='ready',launcher=True,policy=0)
        self.assertEqual(p.returncode,0,p.stdout+p.stderr)
        self.assertLess(t.index('policy'),t.index('audio-1'));self.assertIn('launcher\ndomain\nnative',t)
    def test_policy_failure_starts_no_helper_or_native(self):
        p,t,n=self.run_supervisor(boot='ready',launcher=True,policy=1)
        self.assertNotEqual(p.returncode,0);self.assertEqual(n,0);self.assertNotIn('native',t);self.assertNotIn('launcher',t);self.assertIn('settings',t)
    def test_audio_retries_are_bounded(self):
        p,t,n=self.run_supervisor(boot='ready',failures=99);self.assertNotEqual(p.returncode,0);self.assertEqual(n,5);self.assertIn('settings',t)
    def test_boot_timeout_never_starts_audio(self):
        p,t,n=self.run_supervisor(boot='never');self.assertNotEqual(p.returncode,0);self.assertEqual(n,0);self.assertNotIn('reset',t);self.assertIn('120 seconds',p.stdout)
    def test_missing_audio_service_also_waits(self):
        p,t,n=self.run_supervisor(boot='missing');self.assertNotEqual(p.returncode,0);self.assertEqual(n,0)
    def test_stop_cancels_startup(self):
        p,t,n=self.run_supervisor(boot='never',stop=True);self.assertEqual(n,0);self.assertNotIn('Waiting',p.stdout)
    def test_trial_expires_while_waiting(self):
        p,t,n=self.run_supervisor(boot='never',lease=1);self.assertEqual(n,0);self.assertIn('Trial lease expired',p.stdout)
if __name__=='__main__':unittest.main()
