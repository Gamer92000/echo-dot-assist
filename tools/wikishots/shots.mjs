// Screenshots of the settings page for the wiki (docs/wiki/img/settings/), from the PC build in a headless browser.
//
//   make build/hassmic-host && (cd tools/wikishots && npm ci)
//   node tools/wikishots/shots.mjs            the pictures the wiki's pages use, made again, light and dark
//   node tools/wikishots/shots.mjs --all DIR  every page and every card into DIR, to pick new ones from
//
// build/hassmic-host runs with a state folder of its own on ports of its own (-a 0: no arbitration, so it never
// meets a real Echo on the network), a stand-in Home Assistant (ha.py, .venv's aioesphomeapi) connects, so the page
// shows what it shows on a set-up Echo, and the action button (SIGUSR2) logs the browser in.  Pictures are named
// page-<page>-<light|dark>.png (the top of the page, 1200 x 820), card-<page>--<card title>-<light|dark>.png, and
// login-<light|dark>.png, login-waiting-<light|dark>.png (the login box before and after Ask the Echo).
// A browser: $BROWSER (Firefox or Chrome; puppeteer-core brings none), else the system's Firefox.
import puppeteer from 'puppeteer-core';
import { spawn } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const ROOT = path.resolve(new URL('../..', import.meta.url).pathname);
const WIKI = path.join(ROOT, 'docs', 'wiki');
const DEST = path.join(WIKI, 'img', 'settings');
const all = process.argv[2] === '--all';
const OUT = all ? path.resolve(process.argv[3] || 'wikishots') : fs.mkdtempSync(path.join(os.tmpdir(), 'hm-shots-out-'));
const PAGES = ['overview', 'voice', 'wake', 'sound', 'lights', 'features', 'plugins', 'echos', 'compare', 'models', 'system'];
const WEB = 28991, PORT = 26991;

// the names the pages use: only those are written into docs/wiki/img/settings/ (and old ones removed)
const used = new Set();
for (const f of fs.readdirSync(WIKI).filter((f) => f.endsWith('.md'))) {
  for (const m of fs.readFileSync(path.join(WIKI, f), 'utf8').matchAll(/img\/settings\/([A-Za-z0-9._-]+\.png)/g)) used.add(m[1]);
}
const browserPath = process.env.BROWSER || ['/usr/lib/firefox/firefox', '/usr/bin/firefox', '/Applications/Firefox.app/Contents/MacOS/firefox']
  .find((p) => fs.existsSync(p));
if (!browserPath) { console.error('wikishots: no browser: set BROWSER to Firefox or Chrome'); process.exit(1); }

fs.mkdirSync(OUT, { recursive: true });
const state = fs.mkdtempSync(path.join(os.tmpdir(), 'hm-shots-'));
fs.writeFileSync(path.join(state, 'speaker-gain'), '6\n');
// wake word clips (wakeclip.c) kept, so the Wake word page lists some: 7.5 s of silence each, as the index names them
{
  const dir = path.join(state, 'wakeclips'), now = Math.floor(Date.now() / 1000), n = 120000;
  const wav = Buffer.alloc(44 + n * 2);
  wav.write('RIFF', 0); wav.writeUInt32LE(36 + n * 2, 4); wav.write('WAVEfmt ', 8); wav.writeUInt32LE(16, 16); wav.writeUInt16LE(1, 20);
  wav.writeUInt16LE(1, 22); wav.writeUInt32LE(16000, 24); wav.writeUInt32LE(32000, 28); wav.writeUInt16LE(2, 32); wav.writeUInt16LE(16, 34);
  wav.write('data', 36); wav.writeUInt32LE(n * 2, 40);
  fs.mkdirSync(dir);
  const kept = [[1, 3 * 3600, 'd', 'no_speech'], [2, 50 * 60, 'n', 'near_miss'], [3, 5 * 60, 'd', 'detected']];
  for (const [id] of kept) fs.writeFileSync(path.join(dir, `${id}.wav`), wav);
  fs.writeFileSync(path.join(dir, 'index'), kept.map(([id, ago, k, o]) => `${id} ${now - ago} ${k} 0 ${o} Alexa\n`).join(''));
  fs.writeFileSync(path.join(state, 'config'), 'wake_clips=on\n');
}
const env = { ...process.env, HASSMIC_STATE: state, HASSMIC_CAP: `${ROOT}/testdata/alexa_espeak.raw`,
  HASSMIC_PLAY: path.join(state, 'play.raw'), HASSMIC_MDNS_FILE: path.join(state, 'none'), HASSMIC_MODELS: path.join(state, 'models'),
  HASSMIC_FAKE_WHISPER: '1', HASSMIC_ADB_OPEN: path.join(state, 'adb-open.root'), HASSMIC_LOG: path.join(state, 'log'),
  HASSMIC_CLOCK_SYNCED: '1', HASSMIC_FAKE_SPEAKER_GAIN: path.join(state, 'speaker-gain'), HASSMIC_LOGIN_MS: '60000:300',
  HASSMIC_PLUGIN_DOMAIN: 'plugin' };      // the sandbox as on an installed Echo (the PC has no SELinux)
