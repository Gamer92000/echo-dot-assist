"""Exercise the shipped policy loader with fake Magisk; never changes host policy."""
import os,subprocess,tempfile,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

@unittest.skipIf(os.name=='nt','POSIX fixture; run in Linux/WSL')
class PolicyLoader(unittest.TestCase):
    def run_loader(self,case='ok'):
        with tempfile.TemporaryDirectory() as td:
            d=Path(td)
            for n in ['plugrun','sepolicy.rules']:(d/n).write_text('fixture\n');(d/n).chmod(0o700)
            (d/'sepolicy-mirror.sh').write_text('#!/bin/sh\n! grep -q hassmic "$1" || exit 1\necho mirror\n')
            def tool(n,s):
                p=d/n;p.write_text('#!/bin/sh\n'+s);p.chmod(0o700)
            tool('getenforce','[ "$CASE" = permissive ] && echo Permissive || echo Enforcing\n')
            tool('runas','[ "$CASE" = transition ] && echo u:r:magisk:s0 || echo u:r:hassmic:s0\n')
            tool('magiskpolicy',r'''echo "$*" >> "$TEST_DIR/calls"
case "$1" in
 --print-rules) printf 'type magisk { domain }\nallow hassmic magisk fd use\n';;
 --apply)
  [ "$CASE" != compile ] || exit 1
  [ "$CASE" != dropped ] || echo 'type missing does not exist'
  [ "$CASE" != warning ] || echo 'unknown new diagnostic'
  [ "$CASE" != repeat ] || printf 'Type hassmic already exists\nType hassmic_plugin_type already exists\nType hassmic_plugin already exists\nType hassmic_plugin_file already exists\n'
  echo compiled > "$6";;
 --load) [ "$CASE" != load ] || exit 1;;
esac
''')
            source=(ROOT/'scripts/cube/selinux.sh').read_text().replace('/dev/cube-assist-policy.',td+'/cube-assist-policy.')
            (d/'selinux.sh').write_text(source)
            p=subprocess.run(['sh',str(d/'selinux.sh')],env={**os.environ,'PATH':td+':'+os.environ['PATH'],'CASE':case,'TEST_DIR':td},capture_output=True,text=True,timeout=10)
            calls=(d/'calls').read_text() if (d/'calls').exists() else ''
            self.assertFalse(list(d.glob('cube-assist-policy.*')),'temporary policy must be cleaned')
            return p,calls
    def test_success_and_idempotency(self):
        for c in ['ok','repeat']:
            p,calls=self.run_loader(c);self.assertEqual(p.returncode,0,p.stderr);self.assertIn('--live',calls)
    def test_compile_errors_never_load_partial_policy(self):
        for c in ['compile','dropped','warning','permissive']:
            p,calls=self.run_loader(c);self.assertNotEqual(p.returncode,0);self.assertNotIn('--live',calls)
    def test_load_and_transition_failure_are_fatal(self):
        for c in ['load','transition']:
            p,calls=self.run_loader(c);self.assertNotEqual(p.returncode,0)

if __name__=='__main__':unittest.main()
