"""Installer trust-boundary and failure-path tests; no device is contacted."""
import hashlib,importlib.util,json,tempfile,unittest,zipfile
from pathlib import Path
from unittest.mock import patch
spec=importlib.util.spec_from_file_location('cube_setup',Path(__file__).resolve().parents[1]/'scripts/cube/setup.py')
setup=importlib.util.module_from_spec(spec);spec.loader.exec_module(setup)

def bundle(path,mutate=None):
    files={'hassmic':b'\x7fELFtest','classes.dex':b'dex\n035\0','service.sh':b'#!/system/bin/sh\n'}
    manifest={'format':1,'device':'gazelle','version':'test','files':{k:hashlib.sha256(v).hexdigest() for k,v in files.items()}}
    if mutate:mutate(files,manifest)
    with zipfile.ZipFile(path,'w') as z:
        z.writestr('manifest.json',json.dumps(manifest))
        for k,v in files.items():z.writestr(k,v)

class Fake:
    def __init__(self,existing=False):self.existing=existing;self.commands=[];self.written={};self.services=[]
    def exists(self,path):
        if path==setup.HOOK or path==setup.TRIAL+'/run.lock':return False
        return path in self.written or self.existing and (path==setup.ROOT or path in [setup.ROOT+'/service.sh',setup.ROOT+'/original-wake-setting'])
    def shell(self,cmd,*a):
        self.commands.append(cmd)
        if cmd.startswith('cat ') and cmd.endswith('/original-wake-setting'):return '0'
        if cmd.startswith('sha256sum '):return hashlib.sha256(self.written[cmd.split()[1]]).hexdigest()+' file'
        return ''
    def put(self,data,dest,mode='600'):self.written[dest]=data
    def service(self,action,root=setup.ROOT):self.services.append((action,root))
    def connect(self):self.commands.append('reconnect')