// under the plugins' launcher where it is built (make host), so the Plugins page shows what an Echo shows
const launcher = fs.existsSync(`${ROOT}/build/plugrun-host`) ? [`${ROOT}/build/plugrun-host`, '-L', '--'] : [];
const host = spawn(launcher[0] || `${ROOT}/build/hassmic-host`, [...launcher.slice(1), ...(launcher.length ? [`${ROOT}/build/hassmic-host`] : []), '-P', 'esphome', '-p', String(PORT), '-n', 'Echo Dot 3 5695c4', '-L', '-z', '0',
  '-o', '0', '-a', '0', '-W', String(WEB)], { env, stdio: ['ignore', 'ignore', fs.openSync(path.join(state, 'stderr'), 'w')] });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
await sleep(1500);
const ha = spawn(`${ROOT}/.venv/bin/python`, [path.join(ROOT, 'tools', 'wikishots', 'ha.py'), String(PORT)], { stdio: 'inherit' });
await sleep(2500);

const slug = (t) => t.toLowerCase().replace(/[^a-z0-9]+/g, '-').replace(/^-|-$/g, '');
const browser = await puppeteer.launch({ browser: browserPath.includes('firefox') ? 'firefox' : 'chrome', executablePath: browserPath, headless: true });
let failed = false;
try {
  const page = await browser.newPage();
  await page.setViewport({ width: 1200, height: 820, deviceScaleFactor: 1 });
  const theme = (t) => page.evaluate((t) => { localStorage.setItem('hm.theme', JSON.stringify(t)); document.documentElement.dataset.theme = t; }, t);
  // 'load', not 'networkidle0': in Chrome the page never counts as idle, and goto gave up after 30 s (Chrome 159)
  await page.goto(`http://127.0.0.1:${WEB}/`, { waitUntil: 'load' });
  await page.waitForSelector('.login-card #ask', { visible: true, timeout: 10000 });
  const card = async (name) => { for (const t of ['light', 'dark']) { await theme(t); await (await page.$('.login-card')).screenshot({ path: `${OUT}/${name}-${t}.png` }); } };
  await card('login');
  await page.click('#ask');
  await page.waitForFunction(() => document.body.innerText.includes('Waiting'), { timeout: 10000 });
  await card('login-waiting');
  host.kill('SIGUSR2');                                                 // the action button
  await page.waitForFunction(() => location.hash.startsWith('#/') || document.querySelector('nav'), { timeout: 15000 });
  await sleep(4500);                                                    // the "Logged in" note gone
  for (const t of ['light', 'dark']) {
    await theme(t);
    for (const id of PAGES) {
      await page.goto(`http://127.0.0.1:${WEB}/#/${id}`, { waitUntil: 'load' });
      await sleep(1300);                                                // drawn, with what the page asks the Echo for
      const pid = id.replace('/', '-');
      await page.screenshot({ path: `${OUT}/page-${pid}-${t}.png` });
      const seen = {};
      for (const c of await page.$$('.card')) {
        const box = await c.boundingBox();
        if (!box || box.width < 50 || box.height < 30) continue;
        const title = await c.evaluate((e) => ((e.querySelector('.sub-head, h2, h3, .card-head, b, strong') || e).innerText || '').split('\n')[0].trim());
        let n = slug(title || 'card').slice(0, 40) || 'card';
        seen[n] = (seen[n] || 0) + 1; if (seen[n] > 1) n += `-${seen[n]}`;
        // in view first: on a page taller than the window, Firefox's element shot of a card below the fold came out
        // shifted by the scroll (the Wake word page with its clips, 2026-12-13)
        await c.evaluate((e) => e.scrollIntoView({ block: 'start' })); await sleep(100);
        await c.screenshot({ path: `${OUT}/card-${pid}--${n}-${t}.png` });
      }
    }
  }
} catch (e) {
  console.error(`wikishots: ${e.message}`); failed = true;
} finally {
  await browser.close();
  ha.kill('SIGTERM');
  host.kill('SIGTERM');
}
if (failed) process.exit(1);
if (all) {
  console.log(`wikishots: ${fs.readdirSync(OUT).length} pictures in ${OUT}`);
} else {
  fs.mkdirSync(DEST, { recursive: true });
  const missing = [...used].filter((n) => !fs.existsSync(path.join(OUT, n)));
  for (const n of used) if (fs.existsSync(path.join(OUT, n))) fs.copyFileSync(path.join(OUT, n), path.join(DEST, n));
  for (const n of fs.readdirSync(DEST)) if (!used.has(n)) fs.rmSync(path.join(DEST, n));
  console.log(`wikishots: ${used.size - missing.length} pictures into docs/wiki/img/settings/`);
  if (missing.length) { console.error(`wikishots: not made (no such page or card now): ${missing.join(' ')}`); process.exit(1); }
}
