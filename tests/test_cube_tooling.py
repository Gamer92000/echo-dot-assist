"""Cube build selection and firmware checks; no device access."""
import importlib.util, tempfile, unittest
from pathlib import Path
from unittest.mock import patch
ROOT=Path(__file__).resolve().parents[1]
def load(name):
    spec=importlib.util.spec_from_file_location('cube_'+name,ROOT/'scripts/cube'/f'{name}.py')
    m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m);return m
build,setup=load('build'),load('setup')
class Device:
    def __init__(self,firmware):self.firmware=firmware
    def exists(self,path):return True
    def shell(self,cmd):return {'id -u':'0','getprop ro.product.device':'gazelle','getprop ro.build.version.sdk':'28','getprop ro.build.display.id':self.firmware,'settings get secure alexa_wake_word_disabled':'1','magisk -V':'27000'}[cmd]
class Tooling(unittest.TestCase):
    def test_cube_policy_tracks_upstream_without_forking_its_rules(self):
        import re
        expected=re.sub(r'\bsu\b','magisk',(ROOT/'scripts/system/sepolicy-hassmic.rules').read_text())
        actual=build.selinux_policy()
        self.assertEqual(actual.split('\n',1)[1],expected+'\nenforce hassmic\nenforce hassmic_plugin\n')
    def test_firmware_allowlist(self):
        for version,evidence in [('PS7717.5741N','locally tested'),('PS7718.5826N','tester-reported'),('PS7711.5272N','tester-reported')]:
            report=setup.preflight(Device(version),True)
            self.assertEqual(report['firmware'],version)
            self.assertIn(evidence,report['firmware_evidence'])
        for version in ['PS7711.5272NX','PS7711.5272','PS7718.5826NX','PS7718.5826','PS9999.1','prefixPS7717.5741N']:
            with self.assertRaisesRegex(RuntimeError,'not in the tested/reported list'):setup.preflight(Device(version))
    def test_reported_firmware_still_requires_cube_api28_and_stock_components(self):
        class WrongAPI(Device):
            def shell(self,cmd):return '25' if cmd=='getprop ro.build.version.sdk' else super().shell(cmd)
        class WrongDevice(Device):
            def shell(self,cmd):return 'other' if cmd=='getprop ro.product.device' else super().shell(cmd)
        class MissingComponent(Device):
            def exists(self,path):return path!='/system/framework/aspclient.jar'
        for device in [WrongAPI,WrongDevice,MissingComponent]:
            with self.assertRaises(RuntimeError):setup.preflight(device('PS7711.5272N'))
    def test_plugin_keys_follow_upstream_configuration(self):
        flags=build.plugin_defines()
        self.assertIn('-DPLUGINS_PUB="'+(ROOT/'keys/plugins.pub').read_bytes().hex()+'"',flags)
        with tempfile.TemporaryDirectory() as td,patch.object(build,'ROOT',Path(td)):
            root=Path(td);(root/'keys').mkdir();(root/'scripts').mkdir()
            (root/'keys/plugins.conf').write_bytes((ROOT/'keys/plugins.conf').read_bytes())
            (root/'scripts/otatool.py').write_bytes((ROOT/'scripts/otatool.py').read_bytes())
            (root/'keys/plugins.pub').write_bytes(bytes(32))
            with self.assertRaises(ValueError):build.plugin_defines()
    def test_ndk_selection(self):
        with tempfile.TemporaryDirectory() as td,patch.object(build,'ROOT',Path(td)):
            root=Path(td);sdk=root/'sdk'
            def compiler(ndk):
                host='windows-x86_64' if build.os.name=='nt' else 'linux-x86_64'
                p=ndk/'toolchains/llvm/prebuilt'/host/'bin'/('armv7a-linux-androideabi28-clang'+('.cmd' if build.os.name=='nt' else ''))
                p.parent.mkdir(parents=True,exist_ok=True);p.touch();return p
            with self.assertRaises(SystemExit):build.select_ndk(sdk)
            fallback=compiler(root/'toolchain/android-ndk-r21e');self.assertEqual(build.select_ndk(sdk),fallback)
            older=compiler(sdk/'ndk/21.4');newer=compiler(sdk/'ndk/27.1')
            (sdk/'ndk/99.0').mkdir();self.assertEqual(build.select_ndk(sdk),newer)
            explicit=compiler(root/'custom');self.assertEqual(build.select_ndk(sdk,root/'custom'),explicit)
            with self.assertRaises(SystemExit):build.select_ndk(sdk,root/'missing')
if __name__=='__main__':unittest.main()
