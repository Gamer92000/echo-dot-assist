#!/usr/bin/env python3
"""Build Cube artifacts with an installed Android SDK/NDK; no device writes."""
import argparse, hashlib, json, os, re, shutil, subprocess, zipfile
from pathlib import Path

ROOT=Path(__file__).resolve().parents[2]
def run(args):
    subprocess.run([str(v) for v in args],cwd=ROOT,check=True)
def git(*args):
    os.environ['TZ']='UTC0'
    return subprocess.check_output(["git", *args],cwd=ROOT,text=True).strip()

def select_ndk(sdk,explicit=None):
    host='windows-x86_64' if os.name=='nt' else 'linux-x86_64'
    driver='armv7a-linux-androideabi28-clang'+('.cmd' if os.name=='nt' else '')
    def compiler(ndk):return ndk/'toolchains/llvm/prebuilt'/host/'bin'/driver
    if explicit is not None:
        choices=[explicit]
    else:
        choices=sorted((sdk/'ndk').glob('*'),key=lambda p:tuple(int(v) for v in re.findall(r'\d+',p.name)),reverse=True)
        choices.append(ROOT/'toolchain/android-ndk-r21e')
    for ndk in choices:
        if compiler(ndk).is_file():return compiler(ndk)
    raise SystemExit('No usable Android NDK for '+host+'. Pass --ndk NDK_ROOT, install one under the SDK, or use toolchain/android-ndk-r21e.')

def plugin_defines():
    # Read the same public index keys and replay floors as the upstream Makefile.
    conf=dict(re.findall(r'^(\w+)=(.*)$',(ROOT/'keys/plugins.conf').read_text(encoding='utf8'),re.M))
    values={k:v.strip() for k,v in conf.items()}
    if not re.fullmatch(r'https://[^\s\'"]+/',values['PLUGIN_INDEX']):raise ValueError('Invalid plugin index URL')
    import importlib.util
    spec=importlib.util.spec_from_file_location('cube_otatool',ROOT/'scripts/otatool.py')
    otatool=importlib.util.module_from_spec(spec);spec.loader.exec_module(otatool)
    for name in ['PLUGINS_PUB','PLUGINS_PUB2']:
        data=(ROOT/values[name]).read_bytes() if values[name] else b''
        if data and (len(data)!=32 or otatool.weak(data)):raise ValueError('Invalid plugin public key')
        values[name]=data.hex()
    if not values['PLUGINS_PUB']:raise ValueError('Missing plugin public key')
    if values['PLUGINS_PUB2'] and (values['PLUGINS_PUB2_WITH'].lower()!=values['PLUGINS_PUB'] or values['PLUGINS_PUB2']==values['PLUGINS_PUB']):raise ValueError('Invalid plugin key rotation')
    flags=[f'-D{k}="{values[k]}"' for k in ['PLUGIN_INDEX','PLUGINS_PUB','PLUGINS_PUB2']]
    for k in ['PLUGINS_LEAST_INDEX','PLUGINS_LEAST_REVOKED']:
        if not re.fullmatch(r'[0-9]{1,12}',values[k]):raise ValueError('Invalid plugin serial floor')
        flags.append(f'-D{k}={values[k]}LL')
    return flags

def selinux_policy():
    # Keep one policy source: only the root launcher's domain differs on Magisk.
    policy=(ROOT/'scripts/system/sepolicy-hassmic.rules').read_text(encoding='utf8')
    return ('# Generated from scripts/system/sepolicy-hassmic.rules; su -> magisk.\n'
            + re.sub(r'\bsu\b','magisk',policy)
            + '\nenforce hassmic\nenforce hassmic_plugin\n')

