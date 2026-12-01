#!/usr/bin/env python3
"""Bluetooth speaker software-volume checkbox: real settings API and persistence."""
import gzip
import os
from pathlib import Path
import subprocess
import tempfile

from webclient import Browser, wait_port, req

ROOT = Path(__file__).resolve().parents[1]
NAME = 'bluetooth_speaker_software_volume'
PORT = 17844


def settings_of(browser):
    state = browser.state()
    assert state is not None, 'settings state request failed'
    return {setting['name']: setting for setting in state['settings']}


def main():
    with tempfile.TemporaryDirectory(prefix='hassmic-software-volume-') as directory:
        state = Path(directory) / 'state'
        state.mkdir()
        (state / 'adopted').write_text('ha\n')
        env = dict(os.environ, HASSMIC_STATE=str(state), HASSMIC_BT_DEV='/dev/null',
                   HASSMIC_CAP=str(ROOT / 'testdata/alexa_espeak.raw'),
                   HASSMIC_PLAY=str(Path(directory) / 'play.raw'),
                   HASSMIC_ARB_ADDR='127.255.255.255',
                   HASSMIC_MDNS_FILE=str(Path(directory) / 'mdns'),
                   HASSMIC_MODELS=str(Path(directory) / 'models'))
        browser_key = None
        for restart in (False, True):
            with (Path(directory) / 'log').open('a') as log:
                proc = subprocess.Popen([str(ROOT / 'build/hassmic-host'), '-P', 'esphome',
                    '-p', str(PORT), '-W', str(PORT + 1), '-a', '0', '-z', '0', '-o', '0'],
                    env=env, stderr=log, stdout=log)
                try:
                    wait_port(PORT + 1)
                    assert proc.poll() is None, 'test daemon exited during startup'
                    b = Browser(PORT + 1, browser_key)
                    assert b.login_with_button(proc), 'settings login failed'
                    browser_key = b.sk
                    settings = settings_of(b)
                    assert NAME in settings, 'software-volume checkbox is missing from settings'
                    assert settings[NAME]['type'] == 'bool' and settings[NAME]['label'] == 'Software volume control'
                    status, headers, script = req(PORT + 1, 'GET', '/app.js')
                    if headers.get('Content-Encoding') == 'gzip': script = gzip.decompress(script)
                    assert status == 200 and (NAME + ": { parent: 'bluetooth_speaker'").encode() in script
                    assert settings[NAME]['value'] == int(restart), 'default off / saved on not respected'
                    if restart:
                        assert b.set(**{NAME: 'off'}).get('applied') == 1
                        assert settings_of(b)[NAME]['value'] == 0
                        print('ok: software volume survives restart and can be switched off')
                        continue
                    assert b.set(**{NAME: 'on'}).get('applied') == 1
                    assert NAME + '=on' in (state / 'config').read_text()
                    assert settings_of(b)[NAME]['value'] == 1
                    status, _, exported = b.call('GET', '/api/export')
                    assert status == 200 and NAME.encode() not in exported, 'speaker compatibility is not exported to other Echos'
                    assert b.set(**{NAME: 'invalid'}).get('applied', 0) == 0
                    assert settings_of(b)[NAME]['value'] == 1
                    print('ok: default off, enable, persist, invalid input, no cross-Echo export')
                finally:
                    proc.terminate()
                    proc.wait(timeout=10)


if __name__ == '__main__':
    main()
