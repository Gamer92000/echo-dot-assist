// The Screen & apps page of an Echo Show: its cards (the home app, the apps beside it, the words and timers, music,
// idle and brightness, the light band), and each app's own settings: they come from the app itself (Android's managed
// configurations: the Echo reads the list from the APK and hands the values to the app, appcfg.h), drawn here as the
// Echo's own, with the app's name on them.  Uses app.js's h, settingRow, titled, flow, infoRow, cardHead, moreOf, echo,
// state.
'use strict';

function buildScreenPage(el, list) {
  const pick = (names) => list.filter((s) => names.includes(s.name));
  const rest = list.filter((s) => ![...BRIGHTNESS, ...WORDS, ...IDLE, 'light_band', 'music_on_screen'].includes(s.name));
  const kiosk = state.kiosk_app ? infoRow('Kiosk Satellite', null, 'The app\'s own admin page: its dashboard, screensaver, kiosk mode and the rest, here and logged in.',
    [h('button', { class: 'small', onclick: () => { location.hash = '#/screen/kiosk'; } }, 'Open its settings')]) : null;
  el.append(flow([
    titled(null, h('div', { id: 'home-app' }, homeRow()), kiosk, rest.map(settingRow)),
    appCfgBox('home'),
    appsCard(),
    appCfgBox('others'),
    pick(WORDS).length ? titled('Words and timers', pick(WORDS).map(settingRow)) : null,
    pick(['music_on_screen']).length ? titled('Music on the screen', pick(['music_on_screen']).map(settingRow)) : null,
    pick(IDLE).length ? titled('When idle', pick(IDLE).map(settingRow)) : null,
    pick(BRIGHTNESS).length ? titled(pick(BRIGHTNESS).some((s) => s.name === 'screen_adaptive_colour') ? 'Brightness and colour' : 'Brightness', pick(BRIGHTNESS).map(settingRow)) : null,
    pick(['light_band']).length ? titled('Light band', pick(['light_band']).map(settingRow)) : null,
  ].filter(Boolean)));
  loadAppCfg().then(() => setTimeout(() => loadAppCfg().catch(() => {}), 2500)).catch(() => {});   // (the Echo looks again meanwhile)
}

// ---------------------------------------------------------------- an app's own settings (appcfg.h)

// which: 'home' the home app's, 'others' every other app's
const appCfgBoxes = {};
function appCfgBox(which) {
  const box = h('div', { class: 'appcfg-box' });
  appCfgBoxes[which] = box;
  return box;
}

let appCfg = null;
async function loadAppCfg() {
  try { appCfg = (await echo.call('GET', '/api/apps/cfg')).json(); } catch (e) { appCfg = { apps: [] }; }
  drawAppCfg();
}

function drawAppCfg() {
  const sc = state.screen || {}, apps = (appCfg || {}).apps || [];
  const home = sc.home === null || sc.home === undefined ? (sc.kiosk || '') : sc.home;
  const label = (pkg) => ((sc.apps || []).find((a) => a.pkg === pkg) || {}).label || pkg;
  const card = (a) => {
    const reset = h('button', { class: 'small', onclick: () => appCfgSend(a.pkg, 'reset', `${label(a.pkg)}'s own choices again`) }, 'Its defaults');
    return h('div', { class: 'card appcfg', 'data-pkg': a.pkg },
      cardHead(`${label(a.pkg)} settings`, null, 'box', reset,
        `${label(a.pkg)} declares these itself, as Android's managed configurations. The Echo keeps what you set here and hands it to the app, which reads it as Android's restrictions for it.`),
      h('div', { class: 'appcfg-from' }, h('span', { class: 'badge' }, `from ${label(a.pkg)}`)),
      a.entries.map((e) => appCfgRow(a, e, label(a.pkg))));
  };
  if (appCfgBoxes.home) appCfgBoxes.home.replaceChildren(...apps.filter((a) => a.pkg === home && a.entries.length).map(card));
  // an app whose settings did not fit in the Echo's answer beside the others' (appcfg.c): said, not lost without a word
  const left = ((appCfg || {}).omitted || []).map((p) => h('div', { class: 'card appcfg' }, cardHead(`${label(p)} settings`, null, 'box'),
    h('p', { class: 'help' }, `${label(p)} declares more settings than the Echo hands this page at once: not shown here.`)));
  if (appCfgBoxes.others) appCfgBoxes.others.replaceChildren(...apps.filter((a) => a.pkg !== home && a.entries.length).map(card), ...left);
  reflowPage();                                              // (cards that came: the columns placed again)
}