def build(sdk,java,stock,ndk=None):
    clang=select_ndk(sdk,ndk)
    platform=sorted((sdk/'platforms').glob('android-*'),key=lambda p:int(p.name.split('-')[1]))[-1]
    buildtools=sorted((sdk/'build-tools').iterdir(),key=lambda p:tuple(int(v) for v in re.findall(r'\d+',p.name)))[-1]
    out=ROOT/'build/gazelle';out.mkdir(parents=True,exist_ok=True)
    javaout=out/'java';javaout.mkdir(exist_ok=True)
    suffix='.exe' if os.name=='nt' else ''
    run([java/'bin'/('javac'+suffix),'--release','8','-cp',platform/'android.jar','-d',javaout,*sorted((ROOT/'devices/gazelle').glob('*.java'))])
    env_java=os.environ.get('JAVA_HOME');os.environ['JAVA_HOME']=str(java)
    try: run([buildtools/('d8.bat' if os.name=='nt' else 'd8'),'--min-api','28','--lib',platform/'android.jar','--output',out,*javaout.glob('*.class')])
    finally:
        if env_java is None: os.environ.pop('JAVA_HOME',None)
        else: os.environ['JAVA_HOME']=env_java
    make=(ROOT/'Makefile').read_text(encoding='utf8')
    assets=re.search(r'^WEB := (.+)$',make,re.M).group(1).split()
    run([os.sys.executable,ROOT/'tools/geo/embed.py',ROOT/'build/geo_data.c',ROOT/'geo/borders.bin'])
    run([os.sys.executable,ROOT/'tools/embed.py',ROOT/'build/web_assets.c',*assets])
    make=(ROOT/'Makefile').read_text(encoding='utf8');section=make.split('HASSMIC :=',1)[1].split('\nHASSMIC_H',1)[0]
    # The shared Makefile now selects ring.c/ring_band.c through $(RING).
    sources=re.findall(r'(?:src|build)/[\w/.-]+\.c',section.replace('$(RING)','src/hassmic/ring.c').replace('$(SCREEN)','src/hassmic/screen_none.c'))
    sources += ['src/third_party/rnnoise/'+n+'.c' for n in ['denoise','rnn','rnn_data','pitch','kiss_fft','celt_lpc']]
    # Use the same vendored TLS implementation/configuration as the upstream Makefile.
    sources += [p.relative_to(ROOT).as_posix() for p in sorted((ROOT/'src/third_party/mbedtls/library').glob('*.c'))]
    sources += ['devices/gazelle/board.c','src/hassmic/audio_cube.c','src/hassmic/wake_pryon.c','src/hassmic/sound_pryon.c','src/hassmic/whisper_pryon.c']
    for name in ['libpryon.so','libopus.so']:
        if not (stock/name).is_file():raise SystemExit(f'Missing {stock/name}. Obtain it from your own unlocked Cube; do not redistribute Amazon libraries.')
    version=git('show','-s','--format=%cd','--date=format-local:%Y.%m.%d.%H%M%S','HEAD')
    revision=git('describe','--always','--dirty',"--exclude=*")
    built=git('show','-s','--format=%cI','HEAD')
    flags=['-O2','-Wall','-Wextra','-fPIE','-DCUBE=1','-DINSTALL_METHOD="cube"',f'-DVERSION="{version}"',f'-DBUILD="{revision}"',f'-DBUILD_TIME="{built}"','-Isrc/include','-Isrc/hassmic','-Isdk',
           '-Isrc/third_party/mbedtls/include','-Isrc/third_party/mbedtls','-Isrc/third_party/mbedtls/library',
           '-DMBEDTLS_CONFIG_FILE="hassmic_config.h"',f'-DBUILD_EPOCH={git("show","-s","--format=%ct","HEAD")}LL']
    flags += plugin_defines()
    flags += sources+['-o',str(out/'hassmic'),'-pie','-fuse-ld=lld','-Wl,--allow-shlib-undefined','-lm','-ldl','-lz',str(stock/'libpryon.so'),str(stock/'libopus.so')]
    rsp=out/'build.rsp';rsp.write_text('\n'.join('"'+v.replace('\\','/').replace('"','\\"')+'"' for v in flags))
    run([clang,'@'+str(rsp)])
    # The upstream launcher keeps its own process/UID/filter boundaries on Fire OS.
    run([os.sys.executable,ROOT/'tools/mkfilter.py',ROOT/'sdk/filter.def',ROOT/'build/plugfilter.h'])
    run([clang,'-Os','-Wall','-Wextra','-ffunction-sections','-fdata-sections','-Isrc/include','-Ibuild',
         'src/tools/plugrun.c','-o',out/'plugrun','-static','-s','-fuse-ld=lld','-Wl,--gc-sections'])
    run([clang,'-Os','-Wall','-Wextra','src/tools/runas.c','-o',out/'runas','-static','-s'])
    # Artifact imports use EDA's own isolated model compatibility check.
    run([clang,'-O2','-Wall','-Wextra','-Isrc/include','src/tools/pryon_test.c',stock/'libpryon.so',
         '-Wl,--allow-shlib-undefined','-lz','-o',out/'pryon_test'])
    manifest={'format':1,'product':'Cube Assist','version':version+'-dev','device':'gazelle','source_commit':git('rev-parse','HEAD'),'source_revision':revision,'files':{}}
    shutil.copyfile(ROOT/'scripts/cube/service.sh',out/'service.sh')
    (out/'artifact-install.sh').write_text((ROOT/'scripts/device/artifact-install.sh').read_text(),encoding='utf8',newline='\n')
    (out/'selinux.sh').write_text((ROOT/'scripts/cube/selinux.sh').read_text(),encoding='utf8',newline='\n')
    (out/'sepolicy.rules').write_text(selinux_policy(),encoding='utf8',newline='\n')
    (out/'sepolicy-mirror.sh').write_text(re.sub(r'\bsu\b','magisk',(ROOT/'scripts/system/sepolicy-mirror.sh').read_text()),encoding='utf8',newline='\n')
    # Keep upstream alignment data beside the binary; do not package the speech corpus.
    align=sorted((ROOT/'wakealign').glob('*.wa'))+sorted((ROOT/'wakealign').glob('*.was'))
    for p in align: shutil.copyfile(p,out/p.name)
    shutil.copyfile(ROOT/'wakealign/README.md',out/'wakealign-LICENSE.txt')
    for name in ['hassmic','plugrun','runas','pryon_test','artifact-install.sh','selinux.sh','sepolicy.rules','sepolicy-mirror.sh','classes.dex','service.sh','wakealign-LICENSE.txt']+[p.name for p in align]:
        manifest['files'][name]=hashlib.sha256((out/name).read_bytes()).hexdigest()
    (out/'manifest.json').write_text(json.dumps(manifest,indent=2)+'\n')
    dist=ROOT/'dist';dist.mkdir(exist_ok=True)
    with zipfile.ZipFile(dist/'cube-assist-gazelle.zip','w',zipfile.ZIP_DEFLATED) as z:
        for name in ['manifest.json',*manifest['files']]:z.write(out/name,name)
    print(json.dumps(manifest,indent=2))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--sdk',type=Path,default=Path(os.environ.get('ANDROID_HOME',str(Path.home()/'AppData/Local/Android/Sdk'))))
    p.add_argument('--java',type=Path,default=Path(os.environ['JAVA_HOME']) if os.environ.get('JAVA_HOME') else None,required=not bool(os.environ.get('JAVA_HOME')))
    p.add_argument('--ndk',type=Path,help='NDK root; otherwise use an installed SDK NDK or toolchain/android-ndk-r21e')
    p.add_argument('--stock',type=Path,required=True,help='Private directory containing this Cube\'s libpryon.so and libopus.so')
    a=p.parse_args();build(a.sdk.resolve(),a.java.resolve(),a.stock.resolve(),a.ndk.resolve() if a.ndk else None)