class InstallerTests(unittest.TestCase):
    def setUp(self):self.temp=tempfile.TemporaryDirectory();self.path=Path(self.temp.name)/'bundle.zip';bundle(self.path)
    def tearDown(self):self.temp.cleanup()
    def test_valid_bundle(self):self.assertEqual(setup.validate_bundle(self.path)[0]['device'],'gazelle')
    def test_model_installer_and_probe_are_hashed_and_probe_is_executable(self):
        def add(files,manifest):
            files.update({'pryon_test':b'\x7fELFprobe','artifact-install.sh':b'#!/system/bin/sh\n'})
            manifest['files'].update({k:hashlib.sha256(files[k]).hexdigest() for k in ['pryon_test','artifact-install.sh']})
        bundle(self.path,add)
        self.assertIn('artifact-install.sh',setup.validate_bundle(self.path)[1])
        d=Fake();modes={};original=d.put
        def put(data,dest,mode='600'):modes[dest]=mode;original(data,dest,mode)
        d.put=put
        with patch.object(setup,'preflight',return_value={'original_wake_setting':'0'}),patch.object(setup,'health',return_value={'name':'Cube'}),patch.object(setup.time,'sleep'):
            setup.install(d,self.path)
        self.assertEqual(modes[setup.ROOT+'/current/pryon_test'],'700')
        self.assertEqual(modes[setup.ROOT+'/current/artifact-install.sh'],'600')
    def test_launcher_is_optional_hashed_and_executable(self):
        def add(files,manifest):
            files['plugrun']=b'\x7fELFlauncher';manifest['files']['plugrun']=hashlib.sha256(files['plugrun']).hexdigest()
        bundle(self.path,add)
        self.assertIn('plugrun',setup.validate_bundle(self.path)[1])
        d=Fake();modes={}
        original=d.put
        def put(data,dest,mode='600'):modes[dest]=mode;original(data,dest,mode)
        d.put=put
        with patch.object(setup,'preflight',return_value={'original_wake_setting':'0'}),patch.object(setup,'health',return_value={'name':'Cube'}),patch.object(setup.time,'sleep'):
            setup.install(d,self.path)
        self.assertEqual(modes[setup.ROOT+'/current/plugrun'],'700')
        def bad(files,manifest):
            files['plugrun']=b'not ELF';manifest['files']['plugrun']=hashlib.sha256(files['plugrun']).hexdigest()
        bundle(self.path,bad)
        with self.assertRaises(ValueError):setup.validate_bundle(self.path)

    def test_alignment_resources_hashed_and_allowed(self):
        def add(files, manifest):
            for name in ['alexa-en-GB.wa', 'english_mfa.was', 'wakealign-LICENSE.txt']:
                files[name] = b'resource'
                manifest['files'][name] = hashlib.sha256(files[name]).hexdigest()
        bundle(self.path, add)
        self.assertIn('english_mfa.was', setup.validate_bundle(self.path)[1])
        with zipfile.ZipFile(self.path, 'a') as z: z.writestr('unexpected.key', b'not permitted')
        with self.assertRaises(ValueError): setup.validate_bundle(self.path)

    def test_policy_bundle_is_all_or_nothing_and_hashed(self):
        def add(files,m):
            for name in ['runas','plugrun','selinux.sh','sepolicy.rules','sepolicy-mirror.sh']:
                files[name]=b'\x7fELFtest' if name in setup.OPTIONAL_BINARIES else b'policy'
                m['files'][name]=hashlib.sha256(files[name]).hexdigest()
        bundle(self.path,add);self.assertIn('sepolicy.rules',setup.validate_bundle(self.path)[1])
        def partial(files,m):
            add(files,m);del files['sepolicy.rules'];del m['files']['sepolicy.rules']
        bundle(self.path,partial)
        with self.assertRaisesRegex(ValueError,'Incomplete'):setup.validate_bundle(self.path)
        def tampered(files,m):add(files,m);files['sepolicy.rules']=b'changed'
        bundle(self.path,tampered)
        with self.assertRaisesRegex(ValueError,'Checksum'):setup.validate_bundle(self.path)

    def test_legacy_downgrade_removes_new_policy_files(self):
        d=Fake(True)
        with patch.object(setup,'preflight',return_value={'original_wake_setting':'0'}),patch.object(setup,'health',return_value={'name':'Cube'}),patch.object(setup.time,'sleep'):
            setup.install(d,self.path)
        for n in setup.POLICY_FILES:self.assertIn('rm -f '+setup.ROOT+'/current/'+n,d.commands)

    def test_policy_preflight_fails_before_stopping_existing_service(self):
        def add(files,m):
            for n in ['runas','plugrun','selinux.sh','sepolicy.rules','sepolicy-mirror.sh']:
                files[n]=b'\x7fELFtest' if n in setup.OPTIONAL_BINARIES else b'policy';m['files'][n]=hashlib.sha256(files[n]).hexdigest()
        bundle(self.path,add);d=Fake(True)
        with patch.object(setup,'preflight',return_value={'original_wake_setting':'0'}):
            with self.assertRaisesRegex(RuntimeError,'enforcing SELinux'):setup.install(d,self.path)
        self.assertFalse(d.services);self.assertFalse(d.written)

    def test_tampered_binary_refused_before_device_access(self):
        bundle(self.path,lambda f,m:f.update(hassmic=b'changed'))
        with self.assertRaises(ValueError):setup.install(None,self.path)
    def test_zip_path_escape_refused(self):
        with zipfile.ZipFile(self.path,'a') as z:z.writestr('../service.sh','bad')
        with self.assertRaises(ValueError):setup.validate_bundle(self.path)
    def test_host_shell_injection_refused(self):
        for host in ['192.0.2.10;reboot','host$(bad)','192.0.2.10:5555;id','192.0.2.10:0']:
            with self.assertRaises(ValueError):setup.endpoint(host)
    def test_wrong_device_read_only(self):
        class Wrong(Fake):
            def shell(self,cmd,*a):self.commands.append(cmd);return {'id -u':'0','getprop ro.product.device':'donut','getprop ro.build.version.sdk':'28'}.get(cmd,'')
        d=Wrong()
        with self.assertRaises(RuntimeError):setup.preflight(d)
        self.assertFalse(d.written);self.assertTrue(all(c=='id -u' or c.startswith('getprop ') for c in d.commands))
    def test_failed_first_install_restores_alexa_without_boot_hook(self):
        d=Fake()
        with patch.object(setup,'preflight',return_value={'original_wake_setting':'0'}),patch.object(setup,'health',side_effect=RuntimeError('no mic')):
            with self.assertRaises(RuntimeError):setup.install(d,self.path)
        self.assertNotIn(setup.HOOK,d.written)
        self.assertIn('settings put secure alexa_wake_word_disabled 0',d.commands)
        self.assertIn(('stop',setup.ROOT),d.services)
    def test_failed_update_restores_and_restarts_previous_installation(self):
        d=Fake(True)
        with patch.object(setup,'preflight',return_value={'original_wake_setting':'1'}),patch.object(setup,'health',side_effect=RuntimeError('no mic')):
            with self.assertRaises(RuntimeError):setup.install(d,self.path)
        self.assertEqual(d.services[-1],('start 0',setup.ROOT))
        self.assertIn('reconnect',d.commands)
        self.assertTrue(any(c.startswith('cp -a ') and c.endswith('/installation '+setup.ROOT) for c in d.commands))
        self.assertEqual(d.written[setup.ROOT+'/original-wake-setting'],b'0\n')

if __name__=='__main__':unittest.main()