function appCfgRow(a, e, appName) {
  const id = `ac-${a.pkg}-${e.key}`.replace(/[^A-Za-z0-9_-]/g, '_');
  const has = e.value !== undefined, v = has ? e.value : e.default;
  const send = (val, what) => appCfgSend(a.pkg, `${e.key}=${val}`, what || `${e.title}: saved`);
  let ctl;
  if (e.kind === 'bool') {
    const i = h('input', { type: 'checkbox', id, role: 'switch', onchange: () => send(i.checked ? 'true' : 'false') });
    i.checked = v === 'true';
    ctl = h('label', { class: 'switch' }, i, h('span'));
  } else if (e.kind === 'choice') {
    const sel = h('select', { id, onchange: () => send(sel.value) }, (e.choices || []).map(([cv, cl]) => h('option', { value: cv }, cl)));
    sel.value = v;
    ctl = sel;
  } else if (e.kind === 'multi') {
    const on = new Set((v || '').split('\x1f').filter(Boolean));
    ctl = h('div', { class: 'appcfg-multi', role: 'group', 'aria-label': e.title }, (e.choices || []).map(([cv, cl]) => {
      const c = h('input', { type: 'checkbox', onchange: () => {
        if (c.checked) on.add(cv); else on.delete(cv);
        send((e.choices || []).map(([x]) => x).filter((x) => on.has(x)).join('\x1f'));
      } });
      c.checked = on.has(cv);
      return h('label', { class: 'appcfg-opt' }, c, h('span', {}, cl));
    }));
  } else if (e.secret) {
    const inp = h('input', { type: 'password', id, autocomplete: 'off', placeholder: e.set ? 'Set: type to replace it' : 'Not set' });
    ctl = h('div', { class: 'appcfg-text' }, inp, h('button', { class: 'small', onclick: async () => {
      const t = inp.value; if (!t) return;
      const b = enc.encode(t);
      if (b.length > 255) { toast('255 bytes at most'); return; }
      try {
        await echo.call('POST', '/api/apps/cfg', (ctr) => `${a.pkg}\nsecret ${e.key} ${hex(seal(echo.k, ctr, b))}`);
        inp.value = ''; toast(`${e.title}: kept on the Echo, sealed on the way`); await loadAppCfg();
      } catch (x) { toast(errText(x)); }
    } }, 'Save'));
  } else {
    const inp = h('input', { type: e.kind === 'int' ? 'number' : 'text', id, value: v || '', step: e.kind === 'int' ? '1' : null });
    const save = () => { if (inp.value !== (e.value !== undefined ? e.value : e.default)) send(inp.value); };
    inp.onchange = save;
    inp.onkeydown = (k) => { if (k.key === 'Enter') inp.blur(); };
    ctl = h('div', { class: 'appcfg-text' }, inp);
  }
  const more = e.about ? moreOf(id, h('p', {}, e.about)) : null;
  return h('div', { class: 'row' + (e.kind === 'bool' ? '' : ' val') },
    h('div', { class: 'row-t' }, h('div', { class: 'row-label' }, h('label', { for: id }, e.title), more ? more.btn : null)),
    h('div', { class: 'ctl' }, ctl), more ? more.panel : null);
}

async function appCfgSend(pkg, lines, done) {
  try { await echo.call('POST', '/api/apps/cfg', `${pkg}\n${lines}`); toast(done); }
  catch (e) { toast(errText(e)); }
  await loadAppCfg();
}
