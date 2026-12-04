// The settings page (web.c serves it).  One key pair per browser, kept in localStorage; each Echo approves it once
// (action button), then every request is signed: X-HM-Mac = BLAKE2b-128 keyed with K over "METHOD\nPATH\nCTR\nBODY",
// K = BLAKE2b-256 keyed with X25519(our key, the Echo's) over "hassmic web 1" + Echo key + our key.  The answers carry
// X-HM-Mac too, over "RESP\nCTR\nBODY": what the page carries from one Echo to another (settings, models) is what it sent.
'use strict';

const { x25519, x25519Public, blake2b, seal, seal2, hex, unhex } = hmcrypto;
const enc = new TextEncoder(), dec = new TextDecoder();
// v cut to max bytes of UTF-8, whole characters: the Echo counts bytes where maxlength counts UTF-16 units (an umlaut
// is one there, two here)
const fitBytes = (v, max) => { while (enc.encode(v).length > max) v = [...v].slice(0, -1).join(''); return v; };
const cat = (a, b) => { const o = new Uint8Array(a.length + b.length); o.set(a); o.set(b, a.length); return o; };
const $ = (id) => document.getElementById(id);

function store(k, v) { try { if (v === undefined) return JSON.parse(localStorage.getItem(k)); localStorage.setItem(k, JSON.stringify(v)); } catch (e) { return null; } }

// Light or dark: the system's unless picked here (the page's foot); index.html's tokens go by data-theme
const setTheme = (v) => { if (v === 'auto') delete document.documentElement.dataset.theme; else document.documentElement.dataset.theme = v; };
setTheme(store('hm.theme') || 'auto');

function myKey() {
  let sk = store('hm.sk');
  if (!sk) { const b = new Uint8Array(32); crypto.getRandomValues(b); sk = hex(b); store('hm.sk', sk); }
  const s = unhex(sk);
  return { sk: s, pub: x25519Public(s) };
}
const me = myKey();

// An Echo the page talks to: base URL ('' = the one that served the page) and its key
class Echo {
  constructor(base, hello) {
    this.base = base; this.hello = hello;
    const shared = x25519(me.sk, unhex(hello.pub));
    const msg = new Uint8Array(13 + 64);
    msg.set(enc.encode('hassmic web 1')); msg.set(unhex(hello.pub), 13); msg.set(me.pub, 45);
    this.k = blake2b(32, shared, msg);
  }
  // A counter is new with every request (the Echo takes each once) and what the page seals for an Echo is sealed under
  // it (web.c unseal, seal2): two requests under one counter would seal under one key stream.  Its last three digits at
  // random: two of this browser's tabs that ask in the same millisecond, past the shared last one, do not pick the same
  nextCtr() {
    const key = 'hm.ctr.' + this.hello.pub, last = store(key) || 0, r = new Uint16Array(1);
    crypto.getRandomValues(r);
    const c = Math.max(Date.now() * 1000 + (r[0] % 1000), last + 1);
    store(key, c);
    return c;
  }
  // body: text or bytes, or a function of the counter that returns them (what it seals is bound to this request).
  // Returns { bytes, text(), json() } once the answer's signature checks out.  Errors: 'login' (not approved here), 'old'
  // (an Echo whose answers are not signed yet: update it), 'forged', or the Echo's own words.
  // signal: an AbortSignal that gives up on it (within())
  async call(method, path, body = '', signal = undefined) {
    const ctr = String(this.nextCtr()), raw = typeof body === 'function' ? body(ctr) : body;
    const b = typeof raw === 'string' ? enc.encode(raw) : raw;
    const mac = blake2b(16, this.k, cat(enc.encode(`${method}\n${path}\n${ctr}\n`), b));
    const r = await fetch(this.base + path, { method, body: method === 'POST' ? b : undefined, signal,
      headers: { 'X-HM-Pub': hex(me.pub), 'X-HM-Ctr': ctr, 'X-HM-Mac': hex(mac) } });
    if (r.status === 401) throw new Error('login');
    const bytes = new Uint8Array(await r.arrayBuffer()), got = r.headers.get('X-HM-Mac');
    if (!r.ok) { let m = `${r.status}`; try { m = JSON.parse(dec.decode(bytes)).error || m; } catch (e) { /* not JSON */ } throw new Error(m); }
    if (!got) throw new Error('old');
    if (got !== hex(blake2b(16, this.k, cat(enc.encode(`RESP\n${ctr}\n`), bytes)))) throw new Error('forged');
    return { bytes, ctr, text: () => dec.decode(bytes), json: () => JSON.parse(dec.decode(bytes)) };      // ctr: what an answer is sealed under (seal2)
  }
  // 'approved' | 'waiting' | 'refused'; this.asked has the answer whole (why a login was refused: web.c login_ask)
  async login() {
    const r = await fetch(this.base + '/api/login', { method: 'POST', body: `${hex(me.pub)} ${browserLabel()}` });
    this.asked = await r.json();
    return this.asked.login;
  }
  // Echos of one network trust each other: let in here because `via` (an Echo this browser is approved on) vouches
  async nonce() { return (await (await fetch(this.base + '/api/vouch/nonce', { method: 'POST', body: hex(me.pub) })).json()).nonce; }
  async voucherLogin(nonce, v) {
    const body = `${hex(me.pub)} ${nonce} ${v.voucher} ${hex(enc.encode(v.via))} ${browserLabel()}`;
    return (await (await fetch(this.base + '/api/vouch/login', { method: 'POST', body })).json()).login;
  }
  async through(via) {
    const n = await this.nonce();
    const v = (await via.call('POST', '/api/vouch/issue', `${this.hello.pub} ${hex(me.pub)} ${n}`)).json();
    return this.voucherLogin(n, v);
  }
}

// ---------------------------------------------------------------- DOM helpers

function h(tag, props, ...kids) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props || {})) {
    if (v == null || v === false) continue;
    if (k === 'class') e.className = v;
    else if (k === 'html') e.innerHTML = v;
    else if (k.startsWith('on')) e[k] = v;
    else if (typeof v !== 'string' && k in e) e[k] = v;
    else e.setAttribute(k, v === true ? '' : v);
  }
  for (const c of kids.flat(Infinity)) if (c != null && c !== false) e.append(c instanceof Node ? c : document.createTextNode(String(c)));
  return e;
}

const ICONS = {
  mic: '<path d="M12 3a3 3 0 0 0-3 3v6a3 3 0 0 0 6 0V6a3 3 0 0 0-3-3z"/><path d="M5 11a7 7 0 0 0 14 0M12 18v3"/>',
  talk: '<path d="M3 5h12v8H8l-5 4z"/><path d="M15 9h6v8l-4-3h-6v-1"/>',
  speaker: '<path d="M4 9v6h4l5 4V5L8 9H4z"/><path d="M16.5 8.5a5 5 0 0 1 0 7M19 6a8.5 8.5 0 0 1 0 12"/>',
  timer: '<circle cx="12" cy="13" r="8"/><path d="M12 9v4l2.5 2.5M9 2h6"/>',
  bell: '<path d="M6 16v-5a6 6 0 0 1 12 0v5l2 2H4z"/><path d="M10 20a2 2 0 0 0 4 0"/>',
  screen: '<rect x="3" y="4" width="18" height="12" rx="2"/><path d="M8 20h8M12 16v4"/>',
  thermo: '<path d="M14 14.8V4.5a2 2 0 0 0-4 0v10.3a4 4 0 1 0 4 0z"/><path d="M12 10v6"/>',
  sun: '<circle cx="12" cy="12" r="4"/><path d="M12 2v2M12 20v2M4.9 4.9l1.4 1.4M17.7 17.7l1.4 1.4M2 12h2M20 12h2M4.9 19.1l1.4-1.4M17.7 6.3l1.4-1.4"/>',
  sparkle: '<path d="M12 3l1.8 4.7 4.7 1.8-4.7 1.8L12 16l-1.8-4.7-4.7-1.8 4.7-1.8z"/><path d="M19 15l.8 2.2 2.2.8-2.2.8L19 21l-.8-2.2-2.2-.8 2.2-.8z"/>',
  music: '<path d="M9 18V5l11-2v13"/><circle cx="6" cy="18" r="3"/><circle cx="17" cy="16" r="3"/>',
  bt: '<path d="M7 7l10 10-5 5V2l5 5L7 17"/>',
  net: '<circle cx="12" cy="12" r="2"/><path d="M16.2 7.8a6 6 0 0 1 0 8.4M7.8 16.2a6 6 0 0 1 0-8.4M19 5a10 10 0 0 1 0 14M5 19A10 10 0 0 1 5 5"/>',
  sliders: '<path d="M4 6h9M17 6h3M4 12h3M11 12h9M4 18h11M19 18h1"/><circle cx="15" cy="6" r="2"/><circle cx="9" cy="12" r="2"/><circle cx="17" cy="18" r="2"/>',
  warn: '<path d="M12 3.5l9.5 17h-19z"/><path d="M12 10v4.5M12 17.5v.01"/>',
  info: '<circle cx="12" cy="12" r="9"/><path d="M12 11v5M12 8v.01"/>',
  ha: '<path d="M3 11.5L12 4l9 7.5"/><path d="M5.5 9.5V20h13V9.5"/><circle cx="12" cy="14" r="2"/>',
  wave: '<path d="M3 12h2M7 8v8M11 5v14M15 9v6M19 7v10"/>',
  whisper: '<path d="M4 5h16v11H9l-5 4z"/><path d="M8.5 10.5h.01M12 10.5h.01M15.5 10.5h.01"/>',
  wifi: '<path d="M2 9a15 15 0 0 1 20 0M5 12.5a10 10 0 0 1 14 0M8.5 16a5 5 0 0 1 7 0"/><path d="M12 19.5v.01"/>',
  phone: '<rect x="7" y="2.5" width="10" height="19" rx="2"/><path d="M11 18h2"/>',
  box: '<rect x="5" y="2.5" width="14" height="19" rx="2"/><circle cx="12" cy="14" r="3.5"/><path d="M12 7v.01"/>',
  term: '<path d="M4 6l6 6-6 6M12 18h8"/>',
  file: '<path d="M14 3H6v18h12V7z"/><path d="M14 3v4h4M9 13h6M9 17h6"/>',
  key: '<circle cx="8" cy="15" r="4"/><path d="M11 12l9-9M16 7l3 3"/>',
  check: '<path d="M5 12.5l4.5 4.5L19 7.5"/>',
  arrow: '<path d="M5 12h14M13 6l6 6-6 6"/>',
  ext: '<path d="M14 4h6v6M20 4l-9 9"/><path d="M18 14v5a1 1 0 0 1-1 1H5a1 1 0 0 1-1-1V7a1 1 0 0 1 1-1h5"/>',
  plus: '<path d="M12 5v14M5 12h14"/>',
  minus: '<path d="M6 12h12"/>',
  pen: '<path d="M4 20h4L19 9l-4-4L4 16z"/><path d="M14 6l4 4"/>',
  link: '<path d="M10 14a4 4 0 0 0 5.7 0l3-3a4 4 0 0 0-5.7-5.7l-1 1"/><path d="M14 10a4 4 0 0 0-5.7 0l-3 3a4 4 0 0 0 5.7 5.7l1-1"/>',
  lock: '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V8a4 4 0 0 1 8 0v3"/>',
  x: '<path d="M6 6l12 12M18 6L6 18"/>',
  refresh: '<path d="M20 12a8 8 0 0 1-14.2 5"/><path d="M4 12a8 8 0 0 1 14.2-5"/><path d="M18.5 3v4h-4M5.5 21v-4h4"/>',
  ear: '<path d="M6.5 9a5.5 5.5 0 0 1 11 0c0 3.2-3.5 4.3-3.5 7.5a3 3 0 0 1-5.6 1.5"/><path d="M9.5 9a2.5 2.5 0 0 1 5 0c0 1.2-1 1.8-1.6 2.4"/>',
  trash: '<path d="M4 7h16M10 11v6M14 11v6"/><path d="M6 7l1 13h10l1-13M9 7V4h6v3"/>',
  down: '<path d="M12 4v11M7 10l5 5 5-5M5 20h14"/>',
  up: '<path d="M12 20V9M7 14l5-5 5 5M5 4h14"/>',
  dot: '<circle cx="12" cy="12" r="2.5"/>',
  eye: '<path d="M2 12s3.5-7 10-7 10 7 10 7-3.5 7-10 7S2 12 2 12z"/><circle cx="12" cy="12" r="3"/>',
  home: '<path d="M3 11.5L12 4l9 7.5"/><path d="M5.5 9.5V20h13V9.5"/><path d="M10 20v-6h4v6"/>',
  table: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 10h18M9 10v10M15 10v10"/>',
  unlock: '<rect x="5" y="11" width="14" height="10" rx="2"/><path d="M8 11V8a4 4 0 0 1 7.5-2"/>',
  menu: '<path d="M4 7h16M4 12h16M4 17h16"/>',
  search: '<circle cx="11" cy="11" r="6.5"/><path d="M16 16l4.5 4.5"/>',
};
const icon = (n) => h('span', { html: `<svg class="i" viewBox="0 0 24 24" aria-hidden="true">${ICONS[n] || ''}</svg>`, style: 'display:inline-flex' });

function browserLabel() { return (navigator.userAgentData && navigator.userAgentData.platform) || navigator.platform || 'browser'; }

// In place of the browser's confirm() and prompt(): the page's own dialog.  title, body (nodes or text), ok (the button
// that goes ahead), danger (it deletes or cuts something off), input (a text field: { label, value, max }, max in bytes
// of UTF-8 as the Echo counts), check (a value from the field: an error text, or null).  Resolves to true (or the
// field's text) when gone ahead, null otherwise.
// alt: a second way to go on beside ok, which resolves to 'alt'
function ask({ title, body = [], ok = 'OK', alt = null, danger = false, input = null, check = null }) {
  return new Promise((done) => {
    let result = null;
    const field = input ? h('input', { type: 'text', id: 'ask-field', value: input.value || '', maxlength: String(input.max || 200), autocomplete: 'off' }) : null;
    const msg = h('p', { class: 'help ask-msg' });
    if (field) field.oninput = () => { msg.textContent = ''; const v = fitBytes(field.value, input.max || 200); if (v !== field.value) field.value = v; };
    const go = h('button', { type: 'submit', class: danger ? 'danger' : 'primary' }, ok);
    const cancel = h('button', { type: 'button', onclick: () => dlg.close() }, 'Cancel');
    const other = alt ? h('button', { type: 'button', onclick: () => { result = 'alt'; dlg.close(); } }, alt) : null;
    const close = h('button', { type: 'button', class: 'icon-btn', title: 'Close', 'aria-label': 'Close', onclick: () => dlg.close() }, icon('x'));
    const form = h('form', { method: 'dialog', class: 'ask-form' },
      h('div', { class: 'modal-body' }, ...[].concat(body).map((b) => typeof b === 'string' ? h('p', {}, b) : b),
        field ? h('div', { class: 'field ask-field' }, h('label', { for: 'ask-field' }, input.label), field, msg) : null),
      h('div', { class: 'modal-foot' }, cancel, other, go));
    const dlg = h('dialog', { class: 'modal ask', 'aria-labelledby': 'ask-title' }, h('div', { class: 'modal-head' }, h('h2', { id: 'ask-title' }, title), close), form);
    form.onsubmit = (e) => {
      e.preventDefault();
      if (field) {
        const v = field.value.trim(), bad = check ? check(v) : (v ? null : 'Type something first.');
        if (bad) { msg.textContent = bad; field.focus(); return; }
        result = v;
      } else result = true;
      dlg.close();
    };
    dlg.onclose = () => { dlg.remove(); done(result); };
    document.body.append(dlg);
    dlg.showModal();
    if (field) { field.focus(); field.select(); } else cancel.focus();      // the safe button first: Enter does not go ahead by accident
  });
}

function toast(text) {
  const t = $('toast'); t.textContent = text; t.classList.add('show');
  clearTimeout(toast.t); toast.t = setTimeout(() => t.classList.remove('show'), 3200);
}
const errText = (e) => e.message === 'login' ? 'Not logged in any more: reload the page'
  : e.message === 'forged' ? 'An answer did not carry this Echo\'s signature: someone on the network may be interfering'
  : e.message === 'old' ? 'That Echo runs an older hassmic: update it first' : 'Error: ' + e.message;

// ---------------------------------------------------------------- what the settings are

// The pages, in this order; nav: the heading they stand under.  Settings come from the Echo (settings.c) with their
// group, which says their page (groups); the words are here.  Those MOVED live where people look for them, whatever
// group the Echo has them in, and a parent's children go with it.  always: a page with no settings of its own.
// sub: a page of another one's (its id "<parent>/<name>", its address #/<parent>/<name>): not in the list on the
// left, which marks the parent while it shows
const PAGES = [
  { id: 'overview', title: 'Overview', icon: 'home', always: true, intro: 'How this Echo is doing, and what you reach for most.' },
  { id: 'voice', title: 'Voice', icon: 'mic', nav: 'This Echo', groups: ['Voice'], intro: 'How the Echo hears you, and how it sounds when it does.' },
  { id: 'wake', title: 'Wake word', icon: 'ear', nav: 'This Echo', groups: ['Wake word'], intro: 'Which engine listens for the wake word. Home Assistant picks the wake word itself, from the engine\'s list (the satellite\'s "Wake word" select), and a second one in "Wake word 2" if you like: each starts its own assistant ("Assistant", "Assistant 2").' },
  { id: 'sound', title: 'Sound', icon: 'speaker', nav: 'This Echo', groups: ['Sound'], intro: 'How the Echo\'s speaker sounds. The equalizer is Amazon\'s own, applied to everything the Echo plays: replies, timers, music, Bluetooth.' },
  { id: 'lights', title: 'Lights', icon: 'sun', nav: 'This Echo', groups: ['Lights'], intro: 'The light ring. It shows listening, thinking, speaking, errors and mute whatever you set here.' },
  { id: 'screen', title: 'Screen', icon: 'screen', nav: 'This Echo', when: () => !!state.screen, intro: 'The Echo Show\'s screen: what it shows when nothing else does, and the band of light along its bottom. Pull down from the top edge of the screen for the drawer: home, the face, music, Do not disturb, screen off and the volume.' },
  { id: 'media', title: 'Music & Bluetooth', icon: 'music', nav: 'This Echo', groups: ['Music', 'Bluetooth'], intro: 'Music Assistant plays on the Echo as a Sendspin player, phones play on it over Bluetooth, and it can play on a Bluetooth speaker itself.' },
  { id: 'features', title: 'Features', icon: 'sparkle', nav: 'This Echo', groups: ['Features'], intro: 'Optional extras. While a feature is on, its entities are in Home Assistant; switched off, they are removed there. Home Assistant reconnects for a moment when you switch one.' },
  { id: 'radio', title: 'Thread & Zigbee', icon: 'net', nav: 'This Echo', groups: ['Radio'], intro: 'The Echo\'s Thread and Zigbee radio, for Home Assistant: a Thread border router or router of its own, or the radio itself for Zigbee2MQTT or a border router elsewhere. Amazon\'s own Thread border router and Zigbee hub are stopped.' },
  { id: 'plugins', title: 'Plugins', icon: 'box', nav: 'This Echo', always: true, intro: 'Programs by others that run beside hassmic on this Echo, each in a sandbox: another wake word engine, for instance. A plugin gets only what you accept when you install it, with the action button on the Echo.' },
  { id: 'plugins/browse', sub: 'plugins', title: 'Browse plugins', icon: 'box', nav: 'This Echo', always: true, intro: 'What the plugin index lists: this project\'s own plugins, reviewed, and others\' as they come. The Echo reads the list itself and checks its signature, and installs nothing you have not accepted with its action button.' },
  { id: 'echos', title: 'Echos', icon: 'net', nav: 'All your Echos', always: true, intro: 'Your Echos find each other on the local network and share a key, so nothing else on the network can join them or silence them. This runs with arbitration off too: it is also how this page finds your other Echos.' },
  { id: 'compare', title: 'Compare & copy', icon: 'table', nav: 'All your Echos', always: true, intro: 'Your Echos side by side. Click the value you want and it goes to the other Echos in that row, from whichever Echo has it; click another one to turn it around. Nothing changes until you press Apply.' },
  { id: 'models', title: 'Models', icon: 'box', nav: 'All your Echos', always: true, intro: 'Amazon\'s extra wake words and models, microWakeWord\'s models and your light ring designs: fetched, copied between Echos, kept on file.' },
  { id: 'system', title: 'System', icon: 'sliders', nav: 'This Echo\'s system', groups: ['System', 'Log'], always: true, intro: 'This Echo\'s name and network, updates, backups and troubleshooting.' },
];
const BRIGHTNESS = ['screen_brightness_auto', 'screen_brightness', 'screen_brightness_adjust', 'screen_adaptive_colour'];      // the Show's backlight, and its colour where Fire OS has that
const WORDS = ['screen_text', 'screen_text_seconds', 'screen_timers'];            // the screen UI's words.c
const IDLE = ['screen_sleep_minutes', 'screen_clock', 'date_language', 'screen_motion_keep', 'screen_motion_wake'];   // the screen's timeout, the clock in place of dark and its date, Wi-Fi motion
const MOVED = { plugins: 'plugins', plugins_community: 'plugins', light_band: 'screen', music_on_screen: 'screen', screen_brightness_auto: 'screen', screen_brightness: 'screen', screen_brightness_adjust: 'screen', screen_adaptive_colour: 'screen',
  screen_text: 'screen', screen_text_seconds: 'screen', screen_timers: 'screen', screen_clock: 'screen', date_language: 'screen', screen_sleep_minutes: 'screen', screen_motion_keep: 'screen', screen_motion_wake: 'screen',
  arbitration: 'echos', bluetooth_audio: 'media', bluetooth_speaker: 'media', wall_clock: 'media', wake_sound_removal: 'voice',
  ring_live: 'lights' };
// The cards of a settings page: [title, settings...].  A setting not named here (a new one, or a model's own) comes
// last, in a card of its own, so nothing is ever lost from the page
const LAYOUT = {
  voice: [['Microphone', 'mic_level', 'noise_reduction'], ['Mute', 'mute', 'do_not_disturb'], ['Wake sound', 'wake_sound', 'wake_sound_removal'],
          ['Requests', 'wake_word_in_request', 'end_of_request', 'stop_ends_listening', 'stop_check'], ['Calls', 'answer_by_voice'], ['Action button', 'multi_press', 'button_reset'], ['Timers', 'timer_ring', 'timer_sound', 'timer_stop_any', 'timer_stop_from_others']],
  wake: [['Engine', 'wake_engine'], ['How it hears you', 'speech_language', 'wake_word_adaptation']],
  lights: [['Brightness', 'led_auto_brightness', 'led_brightness'], ['Position', 'ring_rotation', 'light_band'], ['Connection', 'offline_ring'], ['Clock display', 'clock_display', 'clock_auto_brightness', 'clock_darkest', 'clock_brightness', 'clock_face', 'clock_12h', 'clock_timers'], ['Live from Home Assistant', 'ring_live'], ['Screen', ...BRIGHTNESS]],
};

// help: what it does, in the user's terms.  ha: also in Home Assistant (true), or for features the entities it adds.
// icon: features.  parent: shown inside that feature's card while it is on.  tag: an extra badge.
const HELP = {
  mic_level: { help: 'How loud your voice reaches speech-to-text. The Echo adjusts its gain to hold speech at this level. Raise it if quiet commands get misheard or cut off; lower it if loud speech comes out distorted. Default −26 dBFS.' },
  noise_reduction: { help: 'Takes steady background noise (fans, traffic, the dishwasher) out of what speech-to-text hears, by up to 6, 9 or 12 dB. The wake word always gets the untouched sound. Try it if commands fail in a noisy room.' },
  wake_sound: { ha: true, help: 'A tone when the Echo starts listening. Automatic plays it only when you pause after the wake word: go straight on and there is no tone, so none of its echo reaches speech-to-text; wait, and it comes about a second after the word while the Echo listens on. Speak very quietly and it may play over you, but nothing is cut off. The action button and follow-up questions keep their tone. Off keeps the sound you chose: on again, yours or Alexa\'s plays as before. Automatic is what a new Echo starts with.' },
  sound_touch: { help: 'The tone when the action button starts listening. Off keeps the sound you chose.' },
  sound_mics_off: { help: 'The tone when the microphones go off. The ring still shows it. Off keeps the sound you chose.' },
  sound_mics_on: { help: 'The tone when the microphones come back on. Off keeps the sound you chose.' },
  sound_volume: { help: 'The tone at each press of the volume keys. Off keeps the sound you chose.' },
  sound_bluetooth_on: { help: 'The chime when a phone connects. The spoken "Connected to …" is a setting of its own, "Bluetooth announcements": either can be off without the other. A login on this page, a phone\'s setup and pairing Echos borrow this sound and play it either way. Off keeps the sound you chose.' },
  sound_bluetooth_off: { help: 'The chime when a phone leaves. The spoken "Disconnected from …" is a setting of its own, "Bluetooth announcements": either can be off without the other. A refused login on this page and a failed pairing of Echos borrow this sound and play it either way. Off keeps the sound you chose.' },
  wake_sound_removal: { tag: 'Experimental', help: 'Takes the wake sound back out of what speech-to-text hears, so you can speak straight on without waiting for the tone. The Echo\'s own echo canceller leaves part of it in, about as loud as a quiet voice. Each time, the Echo finds the tone in the microphone and turns down only its few pitches. Your first second of speech then reaches Home Assistant all at once, a moment later. The log says how much was taken off each time.' },
  mute: { ha: true, help: 'Stops listening for the wake word, as the switch in Home Assistant does. The mic-off button on the Echo is a separate, hardware mute: only the button can lift it.' },
  do_not_disturb: { ha: true, help: 'Drops announcements from Home Assistant while on. The ring pulses purple when you switch it on.' },
  timer_ring: { step: 10, help: 'How long a finished timer rings before it gives up. All the way left: until someone stops it ("<wake word>, stop", the action button, or "Stop ringing" in Home Assistant; the wake word alone only pauses it while you talk). The time starts with the sound: a timer that ends while the Echo answers rings after the answer. Home Assistant\'s "Timer ringing" is on from the timer\'s end until the ring is over, so an automation can tell when nobody heard it. Default 1 min.' },
  timer_sound: { help: 'What a finished timer plays. Alexa timer and Alexa alarm: Amazon\'s own tones from the Echo\'s firmware, the ones a stock Echo rings with. Beep: a short triple beep, just as loud. Your own: a sound you upload here (MP3, WAV, OGG, or whatever else this browser plays), its first 30 seconds, played over and over; the page measures how loud it is and offers to bring it to Alexa\'s level, so one timer volume suits them all. Each Echo keeps its own, at the timer volume, and every way of stopping a ring stops it. Default Alexa timer (Beep where the firmware has no such tone).',
    unavailable: (c) => c !== 'beep' && c !== 'custom' && !((state.timer_sound || {}).present || []).includes(c),
    before: (c) => c !== 'custom' || (state.timer_sound || {}).custom_ms > 0 || (timerSoundBox().file.click(), false),
    status: () => timerSoundBox().el },
  wake_word_in_request: { help: 'Sends the wake word to Home Assistant too: speech-to-text hears "Alexa, turn on the light" instead of "turn on the light". Speech-to-text then gets the whole sentence: nothing of your first word can be cut off, and no stray end of the wake word turns up in front of the command. Meant for an AI (LLM) conversation agent, which takes the sentence either way. Home Assistant\'s built-in sentences may not recognise a command with the wake word in front; with "Prefer handling commands locally" such commands then go to the agent. "<wake word>, stop" still stops a ringing timer or music, and the wake word with nothing after it still ends quietly. A pause after the wake word is fine: Home Assistant would take the wake word for the start of your command and the pause for its end, so the Echo shortens such a pause to about half a second, leaving out only quiet. Not with Wake sound On, whose tone plays in the pause: use Automatic or Off if you pause. No effect with Home Assistant\'s wake word engine. Off by default.' },
  end_of_request: { tag: 'Experimental', help: 'Lets the Echo end a request once the person who said the wake word stops talking, not when the room goes quiet. Home Assistant ends a request on silence, so with others talking in the room it stays open and speech-to-text writes down their words after your command. The Echo knows how loud you said the wake word: quieter voices (from about 17, 14 or 11 dB under yours) no longer keep the request open, and on the Echo Dots Amazon\'s own speech detector keeps the dishes or a kettle from doing so. Relaxed waits 1.25 s after you stop, Normal 0.7 s, Aggressive 0.45 s and lets in the least of the others. It cannot tell a voice as loud as yours, and if you turn away or drop your voice mid-sentence it may end too soon: start with Relaxed. Home Assistant\'s own end still applies, so a request never runs longer than before. ESPHome only. Off by default.' },
  multi_press: { help: 'Press the action button twice quickly to skip to the next track, three times to go back to the previous one, for Music Assistant and for a phone over Bluetooth. With nothing playing (or the assistant busy) it acts as a single press. The price: a single press waits about half a second to see whether another follows, so the assistant starts, and music pauses, a moment later than without. Home Assistant\'s "Button" event hears whatever acts as a single press, never a skip. Off by default.' },
  button_reset: { help: 'Holding the action button for 10 seconds resets the Echo: its settings, its Wi-Fi and Home Assistant\'s key are gone, with a warning on the ring from 5 seconds on. Switch this off where children or guests reach the button. Holding it then shows no warning and resets nothing, and Amazon\'s own reset, at 21 seconds, is stopped too (within about 10 seconds of the switch). Short presses and Home Assistant\'s "Button" event stay as they are. You can still reset the Echo from Home Assistant ("Factory reset") and on this page (System). Keep in mind: an Echo that lost its Wi-Fi is reached by neither, and the button no longer resets it. After ten minutes without a network you can give it a new one from a phone instead, with a short press of the action button. On by default.' },
  stop_ends_listening: { help: 'Makes "<wake word>, stop" mean "be quiet". An Echo that woke up by mistake (the TV, someone talking in the room) listens for up to 15 seconds, and Home Assistant carries out whatever it heard. With this on, "<wake word>, stop" ends that at once: the Echo stops listening and nothing of it reaches Home Assistant, and when it hears both words together it does not start at all. A ringing timer, a reply, a Drop In call and music on this Echo stop as before. The cost: "<wake word>, stop the timer" no longer reaches Home Assistant (say "<wake word>, cancel the timer"), media Home Assistant plays elsewhere is paused with "<wake word>, pause" instead, and now and then the engine hears "stop" in a short command (about 2 in 350): that command is lost, say it again. Off by default.' },
  stop_check: { help: 'Amazon\'s wake word models also listen for "stop" right after the wake word, and act on it on the Echo itself: music pauses, a ringing timer, a reply or a call ends. They sometimes hear it in commands nobody said it in; the German "Alexa" model does so often ("Alexa, lauter" paused the music). With this on, the Echo only takes it for "stop" when your voice ended right after it (stop is one word): a request that goes on goes to Home Assistant as any other. With the German "Alexa" model the "stop" also has to be a clear one; one the model is unsure of is left to Home Assistant\'s speech-to-text, which stops on "stop" alone. This needs no speech-to-text and adds well under a second. A ringing timer stops at once either way. Off: every "stop" the model hears counts at once, as before. On by default.' },
  answer_by_voice: { help: 'Lets you answer a ringing call by saying "<wake word>, answer" (or "pick up"; "abnehmen", "décroche", "contesta", "rispondi", "opnemen", "răspunde") to this Echo, besides the action button and the screen. Phone calls over Bluetooth answer that way anyway; this is for Drop In with "After the action button" and for plugins\' calls, which otherwise connect only by a touch, so that nobody can listen into a room where nobody is. Only a request this Echo\'s own wake word began counts, never one Home Assistant opened (a question back, an announcement that listens, Home Assistant\'s own wake word). What it costs: Home Assistant turns speech into the words, so with this on a Home Assistant that put "answer" into such a request could answer the call, and so could a TV that says the wake word and "answer" while it rings. Say it to the Echo that rings: if another Echo takes the wake word, nothing is answered. Off by default; Home Assistant has no switch for it.' },
  timer_stop_any: { help: 'While a timer rings, whatever you say after the wake word stops it. That goes for any language and however you put it ("Alexa, stop the timer", "Alexa, Ruhe"). Without it only "stop" does, and "stop the timer" goes to Home Assistant, which has forgotten the finished timer and says none is running. The cost: a question during a ring ("how long is left on the pasta timer?") is not answered, it only stops the ring. Off by default.' },
  equalizer_bass: { ha: true }, equalizer_mid: { ha: true }, equalizer_treble: { ha: true },
  music_duck: { help: 'How far the music is turned down from the moment the wake word is heard until the reply has ended, for Music Assistant and for a phone over Bluetooth. Raise it if the Echo has trouble understanding you over loud music or an audiobook (the music is quieter in your voice, so speech-to-text hears you better); 60 is silence. 0 turns ducking off. Default 16 dB.' },
  timer_stop_from_others: { help: 'While a timer rings on this Echo, "<wake word>, stop" said to any other Echo of the network stops it too. Without it, the ring stops only when this Echo heard you itself: from the next room, or over its own ring, it may not, and another Echo takes the "stop" instead (and pauses its music). The Echos tell each other over the arbitration network, without Home Assistant, so the Echos must be in one arbitration network (Echos page), and the other Echos need this version; set it on the Echos whose rings may be ended that way. It reaches every Echo of the network: a "stop" in the bedroom ends a timer ringing in the kitchen. A "stop" that has something to end where it was heard (a ring, a reply, a call there) ends only that. "Any request stops a ringing timer" stays with the Echo that heard you. Off by default.' },
  duck_for_others: { help: 'Turns this Echo\'s music down by its own "Music ducking" while another Echo answers a wake word this one heard too, and back up when that Echo is done. Echos that hear you are near you, so their music drowns out the reply and reaches the answering Echo\'s microphones; an Echo in another room never heard the wake word and plays on. The Echos tell each other over the arbitration network, without Home Assistant, so this needs arbitration on (Echos page), on both. Each Echo that heard the wake word also turns its music down from that moment, before they have agreed which one answers. Music Home Assistant plays on the answering Echo (a radio it was asked for) does not hold the others down. If the "done" goes missing, the music comes back after about 7 seconds. Off, the music here drops only once this Echo answers itself, as before. On by default.' },
  speaker_gain: { help: 'Makes the Echo\'s own speaker louder at every volume, for an Echo that is too quiet at full volume. It raises the amplifier stage in front of the speaker, which a stock Echo leaves at +0 dB (an Echo Dot 3\'s amplifier has only 2 dB more to give; an Echo Show 5 goes in steps of 1.5 dB, the nearest one to what you pick). Owners of an Echo Dot 2 heard +6 dB loud and clean at full volume; above that, loud music near full volume can distort, and a speaker that plays distorted for long can be damaged. Raise it a step at a time and turn it down at the first crackle. The 3.5 mm jack and Bluetooth speakers are not affected. An Echo Show 8 (1st gen) is loud already at +0 dB and goes down to −6 dB for that; a 2nd gen goes up to +9 dB, below where its amplifier distorts. Default +0 dB.' },
  even_volume: { help: 'Makes every step of the volume the same: each point is 0.5 dB, each press of the volume buttons 5 dB (with "Volume button step" at its default of 10), from 1 (quiet, about 50 dB under full) to 100 (as loud as before). Without it the Echo plays a volume as a stock Echo does, where most of the change happens at one end: on an Echo Show the bottom half covers more than twice the range of the top half, and a step of one point often does nothing at all. The Echo keeps its own volume setting at the nearest step above, and turns the sound down the rest of the way itself. 0 is silent either way. A Bluetooth speaker that sets its own volume still does. Exported with the settings. On by default.' },
  volume_button_step: { help: 'How far one press of a volume button turns the volume up or down, for a call, a voice reply or a timer with a volume of its own too. A press goes to the nearest multiple of the step first: at 43 with a step of 5, up goes to 50 and down to 40. Lower it if a press changes too much. The ring has fewer lights than the volume has points, so with a small step it may look the same after a press. Home Assistant and Music Assistant still set any volume. Default 10 %.' },
  led_auto_brightness: { ha: true, help: 'The ring dims and brightens with the room, from the Echo\'s light sensor and Amazon\'s own curve, as on a stock Echo.' },
  led_brightness: { ha: true, help: 'A fixed brightness for the ring. Setting one turns auto brightness off.' },
  offline_ring: { help: 'Pulses red once Home Assistant has been gone for a minute, and goes out as soon as it is back. The Echo\'s other lights come first, and nothing shows while the microphones are off or in Do not disturb. It pulses for as long as Home Assistant is away, also at night, so it is off by default. For a calmer light, give "No Home Assistant" a design of your own under Light ring animations.' },
  clock_display: { ha: true, help: 'The clock on the front of the Echo. Off leaves it dark: no time, no timers and no text from Home Assistant either.' },
  clock_auto_brightness: { ha: true, help: 'The clock dims and brightens with the room, from the Echo\'s light sensor, as a stock Echo does. It never gets darker than Darkest level. On by default.' },
  clock_darkest: { help: 'How dark the clock may get by itself in a dark room, while auto brightness is on. Lower it if the clock is too bright at night, raise it if you cannot read it. Default 30 %.' },
  clock_brightness: { ha: true, help: 'A fixed brightness for the clock, in even steps as on a stock Echo. 0 is dark. Setting one turns the clock\'s auto brightness off. Default 100 %.' },
  clock_face: { ha: true, help: '"Time" shows the time. "Time and temperature" shows the time and the last text an automation put on the clock in turns, five seconds each: Home Assistant\'s action "clock_show" with a hold of 0 seconds sends it, for example the temperature outside as it changes. Until one arrived it shows the time. The Echo has no temperature of its own to show.' },
  clock_12h: { ha: true, help: 'The time from 1 to 12 in place of 0 to 23.' },
  clock_timers: { ha: true, help: 'While a timer runs, a dot at the top right of the clock is lit. Once less than an hour is left, the clock counts the timer down in place of the time (the one that ends first, if there are several), and while a timer rings, 00:00 fades out and in. Off keeps the time on the clock; the timer rings as always. On by default.' },
  screen_brightness_auto: { ha: true, help: 'The screen dims and brightens with the room, on Amazon\'s own curve from the Echo\'s light sensor, as "Adaptive brightness" on a stock Echo Show does. That curve is dark: under about 5 lux the screen is barely lit, and it is near full brightness only from about 100 lux. If it is too dim for you, raise "Adaptive brightness adjustment", as you would move the slider on a stock Echo Show. Off by default: the screen stays at "Screen brightness".' },
  screen_brightness: { ha: true, help: 'How bright the screen is with adaptive brightness off. Default 47 %, what the Echo ran at before this setting existed. With Kiosk Satellite installed, the Echo switches off the app\'s own adaptive brightness, so these settings set the screen.' },
  screen_brightness_adjust: { ha: true, help: 'With adaptive brightness on: Amazon\'s curve brighter (up to +100) or dimmer (down to −100), as the brightness slider moves it on a stock Echo Show in adaptive mode. At +100 a dark room\'s near-black screen is about as bright as 55 % without adaptive. 0 is Amazon\'s curve as it is.' },
  screen_adaptive_colour: { help: 'Amazon\'s "Adaptive Color" from a stock Echo Show\'s Display settings: the screen\'s white follows the room\'s light, warmer in lamplight, so at night the whole screen turns yellow. Off by default, so dashboard colours stay constant. The switch shows the device\'s current state; changes can take a few seconds. Amazon switches it off by itself while a video plays and back on after.' },
  ring_rotation: { ha: true, help: 'Where the light ring\'s fill starts. Home Assistant\'s "Light ring fill" lights that share of the ring in the light\'s colour, for a timer\'s or a washing machine\'s progress or a battery; it fills the way the volume does, from where the volume starts. Turn the start by this many LEDs, so it starts where you want it to for how the Echo stands. Only where the Echo has room for each LED\'s own animations (Home Assistant then lists "Light ring fill"). Default 0.' },
  screen_text: { help: 'What you said and the assistant\'s reply in large letters over the screen, above the band: your words smaller and grey, the reply white beside a cyan bar, both as large as they fit (a very long reply is cut at the end of the screen). They show over the face, the music and any app, Kiosk Satellite too, but not over the menu pulled down from the top. They appear as speech-to-text and the reply come in, stay while the Echo answers and for 8 seconds after, then fade; the next request takes them away at once. The screen behind them is darkened, so they stay readable over whatever it shows. A tap takes them away, over an app too (the app gets none of those touches while they show). With Wyoming only your words are shown (it tells no reply text). Off by default: what people say appears only where someone wants it to.' },
  screen_text_seconds: { help: 'How long what you said and the reply stay on the screen once the Echo is idle again, in seconds. 0 keeps them until the next request (or a timer that rings). Default 8.' },
  screen_clock: { help: 'A screen saver: where the screen would go dark (after Screen sleeps after, or 1 minute with the mic off or in Do not disturb), it shows the time across the whole screen instead, with the date under it. Until then the face shows as always. Mic off and Do not disturb get a line under the clock saying so; music playing shows its bar. A touch on the clock brings the face back (that touch does nothing else), and the timeout starts again; so does anything the Echo does: a request, a timer, a Drop In, the volume, music starting. Uses Home Assistant\'s time zone, 12-hour where the face\'s clock is. Only in place of the face: with an app or the music page in front, the screen goes dark as before. Off by default. Brightness follows the Brightness card: Adaptive brightness dims it at night.' },
  date_language: { help: 'The language the screen writes the date in: under the clock of Clock when idle, and in the drawer pulled down from the top (while no music shows there). It changes the date only: the wake word goes by Language you speak (Wake word) as before, and the screen\'s other words stay English. Useful where the wake word is found best with another language\'s sounds than your own. Same as Language you speak is the default, whatever that is set to or found by itself. Japanese is not here: the screen\'s font has no characters for it, so with Japanese as the language you speak the date is in English.' },
  screen_sleep_minutes: { help: 'How long the screen stays on after the last thing happened (a request, a touch, the volume, a timer), in minutes; then it goes dark, or shows the clock with Clock when idle on. 0: it never does either, the face stays. With the mic off or in Do not disturb it is 1 minute at most, as on a stock Echo Show; 0 keeps the screen on then too. Running timers on the screen keep it on whatever this says. Default 5, as stock.' },
  screen_motion_keep: { when: () => !!settingValue('wifi_motion'), tag: 'Experimental', help: 'Wi-Fi motion (Features) counts as something happening: while it sees motion, Screen sleeps after does not run out, so the screen goes dark, or shows the clock, only once nobody has moved for that long (plus the 30 s the sensor itself stays on after the last movement). Over an app too. Motion that starts while the clock shows leaves it there (Motion wakes the screen ends it); from a touch on, it holds the face. Wi-Fi motion sees movement between the Echo and your router, through walls as well, so someone in the next room can keep it on. Not in Do not disturb: the screen sleeps after its minute then as always. Off by default; shown while Wi-Fi motion is on.' },
  screen_motion_wake: { when: () => !!settingValue('wifi_motion'), tag: 'Experimental', help: 'A dark screen comes on when Wi-Fi motion (Features) starts seeing motion, with whatever was on it, as a touch would; with Clock when idle on, the clock gives way to the face. With Motion keeps the screen on as well, it then stays on while the motion lasts; without, for Screen sleeps after. A screen put out with Screen off in the drawer stays dark until it is touched or the Echo wakes it itself (a request, a timer); after an update, a restart of the Echo\'s software or of its screen\'s program it no longer knows, and motion wakes it again. Not in Do not disturb, so the night stays dark. Off by default; shown while Wi-Fi motion is on.' },
  screen_timers: { help: 'Timers set on this Echo, on the screen: each one\'s name (or its length) over its time left in large digits with its unit (4:59 min, 1:02:05 h, 45 s) and a bar of what is left, the one that ends first on top; a paused one in grey. When one rings it shows in orange and pulses until it is stopped, with a Stop button. A tap on the timers hides them until the next change, over an app too (the app gets none of those touches while they show). The screen stays on while timers show. What you said and the reply (Speech on screen) go before them while they show. Off by default.' },
  music_on_screen: { help: 'While a track from Music Assistant plays on this Echo, the screen shows the music page (the big cover, title, seek bar and buttons). In place of the face: only where the face is what the screen shows by itself; an app in front (Kiosk Satellite, a dashboard) is left alone. In place of the home app too: also over the app chosen as Home above (or Kiosk Satellite), which comes back when the music stops; other apps are left alone. A request, a call or a ringing timer bring the face as always, and the music page comes back when they are over. It stays until the music stops: a pause keeps it, and so does the gap between two tracks. It goes by itself only if it still shows the Playing tab: browse the library or search on it and it stays, as if opened by hand (Home in the drawer brings the home app back). Pull down the drawer and choose Face or Home, or tap the face button on the music page, and the music page stays away until the music has stopped; a face chosen that way stays as it always has, until Home in the drawer brings the home app back. Off by default.' },
  light_band: { help: 'The Echo Show has no light ring: it shows the ring\'s lights as a band along the bottom of the screen, as Alexa did. That is listening, thinking, mic off, calls, volume, timers and Home Assistant\'s "Light ring". This many pixels at the bottom are kept for it, so an app on the screen never has the band over it. 0 gives the whole screen to the apps and shows no band. Default 10, stock\'s line.' },
  bluetooth_announcements: { help: 'Says "Connected to …" and "Disconnected from …" when a phone connects or leaves, in your voice assistant\'s voice, after the chime. Only the words: the chimes are sounds of their own ("Bluetooth connected" and "Bluetooth disconnected" under Sounds), so switching this off keeps them, and they can be off with the words on. Home Assistant speaks the words, and only once "Allow the device to perform Home Assistant actions" is ticked in this Echo\'s ESPHome options (Settings → Devices & services → ESPHome → the Echo → Configure); without it there is the chime only.' },
  bluetooth_announcement_language: { help: 'The language of those sentences. Home Assistant does not tell the Echo which language your voice assistant speaks, so pick the one that matches its voice.' },
  sendspin_unpaired: { help: 'Lets any Music Assistant server on the network play here without pairing. Off: only a server given this Echo\'s "Sendspin pairing token" (a diagnostic entity in Home Assistant) may play.' },
  https_verify: { help: 'Whether the Echo checks the certificate of a Home Assistant that serves HTTPS itself. Home Assistant then gives the Echo https:// addresses for its spoken replies and announcements, usually its external URL. On (the default): the Echo plays them only from a server whose certificate a known authority signed for that very name, as a browser would. A self-signed certificate, or one that does not name the address Home Assistant gives out, is refused: replies stay silent and the log says why. Off: any certificate is taken, so someone on your network could pass the Echo audio of their own instead of Home Assistant\'s. The same goes for a Music Assistant given as https:// or wss:// (Music, Music Assistant on the screen). Media from the address set under Home Assistant media is always checked against its own CA. Plain http:// addresses are not affected.' },
  log_words: { help: "Whether the log keeps what was said to the Echo and what it answered, and the other words and names people give (timers, Wi-Fi networks, Bluetooth devices, light ring designs, the addresses of what it plays). Off (the default): such a line says only how long the text was, \"transcript: (23 characters, not logged)\", so you can still see when the Echo was spoken to, but not what was said. The log stays on the Echo for days, across restarts. On: written whole, which helps when a request is understood wrong. Lines with the same words that a part's detail adds (below) follow this switch as well. In the settings file: a choice for the household." },
  log_requests: { help: "Every step of a request: the wake word's level and score, where the request starts, the microphone's gain, whisper detection, the end of the request, sounds played, the states the Echo goes through, stop and barge-in. Detail is for looking into trouble: switch on the part you are looking into, make it happen again, then open the log. It goes off again by itself a day after the last part was switched on, so it does not fill the log and wear the Echo's storage for months. Only this Echo: not in the settings file." },
  log_arbitration: { help: "How Echos decide which one answers (every round, claim and score), the network of Echos, Drop In's signalling and call audio (a plugin's call: under Plugins), ducking for other Echos. Detail is for looking into trouble: switch on the part you are looking into, make it happen again, then open the log. It goes off again by itself a day after the last part was switched on, so it does not fill the log and wear the Echo's storage for months. Only this Echo: not in the settings file." },
  log_music: { help: "Sendspin's streams, their sync and drift, media Home Assistant plays, the music sources taking turns, and every volume change. Detail is for looking into trouble: switch on the part you are looking into, make it happen again, then open the log. It goes off again by itself a day after the last part was switched on, so it does not fill the log and wear the Echo's storage for months. Only this Echo: not in the settings file." },
  log_bluetooth: { help: "The Bluetooth proxy's scans and connections, phones and speakers over A2DP, phone calls (the exchange with the phone, the call's microphone). Detail is for looking into trouble: switch on the part you are looking into, make it happen again, then open the log. It goes off again by itself a day after the last part was switched on, so it does not fill the log and wear the Echo's storage for months. Only this Echo: not in the settings file." },
  log_network: { help: "Home Assistant's connections coming and going (ESPHome and Wyoming), the clock and time from the internet, mDNS, the look for updates, the Thread and Zigbee radio's links. Detail is for looking into trouble: switch on the part you are looking into, make it happen again, then open the log. It goes off again by itself a day after the last part was switched on, so it does not fill the log and wear the Echo's storage for months. Only this Echo: not in the settings file." },
  log_plugins: { help: "What the plugin broker, the store and the plugin index do in detail: messages, ports, connections, music and calls of plugins. A plugin's own lines are always kept (with \"Words and names in the log\" off, those of a plugin that hears requests or calls keep only how long each part was). Detail is for looking into trouble: switch on the part you are looking into, make it happen again, then open the log. It goes off again by itself a day after the last part was switched on, so it does not fill the log and wear the Echo's storage for months. Only this Echo: not in the settings file." },
  log_lights: { help: "The light ring's patterns, the live ring, the Show's band and screen, Music Assistant's API for the screen, and the sensors (Wi-Fi and ultrasound motion, sound detection's every window). Detail is for looking into trouble: switch on the part you are looking into, make it happen again, then open the log. It goes off again by itself a day after the last part was switched on, so it does not fill the log and wear the Echo's storage for months. Only this Echo: not in the settings file." },
  internet_time: { help: 'A Dot has no battery for its clock: after every power cut it starts at 1970, and only Home Assistant sets it, over the ESPHome link once it has given the Echo its encryption key (Home Assistant 2026.8 and later do that by themselves), within seconds of connecting. Over Wyoming, or while Home Assistant cannot reach the Echo, nothing does, and then every certificate looks "not yet valid": online updates, the plugin index, Download from Amazon, https:// media and Music Assistant over https:// fail, and the log counts seconds since start. On: the Echo asks an NTP server (pool.ntp.org, or the one under Time server) whenever Home Assistant has not given it the time since it started, and again every 6 hours. Home Assistant\'s time always wins: once it comes, nothing else is asked. NTP has no signature, so someone on the network path to the server could set the Echo\'s clock wrong, and with it which certificates count as valid; Home Assistant\'s time comes over its encrypted link. The plugin index keeps going by Home Assistant\'s time alone. Off by default. The Echo needs to reach the server on UDP port 123.',
    status: () => { const c = state.clock; if (!c || !c.on) return null;
      return c.state === 'failed' ? h('div', { class: 'callout bad' }, icon('warn'), h('p', {}, 'No time from the server: ', h('code', {}, c.error)))
        : c.state === 'ha' ? h('p', { class: 'help' }, 'Home Assistant gave the time: nothing is asked of the server.')
        : c.from === 'ntp' ? h('p', { class: 'help' }, `The clock was set from ${c.server || c.default}.`)
        : h('p', { class: 'help' }, `Asking ${c.server || c.default}…`); } },
  wifi_roaming: { help: 'Where your Wi-Fi has several access points under one name (a mesh, or a router with repeaters), the Echo moves to a stronger one when its signal stays weak: under -70 dBm for half a minute, to one at least 8 dB stronger and no weaker than -67 dBm. It first asks the access point where to go, where the access point offers that (802.11v), then looks for itself on the channels your network was seen on. The move takes about a quarter of a second and keeps the Echo\'s address. Without it the Echo stays on the access point it joined, however weak, until the link breaks. The Wi-Fi row above shows the access point it is on and its last moves. On by default. Off: it stays where it joined.' },
  kiosk_internet: { help: 'Kiosk Satellite may reach the internet while this is on: for its own updates and for web pages it shows (iframes, dashboards). Only that app gets out: the Echo\'s own voice satellite stays on your network except for what it needs, and Amazon\'s software stays cut off. Off: it reaches your network only, so it shows Home Assistant but cannot update itself or load outside pages. On by default. Takes effect within seconds.' },
  kiosk_mic: { help: 'Lets the Kiosk Satellite app use the microphone, for an app plugin that talks, such as a doorbell\'s two-way talk. The Echo\'s own voice satellite keeps listening for the wake word and answers during such a call (tried on the Echo Show 8, 2nd gen; new on the other Shows). In the plugin, pick "Voice communication": that source has its own processing with echo cancellation. "Automatic" picks "Camcorder" first, and that and "Voice recognition" open but give the plugin silence. Off by default. Turning it off closes the app; the Echo opens it again by itself, within half a minute. This switch sets Android\'s permission. It is no wall against the app itself: the update helper gives it the power of an adb shell, so install only an app you trust.' },
  kiosk_camera: { help: 'Lets the Kiosk Satellite app use the camera: to scan a QR code such as the Home Assistant token in its setup, or for a dashboard that shows the camera. Off by default, and while it is off the app\'s scanner cannot work. The token can also be pasted from a PC at this Echo\'s address on port 2324. Turning it off closes the app; the Echo opens it again by itself, within half a minute. As with the microphone, this sets Android\'s permission and is no wall against the app itself.' },
  kiosk_dlna: { help: 'Lets phones and media servers on your network find the Kiosk Satellite app\'s DLNA renderer and play on this Echo, Home Assistant\'s DLNA Digital Media Renderer integration included. Switch the renderer on in the app as well: it is off there by default. The Echo\'s firewall then admits, from private addresses only, the port the app names under Settings > DLNA Renderer > Server port (2326 or so; one you type in works too) while the app listens there, and the network\'s searches for renderers (UDP port 1900, multicast only) while the app alone listens there. The ports close again when the renderer stops, the app goes or this is off. DLNA has no password: while this is on, anyone on your network can play on the Echo. Off by default. Takes effect within seconds.' },
  online_updates: { help: 'Where new versions come from. Release: tested releases only. Beta: every new build, plus releases. Off: nothing is fetched. The Echo downloads them itself from the project\'s releases on GitHub, not through this browser or Home Assistant, so it needs internet access to github.com: an Echo on a network kept off the internet cannot use this, and switching it on first checks that GitHub answers. The Echo\'s "Firmware" entity in Home Assistant then shows what is new and installs it; every update is signature-checked, and the Echo falls back by itself if a new version does not stay up. Another server (a mirror on your network, a fork\'s releases on Forgejo or Gitea): Where software comes from, below.',
    status: () => { const own = ((state.sources || {}).updates || {}).url; return updCheck.busy ? h('div', { class: 'callout info' }, icon('net'), h('p', {}, own ? 'Checking that this Echo can reach the update server…' : 'Checking that this Echo can reach GitHub…'))
      : updCheck.why ? h('div', { class: 'callout bad big' }, icon('warn'), h('div', { class: 'grow' },
        h('p', {}, h('b', {}, own ? 'Online updates were not switched on: this Echo cannot reach the update server.' : 'Online updates were not switched on: this Echo cannot reach GitHub.')),
        h('p', {}, own ? `It downloads updates itself from ${own} (Where software comes from). Check that the server answers from the Echo's network, then pick a channel again.`
          : 'It downloads updates itself, so it needs to get out to the internet. Check that its network, firewall, VLAN or DNS filter lets it reach github.com, api.github.com and GitHub\'s download servers (*.githubusercontent.com) over HTTPS, then pick a channel again.'),
        h('p', { class: 'why' }, 'What failed: ', h('code', {}, updCheck.why)),
        h('button', { class: 'link', onclick: () => { updCheck.why = ''; paintStatus('online_updates'); } }, 'Dismiss')))
      : null; } },

  arbitration: { icon: 'net', ha: ['Arbitration peers'], help: 'When several Echos hear the wake word, only the one that heard you best answers; the others stay silent. Only devices listening for the same wake word compete. Off: this Echo answers every wake word it hears.',
    status: () => {
      const a = state.arbitration; if (!a || !a.arbitrates || a.mode !== 'kiosk') return null;
      if (!a.kiosk_port) return h('p', { class: 'f-bad' }, icon('warn'), h('span', {}, 'Port 2330 could not be opened, so this Echo answers every wake word. The Echo\'s log (boot.log) says why.'));
      return h('p', { class: 'f-model' }, a.kiosk_heard_s == null ? 'No claim from another Kiosk Satellite device heard yet.'
        : `Last claim from another Kiosk Satellite device: ${a.kiosk_heard_s < 90 ? a.kiosk_heard_s + ' s' : Math.round(a.kiosk_heard_s / 60) + ' min'} ago.`);
    } },
  wake_clips: { help: 'Keeps a clip of what the wake word engine heard before each wake word: the 7 seconds before the word ended and half a second after it, as the engine got it (before the Echo raises the level for speech-to-text). Amazon\'s near misses get one too. Listen to them below, or save them all to train a wake word model of your own against its false wakes. The newest 50 are kept, none longer than 7 days. They stay on this Echo: nothing sends them anywhere, only an approved browser can read them, and exports and copies leave them out. A clip can hold whatever was said in the room in those seconds. Off by default; switched off, the clips there stay until you delete them or they are a week old.' },
  wake_word_adaptation: { help: 'The Echo learns from your requests how the wake word sounds here, in your voices, your room and through its microphone. It then finds where the word ends a little more often (in tests 163 of 220 instead of 158, from the sixth request on). What it learns stays on the Echo; it forgets the oldest as new requests come. On by default.' },
  speech_language: { help: 'The language you and the others at home speak. After a wake word the Echo finds where the word ends by its sounds, and it hears those best when it knows how you say them: a German speaker\'s "Alexa" is found far better with German sounds, even with the English wake word. Those sounds come for German, English, French, Spanish and Japanese so far; for the other languages the Echo finds the word\'s end as it did before they were listed: by your time zone where it has sounds for that zone\'s language (in Brazil: English), else by the wake word\'s own (English for "Alexa"). The Echo Show also writes the date on its screen in this language, unless you pick another with Date language (Screen). Automatic takes it from your time zone in Home Assistant (Germany, Austria, Switzerland: German; France: French; Spanish-speaking America: Latin American Spanish; Romania, Moldova: Romanian; ...), else from the wake word\'s own language. Home Assistant tells the Echo only the zone\'s offset and summer time, which many countries share, so the country comes from Home Assistant\'s home location (its Home zone); near a border, or without a location, from your Wi-Fi router; with neither, only a zone set on the Echo before counts. What Automatic found shows under this row.',
    status: () => {
      const z = state.zone; if (!z || settingValue('speech_language') !== 'auto') return null;
      const lang = CHOICE_NAMES.speech_language[z.language];
      const from = { home: z.home ? `the country of Home Assistant's home location (${z.country})` : `the country of Home Assistant's home location as it was (${z.country})`,
        wifi: !z.wifi ? `the country your Wi-Fi router said before (${z.country})`
          : z.home ? `the country your Wi-Fi router says (${z.country}), as the home is close to it or its own country (${z.home}) has no zone with that time`
          : `the country your Wi-Fi router says (${z.country}), as Home Assistant has no home location`,
        kept: 'the zone set on this Echo before', guess: null, rule: null }[z.how];
      const what = lang ? `Automatic: ${lang}` : 'Automatic: no language found, so the wake word\'s own';
      const said = [z.home && `Home Assistant's home location is in ${z.home}`, z.wifi && `your Wi-Fi router says ${z.wifi}`].filter(Boolean).join(', ');
      const why = from ? `, from the time zone ${z.zone}, by ${from}.`
        : z.how === 'guess' ? `. Home Assistant\'s time zone has the same time as ${z.zone}, but ${said ? said + ', which has no zone with that time' : 'neither its home location nor your Wi-Fi router says which country this is'}.`
        : z.how === 'rule' ? '. This Echo knows no zone with Home Assistant\'s time zone.' : '. Home Assistant has not told this Echo its time zone yet.';
      const other = z.wifi && z.country && z.wifi !== z.country ? ` Your Wi-Fi router says ${z.wifi}; if that is right, pick the language above.` : '';
      return h('p', { class: 'f-model' }, what + why + other);
    } },
  wake_engine: { help: 'Amazon\'s engine is the one the Echo was built around. With microWakeWord, the engine of ESPHome\'s voice satellites, you get wake words anyone can train, at the cost of hearing them much less reliably. Home Assistant: the Echo streams its microphone and your Home Assistant listens, with openWakeWord for instance. The microWakeWord built into hassmic is deprecated: the microWakeWord plugin is the same engine in a sandbox of its own (a model file it reads can break the wake word and nothing else), and a later release takes the built-in one out. "Move to the plugin" on this page copies your models to it and, where the built-in engine listens, makes the plugin listen for the same wake words; the built-in engine keeps its own models, and switching back is one click while it is still here.',
    // the warning, a first model, or Home Assistant's side of it, before the switch; from or to Home Assistant the satellite restarts
    before: (c) => c === 'microwakeword' ? mwwSwitchDialog() : c === 'homeassistant' ? haSwitchDialog() : true,
    after: async (c, was) => { if (c === 'homeassistant' || was === 'homeassistant') await restarted(); },
    modes: {
      amazon: { title: 'Amazon\'s engine', tag: 'Default', sub: 'Pryon, with Amazon\'s models: what a stock Echo runs' },
      homeassistant: { title: 'Home Assistant', sub: 'The Echo streams its microphone, your Home Assistant listens (openWakeWord, for instance)' },
      microwakeword: { title: 'microWakeWord, built in', tag: 'Deprecated', sub: 'The open engine of ESPHome\'s voice satellites, built into hassmic. The microWakeWord plugin replaces it: the Wake word page moves your models there' },
    },
    // one row per question, one cell per choice: '+' gives, '-' costs, '' neither
    compare: [
      ['How well it hears', {
        amazon: ['+', 'Best: Amazon trained its models on vast amounts of real speech, for this very microphone array and its audio front end. Few false wakes from TV and conversation'],
        microwakeword: ['-', 'Significantly worse: expect more missed wake words, above all from across the room or over music, and more false wakes. Its small models were trained mostly on synthetic speech, never with this Echo\'s microphones and audio front end'],
        homeassistant: ['-', 'Expect it to be less reliable than Amazon\'s engine: openWakeWord\'s models, like microWakeWord\'s, are trained mostly on synthetic speech'] }],
      ['Wake words', {
        amazon: ['-', 'Amazon\'s only, no new ones: Alexa, and Echo, Computer, Amazon, Ziggy in many languages from Amazon (Models page)'],
        microwakeword: ['+', 'Any someone trained a model for: “Okay Nabu”, “Hey Jarvis”, “Hey Mycroft”, or your own from microWakeWord\'s training notebook. The same model files ESPHome devices (Home Assistant Voice PE) use. Amazon\'s, also those downloaded from Amazon, are not offered (its “Alexa” is a model of its own)'],
        homeassistant: ['+', 'Any your Home Assistant knows, openWakeWord models of your own included: the same as your other satellites, set up in one place'] }],
      ['“<wake word>, stop”', {
        amazon: ['+', 'Ends a ringing timer or a reply'],
        microwakeword: ['-', 'No: a ringing timer or a reply stops with the action button or Home Assistant only'],
        homeassistant: ['-', 'No'] }],
      ['While the Echo plays', {
        amazon: ['+', 'Listens harder while it plays music, rings or speaks, so you can talk over it'],
        microwakeword: ['-', 'No extra sensitivity: talking over it works less often'],
        homeassistant: ['-', 'No extra sensitivity'] }],
      ['Several Echos', {
        amazon: ['+', 'Wake word arbitration scores with the energies of Amazon\'s own audio front end, as stock Echos did'],
        microwakeword: ['-', 'Arbitration scores from the audio level instead: the one that answers is a rougher guess'],
        homeassistant: ['-', 'No arbitration between Echos: Home Assistant lets the first satellite that heard it answer'] }],
      ['Where it runs', {
        amazon: ['+', 'On the Echo'],
        microwakeword: ['+', 'On the Echo'],
        homeassistant: ['-', 'On your Home Assistant\'s hardware: the microphone streams there all the time, about 256 kbit/s on your network, and nothing hears the wake word while Home Assistant or the network is down'] }],
      ['Sound and whisper detection', {
        amazon: ['+', 'Work'],
        microwakeword: ['+', 'Keep working: they do not depend on the wake word engine'],
        homeassistant: ['+', 'Sound detection keeps working'] }],
      ['Setting up', {
        amazon: ['+', 'Nothing to do'],
        microwakeword: ['', 'Add a model below (asked when you pick it)'],
        homeassistant: ['-', 'Needs setting up in Home Assistant (shown when you pick it); switching restarts the satellite for a few seconds'] }],
    ] },
  radio: { after: () => radioRefresh(), help: 'What the Echo\'s 802.15.4 radio is for: Thread (Matter devices on Thread, Nanoleaf, Eve, IKEA\'s newer ones) or Zigbee (Hue, IKEA, Aqara and most sensors). One at a time: the radio has one channel. Off: neither, and Amazon\'s own stay stopped too.' },
  thread_role: { when: () => settingValue('radio') === 'thread', after: () => radioRefresh(), help: 'Border router: the Echo runs a Thread network and connects it with your home network, for Home Assistant\'s OpenThread Border Router integration (with the address under "How to use it"). Router: one more router for a Thread network that another border router runs, extending its reach. Remote radio: the radio itself, for a border router of your own on another machine.' },
  thread_nat64: { when: () => settingValue('radio') === 'thread' && settingValue('thread_role') === 'border_router', after: () => radioRefresh(), help: 'Thread devices reach IPv4 addresses (the internet, a server at home without IPv6) through the Echo: its border router translates their IPv6 into IPv4 (NAT64), and the Echo forwards it from its own address. Matter devices need none of it to work with Home Assistant; some fetch firmware or the time from the internet. Off: Thread devices reach only IPv6 addresses (your home network\'s, and the internet\'s where your router routes IPv6). Off by default. Takes effect within seconds.' },
  radio_program: { when: () => settingValue('radio') !== 'off', after: () => radioRefresh(), help: 'What drives the radio under Thread and Zigbee. Ours: OpenThread\'s radio program on Qorvo\'s own library for the chip, with the transmit security and timing that Thread 1.2 and later ask of a radio, done in software (an OpenThread border router elsewhere should take it as a remote radio, where it refuses Amazon\'s; not tried yet). Amazon\'s: the one in the Echo\'s firmware, which lacks them. Where ours keeps failing, the Echo takes Amazon\'s until the next restart, and this page says so. Switching restarts what runs on the radio.' },
  thread_csl: { when: () => settingValue('radio') === 'thread' && settingValue('thread_role') !== 'remote' && settingValue('radio_program') !== 'amazon', after: () => radioRefresh(), tag: 'Experimental', help: 'Some Thread 1.2 and later devices sleep on a schedule of their own and wake for a moment at known times (CSL), so their parent must send to them at exactly those moments. The Echo\'s radio chip cannot do that as Amazon set it up; with this on, the Echo loads a module of its own into its kernel that gives our radio program the chip\'s own clock and makes the chip answer such devices the way they expect (enhanced acknowledgements), and runs its border router with CSL. Off: those devices pick another parent, as before. The row "Sleepy devices (CSL)" in the card "On the Echo" says whether it is on. Needs our radio program. Off by default; switching restarts the radio for a few seconds.' },
  thread_pd: { when: () => settingValue('radio') === 'thread' && settingValue('thread_role') === 'border_router', after: () => radioRefresh(), help: 'Your router gives the Thread network a prefix of its own (DHCPv6 prefix delegation), so Thread devices get addresses your router routes, as other devices at home have; only routers that delegate prefixes do (many with IPv6 from the provider). Off: the Thread network uses a private prefix of the Echo\'s, which reaches your home network and nothing past it. A delegated prefix is as reachable as your router lets it be: its firewall decides what comes in from the internet. Off by default.' },
  zigbee_role: { when: () => settingValue('radio') === 'zigbee', after: () => radioRefresh(), help: 'Coordinator: the Echo runs a Zigbee network of its own (a stack written for it, not Amazon\'s), and Home Assistant\'s ZHA or Zigbee2MQTT use it as they use a ConBee: ZHA finds it by itself. Router: the Echo joins a Zigbee network another coordinator runs (the first one that lets it join: open joining there, "Add device" in ZHA) and extends it, nothing else. Remote radio: the radio itself, for Zigbee2MQTT\'s experimental zoh adapter, which runs the network in Zigbee2MQTT.' },
  arbitration_mode: { parent: 'arbitration', help: 'How the Echos agree on who answers. Use the same on every Echo: Echos in one mode do not settle wake words with Echos in the other.',
    modes: {
      hassmic: { title: 'Echo network', tag: 'Default', sub: 'hassmic\'s own protocol, between your Echos' },
      kiosk: { title: 'Kiosk Satellite', sub: 'Kiosk Satellite\'s protocol: tablets and Echos together' },
    },
    compare: [
      ['Who takes part', {
        hassmic: ['-', 'Only Echos running hassmic: tablets and other satellites are left to Home Assistant, where the first device to wake up wins'],
        kiosk: ['+', 'Kiosk Satellite tablets too, when they listen for the same wake word (“Alexa”), and Echos in this mode'] }],
      ['Protection', {
        hassmic: ['+', 'Only your Echos: claims are signed with the network\'s key, so nothing else on the network can silence an Echo'],
        kiosk: ['-', 'None: any device on your network can claim every wake word and keep this Echo silent'] }],
      ['Who answers', {
        hassmic: ['+', 'The one that heard you best, scored with the wake word energies of Amazon\'s own audio front end, as stock Echos did. The Echo you are talking to, or one that is ringing, keeps the next wake word'],
        kiosk: ['-', 'The one that heard the wake word loudest over its room. No preference for the device you are talking to: a louder one can take the next wake word in the middle of a conversation. The Echo\'s loudness is not yet calibrated against a tablet\'s microphone: an offset (below) evens it out by ear'] }],
      ['Speed', {
        hassmic: ['+', 'Decided the moment every other Echo\'s claim is in; the full wait, learned from your network, only when one did not hear you. With no other Echo around there is no wait at all'],
        kiosk: ['-', 'Every wake word waits the full window (below), even with no other device around'] }],
      ['Lost on Wi-Fi', {
        hassmic: ['+', 'The winner says it answers, so an Echo that heard the wake word late stays quiet too'],
        kiosk: ['-', 'A lost claim means two devices answer; Home Assistant then lets only the first through'] }],
      ['Firewall', {
        hassmic: ['+', 'Nothing to open'],
        kiosk: ['-', 'Opens UDP port 2330 in the Echo\'s firewall, outside the range it otherwise allows'] }],
    ] },
  arbitration_offset: { parent: 'arbitration', when: () => settingValue('arbitration_mode') === 'kiosk',
    help: 'Evens out the Echo\'s loudness against your tablets\' microphones, which hear differently. If a tablet answers when you spoke to the Echo, raise it; if the Echo answers when you faced a tablet, lower it. Only counts against devices in Kiosk Satellite mode with a different offset: set the same on every Echo. Default 0 dB.' },
  arbitration_ring: { parent: 'arbitration', when: () => settingValue('arbitration_mode') !== 'kiosk',
    help: 'Lights the ring as soon as this Echo hears the wake word. If another Echo wins, this ring goes dark. Only the winner sends the request.' },
  arbitration_window_auto: { parent: 'arbitration', when: () => settingValue('arbitration_mode') !== 'kiosk',
    help: 'Each Echo measures how long the other Echos\' claims take to reach it and waits just long enough. That is for nearly all of them (95 %, plus a little), between 0.15 and 1 s. Wi-Fi repeaters, and routers that hold broadcasts back for devices saving power, make claims late; a wait too short for your network lets the farther Echo answer. Until it has measured ten claims it waits 0.5 s. It answers as soon as every other Echo\'s claim is in, so the wait costs time only when another Echo did not hear you. It also learns which Echos could beat it: it waits for another Echo only if, the last times it heard you about as clearly as now, that Echo heard you better or nearly as well. An Echo in another room that hears you faintly or not at all is not waited for; one close by is. Off: the fixed window below. On by default.',
    status: () => {
      const a = state.arbitration, w = a && a.window; if (!w || a.mode === 'kiosk') return null;
      const p = (...t) => h('p', { class: 'f-model' }, ...t);
      const ours = (a.members || []).filter((m) => m.arbitrates && !m.muted && m.mode !== 'kiosk');
      if (!ours.length) return p('No other Echo settles wake words with this one right now: it answers at once.');
      // never close in the rounds kept: the estimate (arb.c "Rivals") has none of them waited for after two rounds
      const apart = ours.filter((m) => m.rounds >= 2 && m.close === 0).map((m) => peerLabel(m.node));
      if (apart.length === ours.length) return p(`The other Echos never came close to this Echo's wake words lately (other rooms): it answers at once.`);
      const tail = apart.length ? ` Never close lately, so not waited for: ${apart.join(', ')}.` : '';
      const slow = (a.members || []).filter((m) => m.late_ms != null).sort((x, y) => y.late_ms - x.late_ms)[0];
      const measured = w.samples && !w.learning ? `95 % of the last ${w.samples} claims of the other Echos came within ${w.p95} ms`
        + (slow && (a.members || []).filter((m) => m.late_ms != null).length > 1 ? `; slowest: ${peerLabel(slow.node)}, ${slow.late_ms} ms` : '') : '';
      if (!w.auto) return p(`Waits ${w.ms} ms, set below.` + (measured ? ` Measured: ${measured}, so learning would wait ${w.learned} ms.` : '') + tail);
      if (w.learning) return p(`Learning: ${w.samples} of 10 claims measured, waits ${w.ms} ms meanwhile.` + tail);
      return p(`Waits up to ${w.ms} ms: ${measured}.` + tail);
    } },
  arbitration_window: { parent: 'arbitration', step: 50,
    when: () => settingValue('arbitration_mode') === 'kiosk' || !settingValue('arbitration_window_auto'),
    help: 'How long the Echo waits for other devices\' claims before it answers. Longer catches devices whose claims come late, at the cost of a slower answer when one did not hear you. Kiosk Satellite mode: use the same as on your tablets; Kiosk Satellite\'s default is 400 ms. Echo network: it still answers as soon as every other Echo\'s claim is in.' },
  sound_detection: { icon: 'wave', ha: ['Sound (event)'], help: 'Home Assistant gets a "Sound" event for smoke and CO alarms, breaking glass, barking and more. Amazon\'s Alexa Guard model listens for those, and for a crying baby, snoring, coughing, running water and beeping appliances. A stock Echo double-checks every hit in Amazon\'s cloud; this one cannot.',
    note: 'Less reliable than on a stock Echo: treat events as hints, never as a replacement for a smoke detector.',
    status: () => {
      const s = state.sound; if (!s) return null;
      if (s.failed) return h('p', { class: 'f-bad' }, icon('warn'), h('span', {}, 'Could not start: the model did not load, so it was switched off. The Echo\'s log (boot.log) says why.'));
      return h('p', { class: 'f-model' }, s.model === 'newer' ? 'Model: Amazon\'s newer one, from Amazon.'
        : 'Model: the one in the Echo\'s firmware. Download from Amazon (Models page) gets Amazon\'s newer one (retrained, same sounds).');
    } },
  plugins_community: { help: 'Official plugins are made by this project, reviewed, and listed as official by the plugin index. Everything else is a community plugin: listed by the index without a review, or installed from a file. Off (the default), the Echo installs none of them and stops those it has, which stay installed. Switching on here asks first. On an Echo whose sandbox lacks its SELinux wall, the page says in full what is missing and how to close the gap in that question and again in the install dialog of every community plugin, which is the step an import, a preset or a copy from another Echo does not skip. Exported and copied to other Echos like any setting: there too, each plugin is installed only with that Echo\'s action button.' },
  plugins: { help: 'A plugin is a program of its own that its author keeps working: another wake word engine, for instance. It runs as a user of its own, under a filter that leaves it no files and no sockets of its own making, and gets only what you accept when you install it. Off: no plugin runs. While on, Home Assistant has an event entity "Plugin" that fires when a plugin is installed, updated or removed on this Echo. While on and a plugin is installed, the Echo asks the plugin index once a day by itself, at a random time, for its list of withdrawn plugins (a request to GitHub Pages that names no plugin and no version), and passes that list to and from the other Echos of its network. Off, it asks nothing. Exported and copied to other Echos like any setting: there it runs only the plugins installed on that Echo, and each install still takes that Echo\'s action button.' },
  wake_events: { icon: 'ear', ha: ['Wake word (event)'], help: 'Home Assistant gets a "Wake word" event each time this Echo hears its wake word. Its type says what came of it: detected (it took it), near_miss (almost: Amazon\'s engine heard something close but did not wake), answered_elsewhere (another Echo or satellite answered it), no_speech (it woke, then nothing was said) and rejected (Home Assistant checked the word and refused it). Count them per room in an automation; a detected followed by no_speech is a false wake. Near misses can come often while the TV or music plays, each an entry in Home Assistant\'s history. microWakeWord has no near misses.' },
  request_text: { icon: 'whisper', ha: ['Last heard', 'Last reply'], help: 'Two text sensors in Home Assistant: what speech-to-text understood of your last request, and what the assistant answered. For a dashboard beside the Echo, or an automation on a word it keeps mishearing. Both are cleared when a new request starts, so saying the same thing twice still counts as a change. Home Assistant takes at most 255 characters per state: a longer reply ends in "…".',
    note: 'Home Assistant keeps every request and reply in its history while this is on.' },
  whisper_detection: { icon: 'whisper', ha: ['Last request whispered'], help: 'Tells whether your last request was whispered, before speech-to-text finishes. Use it in your conversation agent\'s prompt to have it answer quietly.' },
  wifi_motion: { icon: 'wifi', tag: 'Experimental', ha: ['Wi-Fi motion', 'Wi-Fi motion sensitivity'],
    // tip: a feature card's hint, a function of this Echo's settings (null: none).  Only where Ultrasound motion is
    // offered (Echo 4, Echo Dot 4 and 5): settings.c lists it there alone
    tip: () => settingValue('ultrasound_motion') === undefined ? null : 'This Echo also has Ultrasound motion, made for the room it stands in. Wi-Fi motion sees the way to your router, through walls. Both can be on.',
    tipLink: ['#/features/ultrasound_motion', 'Go to Ultrasound motion'], help: 'A motion sensor without extra hardware. Someone walking between the Echo and your Wi-Fi router changes how the Echo receives the router. It shows motion, not presence, sees best along that path, and other Wi-Fi traffic can set it off.' },
  wifi_motion_sensitivity: { parent: 'wifi_motion', help: 'How much the signal has to change to count as motion. Higher catches more, with more false alarms.' },
  wifi_signal: { icon: 'wifi', ha: ['Wi-Fi signal'], help: 'How strong the Wi-Fi is at the Echo, in dBm: -50 is excellent, -70 fair, under -80 poor. For finding a better spot, or why a stream stutters. Read every 10 seconds; Home Assistant gets the average of the last minute, so a large change starts to show within 10 to 30 seconds, a small one within a minute or so, and the last dB or two of a change at most a minute later. A diagnostic entity, as on ESPHome devices. ESPHome only.' },
  ultrasound_motion: { icon: 'wave', ha: ['Ultrasound motion', 'Ultrasound detection range', 'Ultrasound detection sensitivity'], help: 'Uses the Echo\'s built-in ultrasonic motion detector (USPD) through the stock audio pipeline. Emits inaudible ultrasound from the speaker and listens for reflections on the microphones to report motion in Home Assistant. It sees the room in front of the Echo, not behind walls: Wi-Fi motion sees the way to your router instead, and both can be on.' },
  ultrasound_motion_range: { parent: 'ultrasound_motion', help: 'How far from the Echo ultrasound motion detection reaches.' },
  ultrasound_motion_sensitivity: { parent: 'ultrasound_motion', help: 'How easily movement triggers ultrasound motion detection.' },
  audio_jack: { icon: 'speaker', ha: ['Audio jack'], help: 'Tells Home Assistant whether a plug is in the Echo\'s 3.5 mm jack: on while one is, off while none is. For automations, such as moving the music to another speaker when the cable comes out. It only reports: with a plug in the Echo plays through the jack, not its speaker, whether this is on or off. ESPHome only.' },
  ambient_temperature: { icon: 'thermo', ha: ['Ambient temperature'], help: 'The room\'s temperature in °C, for automations. Amazon\'s own temperature service works it out from the sensor on the Echo\'s top board, the board\'s heat and how hard the Echo is working, so the Echo\'s own warmth is taken out. It changes slowly: the service reads every 15 seconds, and Home Assistant gets every change it would show (it shows tenths of a degree). ESPHome only.' },
  ring_live: { icon: 'sparkle', ha: ['Light ring LED 1 to 12 (24 on an Echo 4)', 'Light ring design', 'the actions light_ring_frame, light_ring_animation, light_ring_design and light_ring_stop'],
    help: 'The Echo draws its light ring itself, from Home Assistant: any colour on any LED, up to 30 pictures a second. "Light ring" then shows its exact colour instead of the nearest of a set, fades when it changes, and has more effects: Breathe, Color loop, Comet, Wave, Sparkle, Fire, and six that move with the music the Echo plays (Music beat, spectrum, VU meter, orbit, drums, aurora): the Echo hears the beat, the drums and left and right itself, and keeps time with what you hear. Over it lie twelve lights, one per LED (LED 1 is where the volume starts, turned by "Light ring rotation"), and over those an animation: your own frames from an action, or a design of yours, which "Light ring design" in Home Assistant and "Show on the Echo" here play at once, without Apply. The Echo plays animations itself, so they run smoothly whatever Home Assistant does meanwhile. The Echo\'s own lights always come first: listening, thinking, replies, timers, volume and mute show as set on this page, and your lights come back after them. Never brighter than the Echo\'s own lights at the ring\'s brightness ("LED brightness", auto included).',
    note: 'Only on an Echo Dot 3, Echo Dot 2, Echo 2, Echo Dot 5 (with or without clock), Echo 4 or Echo Dot 4 (not tried on one yet), and only after an update that lets hassmic draw the ring (the Echo restarts it by itself).' },
  light_sensor: { icon: 'sun', ha: ['Illuminance'], help: 'The room\'s light in lux from the Echo\'s light sensor, for automations. With this on, "LED brightness" in Home Assistant also follows the ring while auto brightness moves it, which puts an entry in its logbook every few minutes. Off, auto brightness works the same; Home Assistant only sees the levels you set.' },
  bluetooth_proxy: { icon: 'bt', ha: ['the Bluetooth proxy'], help: 'Home Assistant hears Bluetooth devices near the Echo through it, as through an ESPHome Bluetooth proxy: their advertisements for sensors and trackers, and connections to up to 3 devices at a time. Off, Home Assistant gets no Bluetooth from this Echo and the Echo stops scanning; disabling its Bluetooth entries in Home Assistant does not. Phones, a Bluetooth speaker and the setup from a phone work either way.' },
  bluetooth_audio: { icon: 'phone', ha: ['Bluetooth pairing', 'Disconnect phones'], help: 'Phones can pair with the Echo and play music on it (SBC, AAC, aptX). Start pairing with the "Bluetooth pairing" switch in Home Assistant; the ring shows a blue chaser meanwhile. The "Disconnect phones" button there disconnects them. Phones paired before still connect while this is off.' },
  bluetooth_reconnect: { help: 'When a paired phone, tablet or TV box drops off (out of range, a hiccup, the Echo restarting), the Echo calls it back, as a stock Echo does: within seconds, then less and less often (every five minutes after the first ten), for up to twelve hours. It connects for music and, with "Phone calls over Bluetooth" on, for calls where it was connected for calls before. A device you disconnect yourself (or, usually, whose Bluetooth you switch off) is left alone until it connects again. Only paired devices are called.' },
  bluetooth_note_name: { help: 'Broadcasts this Echo\'s note instead of its fixed name during Bluetooth discovery and phone setup. Anyone in Bluetooth range can read it. An empty note uses the fixed name. Changes take effect without restarting; off by default.' },
  bluetooth_speaker_delay: { parent: 'bluetooth_speaker', step: 10, help: 'How much later the speaker plays than the Echo would, so Music Assistant keeps it in step with your other players. Raise it if this speaker lags behind them, lower it if it runs ahead. Each speaker differs; the Echo keeps one value.' },
  bluetooth_speaker_keep_awake: { parent: 'bluetooth_speaker', help: 'For speakers that cut off the first word of every reply. Many switch their amplifier off while the Echo is silent and need half a second to switch it on again. With this on the Echo plays a 20 Hz tone too low and too quiet to hear under everything, so the speaker never hears silence. Leave it off if your speaker plays replies whole.',
    warnings: () => settingValue('bluetooth_speaker_stay_connected') ? STAY_TONE_WARN : [] },
  bluetooth_speaker_stay_connected: { parent: 'bluetooth_speaker', help: 'Keeps the speaker connected when "Play on Bluetooth speaker" is switched off, so switching it on again is quick. The sound only moves back to the Echo, and coming back takes well under a second instead of a reconnect. Meant for automations that put music on the speaker and leave replies on the Echo. Home Assistant\'s "Bluetooth speaker" shows "Standing by" meanwhile.',
    warnings: () => [...STAY_WARN, ...STAY_TONE_WARN], before: (v) => v === 'on' ? stayDialog() : true },
  drop_in: { icon: 'talk', ha: ['Drop In', 'Drop In with', 'End Drop In', 'the action drop_in'], help: 'Talk between two of your Echos, as Alexa\'s Drop In. One Echo calls another (the ones on the Echos page), and both hear each other. Start it from Home Assistant (the action drop_in, or by voice with the "Drop In" blueprint: "drop in kitchen") or with the Drop In button of an Echo on the Echos page. End it with the action button, "<wake word>, stop" or "hang up", on either Echo. Off: this Echo neither calls nor can be called. Only your own Echos can call it (the Echo network\'s key), never with do not disturb on or the microphones off. The ring shows green while a call runs.',
    note: 'An Echo that is called opens its microphone at once, unless it is set to answer with the button below.' },
  bluetooth_calls: { icon: 'phone', ha: ['Phone call', 'Phone caller', 'Phone', 'Answer phone call', 'End phone call', 'Take the phone call here', 'the action phone_call'], help: 'The Echo as your phone\'s hands-free speakerphone over Bluetooth, as a car kit is. Turn this on, then pair the phone with the "Bluetooth pairing" switch in Home Assistant; a phone paired before it was on must be paired again, as a phone only looks at what the Echo offers when it pairs. Calls then ring on the Echo too (the phone rings as well): answer with the action button, end with it, "<wake word>, stop" or "hang up", or from Home Assistant ("Answer phone call", "End phone call"). Where a call talks is the phone\'s choice, as with a car kit: a call answered on the phone talks on the Echo when the phone sends its audio over Bluetooth, and its audio picker moves it back; "Take the phone call here" brings one that talks on the phone to the Echo. A paired phone can so turn on the Echo\'s microphone for a call: pair only your own. The action phone_call has the phone call a number, its audio on the Echo. The call uses the Echo\'s speaker and Amazon\'s call processing for its microphone (echo cancelling, noise reduction, an even level); wideband (HD voice) where the phone offers it, else narrowband. With do not disturb on or the microphones off the Echo does not ring; the phone does. One call at a time: during a Drop In a phone\'s call stays on the phone. Off by default: while it is on, every phone paired with the Echo sends its calls here whenever it is connected.' },
  drop_in_answer: { parent: 'drop_in', help: 'At once: a call connects straight away, with a chime, as Alexa\'s Drop In does. After the action button: the Echo rings for 30 s, and only a press of its action button (or, on a Show, its screen) connects; nobody can listen into a room where nobody is. "<wake word>, answer" connects too where "Answer calls by voice" is on (Voice page).' },
  bluetooth_speaker: { icon: 'box', ha: ['Bluetooth speaker search', 'Play on Bluetooth speaker', 'Bluetooth speaker', 'Bluetooth speaker delay'], help: 'Plays everything (replies, timers, music) on a Bluetooth speaker instead of the Echo\'s own. Put the speaker in pairing mode near the Echo and switch on "Bluetooth speaker search" in Home Assistant: the Echo pairs with the strongest one it hears.' },
  wall_clock: { icon: 'timer', ha: ['Wall clock search', 'Wall clock'], help: 'Amazon\'s Echo Wall Clock, the battery clock with 60 lights around its face: this Echo sets its hands and shows its timers on the lights, as an Echo with Alexa did. Pair it here: "Pair a clock", then hold the button on the back of the clock until its light pulses orange (about 6 seconds); the Echo looks for a minute and pairs with the nearest one. Home Assistant is not needed for it (it can start the same search with "Wall clock search"). A red blinking light is a low battery: change them first, a clock in that state ignores the Echo. A clock has one partner, so it leaves the Echo it was paired with before; to give it back, pair it there again. The time comes from Home Assistant\'s time zone (the Echo\'s own until Home Assistant is there) and is set again every half hour. Each timer shows from its start, minute by minute, the last minute by the second; a paused one goes dark until it runs again, and the ring pulses when a timer rings. Off: the clock is let go (it keeps its time) and stays paired, so switching it on again reconnects. Forget unpairs it here.',
    status: () => wallClockBox() },
  // volume, separate_volumes and the kinds' volumes, links and offsets: the Volume card has their words (buildVolumes)
  // not a setting: the System card's Restart button (main.c core_reboot)
  restart: { help: 'Restarts the Echo, the same as pulling the plug and putting it back. For when it is stuck, for instance when Home Assistant cannot reach it any more but this page still can. It is gone for about a minute; nothing is forgotten. Home Assistant has the same as its "Restart" button.' },
};
// The one line under a setting's name, what it is for: enough to find it by.  HELP's words are the ⓘ's.  A page is read
// by scanning, and rows of two and three lines of explanation can't be scanned
const SUB = {
  mic_level: 'How loud your voice reaches speech-to-text',
  noise_reduction: 'Takes steady background noise out of requests',
  wake_sound: 'A tone when the Echo starts listening, or only after a pause',
  sound_touch: 'The button starts listening',
  sound_mics_off: 'The mic button turns the microphones off',
  sound_mics_on: 'The mic button turns them back on',
  sound_volume: 'Each press of the volume keys',
  sound_bluetooth_on: 'A phone connects to play',
  sound_bluetooth_off: 'The phone leaves',
  wake_sound_removal: 'Speak straight on, without waiting for the tone',
  mute: 'Stops listening for the wake word',
  do_not_disturb: 'Drops announcements from Home Assistant',
  wake_word_in_request: 'Speech-to-text hears the wake word too',
  end_of_request: 'A request ends when you stop, not when the room is quiet',
  stop_ends_listening: '"<wake word>, stop" cancels a false wake',
  stop_check: 'Stop counts only when said alone',
  answer_by_voice: '"<wake word>, answer" picks up a Drop In or a plugin\'s call',
  multi_press: 'Press twice for next, three times for previous',
  button_reset: 'Held for 10 seconds, the button erases the Echo',
  timer_ring: 'How long a finished timer rings',
  timer_sound: 'What a finished timer plays',
  timer_stop_any: 'Anything said after the wake word stops the ring',
  speaker_gain: 'For an Echo too quiet at full volume',
  even_volume: 'Each volume step as big as the next',
  volume_button_step: 'How far one press turns the volume',
  music_duck: 'How far music drops while the assistant listens or speaks',
  timer_stop_from_others: '"Stop" said to another Echo stops a ring here too',
  duck_for_others: 'Music drops here too while another Echo that heard you answers',
  led_auto_brightness: 'Follows the room\'s light, as on a stock Echo',
  led_brightness: 'A fixed level; turns auto brightness off',
  offline_ring: 'Pulses red after a minute without Home Assistant',
  clock_display: 'The clock on the front; off leaves it dark',
  clock_auto_brightness: 'Follows the room\'s light',
  clock_darkest: 'How far auto brightness dims the clock in the dark',
  clock_brightness: 'A fixed level; turns the clock\'s auto brightness off',
  clock_face: 'The time alone, or in turns with a text from Home Assistant',
  clock_12h: '1 to 12 in place of 0 to 23',
  clock_timers: 'A timer counts its last hour down in place of the time',
  screen_brightness_auto: 'Follows the room\'s light, as on a stock Echo Show',
  screen_brightness: 'The level with adaptive brightness off',
  screen_brightness_adjust: 'Brighter or dimmer than Amazon\'s curve, with adaptive on',
  screen_adaptive_colour: 'Colours warmer in warm light, yellow at night',
  ring_rotation: 'Where "Light ring fill" starts',
  music_on_screen: 'The big cover while music plays, in place of the face or the home app',
  light_band: 'Pixels kept for the band along the bottom of the screen',
  screen_text: 'What you said and the reply, in large letters on the screen',
  screen_text_seconds: 'How long the words stay after the reply; 0: until the next request',
  screen_timers: 'Running timers counted down, a ringing one in orange',
  screen_clock: 'The time and date in place of a dark screen',
  date_language: 'The date under that clock and in the drawer',
  screen_sleep_minutes: 'Minutes until it goes dark or shows the clock; 0: never',
  screen_motion_keep: 'Idle only once nobody moved for that long',
  screen_motion_wake: 'The screen comes on when someone moves',
  bluetooth_announcements: 'Says when a phone connects or leaves; the chimes are under Sounds',
  bluetooth_announcement_language: 'The language of those sentences',
  sendspin_unpaired: 'Any Music Assistant server may play here',
  https_verify: 'Checks the certificate of an HTTPS Home Assistant',
  wifi_roaming: 'Moves to a stronger access point of your network',
  log_words: "What was said and answered, and names people gave",
  log_requests: "Every step from the wake word to the reply",
  log_arbitration: "Rounds between Echos, Drop In",
  log_music: "Sendspin, media, volume",
  log_bluetooth: "Proxy, phones, speakers, calls",
  log_network: "Home Assistant links, clock, mDNS, updates",
  log_plugins: "The broker, store and index",
  log_lights: "Ring, screen, sensors",
  internet_time: 'Sets the clock from an NTP server when Home Assistant does not',
  kiosk_internet: 'Kiosk Satellite may reach the internet',
  kiosk_mic: 'Kiosk Satellite may use the microphone',
  kiosk_camera: 'Kiosk Satellite may use the camera, also to scan a QR code',
  kiosk_dlna: 'Phones and media servers may play through Kiosk Satellite (DLNA)',
  online_updates: 'Where new versions come from',
  arbitration: 'Only the Echo that heard you best answers',
  wake_word_adaptation: 'Learns how the wake word sounds in your home',
  wake_clips: 'What the engine heard before each wake word, to train false wakes away',
  speech_language: 'Helps find where the wake word ends; the date on the screen',
  wake_engine: 'What listens for the wake word',
  arbitration_mode: 'How the Echos agree on who answers',
  arbitration_offset: 'Evens out the Echo against your tablets',
  arbitration_ring: 'Show local wake word detection before an Echo is chosen',
  arbitration_window_auto: 'Waits just long enough for the other Echos',
  arbitration_window: 'How long the Echo waits for other devices',
  sound_detection: 'Events for smoke alarms, breaking glass, barking and more',
  wake_events: 'An event each time this Echo hears its wake word',
  plugins: 'Programs by others, beside hassmic, each in a sandbox',
  plugins_community: 'Plugins nobody at this project reviewed: installed and run, or not',
  request_text: 'What was heard and answered, as two text sensors',
  whisper_detection: 'Tells Home Assistant when a request was whispered',
  wifi_motion: 'A motion sensor from changes in the Wi-Fi signal',
  wifi_motion_sensitivity: 'Higher catches more, with more false alarms',
  wifi_signal: 'Wi-Fi strength in dBm',
  ultrasound_motion: 'Built-in ultrasonic motion sensor',
  ultrasound_motion_range: 'How far ultrasound detection reaches',
  ultrasound_motion_sensitivity: 'How easily movement triggers detection',
  ambient_temperature: 'The room\'s temperature, for automations',
  audio_jack: 'Whether a plug is in the 3.5 mm jack',
  ring_live: 'Any colour on any LED from Home Assistant, your designs at once',
  light_sensor: 'The room\'s light in lux, for automations',
  bluetooth_proxy: 'Home Assistant hears Bluetooth devices near the Echo',
  bluetooth_audio: 'Phones can pair and play music on the Echo',
  bluetooth_note_name: 'Phones and setup apps see the note as its name',
  bluetooth_reconnect: 'Phones that drop off are called back',
  bluetooth_speaker: 'Plays everything on a Bluetooth speaker instead',
  bluetooth_speaker_delay: 'Keeps the speaker in step with your other players',
  bluetooth_speaker_keep_awake: 'For speakers that cut off the first word',
  bluetooth_speaker_stay_connected: 'Switching it on again is quick',
  wall_clock: 'Time and timers on an Echo Wall Clock',
  drop_in: 'Talk between two of your Echos',
  bluetooth_calls: 'The Echo as your phone\'s speakerphone',
  drop_in_answer: 'How a call connects',
  radio: 'Thread, Zigbee or off',
  thread_role: 'What the Echo is on the Thread network',
  zigbee_role: 'What the Echo is on the Zigbee network',
  thread_nat64: 'Thread devices may reach the internet over IPv4',
  thread_pd: 'Your router\'s IPv6 prefix for the Thread network',
  thread_csl: 'Thread devices that sleep on a schedule (experimental)',
  radio_program: 'What drives the radio',
};
const CHOICE_NAMES = {
  wake_engine: { amazon: 'Amazon', microwakeword: 'microWakeWord (built in, deprecated)', homeassistant: 'Home Assistant' },
  speech_language: { auto: 'Automatic', de: 'German', en: 'English', fr: 'French', es: 'Spanish', ja: 'Japanese', it: 'Italian',
    pt: 'Portuguese', nl: 'Dutch', sv: 'Swedish', da: 'Danish', nb: 'Norwegian', fi: 'Finnish', pl: 'Polish', ro: 'Romanian' },
  arbitration_mode: { hassmic: 'Echo network', kiosk: 'Kiosk Satellite' },
  clock_face: { clock: 'Time', temperature: 'Time and temperature' },
  ultrasound_motion_range: { low: 'Low', medium: 'Medium', high: 'High' },
  ultrasound_motion_sensitivity: { low: 'Low', medium: 'Medium', high: 'High' },
  noise_reduction: { off: 'Off', low: 'Low', medium: 'Medium', high: 'High' },
  wake_sound: { off: 'Off', on: 'On', auto: 'Automatic' },
  online_updates: { off: 'Off', beta: 'Beta', release: 'Release' },
  drop_in_answer: { auto: 'At once', ask: 'After the action button' },
  radio: { off: 'Off', thread: 'Thread', zigbee: 'Zigbee' },
  thread_role: { border_router: 'Border router', router: 'Router', remote: 'Remote radio' },
  zigbee_role: { coordinator: 'Coordinator', router: 'Router', remote: 'Remote radio' },
  radio_program: { ours: 'Ours (Thread 1.4)', amazon: 'Amazon\'s' },
  music_on_screen: { off: 'Off', face: 'In place of the face', home: 'In place of the home app too' },
  timer_sound: { beep: 'Beep', timer: 'Alexa timer', alarm: 'Alexa alarm', custom: 'Your own' },
  end_of_request: { off: 'Off', relaxed: 'Relaxed', normal: 'Normal', aggressive: 'Aggressive' },
  bluetooth_announcement_language: { en: 'English', de: 'Deutsch', fr: 'Français', es: 'Español', it: 'Italiano', pt: 'Português', nl: 'Nederlands',
    sv: 'Svenska', da: 'Dansk', nb: 'Norsk', fi: 'Suomi', pl: 'Polski', ro: 'Română' },
};
CHOICE_NAMES.date_language = { ...CHOICE_NAMES.speech_language, auto: 'Same as Language you speak' };
const settingValueIndex = (name) => { const s = state.settings.find((x) => x.name === name); return s ? s.value : -1; };
const settingValue = (name) => { const s = state.settings.find((x) => x.name === name); return s ? (s.type === 'choice' ? s.choices[s.value] : s.value) : undefined; };
const label = (s) => { const t = s.label.replace(/ \(experimental\)$/, '').replace(/^Equalizer /, '').replace(' with other Echos', ''); return t[0].toUpperCase() + t.slice(1); };
const fmt = (s, v) => {
  if (s.name === 'timer_ring') return !v ? 'until stopped' : v < 60 ? `${v} s` : `${Math.floor(v / 60)} min${v % 60 ? ` ${v % 60} s` : ''}`;
  if (s.unit === 'dB') return `${v > 0 ? '+' : v < 0 ? '−' : ''}${Math.abs(v)} dB`;
  if (s.unit === 'dBFS') return `${v < 0 ? '−' : ''}${Math.abs(v)} dBFS`;
  return s.unit ? `${v} ${s.unit}` : String(v);
};

// ---------------------------------------------------------------- start, login

let echo, state;

// The Echo Show has no action button: both volume keys pressed together stand in for it (hello.action, board.c
// action_combo).  act() words a text for the Echo it is about: this one by default, another one's hello where named.
function act(s, d = echo && echo.hello) {
  if (!d || d.action !== 'volume_keys') return s;
  return s.replace(/its own action button/g, 'both its own volume keys together')
    .replace(/its action button/g, 'both its volume keys together')
    .replace(/the action button/g, 'both volume keys together')
    .replace(/action button/g, 'volume keys pressed together');
}

async function start() {
  // as load() below: a reload that catches the satellite restarting gets no answer for some seconds
  let hello = null;
  for (let i = 0; !hello; i++) {
    try {
      const r = await fetch('/api/hello'), j = r.ok ? await r.json() : null;
      if (!j || !j.pub) throw new Error(`the Echo answered ${r.status}`);       // a proxy's error page, say
      hello = j;
    } catch (e) {
      if (i >= 15) { toast('Error: ' + e.message); return; }
      await new Promise((r) => setTimeout(r, 1000));
    }
  }
  echo = new Echo('', hello);
  renderThrough(hello.members || []);
  showName(hello);
  if (hello.action === 'volume_keys') $('actline').innerHTML = 'Within a minute, press <b>both volume keys together</b> on the Echo, briefly (held 2 s they pair it with other Echos instead).';
  // A page reloaded just as the satellite restarts (installs, the wake word engine) reaches a process on its way out:
  // no answer at all, which fetch calls a TypeError ("Failed to fetch").  It answers again within seconds
  for (let i = 0; ; i++) {
    try { await load(); return; } catch (e) {
      if (e.message === 'login') { showLogin(); return; }
      if (state || !(e instanceof TypeError) || i >= 15) { toast('Error: ' + e.message); return; }   // state: it answered
      await new Promise((r) => setTimeout(r, 1000));
    }
  }
}

function showName(d) {
  $('name').textContent = d.name; $('lname').textContent = d.name; $('mname').textContent = d.name;
  $('ident').textContent = `${d.model} · ${d.node}`;
  // the note (web.c, issue #153): what tells Echos of one model apart, so the login page and the tab say it too
  const n = d.note || '', el = $('whonote');
  el.replaceChildren(n || 'Add a note', icon('pen')); el.classList.toggle('no-note', !n);
  el.setAttribute('aria-label', n ? `Note: ${n}. Edit it` : 'Add a note: where this Echo stands, say');
  $('lnote').textContent = n; $('lnote').classList.toggle('hidden', !n);
  $('mname').title = n;
  setTitle(d);
}
// the tab: the page, and the note where there is one (the tabs of several Echos of one model say which is which)
function setTitle(d = echo && echo.hello) {
  if (!d) return;
  const pg = curPage && pages.find((p) => p.id === curPage), who = d.note || d.name;
  document.title = pg ? `${pg.title} · ${who}` : `${who} · settings`;
}

function showLogin() { $('login').classList.remove('hidden'); $('app').classList.add('hidden'); }

// A note is a display hint, never a peer identifier or proof of trust.
function helloLabel(hello, node) {
  if (!hello || hello.node !== node) return node;
  for (const text of [hello.note, hello.name]) {
    if (typeof text === 'string' && text.trim()) return text.trim();
  }
  return node;
}

// The login page: an Echo of this one's network that this browser is approved on can vouch for it.  Its page opens in a
// small window, asks you, and sends the voucher back here (postMessage).
function renderThrough(members) {
  const box = $('through'); box.innerHTML = '';
  if (!members.length) return;
  box.append(h('p', { class: 'or' }, h('span', {}, 'or, if this browser is logged in on another of your Echos')));
  for (const m of members) {
    let label = m.node;
    const button = h('button', { class: 'big', style: 'margin-top:8px', onclick: () => askThrough(m, label) }, `Log in through ${label}`);
    box.append(button);
    fetch(baseOf(m.ip) + '/api/hello', { signal: within(5000) })
      .then((r) => r.ok ? r.json() : null)
      .then((hello) => {
        if (!box.contains(button)) return;
        label = helloLabel(hello, m.node);
        button.textContent = `Log in through ${label}`;
      }).catch(() => {});                    // offline or unreachable: keep the node
  }
}

async function askThrough(m, label) {
  const msg = $('loginmsg'), base = baseOf(m.ip);
  let nonce;
  try { nonce = await echo.nonce(); } catch (e) { msg.textContent = 'This Echo did not answer.'; return; }
  const req = { target: echo.hello.pub, pub: hex(me.pub), nonce, origin: location.origin, name: echo.hello.name };
  const w = window.open(`${base}/#vouch=${encodeURIComponent(JSON.stringify(req))}`, 'hm-vouch', 'width=480,height=640');
  if (!w) { msg.textContent = 'The browser blocked the window: allow pop-ups for this page and try again.'; return; }
  msg.className = 'login-msg'; msg.textContent = `Confirm in the window of ${label}…`;
  const onMsg = async (ev) => {
    if (ev.origin !== base || !ev.data || ev.data.type !== 'hm-voucher' || ev.data.nonce !== nonce) return;
    window.removeEventListener('message', onMsg);
    const r = await echo.voucherLogin(nonce, ev.data).catch(() => 'refused');
    if (r === 'approved') { $('login').classList.add('hidden'); await load(); toast(`Logged in through ${label}`); }
    else { msg.textContent = 'Not let in: the two Echos are not in the same network any more.'; msg.classList.add('bad'); }
  };
  window.addEventListener('message', onMsg);
}

// This page was opened by another Echo's login page (#vouch=...): once logged in here, ask, check that the asker is an
// Echo of our network with the key it named, then vouch for that browser and hand the voucher back.
async function answerVouch() {
  const m = location.hash.match(/^#vouch=(.*)$/);
  if (!m) return;
  history.replaceState(null, '', location.pathname);
  let q; try { q = JSON.parse(decodeURIComponent(m[1])); } catch (e) { return; }
  const host = (() => { try { return new URL(q.origin).hostname; } catch (e) { return ''; } })();
  const members = (state.arbitration && state.arbitration.members) || [];
  let ok = members.some((x) => x.ip === host);
  if (ok) { try { ok = (await (await fetch(q.origin + '/api/hello')).json()).pub === q.target; } catch (e) { ok = false; } }
  const box = h('div', { class: 'callout ' + (ok ? 'info' : 'bad') }, icon(ok ? 'key' : 'warn'));
  $('vouch').append(box);                         // not #attention: that one is redrawn at every refresh, and this waits for an answer
  if (!ok || !window.opener) { box.append(h('p', {}, `A page at ${q.origin} asked to be let in through this Echo, but it is not one of the Echos in this one's network. Nothing was sent.`)); return; }
  const allow = h('button', { class: 'primary small' }, 'Allow'), no = h('button', { class: 'small' }, 'No');
  box.append(h('div', {}, h('p', {}, `Log this browser in on ${q.name || host} (${host}) through ${echo.hello.name}?`),
    h('div', { class: 'btns', style: 'margin-top:8px' }, allow, no)));
  no.onclick = () => window.close();
  allow.onclick = async () => {
    try {
      const v = (await echo.call('POST', '/api/vouch/issue', `${q.target} ${q.pub} ${q.nonce}`)).json();
      window.opener.postMessage({ type: 'hm-voucher', nonce: q.nonce, voucher: v.voucher, via: v.via }, q.origin);
      setTimeout(() => window.close(), 300);
    } catch (e) { toast(errText(e)); }
  };
}

// Why the Echo did not take, or did not approve, a login (web.c "what waits for the action button"): one thing waits
// for the button at a time, and a press is not turned from the wait it was armed for to another.  What the page adds
// to that: nobody is sent to press unless the Echo's last word was "waiting" for this browser
const WAIT_KIND = { login: 'a login', adb: 'adb over Wi-Fi', plugin: 'a plugin\'s install', note: 'the note of a copied plugin', anyway: 'a withdrawn plugin to run anyway', sources: 'a signing key of Sources' };
const synWaits = new Map();            // "<Echo's key> <note's number>" -> until when the page looks for the hold that dismisses it (renderAttention)
// A browser's key as the Echo shows it beside a label, which whoever logs in chooses freely: the first eight bytes.
// The same in the list of browsers (System) and on the note of a copied plugin, to hold one against the other
const keyMark = (hex) => (hex || '').slice(0, 16).replace(/(.{4})(?=.)/g, '$1 ');
// ... while the page goes on asking by itself (KEPT: the ask's loop does): the Echo takes this login when its time comes
function loginRefused(a, kept) {
  const t = a && a.retry_s ? (a.retry_s >= 90 ? `${Math.ceil(a.retry_s / 60)} min` : `${a.retry_s} s`) : '';
  const s = kept ? ` This page asks again by itself${t ? ` (about ${t})` : ''}: leave it open.` : t ? ` Try again in ${t}.` : ' Try again.';
  if (a && a.why === 'contested') return 'Not approved: another browser asked to log in at the same time, so the Echo lets neither in and the button does nothing for a login just now. Do not press. If the other one is not yours, somebody else on your network is asking.' + s;
  if (a && a.why === 'busy') return 'Not asked yet: something else waits for the action button of this Echo, or did a moment ago. Do not press for this login.' + s;
  if (a && a.why === 'origin') return 'Not asked: the Echo takes a login only from its own page or another Echo\'s, and cannot tell that this page is one. Open the Echo\'s page at its IP address, http://<echo-ip>:28931, and log in there.';
  if (a && a.why === 'rate') return 'Not asked: too many requests to log in came to this Echo.' + s;
  return 'Not approved: the button was not pressed within a minute. Try again.';
}

$('ask').onclick = async () => {
  const msg = $('loginmsg'), art = $('art'), b = $('ask');
  msg.className = 'login-msg'; msg.textContent = act('Asking the Echo…');
  art.classList.add('wait'); b.disabled = true;
  const done = (text, bad) => { art.classList.remove('wait'); b.disabled = false; msg.textContent = text; if (bad) msg.classList.add('bad'); };
  // Told "contested" or "busy" (or over the count of asks), the page keeps asking, every two seconds (once a second
  // while it is told "waiting", below), for up to five minutes: stopping at the first such word left whoever else was asking the only one, and the Echo armed for that one
  // when the hold was over (web.c: an open page of the owner's stays a competitor; alone, its own asks make no hold
  // longer).  The words on the page say not to press meanwhile, and "waiting" comes back only as the Echo's own word
  const until = Date.now() + 300000;
  while (Date.now() < until) {
    let s;
    try { s = await echo.login(); } catch (e) { done('The Echo did not answer. Is it still on the network?', true); return; }
    if (s === 'approved') { art.classList.remove('wait'); $('login').classList.add('hidden'); await load(); toast('Logged in'); return; }
    if (s === 'refused') {
      const why = (echo.asked || {}).why;
      if (why !== 'contested' && why !== 'busy' && why !== 'rate') { done(loginRefused(echo.asked), true); return; }
      art.classList.remove('wait'); msg.classList.add('bad'); msg.textContent = loginRefused(echo.asked, true);
      await new Promise((r) => setTimeout(r, why === 'rate' ? Math.min(10, echo.asked.retry_s || 2) * 1000 : 2000));
      continue;
    }
    // 'waiting' is the Echo's word that the press is this login's: only then is anyone sent to press
    art.classList.add('wait'); msg.classList.remove('bad');
    msg.textContent = act('Waiting… press the action button on the Echo now. Its ring shows that a login waits: the press lets this browser in.');
    await new Promise((r) => setTimeout(r, 1000));
  }
  done('No button press came. Try again.', true);
};

// Identify (main.c core_identify): rainbow ring for 10 s and stock's setup sound, on this Echo or another logged-in one
async function identify(e, name) {
  try { await e.call('POST', '/api/identify'); toast(`${name}: rainbow on the ring for 10 seconds`); } catch (err) { toast(`${name}: ${errText(err)}`); }
}

// ---------------------------------------------------------------- state

async function load() {
  state = await (await echo.call('GET', '/api/state')).json();
  // updated meanwhile (online update, push): this page is the old version's, its header the old number.  Hello does not
  // tell the version: until the first state has, another start than hello's may be an update
  if (echo.hello.version ? state.device.version !== echo.hello.version : state.device.start !== echo.hello.start) { location.reload(); return; }
  echo.hello.version = state.device.version;
  echo.hello.start = state.device.start;          // restarted meanwhile (Home Assistant's button): waitBack's baseline
  if (state.device.name !== echo.hello.name || state.device.node !== echo.hello.node || (state.device.note || '') !== (echo.hello.note || '')) {
    // renamed (hassmic.conf NAME), or the note changed in another browser
    echo.hello.name = state.device.name; echo.hello.node = state.device.node; echo.hello.note = state.device.note || ''; showName(echo.hello);
    if (load.started) renderDevices();
  }
  $('app').classList.remove('hidden');            // before render(): a hidden page has no widths to place cards by, nothing to scroll to
  render();
  if (mwwBox) getMww().catch(() => {});                                  // the engine and its models, as Home Assistant may have picked
  if (clipBox && !clipBusy) getClips().catch(() => {});                  // new clips, and outcomes Home Assistant told since
  if (plgBox && plgShown()) getPlugins().catch(() => {});      // plugins.js
  if (load.started && unseen()) refreshDevices().catch(() => {});        // a new Echo in the beacons: show it now, not next round
  else if (load.started && !devRun && othersShown()) refreshMine().catch(() => {});   // a setting changed here or from HA: copy offers the new value
  if (!load.started) {
    load.started = true;
    answerVouch();
    if (!devRun) refreshDevices().catch(() => {});       // route() may have started it
    getDavs().then(() => { renderDavs(); davsPoll(); }).catch(() => {});
    setInterval(() => { if (!document.hidden) load().catch(() => {}); }, 15000);
    setInterval(() => { if (!document.hidden && othersShown()) refreshDevices().catch(() => {}); }, 30000);
  }
}

// Online updates: the Echo tries GitHub before it takes a channel (web.c updates_gate); what it found shows under the row
let updCheck = { busy: false, why: '' };
const paintStatus = (name) => { const c = controls.get(name); if (c && c.paint) c.paint(); };

async function set(name, value) {
  const gate = name === 'online_updates' && value !== 'off' && settingValue(name) === 'off';
  if (name === 'online_updates') { updCheck = { busy: gate, why: '' }; paintStatus(name); }
  try {
    const r = await (await echo.call('POST', '/api/set', `${name}=${value}\n`)).json();
    if (gate) updCheck.why = r.github_unreachable || '';
    if (r.github_unreachable) { /* the warning under the row says it */ }
    else if (r.errors) toast(r.errors.trim());
    else {
      const s = state.settings.find((x) => x.name === name);
      if (s && s.feature) toast('Saved. Home Assistant reconnects to update its entities.');
      flash(name);
    }
  } catch (e) { toast(errText(e)); }
  if (gate) { updCheck.busy = false; paintStatus(name); }
  await load();
  // once more shortly: what the change set off (a feature that cannot start switches itself back off) shows without the 15 s wait
  clearTimeout(set.again); set.again = setTimeout(() => load().catch(() => {}), 1500);
}

function flash(name) {
  const c = controls.get(name);
  if (!c || !c.saved) return;
  c.saved.classList.add('show'); clearTimeout(c.saved.t); c.saved.t = setTimeout(() => c.saved.classList.remove('show'), 1600);
}

// ---------------------------------------------------------------- Voice: the timer's own sound (sounds.c, issue #63)

// The Echo takes one format only, 16-bit mono WAV at 48 kHz, the Earcon stream's rate: it has no decoder or resampler
// for it.  The browser decodes whatever it plays, mixes it down and resamples it (OfflineAudioContext), and keeps the
// first 30 s.  Its loudness is held to Alexa's timer tone's (web/loudness.js, BS.1770): -16.6 LUFS on the Dots, -16.2
// on the Shows (the ring's beep is matched to it in main.c); more than 3 LU off, the page offers to bring it there.
// Built once: the row's status is painted again at every refresh, and a file picker must outlive that.
// TS_FILE_MAX: 30 s of a studio WAV (96 kHz, 24 bit, stereo: 17 MB) fits; a long song past it would decode whole in
// the tab, hundreds of MB, to keep 30 s of it
const TS_RATE = 48000, TS_SECS = 30, TS_LUFS = -16.5, TS_OFF = 3, TS_FILE_MAX = 20 << 20;
let tsBox = null, tsBusy = '';

// what the Echo takes of any sound the browser plays (bytes: an ArrayBuffer), its first secs
async function pcmOf(bytes, name, secs) {
  const AC = window.AudioContext || window.webkitAudioContext;
  if (!AC || !window.OfflineAudioContext) throw new Error('this browser cannot convert sounds');
  const ctx = new AC();
  let buf;
  try { buf = await ctx.decodeAudioData(bytes); } catch (e) { throw new Error(`${name} is no sound this browser plays`); } finally { ctx.close(); }
  const frames = Math.max(1, Math.ceil(Math.min(buf.duration, secs) * TS_RATE));
  const off = new OfflineAudioContext(1, frames, TS_RATE), src = off.createBufferSource();
  src.buffer = buf; src.connect(off.destination); src.start();      // one channel: the Web Audio down-mix, (L + R) / 2
  return { pcm: (await off.startRendering()).getChannelData(0), cut: buf.duration > secs };
}

async function timerSoundPcm(file, secs = TS_SECS) {
  if (file.size > TS_FILE_MAX) throw new Error(`${file.name} is ${(file.size / 1048576).toFixed(0)} MB: ${TS_FILE_MAX >> 20} MB at most (cut the part you want, ${secs} s are kept)`);
  return pcmOf(await file.arrayBuffer(), file.name, secs);
}

function wavOf(pcm) {
  const n = pcm.length, v = new DataView(new ArrayBuffer(44 + n * 2));
  const tag = (o, t) => { for (let i = 0; i < 4; i++) v.setUint8(o + i, t.charCodeAt(i)); };
  tag(0, 'RIFF'); v.setUint32(4, 36 + n * 2, true); tag(8, 'WAVE'); tag(12, 'fmt '); v.setUint32(16, 16, true);
  v.setUint16(20, 1, true); v.setUint16(22, 1, true); v.setUint32(24, TS_RATE, true); v.setUint32(28, TS_RATE * 2, true);
  v.setUint16(32, 2, true); v.setUint16(34, 16, true); tag(36, 'data'); v.setUint32(40, n * 2, true);
  for (let i = 0; i < n; i++) v.setInt16(44 + 2 * i, Math.max(-32768, Math.min(32767, Math.round(pcm[i] * 32767))), true);
  return new Uint8Array(v.buffer);
}

// far from Alexa's level: what the user wants of it.  The samples to upload, null to upload nothing, and what to say.
// to: the level it is held to, Alexa's sound there (the timer tone; the sound it stands in for on the Sounds card) and
// the volume that plays it
async function timerSoundLevel(pcm, l, to = { lufs: TS_LUFS, ref: 'Alexa\'s timer tone', volume: 'timer volume' }) {
  const d = l - to.lufs, dB = (x) => `${Math.abs(x).toFixed(Math.abs(x) < 10 ? 1 : 0)} dB`, lv = to.lufs.toFixed(1).replace(/\.0$/, '');
  if (Math.abs(d) <= TS_OFF) return { pcm, said: `about as loud as ${to.ref}` };
  const m = hmloud.match(pcm, to.lufs, { loop: true }), quiet = d < 0;
  const body = [`Measured ${l.toFixed(1)} LUFS, ${to.ref} ${lv} LUFS. ` + (quiet
    ? `At the same ${to.volume} it would be that much harder to hear from another room.`
    : `At a ${to.volume} that suits ${to.ref} it would blare, and turned down for it, the other sounds would be too quiet.`)];
  if (quiet && m.limited) body.push('To get there its loudest moments are held back, so nothing clips.');
  if (m.short_db >= 0.5) body.push(`It can be turned up by 24 dB at most: it stays ${dB(m.short_db)} under Alexa's.`);
  body.push(`Or keep it as it is and set the ${to.volume} to suit it.`);
  const pick = await ask({ title: `Your sound is ${dB(d)} ${quiet ? 'quieter' : 'louder'} than ${to.ref}`, body,
    ok: 'Match Alexa\'s level', alt: 'Keep it as it is' });
  if (!pick) return null;
  if (pick === 'alt') return { pcm, said: `${dB(d)} ${quiet ? 'quieter' : 'louder'} than ${to.ref}, as you kept it` };
  return { pcm: m.out, said: m.short_db >= 0.5 ? `turned up by 24 dB, ${dB(m.short_db)} under Alexa's level` : 'at Alexa\'s level' };
}

async function timerSoundDo(what, fn) {
  tsBusy = what; paintStatus('timer_sound');
  try { await fn(); } catch (e) { toast(errText(e)); }
  tsBusy = ''; await load().catch(() => {});
}

const timerSoundUpload = (file) => timerSoundDo('Converting…', async () => {
  const { pcm, cut } = await timerSoundPcm(file), l = hmloud.ringLufs(pcm);      // as it rings: over and over
  if (!isFinite(l)) throw new Error(`${file.name} is silent`);
  const lv = await timerSoundLevel(pcm, l);
  if (!lv) return;
  tsBusy = 'Uploading…'; paintStatus('timer_sound');
  await echo.call('POST', '/api/timer-sound', wavOf(lv.pcm));
  await set('timer_sound', 'custom');
  if (settingValue('timer_sound') !== 'custom') return;               // refused: set() said why
  toast(`Uploaded${cut ? ` its first ${TS_SECS} seconds` : ''}, ${lv.said}: timers ring with it now`);
});

const timerSoundDelete = async () => {
  if (await ask({ title: 'Delete your timer sound?', ok: 'Delete', danger: true, body: 'Timers that ring with it go back to Alexa\'s timer tone (the beep where this Echo\'s firmware has none).' }))
    timerSoundDo('Deleting…', () => echo.call('POST', '/api/timer-sound', ''));
};

function timerSoundBox() {
  if (!tsBox) tsBox = { el: h('div', { class: 'btns ts-box' }),
    file: h('input', { type: 'file', accept: 'audio/*', class: 'hidden', onchange: () => { const f = tsBox.file.files[0]; tsBox.file.value = ''; if (f) timerSoundUpload(f); } }) };
  const ms = (state.timer_sound || {}).custom_ms || 0, busy = !!tsBusy;
  tsBox.el.replaceChildren(...[
    h('button', { class: 'small', disabled: busy, title: 'Play the chosen sound once here, at the timer volume', onclick: () => echo.call('POST', '/api/timer-sound/play').catch((e) => toast(errText(e))) }, icon('speaker'), 'Play'),
    h('button', { class: 'small', disabled: busy, onclick: () => tsBox.file.click() }, icon('up'), ms ? 'Replace your sound…' : 'Upload a sound…'),
    ms ? h('span', { class: 'f-model' }, `Your own: ${(ms / 1000).toFixed(1)} s`) : null,
    ms ? h('button', { class: 'small danger', disabled: busy, title: 'Delete your sound', onclick: timerSoundDelete }, icon('trash')) : null,
    busy ? h('span', { class: 'f-model' }, tsBusy) : null, tsBox.file].filter(Boolean));
  return tsBox;
}

// ---------------------------------------------------------------- Voice: sounds of one's own in place of Alexa's (sounds.c)

// The Echo's sounds, by sounds.c's id: [name, when it plays].  Uploads are made as the timer sound's (16-bit mono WAV
// at 48 kHz) and held to the loudness of Alexa's sound they stand in for, measured as rings measure (looped: the
// volume click is shorter than one 400 ms block).  How long each may be comes with it (`max_s`, sounds.c says
// why).  Each Echo keeps its own: exports and copies leave them out, a factory reset deletes them
const SOUNDS = {
  wake: ['Wake sound', 'The Echo starts listening after the wake word'],
  touch: ['Action button', 'The button starts listening'],
  mics_off: ['Microphone off', 'The mic button turns the microphones off'],
  mics_on: ['Microphone on', 'The mic button turns them back on'],
  volume: ['Volume keys', 'Each press, at the volume it just set'],
  bluetooth_on: ['Bluetooth connected', 'A phone connects to play'],
  bluetooth_off: ['Bluetooth disconnected', 'The phone leaves'],
  identify: ['Identify', 'Identify asks which Echo this is'],
  drop_in: ['Drop In', 'Another Echo drops in'],
  call_on: ['Call connected', 'A Drop In call is answered'],
  call_off: ['Call ended', 'Either side hangs up'],
  ring_in: ['Incoming call', 'Rings until answered'],
  ring_out: ['Outgoing call', 'Rings while the other Echo does'],
};
// The sounds with a switch, its setting by sounds.c's id.  Identify and Drop In's have none (main.c sound_request)
const SOUND_SWITCH = { wake: 'wake_sound', touch: 'sound_touch', mics_off: 'sound_mics_off', mics_on: 'sound_mics_on', volume: 'sound_volume',
  bluetooth_on: 'sound_bluetooth_on', bluetooth_off: 'sound_bluetooth_off' };
const soundSwitch = (name) => Object.values(SOUND_SWITCH).includes(name);
const BLIP = ['wake', 'touch', 'identify'];       // main.c earcon_thread: where none is on the firmware, the short blip plays
const sndBusy = {};
let sndCtl = null;

const soundWord = (name) => `${name.toLowerCase().replace(/ sound$/, '')} sound`;

// Alexa's sound's loudness, from the Echo: decoded there, as it plays
async function stockLufs(id) {
  const r = await echo.call('GET', `/api/sound/${id}/stock`);
  const { pcm } = await pcmOf(r.bytes.slice().buffer, 'Alexa\'s sound', TS_SECS);
  return hmloud.ringLufs(pcm);
}

async function soundDo(id, what, fn) {
  sndBusy[id] = what; renderSounds();
  try { await fn(); } catch (e) { toast(errText(e)); }
  delete sndBusy[id]; await load().catch(() => {});
}

const soundUpload = (snd, file) => soundDo(snd.id, 'Converting…', async () => {
  const [name] = SOUNDS[snd.id] || [snd.id];
  const { pcm, cut } = await timerSoundPcm(file, snd.max_s), l = hmloud.ringLufs(pcm);
  if (!isFinite(l)) throw new Error(`${file.name} is silent`);
  let lv = { pcm, said: 'as it is' };
  if (snd.stock) {
    const target = await stockLufs(snd.id).catch(() => NaN);        // the match is an offer: without it, as it is
    if (isFinite(target)) lv = await timerSoundLevel(pcm, l, { lufs: target, ref: `Alexa's ${soundWord(name)}`, volume: 'sounds volume' });
  }
  if (!lv) return;
  sndBusy[snd.id] = 'Uploading…'; renderSounds();
  await echo.call('POST', `/api/sound/${snd.id}`, wavOf(lv.pcm));
  toast(`${name}: yours from now on${cut ? `, its first ${snd.max_s} seconds` : ''}, ${lv.said}`);
});

const soundDelete = async (snd) => {
  const [name] = SOUNDS[snd.id] || [snd.id];
  if (await ask({ title: `Delete your ${soundWord(name)}?`, ok: 'Delete', danger: true,
    body: snd.stock ? 'Alexa\'s own plays again in its place.' : 'This Echo\'s firmware has none of Alexa\'s for it: ' + (BLIP.includes(snd.id) ? 'a short blip plays instead.' : 'it is silent again.') }))
    soundDo(snd.id, 'Deleting…', () => echo.call('POST', `/api/sound/${snd.id}`, ''));
};

// Laid out as the light ring's animations (ring.js): full width, a group per kind, a tile per sound.  The tile's face plays
// it, as a design's plays; its foot has what changes it.  The file pickers are built once (a refresh must not take one
// away while it is open), the tiles painted again at every refresh
const SOUND_GROUPS = [['Voice', 'wake', 'touch'], ['Microphone', 'mics_off', 'mics_on'], ['Volume', 'volume'], ['Bluetooth', 'bluetooth_on', 'bluetooth_off'],
  ['Identify', 'identify'], ['Drop In', 'drop_in', 'call_on', 'call_off', 'ring_in', 'ring_out']];

// The wake sound's tile: a switch as every tile has.  When it plays (always, or only after a pause) is the row of the
// Wake sound card above (Off / On / Automatic); off and on again here comes back to the one it was
let wakeOnMode = 'auto';
function wakeSwitch() {
  const i = h('input', { type: 'checkbox', role: 'switch', onchange: () => set('wake_sound', i.checked ? wakeOnMode : 'off') });
  return { el: h('label', { class: 'switch' }, i, h('span')), update: (x) => {
    const v = x.choices[x.value]; if (v !== 'off') wakeOnMode = v; i.checked = v !== 'off'; } };
}
const WAKE_TILE_HELP = 'Plays when the Echo starts listening after the wake word. Whether it plays every time or only when you pause after the word is the Wake sound setting above.';

function soundTile(snd) {
  const [name, when] = SOUNDS[snd.id] || [snd.id, ''];
  const st = state.settings.find((x) => x.name === SOUND_SWITCH[snd.id]);
  const sw = !st ? null : st.name === 'wake_sound' ? wakeSwitch() : control(st);
  if (sw) sw.el.querySelector('input').setAttribute('aria-label', name);       // the name is on the tile's face, no label of the switch's
  const info = (st && HELP[st.name]) || {}, saved = h('span', { class: 'saved' }, 'Saved');
  const help = st && st.name === 'wake_sound' ? WAKE_TILE_HELP : info.help || when, more = moreOf('snd ' + snd.id, h('p', {}, act(help)));         // no hover on a phone: not a tooltip
  const file = h('input', { type: 'file', accept: 'audio/*', class: 'hidden', onchange: () => {
    const f = file.files[0]; file.value = ''; const now = (state.sounds || []).find((x) => x.id === snd.id);
    if (f && now) soundUpload(now, f); } });
  const sub = h('span', { class: 'ringd-sub' }), acts = h('span', { class: 'ringd-tile-acts' });
  const main = h('button', { class: 'ringd-tile-main snd-main', title: 'Play it once here, at the sounds volume',
    onclick: () => echo.call('POST', `/api/sound/${snd.id}/play`).catch((e) => toast(errText(e))) },
    h('span', { class: 'ringd-art' }, icon('speaker')), h('span', { class: 'ringd-name' }, name, info.ha === true ? haMark() : null), sub, saved);
  const tile = h('div', { class: 'ringd-tile snd-tile', id: 'sound-' + snd.id }, main, more.btn,
    h('div', { class: 'ringd-tile-foot' }, sw ? sw.el : null, acts, file), more.panel);
  const row = sw && controls.get(st.name);         // the wake sound's row (Voice's card) has the name: both follow it
  if (sw && row && st.name === 'wake_sound') controls.set(st.name, { ...row, update: (x) => { row.update(x); sw.update(x); } });
  else if (sw) controls.set(st.name, { update: sw.update, paint() {}, saved, root: tile });
  sndCtl.tiles.set(snd.id, { main, sub, acts, file });
  return tile;
}

function soundsCard() {
  sndCtl = { tiles: new Map(), all: h('button', { class: 'small', onclick: () => soundsAll(sndCtl.all.dataset.to) }) };
  const have = new Map((state.sounds || []).map((s) => [s.id, s]));
  const groups = SOUND_GROUPS.map(([title, ...ids]) => [title, ids.filter((id) => have.has(id))]).filter(([, ids]) => ids.length);
  const card = h('div', { class: 'card ringd-designs', id: 'sounds' },
    cardHead('Sounds', 'Any sound this browser plays (MP3, WAV, OGG, …), held to the loudness of Alexa\'s own. Click one to hear it.', 'speaker', h('div', { class: 'ringd-headbtns' }, sndCtl.all),
      'A switch silences that sound and keeps your choice; playing it here still works. Identify and Drop In have none: Identify is asked for, and Drop In\'s tell the room a microphone is open. Each Echo keeps its own sound files: exports and copies leave them out, and a factory reset deletes them.'),
    h('div', { class: 'snd-groups' }, groups.map(([title, ids]) => h('div', { class: 'ringd-group snd-group', style: `--c:${ids.length}` }, h('div', { class: 'ringd-group-head' }, title),
      h('div', { class: 'ringd-acts' }, ids.map((id) => soundTile(have.get(id))))))));
  renderSounds();
  return card;
}

// ---------------------------------------------------------------- Voice: sound packs (soundpack.c)

// Sets of the sounds kept on the Echo; a pack file is a tar any computer opens: pack.json first, then <sound id>.wav.
// A pack is the whole set: applied, a sound it has none of goes back to Alexa's
const PACK_FILE_MAX = 16 << 20;                              // what the longest of every sound comes to, and room
let packs = null, packCtl = null;

async function loadPacks() {
  packs = await (await echo.call('GET', '/api/sound-pack')).json();
  renderPacks();
}
const packDo = (what, fn) => { packCtl.busy.textContent = what; return fn().catch((e) => toast(errText(e))).finally(() => { packCtl.busy.textContent = ''; return loadPacks().catch(() => {}); }); };

const packName = (title, value = '') => ask({ title, ok: 'Save', input: { label: 'Name', value, max: 63 } });
async function packSaveCurrent() {
  const name = await packName('Save these sounds as a pack');
  if (name) packDo('Saving…', async () => { await echo.call('POST', '/api/sound-pack/save', name); toast(`Saved "${name}"`); });
}

async function packApply(p) {
  if (await ask({ title: `Use "${p.name}"?`, ok: 'Use it', danger: true,
    body: 'Your sounds on this Echo are replaced: save them as a pack first to keep them. Sounds this pack has none of go back to Alexa\'s.' }))
    packDo('Applying…', async () => { await echo.call('POST', `/api/sound-pack/${p.id}/apply`); await load(); toast(`"${p.name}" in use`); });
}

async function packDelete(p) {
  if (await ask({ title: `Delete "${p.name}"?`, ok: 'Delete', danger: true, body: 'The sounds in use stay as they are.' }))
    packDo('Deleting…', () => echo.call('POST', `/api/sound-pack/${p.id}/delete`));
}

const packExport = (p) => packDo('Reading…', async () => {
  const files = [];
  for (const id of p.sounds) files.push({ id, bytes: (await echo.call('GET', `/api/sound-pack/${p.id}/file/${id}`)).bytes });
  const url = URL.createObjectURL(new Blob(hmtar.packWrite(p.name, files), { type: 'application/x-tar' }));
  const link = h('a', { href: url, download: `${p.name.replace(/[^\w-]+/g, '-') || 'sounds'}.soundpack` });
  document.body.append(link); link.click(); link.remove(); setTimeout(() => URL.revokeObjectURL(url), 60000);
});

// The Echo checks each sound; here only what makes it a pack.  Half loaded is taken back
const packImport = (file) => packDo('Loading…', async () => {
  if (file.size > PACK_FILE_MAX) throw new Error(`${file.name}: too big for a sound pack`);
  const read = async (off, len) => new Uint8Array(await file.slice(off, off + len).arrayBuffer());
  const head = await hmtar.packRead(read, file.size).catch((e) => { throw new Error(`${file.name}: ${e.message}`); });
  const { id } = await (await echo.call('POST', '/api/sound-pack/new', fitBytes(head.name.trim(), 63))).json();
  try {
    for (const f of head.files) if ((state.sounds || []).some((s) => s.id === f.id)) await echo.call('POST', `/api/sound-pack/${id}/file/${f.id}`, await read(f.off, f.size));
  } catch (e) { await echo.call('POST', `/api/sound-pack/${id}/delete`).catch(() => {}); throw e; }
  toast(`Loaded "${head.name}"`);
});

function packsCard() {
  const file = h('input', { type: 'file', accept: '.soundpack,.tar', class: 'hidden', onchange: () => { const f = file.files[0]; file.value = ''; if (f) packImport(f); } });
  packCtl = { list: h('div'), busy: h('span', { class: 'f-model' }), use: h('span', { class: 'help' }) };
  const card = h('div', { class: 'card ringd-designs', id: 'sound-packs' },
    cardHead('Sound packs', 'Sets of sounds kept on this Echo, used at once and shared as one: saved as a file, a pack goes to any other Echo.', 'box',
      h('div', { class: 'ringd-headbtns' }, packCtl.busy,
        h('button', { class: 'small', onclick: packSaveCurrent }, icon('plus'), 'Save these sounds'),
        h('button', { class: 'small', onclick: () => file.click(), title: 'A .soundpack file' }, icon('up'), 'Import'))),
    file, packCtl.list, h('div', { class: 'card-foot' }, packCtl.use));
  loadPacks().catch(() => {});
  return card;
}

function renderPacks() {
  if (!packCtl || !packs) return;
  packCtl.use.textContent = `${mb(packs.bytes)} of ${mb(packs.max)} used, ${packs.packs.length} of ${packs.packs_max} packs`;
  packCtl.list.replaceChildren(packs.packs.length ? h('div', { class: 'ringd-packs' }, packs.packs.map((p) => h('div', { class: 'ringd-pack' },
    h('div', { class: 'ringd-pack-text' }, h('span', { class: 'ringd-name' }, p.name), h('span', { class: 'ringd-sub' }, `${plural(p.sounds.length, 'sound')} · ${mb(p.bytes)}`)),
    h('div', { class: 'ringd-tile-foot' },
      h('button', { class: 'link', onclick: () => packApply(p) }, 'Use'),
      h('button', { class: 'link', title: 'Save it as a .soundpack file', onclick: () => packExport(p) }, 'Export'),
      h('button', { class: 'link', onclick: () => packDelete(p) }, 'Delete'))))) : h('div', { class: 'ringd-sect-title' }, 'None yet'));
}

// Every switch at once: only the page's convenience, the settings stay one each
async function soundsAll(to) {
  try {
    const names = Object.values(SOUND_SWITCH).filter((n) => !(to === 'on' && settingValue(n) === 'auto'));    // Automatic is on already
    const r = await (await echo.call('POST', '/api/set', names.map((n) => `${n}=${to}\n`).join(''))).json();
    if (r.errors) toast(r.errors.trim());
  } catch (e) { toast(errText(e)); }
  await load();
}

function renderSounds() {
  if (!sndCtl) return;
  const on = Object.values(SOUND_SWITCH).some((n) => { const v = settingValue(n); return v && v !== 'off'; });    // wake_sound: off, on, auto
  sndCtl.all.dataset.to = on ? 'off' : 'on'; sndCtl.all.textContent = on ? 'All off' : 'All on';
  for (const snd of state.sounds || []) {
    const c = sndCtl.tiles.get(snd.id), busy = sndBusy[snd.id];
    if (!c) continue;
    c.main.disabled = !!busy || (!snd.own_ms && !snd.stock && !BLIP.includes(snd.id));
    c.main.classList.toggle('custom', !!snd.own_ms);
    c.sub.textContent = busy || (snd.own_ms ? `Yours · ${(snd.own_ms / 1000).toFixed(1)} s` : snd.stock ? 'Alexa\'s' : BLIP.includes(snd.id) ? 'A short blip' : 'None on this firmware')
      + (!busy && snd.id === 'wake' && settingValue('wake_sound') === 'auto' ? ' · after a pause' : '');
    c.acts.replaceChildren(...[
      h('button', { class: 'link', disabled: !!busy, onclick: () => c.file.click() }, snd.own_ms ? 'Replace…' : 'Upload…'),
      snd.own_ms ? h('button', { class: 'link', disabled: !!busy, title: 'Delete yours: Alexa\'s again', 'aria-label': 'Delete yours', onclick: () => soundDelete(snd) }, icon('trash')) : null].filter(Boolean));
  }
}

// ---------------------------------------------------------------- controls (built once, updated in place)

const controls = new Map();             // setting name -> { update(s), saved, root }
const compareOpen = new Set();          // settings whose pros and cons are open
let built = '';

// a choice's card.  The wake word engine's choices also name the wake plugins installed ("plugin:<id>", main.c
// core_wake_engines): no card of the page's own for those, the plugin says what it is on its card
const modeOf = (modes, c) => modes[c] || (c.startsWith('plugin:')
  ? { title: `Plugin: ${c.slice(7)}`, tag: 'Plugin', sub: 'A wake word engine that runs as a plugin, with the wake words you add on its card (Plugins page). While it is not installed, Amazon\'s wake word listens; installed and not running, none does' }
  : { title: c, sub: '' });

function control(s, prefix = 's-') {
  const id = prefix + s.name;
  if (s.type === 'bool') {
    const i = h('input', { type: 'checkbox', id, role: 'switch', onchange: async () => {
      const v = i.checked ? 'on' : 'off', before = (HELP[s.name] || {}).before;      // a dialog of the page's own first
      if (before && !(await before(v))) { i.checked = !i.checked; return; }
      set(s.name, v);
    } });
    return { el: h('label', { class: 'switch' }, i, h('span')), update: (x) => { i.checked = !!x.value; } };
  }
  if (s.type === 'int') {
    const r = h('input', { type: 'range', id, min: String(s.min), max: String(s.max), step: String((HELP[s.name] || {}).step || 1) });
    const out = h('output', { for: id });
    const paint = () => { r.style.setProperty('--p', `${((r.value - s.min) * 100) / (s.max - s.min)}%`); out.textContent = fmt(s, +r.value); };
    r.oninput = paint; r.onchange = () => set(s.name, r.value);
    return { el: h('div', { class: 'slider' }, r, out), update: (x) => { if (!r.matches(':active')) { r.value = x.value; paint(); } } };     // not while dragging
  }
  const names = CHOICE_NAMES[s.name] || {}, modes = (HELP[s.name] || {}).modes;
  if (modes) {                          // choices worth weighing: a small card each, what each gives and costs one click away
    const cards = s.choices.map((c) => {
      const { before, after } = HELP[s.name] || {}, m = modeOf(modes, c);  // a dialog of the page's own before a choice counts
      const pick = async () => {
        const was = s.choices[settingValueIndex(s.name)];
        if (was === c || (before && !(await before(c)))) return;
        await set(s.name, c);
        if (after && settingValue(s.name) === c) await after(c, was);
      };
      return h('div', { class: 'mode', role: 'radio', tabindex: '0', 'aria-checked': 'false', onclick: pick,
        onkeydown: (e) => { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); pick(); } } },
        h('span', { class: 'radio' }),
        h('div', { class: 'mode-body' },
          h('div', { class: 'mode-head' }, h('b', {}, m.title), m.tag ? h('span', { class: 'badge' + (m.tag === 'Experimental' ? ' warn' : '') }, m.tag) : null),
          h('p', { class: 'mode-sub' }, m.sub)));
    });
    // what each gives and costs, question by question: a table, one column per choice (on a phone, one block per
    // question); open stays open over rebuilds
    const mark = { '+': ['pro', 'plus', 'Gives: '], '-': ['con', 'minus', 'Costs: '], '': ['mid', 'dot', ''] };
    const cols = s.choices.map((c) => h('th', { scope: 'col' }, modeOf(modes, c).title));
    const rows = (HELP[s.name].compare || []).map(([q, by]) => h('tr', {}, h('th', { scope: 'row' }, q), s.choices.map((c, i) => {
      const [k, t] = by[c] || ['', '—'], [cls, ic, sr] = mark[k];
      return h('td', { class: cls, 'data-col': i, 'data-mode': modeOf(modes, c).title }, h('div', { class: 'cell' }, icon(ic), h('span', {}, h('span', { class: 'sr' }, sr), act(t))));
    })));
    const table = h('table', { class: 'cmp-table' }, h('thead', {}, h('tr', {}, h('td'), cols)), h('tbody', {}, rows));
    const more = h('details', { class: 'more compare', open: compareOpen.has(s.name),
      ontoggle: () => { if (more.open) compareOpen.add(s.name); else compareOpen.delete(s.name); } },
      h('summary', {}, 'Compare: what each one gives and what it costs'), h('div', { class: 'cmp-wrap' }, table));
    return { el: h('div', { class: 'mode-pick' }, h('div', { class: 'modes', role: 'radiogroup', 'aria-label': s.label }, cards), more),
             update: (x) => {
               cards.forEach((b, i) => { const on = i === x.value; b.classList.toggle('on', on); b.setAttribute('aria-checked', String(on)); cols[i].classList.toggle('on', on); });
               table.querySelectorAll('td[data-col]').forEach((td) => td.classList.toggle('on', +td.dataset.col === x.value));
             } };
  }
  if (s.choices.length <= 4) {
    const { before, unavailable } = HELP[s.name] || {};          // a dialog (or a file to pick) first; one this Echo lacks greyed out
    const btns = s.choices.map((c) => h('button', { type: 'button', onclick: async () => { if (!before || await before(c)) set(s.name, c); } }, act(names[c] || c)));
    return { el: h('div', { class: 'seg', role: 'group', 'aria-label': s.label }, btns),
             update: (x) => btns.forEach((b, i) => {
               b.classList.toggle('on', i === x.value); b.setAttribute('aria-pressed', String(i === x.value));
               b.disabled = !!(unavailable && unavailable(s.choices[i])); b.title = b.disabled ? 'Not in this Echo\'s firmware' : '';
             }) };
  }
  const sel = h('select', { id, onchange: () => set(s.name, sel.value) }, s.choices.map((c) => h('option', { value: c }, names[c] || c)));
  return { el: sel, update: (x) => { sel.value = s.choices[x.value]; } };
}

function haBadge() { return h('span', { class: 'badge ha', title: 'Also in Home Assistant' }, icon('ha'), 'Home Assistant'); }
const haMark = () => h('span', { class: 'ha-mark', title: 'Also in Home Assistant', role: 'img', 'aria-label': 'Also in Home Assistant' }, icon('ha'));

// A setting's long words, behind the ⓘ beside its name, under the whole row; what is open stays open over rebuilds
const moreOpen = new Set();
function moreOf(key, ...kids) {
  const panel = h('div', { class: 'row-more' + (moreOpen.has(key) ? '' : ' hidden') }, kids);
  const btn = h('button', { type: 'button', class: 'more-btn', title: 'What this does', 'aria-label': 'What this does', 'aria-expanded': String(moreOpen.has(key)), onclick: () => {
    const open = panel.classList.toggle('hidden') === false;
    if (open) moreOpen.add(key); else moreOpen.delete(key);
    btn.setAttribute('aria-expanded', String(open));
  } }, icon('info'));
  return { btn, panel };
}

// Every row the same: name, one line, control.  A switch stays beside them; a slider or a choice goes under them, or in
// a column of its own where the card is wide: one way per card, so the eye finds every control where the last one was
function settingRow(s) {
  const info = HELP[s.name] || {}, c = control(s), saved = h('span', { class: 'saved' }, 'Saved');
  const status = info.status ? h('div', { class: 'row-status' }) : null;      // under the whole row: what the last change found
  const warns = info.warnings ? h('ul', { class: 'pc row-warn' }) : null;     // what it costs, with the long words
  const more = (info.help && SUB[s.name]) || warns ? moreOf(s.name, info.help && SUB[s.name] ? h('p', {}, act(info.help)) : null, warns) : null;
  const row = h('div', { class: 'row' + (info.modes ? ' wide' : s.type === 'bool' ? '' : ' val') },
    h('div', { class: 'row-t' },
      h('div', { class: 'row-label' }, h('label', { for: 's-' + s.name }, label(s)), info.ha === true ? haMark() : null,
        info.tag ? h('span', { class: 'badge' + (info.tag === 'Experimental' ? ' warn' : '') }, info.tag) : null, more ? more.btn : null, saved),
      SUB[s.name] ? h('p', { class: 'help' }, act(SUB[s.name])) : info.help ? h('p', { class: 'help' }, act(info.help)) : null),
    h('div', { class: 'ctl' }, c.el), more ? more.panel : null, status);
  const paint = () => {
    if (status) keepFocus(status, () => status.replaceChildren(...[info.status()].filter(Boolean)));
    if (warns) warns.replaceChildren(...info.warnings().map((t) => h('li', {}, icon('warn'), h('span', {}, t))));
  };
  // (a feature's own: its card does it).  Changed while its page is hidden (Wi-Fi motion is switched on the Features
  // page, its rows are the Screen page's): that page's cards placed anew when it shows, by the heights they have then
  const shown = () => {
    if (!info.when || info.parent) return;
    const hide = !info.when();
    if (row.classList.contains('hidden') === hide) return;
    row.classList.toggle('hidden', hide);
    const f = row.closest('.flow');
    if (f && row.closest('.page.hidden')) f.most = 0;
  };
  shown();
  controls.set(s.name, { update: (x) => { c.update(x); paint(); shown(); }, paint, saved, root: row });
  return row;
}

function featureCard(s, children) {
  const info = HELP[s.name] || {}, c = control(s), saved = h('span', { class: 'saved' }, 'Saved');
  const kids = children.map((k) => { const r = settingRow(k); r.classList.add('f-child'); return r; });
  const status = h('div');
  const more = moreOf(s.name, info.help ? h('p', {}, act(info.help)) : null,
    info.ha ? h('div', { class: 'f-ha' }, icon('ha'), h('span', {}, 'In Home Assistant while on: ', info.ha.map((n, i) => [i ? ', ' : '', h('b', {}, n)]))) : null);
  const card = h('article', { class: 'feature' },
    h('div', { class: 'f-head' }, h('span', { class: 'f-icon' }, icon(info.icon || 'sparkle')),
      h('div', { class: 'f-text' }, h('div', { class: 'f-title' }, h('label', { for: 's-' + s.name }, label(s)), info.tag ? h('span', { class: 'badge warn' }, info.tag) : null, more.btn, saved),
        SUB[s.name] ? h('p', { class: 'help' }, act(SUB[s.name])) : null), c.el),
    more.panel,
    info.note ? h('p', { class: 'f-note' }, info.note) : null,
    info.tip && info.tip() ? h('div', { class: 'callout info f-tip' }, icon('info'), h('p', {}, info.tip(), ' ',
      info.tipLink ? h('a', { href: info.tipLink[0] }, info.tipLink[1]) : null)) : null,
    status,
    kids);
  controls.set(s.name, { saved, root: card, update: (x) => {
    c.update(x); card.classList.toggle('on', !!x.value);
    kids.forEach((k, i) => { const w = (HELP[children[i].name] || {}).when; k.classList.toggle('hidden', !x.value || !!(w && !w())); });
    if (info.status) keepFocus(status, () => status.replaceChildren(...[info.status()].filter(Boolean)));
  } });
  return card;
}

// ---------------------------------------------------------------- pages

let pages = PAGES, curPage = '';
const pageShell = (pg) => h('section', { class: 'page hidden', 'data-page': pg.id },
  h('div', { class: 'p-head' }, h('span', { class: 'ic' }, icon(pg.icon)), h('h2', {}, pg.title)),
  pg.intro ? h('p', { class: 'intro' }, pg.intro) : null);
const titled = (title, ...rows) => h('div', { class: 'card' }, title ? h('div', { class: 'sub-head' }, title) : null, rows);

// Cards in as many columns as the page has room for (min: a card's least width), each under the shortest column so far,
// measured at the width it will have: fixed columns left half a page empty beside a short card.  Placed when a page is
// first shown and when the number of columns changes, never when a card grows ("More", a feature switched on): a
// card must not jump to another column under the pointer that opened it
function flow(cards, min = 400) {
  const el = h('div', { class: 'flow' }, h('div', { class: 'col' }, cards));
  el.cards = cards.filter(Boolean); el.min = min;
  return el;
}
const CARD_MAX = 860;                          // index.html .flow
function reflow(el) {
  const gap = 14, w = el.clientWidth;
  if (!w) return;                                // a hidden page: no widths to go by
  const most = Math.max(1, Math.min(el.cards.length, Math.floor((w + gap) / (el.min + gap))));
  if (most === el.most) return;
  el.most = most;
  const focus = document.activeElement, one = h('div', { class: 'col' });
  el.replaceChildren(one); one.append(...el.cards);
  // the most that fit, unless fewer leave clearly less empty: four columns of System stranded two short cards each alone
  let best = null;
  for (let n = most; n >= Math.ceil(most * 0.6); n--) {
    one.style.width = `${Math.min((w - (n - 1) * gap) / n, CARD_MAX)}px`;
    const heights = el.cards.map((c) => c.offsetHeight), used = Array(n).fill(0);
    const at = heights.map((x) => { const k = used.indexOf(Math.min(...used)); used[k] += x + gap; return k; });
    const empty = 1 - heights.reduce((a, b) => a + b, 0) / (n * Math.max(...used));
    if (!best || empty < best.empty - 0.05) best = { n, at, empty };
  }
  const cols = Array.from({ length: best.n }, () => h('div', { class: 'col' }));
  el.style.setProperty('--n', best.n); el.replaceChildren(...cols);
  el.cards.forEach((c, i) => cols[best.at[i]].append(c));
  if (focus && focus !== document.activeElement && el.contains(focus)) focus.focus();
}
const reflowPage = () => document.querySelectorAll('.page:not(.hidden) .flow').forEach(reflow);
new ResizeObserver(reflowPage).observe($('pages'));

function pageOf(s) {
  let moved = MOVED[(HELP[s.name] || {}).parent || s.name];
  if (moved === 'screen' && !state.screen) moved = null;      // the Shows without hassmic's screen: the band stays on Lights
  return moved || (pages.find((p) => (p.groups || []).includes(s.group)) || { id: s.group }).id;
}

// A settings page by LAYOUT: its cards, then whatever is left
function settingCards(list, id) {
  const left = new Set(list);
  const take = (n) => { const s = list.find((x) => x.name === n); if (s) left.delete(s); return s; };
  const cards = (LAYOUT[id] || []).map(([title, ...names]) => {
    const rows = names.map(take).filter(Boolean);
    return rows.length ? titled(title, rows.map(settingRow)) : null;
  }).filter(Boolean);
  if (left.size) cards.push(titled(cards.length ? 'More' : null, [...left].map(settingRow)));
  return cards;
}

// What only some pages have, beside their settings cards
const PAGE_BUILD = {
  overview: (el) => buildOverview(el),
  voice: (el, list) => { el.append(flow(settingCards(list.filter((s) => !soundSwitch(s.name) || s.name === 'wake_sound'), 'voice'))); el.append(h('div', { class: 'ringd' }, soundsCard(), packsCard())); },   // laid out as lights' ring designs
  wake: (el, list) => {
    const clipSet = list.find((x) => x.name === 'wake_clips');
    el.append(flow([...settingCards(list.filter((x) => x !== clipSet), 'wake'), clipSet ? clipsCard(clipSet) : null].filter(Boolean)));
    buildWake(el);
  },
  sound: (el, list) => {
    const vol = h('div', {}), cards = [];
    if (list.some((s) => s.name === 'separate_volumes')) { buildVolumes(vol); cards.push(vol.firstChild); }
    const eq = list.filter((s) => s.name.startsWith('equalizer_')), rest = list.filter((s) => !eq.includes(s) && !VOLUMES.includes(s.name));
    if (eq.length) cards.push(h('div', { class: 'card' }, h('div', { class: 'sub-head' }, 'Equalizer'), h('div', { class: 'eq' }, eq.map(settingRow)),
      h('div', { class: 'card-foot eq-foot' }, h('span', { class: 'help' }, haBadge(), ' also as number entities'),
        h('button', { class: 'small', onclick: async () => { for (const s of eq) await set(s.name, 0); } }, 'Flat'))));
    if (rest.length) cards.push(titled('Speaker', rest.map(settingRow)));
    el.append(flow(cards));
  },
  lights: (el, list) => { el.append(flow(settingCards(list, 'lights'))); buildRing(el); },
  screen: (el, list) => {      // ring.js: the designs and where they show
    const bright = list.filter((s) => BRIGHTNESS.includes(s.name)), words = list.filter((s) => WORDS.includes(s.name)), idle = list.filter((s) => IDLE.includes(s.name));
    el.append(flow([titled(null, h('div', { id: 'home-app' }, homeRow()), list.filter((s) => !bright.includes(s) && !words.includes(s) && !idle.includes(s)).map(settingRow)),
      idle.length ? titled('When idle', idle.map(settingRow)) : null,
      bright.length ? titled(bright.some((s) => s.name === 'screen_adaptive_colour') ? 'Brightness and colour' : 'Brightness', bright.map(settingRow)) : null,
      words.length ? titled('Words and timers', words.map(settingRow)) : null].filter(Boolean)));
  },
  media: (el, list) => {
    const parent = (k) => (HELP[k.name] || {}).parent, plain = list.filter((x) => !x.feature && !parent(x));
    const own = ['bluetooth_note_name', 'bluetooth_reconnect'];       // cards of their own, below
    const music = plain.filter((x) => x.group === 'Music'), bt = plain.filter((x) => x.group !== 'Music' && !own.includes(x.name));
    const btName = plain.find((x) => x.name === 'bluetooth_note_name'), btBack = plain.find((x) => x.name === 'bluetooth_reconnect');
    const api = state.mass ? h('div', { id: 'mass' }, massRow()) : null;     // models with a screen: its music pages
    el.append(flow([music.length || api ? titled('Music Assistant', api, music.map(settingRow)) : null, bt.length ? titled('Announcements', bt.map(settingRow)) : null,
      btBack ? titled('Connections', settingRow(btBack)) : null,
      btName ? titled('Bluetooth discovery', settingRow(btName)) : null,
      ...list.filter((x) => x.feature).map((s) => featureCard(s, list.filter((k) => parent(k) === s.name)))].filter(Boolean)));
  },
  features: (el, list) => {
    const cards = list.filter((x) => x.feature).map((s) => featureCard(s, list.filter((k) => (HELP[k.name] || {}).parent === s.name)));
    const loose = list.filter((x) => !x.feature && !(HELP[x.name] || {}).parent);
    if (loose.length) cards.push(titled(null, loose.map(settingRow)));
    el.append(flow(cards, 360));
  },
  echos: (el, list) => buildEchos(el, list.find((s) => s.name === 'arbitration'), list.filter((s) => s.name !== 'arbitration' && (HELP[s.name] || {}).parent === 'arbitration')),
  compare: (el) => buildCompare(el),
  models: (el) => buildModels(el),
  radio: (el, list) => buildRadio(el, list),              // radio.js
  plugins: (el, list) => buildPlugins(el, list),          // plugins.js
  'plugins/browse': (el) => buildBrowse(el),
  system: (el, list) => buildSystem(el, list),
};

function build() {
  controls.clear(); quick.length = 0;
  const root = $('pages'), nav = $('nav');
  root.innerHTML = ''; nav.innerHTML = '';
  const known = new Set(PAGES.flatMap((p) => p.groups || []));
  pages = [...PAGES.slice(0, -1), ...[...new Set(state.settings.map((s) => s.group))].filter((g) => !known.has(g)).map((g) => ({ id: g, title: g, icon: 'sliders', groups: [g], nav: 'This Echo' })), PAGES[PAGES.length - 1]];
  const by = new Map();
  for (const s of state.settings) { const id = pageOf(s); if (!by.has(id)) by.set(id, []); by.get(id).push(s); }
  let head = null;
  for (const pg of pages) {
    const list = by.get(pg.id) || [];
    if (!list.length && !pg.always && !(pg.when && pg.when())) continue;
    const el = pageShell(pg);
    if (PAGE_BUILD[pg.id]) PAGE_BUILD[pg.id](el, list);
    else el.append(flow(settingCards(list, pg.id)));
    root.append(el);
    if (pg.sub) continue;
    if (pg.nav && pg.nav !== head) nav.append(h('div', { class: 'nav-h' }, head = pg.nav));
    nav.append(h('a', { href: '#/' + pg.id, 'data-page': pg.id }, icon(pg.icon), h('span', { class: 'nav-t' }, pg.title), h('span', { class: 'nav-n hidden' })));
  }
  $('foot').textContent = `hassmic ${state.device.version} · This page is plain HTTP, so it never shows keys or tokens; every change is signed by this browser.`;
  curPage = '';
}

// Asking the other Echos is six requests each, a whole design library among them: with 15 of them not for nothing, only
// while a page shows them, and once more on arriving there.  This Echo's own values too: nothing else reads them
const othersShown = () => ['overview', 'echos', 'compare', 'models', 'plugins'].includes(curPage);   // plugins: "Copy plugins" (plugins.js)
let lastRound = 0;

const pageBuilt = (id) => [...document.querySelectorAll('.page')].some((el) => el.dataset.page === id);   // pages keeps them all: settings of other models go by it

// #/voice opens a page, #/voice/mic_level a setting on it (or anything with that id): the browser's back button,
// bookmarks and the search all work by address.  Pages stay built and hidden: what polls keeps them up to date, and a
// page half way through a copy or a sign-in goes on behind another one
function route() {
  const m = /^#\/([^/]+)(?:\/(.+))?$/.exec(location.hash), part = (s) => { try { return decodeURIComponent(s); } catch (e) { return s; } };
  // #/plugins/browse is a page of its own (a sub page); #/voice/mic_level a setting on a page
  const sub = !!m && !!m[2] && pageBuilt(`${part(m[1])}/${part(m[2])}`) ? `${part(m[1])}/${part(m[2])}` : '';
  const here = !!m && (!!sub || pageBuilt(part(m[1]))), id = sub || (here ? part(m[1]) : 'overview');   // a bookmark or a link from another model may name a page this Echo has not got
  const changed = id !== curPage, inNav = (pages.find((p) => p.id === id) || {}).sub || id;
  curPage = id;
  document.querySelectorAll('.page').forEach((el) => el.classList.toggle('hidden', el.dataset.page !== id));
  $('nav').querySelectorAll('a').forEach((a) => { const on = a.dataset.page === inNav; a.classList.toggle('cur', on); if (on) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current'); });
  setTitle();
  menu(false); switcher(false);
  reflowPage();
  if (changed) window.scrollTo(0, 0);
  if (changed && echo && state && othersShown()) {
    if (Date.now() - lastRound > 30000) refreshDevices().catch(() => {});
    else if (!devRun) refreshMine().catch(() => {});       // what was changed on the page just left
  }
  if (here && m[2] && !sub) reveal(part(m[2]));
  // the plugins' pages read the Echo's lists now, and ask the index once per page shown (plugins.js)
  if (changed && plgBox && plgShown()) { plgIxAsked = false; getPlugins().catch(() => {}); }
  renderAttention();
}
window.addEventListener('hashchange', route);
$('skip').onclick = (e) => { e.preventDefault(); $('main').focus(); };        // no #main in the address: that is the page's

// To a setting, or to what holds it while it is hidden (a feature's child with the feature off), and mark it a moment
function reveal(key) {
  const c = controls.get(key);
  let el = (c && c.root) || $(key);
  if (!el) return;
  const shut = el.closest('.hidden');
  if (shut) el = shut.parentElement.closest('.feature, .card') || el;
  el.scrollIntoView({ block: 'center' });
  el.classList.remove('hit'); void el.offsetWidth; el.classList.add('hit');
  setTimeout(() => el.classList.remove('hit'), 2000);
}

// The list on a phone: a drawer
function menu(open) {
  $('side').classList.toggle('open', open); $('scrim').classList.toggle('hidden', !open);
  $('menu').setAttribute('aria-expanded', String(open));
}
$('menu').onclick = () => menu(true);
$('whonote').onclick = () => editNote();

// The note (web.c, issue #153): a few words of the owner's under the name.  Not a name: that is Home Assistant's
async function editNote() {
  const v = await ask({ title: echo.hello.note ? 'Edit the note' : 'Add a note', ok: 'Save', check: () => null,
    body: ['A few words to tell this Echo from your others: where it stands, say. They show under its name here, on your other Echos\' pages and on the login page, where anyone on your network can read them.'],
    input: { label: 'Note (empty removes it)', value: echo.hello.note || '', max: 80 } });
  if (v === null) return;
  try {
    const r = (await echo.call('POST', '/api/note', v)).json();
    echo.hello.note = r.note; if (state) state.device.note = r.note;
    showName(echo.hello); renderDevices(); if (noteCtl) noteCtl.paint();
    toast(r.note ? 'Note saved' : 'Note removed');
  } catch (e) { toast(errText(e)); }
}

// The other Echos from the name (issue #153): the same page on another one, without the way round the Echos page.
// Its list is the Echos page's (others): known from the beacons and the addresses added there, read every round
const noteOf = (d) => (d.state && d.state.device ? d.state.device.note : d.echo && d.echo.hello.note) || '';
function switcher(open) {
  const b = $('switch'), m = $('emenu');
  if (open === undefined) open = m.classList.contains('hidden');
  if (open === !m.classList.contains('hidden')) return;
  m.classList.toggle('hidden', !open); b.setAttribute('aria-expanded', String(open));
  if (!open) return;
  drawSwitcher();
  // the list may be a round old (others are read every 30 s only while a page shows them)
  if (echo && state && !devRun && Date.now() - lastRound > 30000) refreshDevices().catch(() => {});
}
// redrawn as each Echo answers: keepFocus, or the arrow keys lost their place whenever a slow one came in
function drawSwitcher() {
  const m = $('emenu');
  if (m.classList.contains('hidden') || !echo || !state) return;
  keepFocus(m, () => fillSwitcher(m));
}
function fillSwitcher(m) {
  const hash = location.hash.startsWith('#/') ? location.hash : '';
  const sub = (...p) => h('span', { class: 'em-s' }, p.filter(Boolean).map((x, i) => [i ? ' · ' : '', x]));
  // those that answered first: an address nothing answers at is the least likely pick
  const list = [...others].sort(([, p], [, q]) => !p.echo - !q.echo || echoName(p).localeCompare(echoName(q)));
  const items = list.map(([base, d]) => {
    const name = echoName(d), note = noteOf(d), r = arbOf(d.ip);
    const how = d.error || (!d.echo ? (d.looking ? 'Looking…' : null) : !d.logged ? 'Not logged in' : null);
    return h('a', { href: base + '/' + hash, 'data-k': 'em ' + base, class: d.error ? 'em-x' : null, title: d.hint || null },
      h('span', { class: 'mini-puck' + (r && r.member ? ' on' : '') }),
      h('span', { class: 'em-t' }, h('span', { class: 'em-n' }, name), sub(note ? h('b', {}, note) : null, d.echo ? shortAddr(base) : null, how)));
  });
  const me = echo.hello;
  m.replaceChildren(...[
    h('div', { class: 'em-me', 'aria-current': 'true' }, h('span', { class: 'mini-puck on' }),
      h('span', { class: 'em-t' }, h('span', { class: 'em-n' }, me.name), sub(me.note ? h('b', {}, me.note) : null, 'This Echo')), icon('check')),
    ...items,
    items.length ? null : h('div', { class: 'em-none' }, devRun ? 'Looking for your other Echos…' : 'No other Echo yet.'),
    h('div', { class: 'em-all' }, h('a', { href: '#/echos', 'data-k': 'em all' }, icon('net'), 'All your Echos'))].filter(Boolean));
}
$('switch').onclick = (e) => { e.stopPropagation(); switcher(); };
$('switch').onkeydown = (e) => {
  if (e.key !== 'ArrowDown') return;
  e.preventDefault(); switcher(true); const f = $('emenu').querySelector('a'); if (f) f.focus();
};
$('emenu').onkeydown = (e) => {
  const l = [...$('emenu').querySelectorAll('a')], i = l.indexOf(document.activeElement);
  if (e.key === 'Escape') { e.preventDefault(); switcher(false); $('switch').focus(); }
  else if (e.key === 'ArrowDown' || e.key === 'ArrowUp') { e.preventDefault(); const n = l[(i + (e.key === 'ArrowDown' ? 1 : l.length - 1)) % l.length]; if (n) n.focus(); }
};
document.addEventListener('click', (e) => { if (!$('emenu').contains(e.target)) switcher(false); });
document.addEventListener('keydown', (e) => { if (e.key === 'Escape' && !$('emenu').classList.contains('hidden')) { switcher(false); $('switch').focus(); } });
$('scrim').onclick = () => menu(false);
$('identify').onclick = () => identify(echo, echo.hello.name);

// The page's foot: Automatic, Light, Dark
{
  const now = store('hm.theme') || 'auto';
  const btns = [['auto', 'Auto'], ['light', 'Light'], ['dark', 'Dark']].map(([v, t]) => h('button', { type: 'button', class: v === now ? 'on' : '', 'aria-pressed': String(v === now),
    onclick: () => { store('hm.theme', v); setTheme(v); btns.forEach((b) => { const on = b.textContent === t; b.classList.toggle('on', on); b.setAttribute('aria-pressed', String(on)); }); } }, t));
  $('theme').append(...btns);
}

// ---------------------------------------------------------------- search

// Anything on the pages that is no setting: [what it is called, page, id to go to, other words for it, (where it is)]
const FINDABLE = [
  ['Compare and copy settings', 'compare', '', 'matrix sync differences other echos same'],
  ['Your Echos', 'echos', '', 'network arbitration key pairing'],
  ['Download from Amazon', 'models', 'davs', 'wake words whisper sound detection model'],
  ['Copy models', 'models', 'model-copy', 'wake word design theme pack'],
  ['Move to the microWakeWord plugin', 'wake', 'mww-move', 'microwakeword built in deprecated plugin migrate switch back',
    () => !!((mww || {}).models || []).length || settingValue('wake_engine') === 'microwakeword'],
  ['Models on file', 'models', 'model-file', 'backup tar save load'],
  ['Light ring animations', 'lights', 'ring-acts', 'designs led theme pack'],
  ['Sounds', 'voice', 'sounds', 'wake sound chime earcon ringtone your own upload replace'],
  ['Sound packs', 'voice', 'sound-packs', 'sets themes share file soundpack'],
  ['Wi-Fi', 'system', 'wifi', 'network switch password ssid'],
  ['Network address', 'system', 'address', 'static fixed ip address dhcp subnet mask gateway router dns'],
  ['Clock', 'system', 'clock', 'time date 1970 ntp set certificate'],
  ['Time server', 'system', 'time-server', 'ntp sntp clock time server pool.ntp.org router'],
  ['Music Assistant on the screen', 'media', 'mass', 'token library browse queue speakers groups api', () => !!state.mass],
  ['Home app', 'screen', 'home-app', 'kiosk satellite face launcher start screen'],
  ['Settings file', 'system', 'settings-file', 'export import backup preset'],
  ['Log', 'system', 'log', 'boot.log troubleshooting bug report'],
  ['Debug access', 'system', 'debug', 'adb root shell'],
  ['Home Assistant media CA', 'system', 'media-ca', 'https tls certificate authority ca local root self-signed pem import'],
  ['Where software comes from', 'system', 'sources', 'sources update server forgejo gitea github mirror fork plugin index url signing key signature check'],
  ['Note', 'system', 'note', 'description location room label where which echo'],
  ['Restart', 'system', 'restart', 'reboot'],
  ['Factory reset', 'system', 'factory-reset', 'erase forget'],
  ['Approved browsers', 'system', 'browsers', 'login revoke log out'],
  ['Browse plugins', 'plugins/browse', '', 'plugin index install official community find add'],
];

function searchHits(q) {
  const words = q.toLowerCase().split(/\s+/).filter(Boolean), all = [];
  if (!words.length) return [];
  const titleOf = (id) => (pages.find((p) => p.id === id) || { title: id }).title;
  for (const s of state.settings) {
    if (controls.has(s.name)) all.push({ t: label(s), sub: titleOf(pageOf(s)), page: pageOf(s), key: s.name, more: `${SUB[s.name] || ''} ${(HELP[s.name] || {}).help || ''}` });
  }
  for (const [t, page, key, more, when] of FINDABLE) if (pageBuilt(page) && (!when || when())) all.push({ t, sub: titleOf(page), page, key, more });
  const score = (x) => {
    const a = x.t.toLowerCase(), b = x.more.toLowerCase();
    if (!words.every((w) => a.includes(w) || b.includes(w))) return 0;
    return (a.startsWith(words[0]) ? 4 : 0) + words.filter((w) => a.includes(w)).length * 2 + 1;
  };
  return all.map((x) => [score(x), x]).filter(([n]) => n).sort((p, r) => r[0] - p[0]).slice(0, 8).map(([, x]) => x);
}

{
  const box = $('q'), list = $('qres');
  let hits = [], at = 0;
  const paint = () => {
    list.replaceChildren(...hits.map((x, i) => h('li', { role: 'option', class: i === at ? 'on' : '', 'aria-selected': String(i === at), onmousedown: (e) => { e.preventDefault(); go(x); } },
      h('span', {}, x.t), h('span', { class: 'qres-p' }, x.sub))));
    if (box.value.trim() && !hits.length) list.replaceChildren(h('li', { class: 'none' }, 'Nothing by that name'));
    list.classList.toggle('hidden', !box.value.trim());
  };
  const go = (x) => { box.value = ''; hits = []; paint(); box.blur(); const to = '#/' + x.page + (x.key ? '/' + x.key : ''); if (location.hash === to) route(); else location.hash = to; };
  box.oninput = () => { hits = searchHits(box.value); at = 0; paint(); };
  box.onblur = () => list.classList.add('hidden');
  box.onfocus = () => { if (box.value.trim()) paint(); };
  box.onkeydown = (e) => {
    if (e.key === 'ArrowDown' || e.key === 'ArrowUp') { e.preventDefault(); at = (at + (e.key === 'ArrowDown' ? 1 : hits.length - 1)) % (hits.length || 1); paint(); }
    else if (e.key === 'Enter' && hits[at]) go(hits[at]);
    else if (e.key === 'Escape') { box.value = ''; hits = []; paint(); box.blur(); }
  };
  document.addEventListener('keydown', (e) => {         // "/" from anywhere that is not a field
    if (e.key !== '/' || e.ctrlKey || e.metaKey || /^(input|textarea|select)$/i.test(e.target.tagName) || document.querySelector('dialog[open]') || $('app').classList.contains('hidden')) return;
    e.preventDefault();
    if (matchMedia('(max-width: 960px)').matches) menu(true);     // on a phone the box is in the menu
    box.focus();
  });
}

// ---------------------------------------------------------------- the Volume card (separate volumes, main.c)

// Its settings, drawn here as one card instead of rows: one volume, or music and four kinds, where replies, sounds,
// timers and calls (only while Drop In is on) each have a volume of their own or follow the music's, some points above
// or below it
const KINDS = ['assistant_volume', 'sounds_volume', 'timer_volume', 'call_volume'];
const VOLUMES = ['volume', 'separate_volumes', ...KINDS.flatMap((k) => [k, k + '_linked', k + '_offset'])];

function buildVolumes(el) {
  const saved = h('span', { class: 'saved' }, 'Saved');
  const slider = (name, min, max, show, moved) => {
    const r = h('input', { type: 'range', min: String(min), max: String(max), step: '1', 'aria-label': (state.settings.find((x) => x.name === name) || {}).label || name });
    const out = h('output');
    const look = () => { r.style.setProperty('--p', `${((r.value - min) * 100) / (max - min)}%`); out.textContent = show(+r.value); if (moved) moved(+r.value); };
    r.oninput = look; r.onchange = () => set(name, r.value);
    return { el: h('div', { class: 'slider' }, r, out),
             set: (v) => { if (!r.matches(':active') && document.activeElement !== r) { r.value = v; look(); } } };    // not while moved
  };
  const pct = (v) => `${v} %`, points = (v) => (v > 0 ? `+${v}` : v < 0 ? `−${-v}` : '±0');
  const row = (ic, title, sub, name) => {
    const sl = slider(name, 0, 100, pct);
    return { el: h('div', { class: 'vol-row' }, h('span', { class: 'vol-ic' }, icon(ic)),
      h('div', {}, h('div', { class: 'vol-title' }, title), h('div', { class: 'vol-sub' }, sub)), h('div', { class: 'vol-ctl' }, sl.el)),
      paint: () => sl.set(+settingValue(name)) };
  };
  // a kind: its own volume, or the music's plus an offset; the line under its name says what it plays at
  const kindRow = (ic, title, sub, name) => {
    const subEl = h('div', { class: 'vol-sub' }, sub);
    const says = (off) => {
      const at = Math.max(0, Math.min(100, +settingValue('volume') + off));
      subEl.textContent = off === 0 ? `As loud as the music: now ${at} %`
        : `${Math.abs(off)} ${off < 0 ? 'below' : 'above'} the music volume: now ${at} %`;
    };
    const off = state.settings.find((x) => x.name === name + '_offset') || { min: -100, max: 100 };
    const own = slider(name, 0, 100, pct), linked = slider(name + '_offset', off.min, off.max, points, says);
    const btns = [['Own volume', 'off'], ['Follow music', 'on']].map(([t, v]) =>
      h('button', { type: 'button', 'data-v': v, onclick: () => set(name + '_linked', v) }, t));
    return { el: h('div', { class: 'vol-row' }, h('span', { class: 'vol-ic' }, icon(ic)),
      h('div', {}, h('div', { class: 'vol-title' }, title), subEl),
      h('div', { class: 'vol-ctl' }, h('div', { class: 'seg', role: 'group', 'aria-label': title }, btns), own.el, linked.el)),
      paint: () => {
        const on = !!settingValue(name + '_linked');
        btns.forEach((b) => { const p = (b.dataset.v === 'on') === on; b.classList.toggle('on', p); b.setAttribute('aria-pressed', String(p)); });
        own.el.classList.toggle('hidden', on); linked.el.classList.toggle('hidden', !on);
        own.set(+settingValue(name)); linked.set(+settingValue(name + '_offset'));
        if (on) says(+settingValue(name + '_offset')); else subEl.textContent = sub;
      } };
  };
  const btns = [['One volume for everything', 'off'], ['Separate volumes', 'on']].map(([t, v]) =>
    h('button', { type: 'button', 'data-v': v, onclick: () => set('separate_volumes', v) }, t));
  const one = [row('speaker', 'Volume', 'Music, voice replies, sounds and timers, as on a stock Echo', 'volume')];
  const sep = [
    row('music', 'Music', 'Music Assistant, Bluetooth from your phone, Home Assistant\'s media player', 'volume'),
    kindRow('talk', 'Voice replies', 'What your voice assistant says, and announcements', 'assistant_volume'),
    kindRow('bell', 'Echo sounds', 'The wake sound, button presses and chimes', 'sounds_volume'),
    kindRow('timer', 'Timers', 'The ring of a finished timer', 'timer_volume'),
    kindRow('phone', 'Calls', 'The other side of a Drop In call', 'call_volume'),
  ];
  const calls = sep[sep.length - 1];
  const oneBox = h('div', {}, one.map((x) => x.el));
  const sepBox = h('div', {}, sep.map((x) => x.el),
    h('p', { class: 'vol-hint' }, 'Follow music: it stays as far above or below the music volume as you set, and moves with it. ' +
      'The volume buttons change what is playing: a call, a reply (the light ring turns cyan), a ringing timer, otherwise the music; one that follows the music moves with it.'),
    h('div', { class: 'card-foot' }, h('span', { class: 'help' }, haBadge(),
      ' The media player\'s volume is the music volume; "Assistant volume", "Sounds volume", "Timer volume" and "Call volume" set the others while they have their own.')));

  function paint() {
    const split = !!settingValue('separate_volumes');
    btns.forEach((b) => { const on = (b.dataset.v === 'on') === split; b.classList.toggle('on', on); b.setAttribute('aria-pressed', String(on)); });
    oneBox.classList.toggle('hidden', split); sepBox.classList.toggle('hidden', !split);
    for (const x of [...one, ...sep]) x.paint();
    calls.el.classList.toggle('hidden', !settingValue('drop_in') && !settingValue('bluetooth_calls'));   // no calls without Drop In or a phone's
  }
  const card = h('div', { class: 'card vol' },
    h('div', { class: 'vol-head' }, h('h3', {}, 'Volume ', saved), h('div', { class: 'seg', role: 'group', 'aria-label': 'Volume' }, btns)),
    oneBox, sepBox);
  for (const n of VOLUMES) controls.set(n, { update: paint, saved, root: card });
  el.append(card);
  paint();
}

function render() {
  // (the wake word engine's choices too: a wake plugin installed or removed is another card in its list)
  const sig = state.settings.map((s) => s.name + (s.name === 'wake_engine' ? ':' + s.choices.join(',') : '')).join() + '|' + !!state.arbitration + '|' + !!state.kiosk_app + '|' + !!state.screen, fresh = sig !== built;
  if (fresh) { built = sig; build(); }
  for (const s of state.settings) { const c = controls.get(s.name); if (c) c.update(s); }
  for (const q of quick) { const s = state.settings.find((x) => x.name === q.name); if (s) q.update(s); }
  renderTop(); renderAttention(); renderNetwork(); renderDevices(); renderSystem(); renderWake(); renderSounds(); if (massCtl) massCtl.paint(); if (homeCtl) homeCtl.paint();
  if (fresh) route();                   // after the controls: cards are placed by their height, with what is hidden hidden
}

function renderTop() {
  const p = $('pills');
  p.replaceChildren(h('span', { class: 'pill ' + (state.ha ? 'ok' : 'bad') }, h('span', { class: 'd' }), state.ha ? 'Home Assistant connected' : 'Home Assistant not connected'));
  $('mdot').className = 'mdot ' + (state.ha ? 'ok' : 'bad');
  $('mdot').title = state.ha ? 'Home Assistant connected' : 'Home Assistant not connected';
  renderOverview();
}

// "Download from Amazon" and "Copy models" in a warning: links to those cards
const MODEL_CARDS = [['Download from Amazon', '#/models/davs'], ['Copy models', '#/models/model-copy']];
const MODEL_WARN = /Download from Amazon|Copy models/;
function linkModels(text) {
  return MODEL_CARDS.reduce((parts, [name, href]) => parts.flatMap((p) => typeof p !== 'string' ? [p]
    : p.split(name).flatMap((s, i) => i ? [h('a', { href }, name), s] : [s])), [text]);
}

// What does not work: Home Assistant's link on every page, the rest on Overview (its count on the menu) and, for the
// models they are about, on Models
function renderAttention() {
  const box = $('attention'), all = (state && state.warnings) || [];
  if (!box) return;
  box.innerHTML = '';
  const says = (text) => {
    const ha = /Home Assistant is not connected/.test(text);
    return h('div', { class: 'callout' + (ha ? ' bad' : '') }, icon('warn'),
      h('p', {}, ha ? 'Home Assistant is not connected. The Echo cannot answer requests until it is; check that the ESPHome integration has this device and that both are on the same network.'
        : MODEL_WARN.test(text) ? linkModels(text) : text));
  };
  // Sources (issue #175): where updates and plugins come from, while not the project's: on every page, yellow for a
  // server of the owner's, red for a key of the owner's or no signature check
  if (state && state.sources && state.sources.level) box.append(sourcesCallout(state.sources));
  // Home Assistant before 2026.8 sends the encryption key over plaintext, which the Echo refuses (issue #310): on every
  // page, as the clock, plugins' entities and Music Assistant's pairing all wait for that key (above the clock's
  // warning, which points up to it)
  if (state && state.ha_key && state.ha_key.refused) box.append(keyCallout());
  // The clock (sntp.c, discussion #268): nobody set it since the Echo started, past a grace time: on every page, as
  // certificates fail everywhere without it
  if (state && state.clock && state.clock.warn) box.append(clockCallout(state.clock));
  for (const text of all) {
    const ha = /Home Assistant is not connected/.test(text);
    // (a wake word engine that does not listen: on every page, as Home Assistant missing is)
    if (ha || /^The wake word engine is the plugin/.test(text) || curPage === 'overview' || (curPage === 'models' && MODEL_WARN.test(text))) box.append(says(text));
  }
  // A plugin that came to an Echo on a voucher of the network, without that Echo's button (web.c "sync"): on every
  // page until it is dismissed, since nobody stood at that Echo for it.  This Echo's own, and those of the other
  // Echos while a page polls them: what was copied to the kitchen's Echo is said on the bedroom's page too, where
  // the owner may come by first.  The plugin's name is its manifest's word, the label the browser's own: text.  The
  // Echo the voucher named is what the voucher said: any Echo of the network can make one in any member's name
  const notes = ((state && state.plugins_synced) || []).map((s) => ({ s, e: echo, on: null }));
  if (othersShown()) for (const d of others.values()) if (d.echo && d.logged && d.state) for (const s of d.state.plugins_synced || []) notes.push({ s, e: d.echo, on: d.echo.hello.name });
  for (const { s, e, on } of notes) {
    const named = e === echo && s.node === echo.hello.node ? echo : ([...others.values()].find((d) => d.echo && d.echo.hello.node === s.node) || {}).echo;
    const key = `${e.hello.pub} ${s.n}`, waits = synWaits.has(key);
    const when = s.at ? ` on ${new Date(s.at * 1000).toLocaleString()}` : ', at a time that Echo could not tell (its clock was not set yet)';
    const again = () => (e === echo ? load() : refreshDevices()).catch(() => {});
    const dismiss = async () => {
      try {
        const r = (await e.call('POST', '/api/plugins/synced', `dismiss ${s.n}`)).json();
        // (its own wait, armed for the notes of that moment: the hold takes those, not this one)
        if (r.dismiss === 'busy' && r.holds === 'note' && [...synWaits.keys()].some((k) => k.startsWith(`${e.hello.pub} `))) toast(act(`${e.hello.name} already waits for its action button to be held for the notes it showed before this one. Hold it for those, or say "Keep it" there, then ask for this one`, e.hello));
        else if (r.dismiss === 'busy') toast(act(`Not asked: ${WAIT_KIND[r.holds] || 'something else'} waits for the action button of ${e.hello.name} first. A press now serves that: try again when it is done`, e.hello));
        // (the wait for the hold is armed three times an hour on an Echo, whoever asks: web.c "not there for the asking")
        else if (r.dismiss === 'later') toast(act(`${e.hello.name} was asked to wait for its action button for such notes three times within the hour, and waits again in ${r.retry_s >= 90 ? `${Math.ceil(r.retry_s / 60)} min` : `${r.retry_s || 1} s`}. A browser let in with that Echo's own button, which did not bring the plugin, can dismiss it at once`, e.hello));
        else if (r.dismiss === 'waiting') {
          // the Echo's own wait is a minute; the page looks until the note is gone or that time is up
          synWaits.set(key, Date.now() + 65000);
          const t = setInterval(() => { if (!synWaits.has(key) || Date.now() > synWaits.get(key)) { synWaits.delete(key); clearInterval(t); renderAttention(); } else again(); }, 2000);
        }
      } catch (err) { toast(errText(err)); }
      again(); renderAttention();
    };
    const keep = async () => { synWaits.delete(key); try { await e.call('POST', '/api/plugins/synced', 'keep'); } catch (err) { toast(errText(err)); } again(); renderAttention(); };
    box.append(h('div', { class: 'callout info', 'data-k': `synced ${key}` }, icon('info'), h('div', { class: 'grow' },
      h('p', {}, h('b', {}, s.name), ` (version ${s.version}) was installed on `, on ? h('b', {}, on) : 'this Echo', act(' without its action button', e.hello), `${when}. The voucher that stood in for the press named `,
        h('b', {}, named ? named.hello.name : s.node), `; the browser ${s.by}${s.key ? ` (key ${keyMark(s.key)})` : ''} brought the package. `,
        act('Any Echo of your network can make such a voucher, so that name is what the voucher said, not proof of where the plugin came from. The Echo checked the package itself: it is one the plugin index listed as official. If this was not you, remove the plugin on that Echo\'s Plugins page and look at who is logged in (System): a browser\'s name is its own word, its key\'s first digits, shown there too, are not.', e.hello)),
      waits ? h('p', {}, act(`Hold the action button on ${on || 'this Echo'} for a second, then let go, to dismiss this. A short press does not: it does what it always does. `, e.hello), h('button', { class: 'link', onclick: keep }, 'Keep it'))
        : h('button', { class: 'link', title: s.dismiss === 'now' ? '' : act('The browser that brought the plugin, and one that was not let in with this very Echo\'s action button, cannot take this off by itself: the Echo asks for its action button, held for a second', e.hello), onclick: dismiss },
          s.dismiss === 'now' ? 'Dismiss' : act('Dismiss with the action button', e.hello)))));
  }
  for (const k of [...synWaits.keys()]) if (!notes.some(({ s, e }) => `${e.hello.pub} ${s.n}` === k)) synWaits.delete(k);
  const rest = all.filter((t) => !/Home Assistant is not connected/.test(t)).length, n = $('nav').querySelector('[data-page=overview] .nav-n');
  if (n) { n.textContent = String(rest); n.classList.toggle('hidden', !rest); n.title = plural(rest, 'thing') + ' to look at'; }
}

// ---------------------------------------------------------------- Overview

// The switches people use most, a second control on the same setting; render() keeps them in step
const quick = [];
let ovTiles = null, ovEchos = null;

function buildOverview(el) {
  ovTiles = h('div', { class: 'tiles' });
  ovEchos = h('div', { class: 'card' });
  const row = (name, title, sub) => {
    const s = state.settings.find((x) => x.name === name); if (!s) return null;
    const c = control(s, 'q-'), line = h('p', { class: 'help' }, typeof sub === 'string' ? sub : '');
    quick.push({ name, update: (x) => { c.update(x); if (typeof sub !== 'string') line.textContent = sub(); } });
    return h('div', { class: 'row' + (s.type === 'bool' ? '' : ' val') }, h('div', { class: 'row-t' }, h('div', { class: 'row-label' }, h('label', { for: 'q-' + name }, title)), line), h('div', { class: 'ctl' }, c.el));
  };
  el.append(ovTiles, flow([titled('Quick controls',
    row('volume', 'Volume', () => (settingValue('separate_volumes') ? 'The music volume; the others are on the Sound page' : 'Everything the Echo plays')),
    row('mute', 'Mute', 'Stops listening for the wake word'),
    row('do_not_disturb', 'Do not disturb', 'Drops announcements from Home Assistant'),
    row('wake_sound', 'Wake sound', () => ({ off: 'No tone when the Echo starts listening', auto: 'A tone only when you pause after the wake word' })[settingValue('wake_sound')]
      || 'A tone when the Echo starts listening')), ovEchos, featureList()].filter(Boolean)));
}

// Every feature with its switch: what is on, at a glance
function featureList() {
  const list = state.settings.filter((s) => s.feature && (HELP[s.name] || {}).icon);
  if (!list.length) return null;
  return h('div', { class: 'card' }, h('div', { class: 'sub-head' }, 'Features'), h('div', { class: 'minis' }, list.map((s) => {
    const c = control(s, 'q-'); quick.push({ name: s.name, update: c.update });
    return h('div', { class: 'mini' }, h('span', { class: 'mini-ic' }, icon(HELP[s.name].icon)), h('label', { for: 'q-' + s.name }, label(s)), c.el);
  })));
}

function renderOverview() {
  if (!ovTiles) return;
  const tile = (ic, name, value, sub, href, cls) => h(href ? 'a' : 'div', { class: 'tile' + (cls ? ' ' + cls : ''), href: href || null, 'data-k': name },
    h('span', { class: 'tile-l' }, h('span', { class: 'tile-ic' }, icon(ic)), name), h('span', { class: 'tile-v' }, value), sub ? h('span', { class: 'tile-s' }, sub) : null);
  const d = state.diag, w = state.wifi, engine = settingValue('wake_engine'), up = settingValue('online_updates');
  keepFocus(ovTiles, () => ovTiles.replaceChildren(...[
    tile('ha', 'Home Assistant', state.ha ? 'Connected' : 'Not connected', state.ha ? 'Requests go through' : 'The Echo cannot answer requests', null, state.ha ? 'ok' : 'bad'),
    engine !== undefined ? tile('ear', 'Wake word engine', (CHOICE_NAMES.wake_engine || {})[engine] || engine, null, '#/wake') : null,
    tile('wifi', 'Wi-Fi', w && w.ssid ? w.ssid : 'Not known yet', (w && w.ip) || location.hostname, '#/system/wifi'),
    tile('sliders', 'Firmware', state.device.version, up !== undefined ? `Online updates: ${(CHOICE_NAMES.online_updates || {})[up] || up}` : null, '#/system/online_updates'),
    d.soc_temp !== null || d.cpu !== null ? tile('wave', d.soc_temp !== null ? 'Chip temperature' : 'CPU', d.soc_temp !== null ? `${Math.round(d.soc_temp)} °C` : `${d.cpu} %`,
      d.soc_temp !== null && d.cpu !== null ? `CPU ${d.cpu} %` : null) : null].filter(Boolean)));
  keepFocus(ovEchos, drawOvEchos);
}

// Every Echo, how it stands against this one, and the way to tell them apart
function drawOvEchos() {
  const line = (on, name, sub, badge, btn, href) => h('div', { class: 'row ov-echo' }, h('div', { class: 'ov-who' }, h('span', { class: 'mini-puck' + (on ? ' on' : '') }),
    h('div', {}, h(href ? 'a' : 'div', { class: 'ov-name', href }, name), h('div', { class: 'mx-sub' }, sub))), h('div', { class: 'ctl' }, badge, btn));
  const list = [...others.values()].sort((a, b) => echoName(a).localeCompare(echoName(b)));
  ovEchos.replaceChildren(...[h('div', { class: 'sub-head' }, 'Your Echos'),
    line(true, echo.hello.name, [echo.hello.note, 'This Echo'].filter(Boolean).join(' · '), null, idButton(echo, echo.hello.name)),
    ...list.map((d) => {
      const name = echoName(d);
      return line(false, name, [noteOf(d), d.echo ? shortAddr(d.echo.base) : d.ip].filter(Boolean).join(' · '), d.error ? h('span', { class: 'badge bad', title: d.hint }, d.error)
        : !d.echo ? h('span', { class: 'badge' }, 'Looking…') : !d.logged ? h('a', { class: 'badge', href: '#/echos' }, 'Not logged in')
          : d.diff.length ? h('a', { class: 'badge warn', href: '#/compare' }, `${d.diff.length} differ${d.diff.length === 1 ? 's' : ''}`) : h('span', { class: 'badge ok' }, icon('check'), 'Same'),
      d.echo && d.logged && !d.error ? idButton(d.echo, name) : null, d.echo ? d.echo.base + '/' : null);
    }),
    list.length ? null : h('p', { class: 'help ov-none' }, `No other Echo yet. ${noOthers('on the Echos page')}`)].filter(Boolean));
}

// ---------------------------------------------------------------- Wake word: microWakeWord's models (mww_store.c)

// ESPHome's collection (github.com/esphome/micro-wake-word-models): the browser fetches them and hands them to the Echo
const MWW_REPO = 'https://raw.githubusercontent.com/esphome/micro-wake-word-models/main/models/v2/';
const MWW_OFFICIAL = [['okay_nabu', 'Okay Nabu'], ['hey_jarvis', 'Hey Jarvis'], ['hey_mycroft', 'Hey Mycroft'], ['alexa', 'Alexa'],
  ['hey_home_assistant', 'Hey Home Assistant', 'experiments/'], ['okay_computer', 'Okay Computer', 'experiments/']];
let mwwBox, mwwWarn, mww = null, mwwBusy = '';
const mwwOpen = new Set();                      // models whose "Tune" is open: still open after the next refresh
const mwwId = (file) => file.replace(/\.(tflite|json)$/i, '').toLowerCase().replace(/[^a-z0-9_-]+/g, '_').replace(/^[^a-z0-9]+/, '').slice(0, 40);

async function getMww() { mww = (await echo.call('GET', '/api/mww')).json(); renderWake(); }

function buildWake(el) {
  mwwWarn = h('div');
  mwwMoveBox = h('div', { class: 'card hidden', id: 'mww-move' });
  mwwBox = h('div', { class: 'card' });
  mwwBox.id = 'mww';
  el.append(mwwWarn, mwwMoveBox, mwwBox);
}

// ---- the built-in microWakeWord is deprecated: the plugin replaces it (docs/plugins.md 5.9, web.c mww_migrate).
// The move is the owner's: this card, one button.  Plugins switched on if they are off (and off again if nothing was
// installed), the official plugin installed from the plugin index with the dialog and the action button as any
// install, then the Echo copies every model into the plugin's own list (each checked by it, threshold and window as
// tuned here) and, where the built-in engine is the one listening, switches the engine with the same wake words.
// Where another engine listens (Amazon's, another plugin) the models are copied and nothing else changes: the
// switch is a separate step, offered with what it means.  The built-in engine's models stay as they are: switching
// back is the engine setting alone.  A plugin installed as microwakeword that is not the official one is named (its
// author, its tier) and the owner asked before his models go to it.
let mwwMoveBox = null;
const mwwMove = { busy: false, steps: [], offer: null };    // what the move did, step by step; the switch it offers
const mwwDeprecated = () => callout('warn', h('p', {}, h('b', {}, 'The built-in microWakeWord is deprecated. '),
  'The microWakeWord plugin replaces it: the same engine, in a sandbox of its own. A later release takes the built-in one out; ',
  h('a', { href: '#/wake/mww-move' }, 'Move to the plugin'), ' on the Wake word page copies your models there.'));
const mwwPlugs = async () => (((await echo.call('GET', '/api/plugins')).json().plugins) || []);
const mwwPlug = async () => (await mwwPlugs()).find((p) => p.id === 'microwakeword');
const mwwTier = (t) => (t === 'official' ? 'official' : t === 'community' ? 'community, not reviewed' : 'a file, not listed by the plugin index');
const mwwEngName = (e) => (e && e.startsWith('plugin:') ? `the ${e.slice(7)} plugin` : { amazon: 'Amazon\'s engine', microwakeword: 'the built-in microWakeWord', homeassistant: 'Home Assistant' }[e] || e || 'none');

// MODE 'move': the built-in engine listens, and the engine follows the models; 'copy': another engine listens, only
// the models go
async function mwwMigrate(mode) {
  const ms = (mww || {}).models || [], off = !settingValue('plugins'), eng = settingValue('wake_engine');
  let p0 = null, others = [];
  try { const all = await mwwPlugs(); p0 = all.find((p) => p.id === 'microwakeword'); others = all.filter((p) => p.id !== 'microwakeword' && p.enabled && p.here !== false); } catch (e) { /* (asked again below) */ }
  const have = p0 && p0.here !== false && p0.accepted;
  if (have && p0.tier !== 'official' && !(await ask({ title: 'Copy your models to this plugin?', ok: 'Copy them', danger: true,
    body: [h('p', {}, h('b', {}, `The plugin installed here as microwakeword is not the official microWakeWord. `),
      `It is ${p0.name} version ${p0.version}, which says it is by ${p0.author}: ${mwwTier(p0.tier)}.`),
      p0.key ? h('p', {}, 'Signed with the author key ', h('b', { class: 'plg-key' }, p0.key),
        '. Its name is the plugin\'s own word; the key is who made it: compare it with what its author publishes.') : null,
      h('p', {}, 'Anyone can make a plugin and call it microwakeword. Copy your wake word models to it only if you trust who made it; or remove it on the Plugins page, and the move installs the official one.')] }))) return;
  const any = have && p0.tier !== 'official' ? ' any' : '';
  if (!(await ask({ title: mode === 'move' ? 'Move to the microWakeWord plugin?' : 'Copy the models to the microWakeWord plugin?', ok: mode === 'move' ? 'Move' : 'Copy',
    body: [h('p', {}, 'Step by step, each shown here as it is done:'),
      h('ol', { class: 'plg-caps' },
        off ? h('li', {}, 'Plugins are switched on (they are off now). Home Assistant reconnects once.'
          + (others.length ? ` ${nameList(others.map((p) => p.name))} ${others.length === 1 ? 'is' : 'are'} switched on as well and start${others.length === 1 ? 's' : ''} with them.` : '')
          + ' If nothing gets installed, plugins are switched off again.') : null,
        have ? null : h('li', {}, 'The Echo fetches the official microWakeWord plugin from the plugin index. You see what it may do, and accept it with the Echo\'s action button.'),
        h('li', {}, `The Echo copies ${plural(ms.length, 'model')} into the plugin's own list, each checked by the plugin, with the threshold and window you set here (brought into the plugin's range where they are outside it).`
          + (have ? ' A model the plugin has already gets these files in place of its own and keeps the threshold and window it has on the plugin.' : '')),
        mode === 'move' ? h('li', {}, 'The wake word engine becomes the plugin, listening for the same wake words.')
          : eng === 'plugin:microwakeword' ? h('li', {}, 'The plugin stays the wake word engine, with the wake words it has now.')
            : h('li', {}, `The wake word engine stays ${mwwEngName(eng)}. Afterwards you can make the plugin the engine, as a separate step.`)),
      h('p', {}, mode === 'move' ? 'If anything fails on the way, the built-in engine keeps listening as now. ' : '',
        'The built-in engine keeps its own models as they are: what you change or delete on the plugin is the plugin\'s copy.')].filter(Boolean) }))) return;
  mwwMove.busy = true; mwwMove.steps = []; mwwMove.offer = null;
  const step = (text, kind = 'ok') => { mwwMove.steps = mwwMove.steps.filter((x) => x.kind !== 'busy'); mwwMove.steps.push({ text, kind }); renderWake(); };
  let on = false, installed = false;
  try {
    if (off) {
      step('Switching plugins on…', 'busy');
      const r = (await echo.call('POST', '/api/set', 'plugins=on\n')).json();
      if (r.errors) throw new Error(r.errors.trim());
      on = true; step(others.length ? `Plugins switched on (${nameList(others.map((p) => p.name))} too)` : 'Plugins switched on'); await load().catch(() => {});
    }
    let p = await mwwPlug();
    if (!p || p.here === false || !p.accepted) {
      step('The Echo fetches the plugin from the plugin index…', 'busy');
      await echo.call('POST', '/api/plugins/fetch', 'microwakeword');
      let info = null;
      for (let i = 0; !info && i < 900; i++) {
        await new Promise((res) => setTimeout(res, i < 10 ? 300 : 1000));
        const st = (await echo.call('GET', '/api/plugins/fetch')).json();
        if (st.state === 'checked' && st.check) info = st.check;
        else if (st.state !== 'fetching') throw new Error(st.error || 'The Echo did not fetch the plugin');
      }
      if (!info) { echo.call('POST', '/api/plugins/cancel').catch(() => {}); throw new Error('The Echo did not fetch the plugin in time'); }
      if (info.tier !== 'official') { echo.call('POST', '/api/plugins/cancel').catch(() => {}); throw new Error(`The plugin index lists microwakeword as ${mwwTier(info.tier)}, not as the official microWakeWord: nothing installed`); }
      step(`Fetched: ${info.name}, version ${info.version}, by ${info.author} (official)`);
      if (!(await plgDialog(info, echo, []))) { echo.call('POST', '/api/plugins/cancel').catch(() => {}); throw new Error('Not installed: you did not accept it'); }
      step(info.button ? 'Waiting for the action button on the Echo…' : 'Installing…', 'busy');
      await plgFinish();
      installed = true;
      step(`${info.name} installed`);
    } else step(`${p.name} version ${p.version} by ${p.author} (${mwwTier(p.tier)}) is installed already`);
    step('Waiting for the plugin to run…', 'busy');
    for (let i = 0; i < 60 && !(p && p.state === 'running'); i++) { await new Promise((res) => setTimeout(res, 500)); p = await mwwPlug(); }
    if (!p || p.state !== 'running') throw new Error(`The plugin does not run${p && p.detail ? ': ' + p.detail : ''}`);
    step(`Copying ${plural(ms.length, 'model')} to the plugin…`, 'busy');
    const r = (await echo.call('POST', '/api/mww/migrate', 'go' + any)).json();
    if (r.copied) step(`${r.copied} of ${plural(r.models, 'model')} copied, each checked by the plugin`);
    for (const x of r.adjusted || []) step(`${x.id}: ${x.why}`, 'info');
    if ((r.kept || []).length) step(`${nameList(r.kept)}: the plugin had ${r.kept.length === 1 ? 'it' : 'them'} already; the files replaced, the threshold and window as set on the plugin`, 'info');
    for (const x of r.refused || []) step(`${x.id}: not copied (${x.why})`, 'warn');
    if (r.error) throw new Error(r.error);
    if (r.switched) {
      step(`The engine is the plugin now, listening for ${nameList(r.words)}`);
      toast('The microWakeWord plugin listens now');
    } else {
      step(`The wake word engine is still ${mwwEngName(r.engine)}: nothing else changed`, 'info');
      if ((r.offer || []).length && r.engine !== 'plugin:microwakeword') mwwMove.offer = { words: r.offer, any };
    }
    setTimeout(() => load().catch(() => {}), 1500);     // (its words load a moment after the switch: the warning of a moment ago goes)
  } catch (e) {
    if (on && !installed) { await echo.call('POST', '/api/set', 'plugins=off\n').catch(() => {}); step('Plugins switched off again, as they were', 'info'); }
    step(`${errText(e)}. ${mode === 'move' ? 'The built-in engine listens as before.' : 'The wake word engine is as it was.'}`, 'bad');
  }
  mwwMove.busy = false;
  await getMww().catch(() => {}); await load().catch(() => {});
}

// the separate step after a copy beside another engine: the plugin becomes the engine, with those words
async function mwwSwitch() {
  const o = mwwMove.offer || { words: [], any: '' }, eng = settingValue('wake_engine');
  if (!(await ask({ title: 'Make the microWakeWord plugin the wake word engine?', ok: 'Switch the engine',
    body: [h('p', {}, h('b', {}, `The Echo then answers to ${nameList(o.words)}, `), `and no longer to the wake words of ${mwwEngName(eng)}.`),
      h('p', {}, 'Switching back is the engine setting on this page.')] }))) return;
  mwwMove.busy = true; renderWake();
  try {
    const r = (await echo.call('POST', '/api/mww/migrate', 'switch' + (o.any || ''))).json();
    if (r.error) throw new Error(r.error);
    mwwMove.steps.push({ text: `The engine is the plugin now, listening for ${nameList(r.words)}`, kind: 'ok' }); mwwMove.offer = null;
    toast('The microWakeWord plugin listens now');
    setTimeout(() => load().catch(() => {}), 1500);     // (its words load a moment after the switch, as after the move)
  } catch (e) { mwwMove.steps.push({ text: `${errText(e)}. The wake word engine is as it was.`, kind: 'bad' }); }
  mwwMove.busy = false;
  await getMww().catch(() => {}); await load().catch(() => {});
}

function renderMove(eng, ms) {
  // where the built-in engine has models or is the engine; not while Home Assistant listens (switching there restarts)
  const plug = eng === 'plugin:microwakeword', builtin = eng === 'microwakeword', show = (ms.length > 0 || builtin) && eng !== 'homeassistant';
  mwwMoveBox.classList.toggle('hidden', !show);
  if (!show) return;
  const steps = mwwMove.steps.length ? h('ul', { class: 'mww-steps' }, mwwMove.steps.map((x) => h('li', { class: 'mww-step ' + x.kind },
    x.kind === 'busy' ? h('span', { class: 'spin' }) : icon(x.kind === 'ok' ? 'check' : x.kind === 'info' ? 'info' : 'warn'), h('span', {}, x.text)))) : null;
  const back = async () => {
    if (!(await ask({ title: 'Back to the built-in microWakeWord?', ok: 'Switch back',
      body: [mwwDeprecated(), h('p', {}, 'It listens for the wake words it listened for before the move, with its own models as they were. The plugin stays installed, with its copies.')] }))) return;
    await set('wake_engine', 'microwakeword'); await getMww().catch(() => {});
  };
  const off = settingValue('plugins') ? '' : ' Plugins are off: this switches them on first.';
  mwwMoveBox.replaceChildren(
    cardHead(plug ? 'The microWakeWord plugin listens' : builtin ? 'Move to the microWakeWord plugin' : 'The built-in microWakeWord\'s models',
      plug ? 'The built-in engine\'s models are still on this Echo, as they were: the plugin has its own copies. Switching back to it is one click; a later release takes the built-in engine out.'
        : builtin ? 'The built-in microWakeWord engine is deprecated. Its plugin is the same engine, kept up on its own, in a sandbox: a model file it reads can break the wake word and nothing else. A later release takes the built-in engine out.'
          : `The built-in microWakeWord engine is deprecated, and does not listen now: the wake word engine is ${mwwEngName(eng)}. Its models can go to the microWakeWord plugin all the same.`, 'box'),
    h('div', { class: 'card-body' }, steps,
      plug ? h('p', { class: 'help' }, `Models added to the built-in engine since can be copied again: the plugin's copies of the same name get the built-in engine's files and keep the threshold and window set on the plugin.${off}`)
        : h('p', { class: 'help' }, builtin ? `Installs the official plugin from the plugin index (with the Echo's action button), copies your ${plural(ms.length, 'model')} into its own list with their thresholds, and switches the engine with the same wake words.${off}`
          : mwwMove.offer ? `The models are copied. ${mwwEngName(eng)[0].toUpperCase() + mwwEngName(eng).slice(1)} still listens; the button below makes the plugin the wake word engine instead.`
            : `Installs the official plugin from the plugin index (with the Echo's action button) and copies your ${plural(ms.length, 'model')} into its own list with their thresholds. The engine stays ${mwwEngName(eng)}; making the plugin the engine is a separate step.${off}`)),
    h('div', { class: 'card-foot' }, mwwMove.busy ? h('div', { class: 'busy grow' }, h('span', { class: 'spin' }), 'Working…') : h('span', { class: 'grow' }),
      plug ? h('button', { disabled: mwwMove.busy || !ms.length, onclick: () => mwwMigrate('copy') }, 'Copy the models again') : null,
      plug ? h('button', { disabled: mwwMove.busy, onclick: back }, 'Switch back to the built-in engine')
        : builtin ? h('button', { class: 'primary', disabled: mwwMove.busy || !ms.length, onclick: () => mwwMigrate('move') }, icon('box'), 'Move to the plugin')
          : mwwMove.offer ? h('button', { class: 'primary', disabled: mwwMove.busy, onclick: () => mwwSwitch() }, `Listen with the plugin for ${nameList(mwwMove.offer.words)}`)
            : h('button', { class: 'primary', disabled: mwwMove.busy || !ms.length, onclick: () => mwwMigrate('copy') }, icon('box'), 'Copy the models to the plugin')));
}

// Fetched, copied, kept on file: every model in one place
function buildModels(el) {
  davsBox = h('div', { class: 'card', id: 'davs' });
  modelBox = h('div', { class: 'card', id: 'model-copy' });
  fileBox = h('div', { class: 'card', id: 'model-file' });
  davsKey = ''; mcopy.sig = '';                  // new, empty cards: what they drew last is not on them
  // down the side, the table beside them: nothing stands under a short card, whatever each one holds
  el.append(h('div', { class: 'models' }, h('div', { class: 'models-side' }, davsBox, fileBox), modelBox));
}

async function mwwAdd(id, model, manifest) {
  const j = manifest ? enc.encode(manifest) : new Uint8Array(0);
  await echo.call('POST', `/api/mww/add/${id}`, cat(cat(enc.encode(`${j.length}\n`), j), model));
}

async function mwwDo(what, fn) {
  mwwBusy = what; renderWake();
  try { await fn(); } catch (e) { toast(errText(e)); }
  mwwBusy = ''; await getMww().catch(() => {}); await load().catch(() => {});
}

// files picked: a .tflite each, with the .json of the same name if there is one
// files picked: a .tflite each, with the .json of the same name if there is one.  Map id -> { tflite, json }; throws
// when a manifest came without its model
function mwwGroups(list) {
  const groups = new Map();
  for (const f of list) { const id = mwwId(f.name), g = groups.get(id) || {}; g[/\.json$/i.test(f.name) ? 'json' : 'tflite'] = f; groups.set(id, g); }
  const bad = [...groups].filter(([id, g]) => !g.tflite || !id).map(([id, g]) => (g.json || {}).name || id);
  if (bad.length) throw new Error(`No .tflite for ${bad.join(', ')}: pick the model file together with its manifest`);
  if (!groups.size) throw new Error('Pick a .tflite file');
  return groups;
}

// adds them; the ids that came without a manifest (microWakeWord's defaults then)
async function mwwUpload(groups) {
  for (const [id, g] of groups) await mwwAdd(id, new Uint8Array(await g.tflite.arrayBuffer()), g.json ? await g.json.text() : null);
  return [...groups].filter(([, g]) => !g.json).map(([id]) => id);
}

// one of ESPHome's: the browser fetches it from GitHub, the Echo gets it from here
async function mwwFetch(id, name, dir) {
  const get = async (ext) => { const r = await fetch(MWW_REPO + (dir || '') + id + ext); if (!r.ok) throw new Error(`GitHub: ${r.status}`); return r; };
  let json, model;
  try { json = await (await get('.json')).text(); model = new Uint8Array(await (await get('.tflite')).arrayBuffer()); }
  catch (e) { throw new Error(`Cannot fetch ${name} from GitHub (this browser needs the internet): ${e.message}`); }
  await mwwAdd(id, model, json);
}

async function mwwFiles(list) {
  let groups;
  try { groups = mwwGroups(list); } catch (e) { toast(e.message); return; }
  const have = new Set(((mww || {}).models || []).map((m) => m.id)), again = [...groups.keys()].filter((id) => have.has(id));
  if (again.length && !(await ask({ title: `Replace ${nameList(again)}?`, ok: 'Replace', body: `This Echo has ${again.length > 1 ? 'these models' : 'this model'} already. The file${again.length > 1 ? 's' : ''} you picked take${again.length > 1 ? '' : 's'} ${again.length > 1 ? 'their' : 'its'} place, with ${again.length > 1 ? 'their' : 'its'} own name and threshold.` }))) return;
  mwwDo('Adding…', async () => {
    const lone = await mwwUpload(groups);
    toast(lone.length ? `Added. ${nameList(lone)} came without a manifest (.json): threshold and name are microWakeWord's defaults, change them below.` : 'Added');
  });
}

function mwwOfficial(id, name, dir) {
  mwwDo(`Fetching ${name} from GitHub…`, async () => { await mwwFetch(id, name, dir); toast(`${name} added`); });
}

const mwwLosses = () => [callout('warn', h('p', {}, h('b', {}, 'It hears the wake word significantly worse than Amazon\'s engine. '),
    'Expect more missed wake words, above all from across the room or over music, and more false wakes from TV and conversation.')),
  h('p', { class: 'ask-sub' }, 'While it is on, you also lose:'),
  h('ul', { class: 'pc' }, ['\u201c<wake word>, stop\u201d to end a ringing timer or a reply',
    'The extra sensitivity while the Echo plays music, rings or speaks',
    'Amazon\'s wake words, also those downloaded from Amazon',
    'The audio front end\'s scores in wake word arbitration: with several Echos, the one that answers is a rougher guess']
    .map((t) => h('li', { class: 'con' }, icon('minus'), h('span', {}, t)))),
  h('p', { class: 'help' }, 'Sound detection and whisper detection keep working. You can switch back at any time.'
    + (settingValue('wake_engine') === 'homeassistant' ? ' Leaving Home Assistant\'s wake word restarts the satellite for a few seconds.' : ''))];

// What Home Assistant needs before it hears the wake word in the Echo's stream (its docs, 2026-10: add-ons are "Apps")
const haSteps = () => h('ol', { class: 'ha-steps' },
  h('li', {}, h('b', {}, 'A wake word engine in Home Assistant. '), 'Settings \u203a Apps (Add-ons on older versions) \u203a ', h('b', {}, 'openWakeWord'),
    ' \u203a Install, then Start. Settings \u203a Devices & services then shows it as discovered: Configure, Submit. Home Assistant in a container? Run ',
    h('code', {}, 'wyoming-openwakeword'), ' beside it and add it with the Wyoming Protocol integration (port 10400).'),
  h('li', {}, h('b', {}, 'Your own wake words (optional). '), 'Put the ', h('code', {}, '.tflite'), ' file into ', h('code', {}, '/share/openwakeword'),
    ' (with the Samba app, for instance). The app takes ', h('code', {}, '.tflite'), ' only: an ', h('code', {}, '.onnx'),
    ' model, as EchoMuse\'s Forge makes them, has to be converted to ', h('code', {}, '.tflite'), ' first.'),
  h('li', {}, h('b', {}, 'The assistant. '), 'Settings \u203a Voice assistants: open the assistant this Echo uses, then \u22ee (top right) \u203a ',
    h('b', {}, 'Add streaming wake word'), '. Under \u201cStreaming wake word engine\u201d pick openwakeword and the wake word, then Update.'),
  h('li', {}, h('b', {}, 'This Echo. '), 'On its device page (Settings \u203a Devices & services \u203a ESPHome), pick that assistant as its ', h('b', {}, 'Assistant'), '.'));

// the satellite restarts (the wake word moved to or from Home Assistant): this page's Echo answers again within seconds
async function restarted() {
  toast('The satellite restarts, back in a few seconds\u2026');
  await waitBack(echo);
  await load().catch(() => {});
}

// "Stay connected when off" (a2dp.c out_stay): what keeping the speaker's link costs, under the row and to accept first
const STAY_WARN = [
  'While the Echo holds it, the speaker usually cannot connect to your phone or anything else, unless it takes two sources at once.',
  'A battery speaker stays connected and runs down sooner.',
  'Many speakers switch themselves off after some minutes without sound. The Echo then connects again only once "Play on Bluetooth speaker" is on, which takes a few seconds as before.'];
const STAY_TONE_WARN = [
  'With "Keep the speaker awake" on, the Echo keeps sending the speaker its inaudible tone while it stands by, so it should not switch itself off. Whether that works is up to the speaker: some go by loudness and switch off all the same.',
  'That tone is a Bluetooth stream that never stops. Bluetooth and Wi-Fi share the Echo\'s antenna, so a few more Wi-Fi broadcasts get lost (other Echos\' wake word claims among them), as whenever the Echo plays on the speaker.'];

function stayDialog() {
  return ask({ title: 'Keep the speaker connected?', ok: 'Keep it connected',
    body: [h('p', {}, '"Play on Bluetooth speaker" switched off will only move the sound back to the Echo; the speaker stays connected, so switching it on again is quick.'),
      h('p', { class: 'ask-sub' }, 'What it costs:'),
      h('ul', { class: 'pc' }, [...STAY_WARN, ...STAY_TONE_WARN].map((t) => h('li', { class: 'con' }, icon('minus'), h('span', {}, t))))] });
}

function haSwitchDialog() {
  const fromMww = settingValue('wake_engine') === 'microwakeword';
  return ask({ title: 'Let Home Assistant listen?', ok: 'Stream to Home Assistant',
    body: [callout('info', h('p', {}, h('b', {}, 'The Echo stops listening for the wake word itself and streams its microphone to Home Assistant all the time. '),
        'Home Assistant needs a wake word engine for that; without one nothing hears the wake word. Set it up there, before or after switching:')),
      haSteps(),
      h('p', { class: 'ask-sub' }, 'Compared with Amazon\'s engine, you lose:'),
      h('ul', { class: 'pc' }, ['Likely some reliability: openWakeWord\'s models are trained mostly on synthetic speech',
        'Wake word arbitration between Echos: Home Assistant lets the first satellite that heard it answer',
        '\u201c<wake word>, stop\u201d, and the extra sensitivity while the Echo plays music, rings or speaks',
        'The wake word while Home Assistant or the network is down']
        .map((t) => h('li', { class: 'con' }, icon('minus'), h('span', {}, t)))),
      h('p', { class: 'help' }, 'The satellite restarts for a few seconds.' + (fromMww ? ' microWakeWord\'s models stay on the Echo for when you switch back.' : ''))] });
}

// Before the engine becomes microWakeWord: what it costs, and, on an Echo without a model yet, the wake word to start
// with (one of ESPHome's, or files of your own), added before the switch: the Echo refuses microWakeWord without one.
// Resolves true once the switch may go ahead.
async function mwwSwitchDialog() {
  try { await getMww(); } catch (e) { toast(errText(e)); return false; }
  const need = !mww.models.length;
  return new Promise((done) => {
    let ok = false, busy = false, choice = null;
    const msg = h('p', { class: 'help ask-msg', role: 'alert' });
    const go = h('button', { type: 'submit', class: 'primary', disabled: need }, 'Switch to microWakeWord');
    const cancel = h('button', { type: 'button', onclick: () => dlg.close() }, 'Cancel');
    const close = h('button', { type: 'button', class: 'icon-btn', title: 'Close', 'aria-label': 'Close', onclick: () => dlg.close() }, icon('x'));
    const file = h('input', { type: 'file', accept: '.tflite,.json', multiple: true, class: 'hidden' });
    const fileName = h('span', { class: 'mww-pick-sub' }, 'A .tflite with its .json manifest');
    const opts = [...MWW_OFFICIAL.map(([id, name, dir]) => ({ key: id, name, sub: dir ? 'experiment' : 'from ESPHome\'s collection', id, dir })),
      { key: 'files', name: 'Files of your own…', sub: null }];
    const rows = opts.map((o) => {
      const row = h('label', { class: 'mww-pick' }, h('input', { type: 'radio', name: 'mww-first', value: o.key }),
        h('span', { class: 'mww-pick-t' }, o.name, o.sub ? h('span', { class: 'mww-pick-sub' + (o.sub === 'experiment' ? ' warn' : '') }, o.sub) : fileName));
      if (o.key === 'files') row.firstChild.onclick = () => file.click();      // also when it is ticked already: other files
      row.firstChild.onchange = () => {
        msg.textContent = '';
        if (o.key === 'files') { if (!(choice && choice.key === 'files')) { choice = null; go.disabled = true; } return; }
        choice = o; go.disabled = false;
      };
      return row;
    });
    file.onchange = () => {
      msg.textContent = '';
      try { const g = mwwGroups([...file.files]); choice = { key: 'files', groups: g }; fileName.textContent = [...g.keys()].join(', '); go.disabled = false; }
      catch (e) { choice = null; go.disabled = true; msg.textContent = e.message; }
    };
    const pickBox = need ? [h('p', { class: 'ask-sub' }, 'This Echo has no microWakeWord model yet. Pick the wake word to start with:'),
      h('div', { class: 'mww-picks', role: 'radiogroup' }, rows), file,
      h('p', { class: 'help' }, 'ESPHome\'s models come from GitHub through this browser. More, and settings per model, under \u201cmicroWakeWord models\u201d once it is on.')] : [];
    const form = h('form', { method: 'dialog', class: 'ask-form' }, h('div', { class: 'modal-body' }, mwwDeprecated(), ...mwwLosses(), ...pickBox, msg), h('div', { class: 'modal-foot' }, cancel, go));
    const dlg = h('dialog', { class: 'modal ask', 'aria-labelledby': 'mww-sw-title' }, h('div', { class: 'modal-head' }, h('h2', { id: 'mww-sw-title' }, 'Switch to microWakeWord?'), close), form);
    form.onsubmit = async (e) => {
      e.preventDefault();
      if (busy) return;
      if (need) {
        if (!choice) { msg.textContent = 'Pick a wake word first.'; return; }
        busy = true; go.disabled = cancel.disabled = close.disabled = true; rows.forEach((r) => { r.firstChild.disabled = true; });
        go.replaceChildren(h('span', { class: 'spin' }), choice.key === 'files' ? 'Adding the model…' : `Fetching ${choice.name}…`);
        try {
          if (choice.key === 'files') { const lone = await mwwUpload(choice.groups); if (lone.length) toast(`${nameList(lone)} came without a manifest: microWakeWord's default threshold, change it under \u201cTune\u201d`); }
          else await mwwFetch(choice.id, choice.name, choice.dir);
        } catch (err) {
          busy = false; go.disabled = cancel.disabled = close.disabled = false; rows.forEach((r) => { r.firstChild.disabled = false; });
          go.textContent = 'Switch to microWakeWord'; msg.textContent = errText(err); return;
        }
      }
      ok = true; dlg.close();
    };
    dlg.oncancel = (e) => { if (busy) e.preventDefault(); };            // Escape: not while a model is on its way
    dlg.onclose = () => { dlg.remove(); done(ok); };
    document.body.append(dlg);
    dlg.showModal(); cancel.focus();
  });
}

async function mwwSave(m) {
  try {
    const [man, model] = await Promise.all([echo.call('GET', `/api/mww/file/${m.id}/manifest.json`), echo.call('GET', `/api/mww/file/${m.id}/model.tflite`)]);
    const j = man.json(); j.model = `${m.id}.tflite`;               // as ESPHome expects them: side by side, named alike
    for (const [name, data, type] of [[`${m.id}.json`, JSON.stringify(j, null, 2), 'application/json'], [`${m.id}.tflite`, model.bytes, 'application/octet-stream']]) {
      const a = h('a', { href: URL.createObjectURL(new Blob([data], { type })), download: name });
      document.body.append(a); a.click(); a.remove(); setTimeout(() => URL.revokeObjectURL(a.href), 5000);
    }
  } catch (e) { toast(errText(e)); }
}

function mwwTune(m) {
  const row = (label, min, max, step, value, show, key, help) => {
    const r = h('input', { type: 'range', min: String(min), max: String(max), step: String(step), value: String(value), 'aria-label': label });
    const out = h('output', {}, show(value));
    const paint = () => { r.style.setProperty('--p', `${((r.value - min) * 100) / (max - min)}%`); out.textContent = show(+r.value); };
    r.oninput = paint; r.onchange = () => mwwDo('Saving…', () => echo.call('POST', `/api/mww/edit/${m.id}`, `${key}=${r.value}\n`)); paint();
    return h('div', { class: 'mww-tune' }, h('div', { class: 'row-label' }, label), h('p', { class: 'help' }, help), h('div', { class: 'slider' }, r, out));
  };
  const d = h('details', { class: 'mww-more', ontoggle: () => { if (d.open) mwwOpen.add(m.id); else mwwOpen.delete(m.id); } }, h('summary', {}, 'Tune'),
    row('Threshold', 0.5, 0.99, 0.01, m.cutoff, (v) => v.toFixed(2), 'cutoff',
      'How sure the model must be. Lower: it hears you more often, and wakes by mistake more often. The model\'s author set it for a Voice PE; on the Echo try 0.05 lower if it misses you.'),
    row('Window', 1, 20, 1, m.window, (v) => `${v * 30} ms`, 'window',
      'How long it must stay that sure. Longer: fewer false wakes from short sounds, slower to answer.'));
  d.open = mwwOpen.has(m.id);
  return d;
}

// ---------------------------------------------------------------- wake word clips (wakeclip.c, issue #356)

// What the wake word engine heard before each wake word (and each of Amazon's near misses), kept on this Echo: played
// here in the browser, saved one by one, or all at once as a tar (index.json with each clip's time, word and outcome,
// then the WAVs: what a training script reads); deleted all at once.  One list of rows, newest first
let clipBox = null, clipFoot = null, clipActs = null, clips = null, clipBusy = '', clipAudio = null, clipPlaying = 0, clipAsk = 0;
const CLIP_OUTCOME = { detected: 'Taken, nothing known yet', no_speech: 'Nothing said after it', rejected: 'Home Assistant did not hear the word',
  answered_elsewhere: 'Another device answered', near_miss: 'Near miss, not taken' };
const clipTime = (c) => (c.time ? new Date(c.time * 1000).toLocaleString([], { day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit', second: '2-digit' }) : 'Time unknown (clock not set)');
const clipFile = (c) => `${c.time ? new Date(c.time * 1000).toISOString().replace(/\.\d+Z$/, 'Z').replace(/:/g, '-') : 'no-clock'}_${c.id}_${(c.word || 'word').replace(/[^\w-]+/g, '-').slice(0, 40)}_${c.outcome}.wav`;   // (40: a tar's names are 100 bytes)
const clipBytes = async (c) => (await echo.call('GET', `/api/wakeclips/${c.id}`)).bytes;

async function getClips() { clips = (await echo.call('GET', '/api/wakeclips')).json(); renderClips(); }
const clipDo = (what, fn) => { clipBusy = what; renderClips(); return fn().catch((e) => toast(errText(e))).finally(() => { clipBusy = ''; return getClips().catch(() => {}); }); };

// one at a time: a click while the bytes are on their way makes the earlier one's answer stale (clipAsk), never a
// second Audio that nothing can stop
function clipStop() { clipAsk++; if (clipAudio) { clipAudio.pause(); URL.revokeObjectURL(clipAudio.src); } clipAudio = null; clipPlaying = 0; renderClips(); }
async function clipPlay(c) {
  const was = clipPlaying; clipStop();
  if (was === c.id) return;
  const ask = clipAsk; clipPlaying = c.id; renderClips();
  try {
    const bytes = await clipBytes(c);
    if (ask !== clipAsk) return;
    const a = new Audio(URL.createObjectURL(new Blob([bytes], { type: 'audio/wav' })));
    clipAudio = a; a.onended = () => { if (clipAudio === a) clipStop(); };
    await a.play();
  } catch (e) { if (ask === clipAsk) { clipStop(); toast(errText(e)); } }
}
const clipSave = (c) => clipDo('Reading…', async () => {
  const url = URL.createObjectURL(new Blob([await clipBytes(c)], { type: 'audio/wav' }));
  const link = h('a', { href: url, download: clipFile(c) });
  document.body.append(link); link.click(); link.remove(); setTimeout(() => URL.revokeObjectURL(url), 60000);
});
const clipSaveAll = () => clipDo('Reading…', async () => {
  const list = (clips && clips.clips) || [], files = [], index = []; let unread = 0;
  for (const c of list) {
    const name = clipFile(c);
    // the oldest go last, and a wake word meanwhile can take the 50th's place: one gone (or one the Echo could not
    // read: the same answer) is left out and counted, not the whole tar
    let bytes;
    try { bytes = await clipBytes(c); } catch (e) { if (e.message === 'no such clip') { unread++; continue; } throw e; }
    files.push({ path: `wake-clips/${name}`, parts: [bytes] });
    index.push({ file: name, time: c.time ? new Date(c.time * 1000).toISOString() : null, word: c.word, slot: c.slot, kind: c.kind, outcome: c.outcome, ms: c.ms });
  }
  files.unshift({ path: 'wake-clips/index.json', parts: [new TextEncoder().encode(JSON.stringify({ echo: echo.hello.node, rate: 16000, before_ms: 7000, after_ms: 500, clips: index }, null, 1))] });
  const url = URL.createObjectURL(new Blob(hmtar.write(files), { type: 'application/x-tar' }));
  const link = h('a', { href: url, download: `wake-clips-${echo.hello.node}-${new Date().toISOString().slice(0, 10)}.tar` });
  document.body.append(link); link.click(); link.remove(); setTimeout(() => URL.revokeObjectURL(url), 60000);
  toast(`Saved ${plural(index.length, 'clip')}${unread ? `, ${unread} could not be read (deleted meanwhile, or the Echo failed to read them)` : ''}`);
});
async function clipDeleteAll() {
  const n = ((clips && clips.clips) || []).length;
  if (await ask({ title: `Delete ${plural(n, 'clip')}?`, ok: 'Delete', danger: true, body: 'Every wake word clip on this Echo is deleted. New ones are kept while the switch is on.' })) {
    clipStop(); clipDo('Deleting…', () => echo.call('POST', '/api/wakeclips/delete'));
  }
}

function clipsCard(s) {
  clipBox = h('div', { class: 'clients' }); clipFoot = h('span', { class: 'help' });
  clipActs = h('div', { class: 'ctl btns' });
  const card = titled('Finding false wakes', settingRow(s), h('div', { class: 'row info', id: 'wake-clips' },
    h('div', { class: 'row-t' }, h('div', { class: 'row-label' }, h('span', {}, 'Clips on this Echo')), h('p', { class: 'help' }, clipFoot)), clipActs), clipBox);
  getClips().catch(() => {});
  return card;
}

function renderClips() {
  if (!clipBox || !clips) return;
  const list = clips.clips || [];
  clipFoot.textContent = clipBusy || (list.length ? `${plural(list.length, 'clip')} of ${clips.max}, ${mb(clips.bytes)}, none older than ${clips.days} days` : clips.on ? 'None yet: one comes with the next wake word' : 'None');
  clipActs.replaceChildren(
    h('button', { class: 'small', disabled: !list.length || !!clipBusy, title: 'Every clip with index.json, as a .tar file', onclick: clipSaveAll }, icon('down'), 'Save all'),
    h('button', { class: 'small danger', disabled: !list.length || !!clipBusy, onclick: clipDeleteAll }, icon('trash'), 'Delete all'));
  clipBox.replaceChildren(...list.map((c) => infoRow(clipTime(c), `${c.word && c.word !== '-' ? `${c.word} · ` : ''}${CLIP_OUTCOME[c.outcome] || c.outcome} · ${(c.ms / 1000).toFixed(1)} s`, null,
    [h('button', { class: 'link', disabled: !!clipBusy, onclick: () => clipPlay(c) }, clipPlaying === c.id ? 'Stop' : 'Play'),
      h('button', { class: 'link', disabled: !!clipBusy, title: 'Save it as a .wav file', onclick: () => clipSave(c) }, 'Save')])));
}

function renderWake() {
  if (!mwwBox) return;
  const eng = settingValue('wake_engine'), on = eng === 'microwakeword', ms = (mww || {}).models || [];
  renderMove(eng, ms);
  mwwWarn.replaceChildren(...(on ? [callout('warn', h('p', {}, h('b', {}, 'The built-in microWakeWord is listening for the wake word, and it is deprecated: '),
    'the microWakeWord plugin replaces it (below), and a later release takes the built-in engine out. ',
    'It detects significantly worse than Amazon\'s engine, and \u201c<wake word>, stop\u201d, the extra sensitivity while the Echo plays and the front end\'s arbitration scores are off. Switch back above at any time.'))]
    : eng === 'homeassistant' ? [h('div', { class: 'card' }, cardHead('Home Assistant listens', 'The Echo streams its microphone to Home Assistant, which listens for the wake word. What it needs there:', 'ha'),
      h('div', { class: 'card-body' }, haSteps()))] : []));
  mwwBox.classList.toggle('hidden', !on);                     // the models are microWakeWord's business: shown while it is on
  if (!on) return;
  if (mwwBox.contains(document.activeElement) && document.activeElement.type === 'range') return;     // not under a dragging thumb
  const file = h('input', { type: 'file', accept: '.tflite,.json', multiple: true, class: 'hidden', onchange: () => { mwwFiles([...file.files]); file.value = ''; } });
  const head = cardHead('microWakeWord models', ['Wake word models for microWakeWord: a ', h('code', {}, '.tflite'), ' file with its ', h('code', {}, '.json'),
    ' manifest, as ESPHome uses them. Home Assistant\'s wake word select offers them; pick one there or with \u201cUse\u201d. ',
    'A second one picked in Home Assistant\'s \u201cWake word 2\u201d listens beside it and starts \u201cAssistant 2\u201d. ',
    'The Models page copies them to your other Echos.'], 'ear');
  const rows = ms.map((m) => {
    const second = on && mww.second === m.id, active = (on && mww.active === m.id) || second, busy = !!mwwBusy;
    const rename = async () => {
      const n = await ask({ title: `Rename ${m.name}`, ok: 'Rename', body: 'The name Home Assistant shows in the satellite\'s wake word select and in the pipeline\'s runs. Echos in wake word arbitration only compete for wake words of the same name.',
        input: { label: 'Name', value: m.name, max: 63 }, check: (v) => !v ? 'Give it a name.' : enc.encode(v).length > 63 ? 'At most 63 bytes.' : null });
      if (n && n !== m.name) mwwDo('Saving…', () => echo.call('POST', `/api/mww/edit/${m.id}`, `name=${n}\n`));
    };
    const del = async () => {
      const last = on && ms.length === 1;
      if (await ask({ title: `Delete ${m.name}?`, ok: 'Delete', danger: true,
        body: last ? [callout('info', h('p', {}, 'It is the only model, so the Echo goes back to Amazon\'s engine.'))] : 'It goes from this Echo; other Echos keep their copy.' }))
        mwwDo('Deleting…', () => echo.call('POST', `/api/mww/delete/${m.id}`));
    };
    const meta = [m.langs ? m.langs.split(',').join(', ') : null, m.author || null, mb(m.size), `threshold ${m.cutoff.toFixed(2)}`].filter(Boolean).join(' · ');
    return h('div', { class: 'row mww-row' },
      h('div', {}, h('div', { class: 'row-label' }, m.name, active ? h('span', { class: 'badge ok' }, icon('check'), second ? 'Listening for it (wake word 2)' : 'Listening for it') : null, h('code', { class: 'mww-id' }, m.id)),
        h('p', { class: 'help' }, meta), mwwTune(m)),
      h('div', { class: 'ctl btns' },
        on && !active ? h('button', { class: 'small', disabled: busy, onclick: () => mwwDo('Switching…', () => echo.call('POST', `/api/mww/use/${m.id}`)) }, 'Use') : null,
        h('button', { class: 'small', disabled: busy, title: 'Rename', onclick: rename }, icon('pen'), 'Rename'),
        h('button', { class: 'small', disabled: busy, title: 'Save the .tflite and .json', onclick: () => mwwSave(m) }, icon('down')),
        h('button', { class: 'small danger', disabled: busy, title: 'Delete', onclick: del }, icon('trash'))));
  });
  const have = new Set(ms.map((m) => m.id));
  const official = h('div', { class: 'chips' }, MWW_OFFICIAL.map(([id, name, dir]) => h('button', { type: 'button', class: 'chip' + (have.has(id) ? ' on' : ''),
    disabled: have.has(id) || !!mwwBusy || ms.length >= 16, onclick: () => mwwOfficial(id, name, dir) }, h('span', { class: 'tick' }, icon(have.has(id) ? 'check' : 'plus')), name,
    dir ? h('span', { class: 'chip-n warn' }, 'experiment') : null)));
  mwwBox.replaceChildren(head,
    ms.length ? h('div', { class: 'clients' }, rows) : empty('ear', 'No microWakeWord model on this Echo yet. Add one from ESPHome\'s collection or from your files.'),
    h('div', { class: 'card-body mww-add' }, h('p', { class: 'help' }, 'Add from ESPHome\'s collection on GitHub (your browser downloads them for the Echo):'), official),
    h('div', { class: 'card-foot' }, mwwBusy ? h('div', { class: 'busy grow' }, h('span', { class: 'spin' }), mwwBusy) : h('span', { class: 'help grow' }, `${ms.length} of 16 models`),
      h('button', { disabled: !!mwwBusy || ms.length >= 16, onclick: () => file.click() }, icon('up'), 'Add from files…'), file));
}

// ---------------------------------------------------------------- Echos: the network, arbitration, settings sync

const escape = (t) => String(t).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
const others = new Map();                // base URL -> { echo, hello, logged, diff, error }
// The port the Echos' pages are on: this one's, as it says it (all Echos run it on the same one).  Not the page's URL:
// behind a reverse proxy that is 80 or 443, and the other Echos were asked there (forum #171)
const echoPort = () => (echo && echo.hello.port) || location.port || 80;
const baseOf = (ip) => ip.includes(':') ? `http://${ip}` : `http://${ip}:${echoPort()}`;   // host:port when added so
const plural = (n, one, many = one + 's') => `${n} ${n === 1 ? one : many}`;
const nameList = (l) => l.length <= 2 ? l.join(' and ') : `${l.slice(0, -1).join(', ')} and ${l[l.length - 1]}`;
let netHead, netWarn, devBox, syncBox, modelBox;

function cardHead(title, help, ic, extra, long) {
  const more = long ? moreOf('card ' + title, h('p', {}, long)) : null;
  return h('div', { class: 'card-head' }, ic ? h('span', { class: 'ic' }, icon(ic)) : null,
    h('div', { class: 'grow' }, h('h3', {}, title, more ? more.btn : null), help ? h('p', { class: 'help' }, help) : null, more ? more.panel : null), extra || null);
}
function empty(ic, text, ok) { return h('div', { class: 'empty' + (ok ? ' ok' : '') }, h('span', { class: 'ic' }, icon(ic)), h('div', {}, text)); }

function buildEchos(el, arbSetting, arbKids) {
  netHead = h('div', { class: 'net-line' });
  netWarn = h('div', { class: 'net-warn' });
  devBox = h('div', { class: 'echos' });
  scanMark = h('span', { class: 'scan hidden', title: 'Asking your Echos' }, h('span', { class: 'spin' }), 'Checking…');
  const input = h('input', { type: 'text', placeholder: 'IP address', 'aria-label': 'IP address of another Echo' });
  const add = () => {
    const ip = input.value.trim();
    if (!/^[0-9a-zA-Z.:-]+$/.test(ip)) { toast('That is not an address'); return; }
    const l = new Set(store('hm.extra') || []); l.add(ip); store('hm.extra', [...l]); input.value = '';
    toast('Looking for it…'); refreshDevices().catch(() => {});
  };
  input.onkeydown = (e) => { if (e.key === 'Enter') add(); };
  el.append(flow([h('div', { class: 'card' },
    h('div', { class: 'card-head' }, h('div', { class: 'grow' }, h('h3', {}, 'Your Echos'), netHead), scanMark),
    netWarn, devBox,
    h('div', { class: 'card-foot' }, h('span', { class: 'help grow add-help' }, 'One missing? Echos on another subnet do not show up by themselves.'),
      input, h('button', { onclick: add }, icon('plus'), 'Add'))), arbSetting ? featureCard(arbSetting, arbKids) : null].filter(Boolean), 520));
}

function renderNetwork() {
  if (!netHead) return;
  const a = state.arbitration; netHead.innerHTML = ''; netWarn.innerHTML = '';
  if (!a) { netHead.append('The Echo network does not run on this Echo: it needs the wake word heard here, and ESPHome. Add other Echos by address below.'); return; }
  const n = a.members.length + 1;
  netHead.append(...[h('span', { class: 'dot' + (a.network && n > 1 ? ' ok' : '') }),
    a.network ? (n > 1 ? `${n} Echos share a network` : 'Only this Echo in its network') : 'Looking for other Echos…',
    a.network ? h('code', { title: 'Network id' }, a.network) : null,
    a.pairing ? h('span', { class: 'badge acc' }, 'Pairing with the volume keys') : null].filter(Boolean));
  const out = a.others || [];
  const stuck = out.filter((o) => o.state === 'none' && o.for_s > 60);
  const nets = new Set(out.filter((o) => o.network).map((o) => o.network));
  const warn = (text) => netWarn.append(h('div', { class: 'callout' }, icon('warn'), h('p', {}, text)));
  // Same 60 s as the hint arb.c logs: the tags take a read, a scan and a read again, the action 30 s
  const waiting = out.filter((o) => o.network && o.state === 'older' && o.for_s > 60).map((o) => peerLabel(o.node));
  if (state.ha && waiting.length)
    warn(`This Echo has not got the key from ${nameList(waiting)} for over a minute. Home Assistant has not confirmed the Echos' tags: its Tags integration (part of the default configuration) may be off, or one of them is not adopted there. Tick "Allow the device to perform Home Assistant actions" in ${waiting.length > 1 ? 'their' : 'its'} ESPHome options, or pair with the volume keys.`);
  if (nets.size) warn(`${nets.size === 1 ? 'A second network' : nets.size + ' other networks'} beside this one: its Echos do not settle wake words with these. They merge by themselves when Home Assistant can carry the key; if they do not, pair them with the volume keys.`);
  const myMode = a.arbitrates ? a.mode || 'hassmic' : null;       // older Echos say nothing: they are in ours
  const odd = a.members.filter((m) => myMode && m.arbitrates && (m.mode || 'hassmic') !== myMode).map((m) => peerLabel(m.node));
  if (odd.length) warn(`${nameList(odd)} ${odd.length > 1 ? 'use' : 'uses'} the other arbitration mode (${myMode === 'kiosk' ? 'Echo network' : 'Kiosk Satellite'}): this Echo and ${odd.length > 1 ? 'they' : 'it'} do not settle wake words with each other, and both may answer. Set the same mode on every Echo.`);
  if (stuck.length) warn(`${nameList(stuck.map((o) => peerLabel(o.node)))} ${stuck.length > 1 ? 'have' : 'has'} not got the key for over a minute. Usually Home Assistant has not confirmed ${stuck.length > 1 ? 'their' : 'its'} tag: its Tags integration (part of the default configuration) is off, or ${stuck.length > 1 ? 'they are' : 'it is'} not adopted there. Pair with the volume keys instead.`);
  const more = h('details', { class: 'more', open: renderNetwork.open, ontoggle: () => { renderNetwork.open = more.open; } });
  netWarn.append(more);
  more.append(h('summary', {}, 'How Echos get the key'),
    h('ul', {},
      h('li', {}, 'Through Home Assistant, by themselves: each Echo reports a tag named after its key as scanned (Settings › Tags lists one "Tag hassmic_…" per Echo), and an Echo hands the key only to one whose tag Home Assistant confirms. Nothing to set up; it needs the Tags integration, part of the default configuration.'),
      h('li', {}, 'Or, without tags: tick "Allow the device to perform Home Assistant actions" in each Echo\'s ESPHome options.'),
      h('li', {}, 'Without Home Assistant: hold Volume up and Volume down together for 2 s on the new Echo, then on one already in. A tap sounds; the Bluetooth "connected" sound when it worked.')));
}

async function exportOf(e) { return (await e.call('GET', '/api/export')).text(); }
const parse = (text) => new Map(text.split('\n').filter((l) => l.includes('=') && !l.startsWith('#')).map((l) => { const i = l.indexOf('='); return [l.slice(0, i), l.slice(i + 1)]; }));
let mine = new Map(), myArts = null, myRing = null, scanMark = null, devRun = null, devNext = null;
// An Echo's settings as the copy compares them: its export, and (ring.js) the ring's designs and what shows where
async function valuesOf(e) {
  const v = parse(await exportOf(e)), r = await ringSnapshot(e);
  if (r) for (const [k, x] of r.values) v.set(k, x);
  return { values: v, ring: r };
}
// What an Echo has for a row (undefined: a row it has not got)
const valOf = (d, n) => d.values.get(n);
const selfAt = new Set();                // this Echo's own other addresses
const within = (ms) => { const c = new AbortController(); setTimeout(() => c.abort(), ms); return c.signal; };

// Addresses to look at: the ones added by hand, and every Echo this one hears beacons from
function knownIps() {
  const ips = new Set(store('hm.extra') || []);
  const a = state.arbitration;
  if (a) for (const m of [...a.members, ...(a.others || [])]) if (m.ip) ips.add(m.ip);
  return ips;
}
const unseen = () => [...knownIps()].some((ip) => { const b = baseOf(ip); return b !== location.origin && !selfAt.has(b) && !others.has(b); });

// One round at a time; a call during a round gets one more after it, so what a login or a copy changed shows
function refreshDevices() {
  if (devRun) return devNext || (devNext = devRun.catch(() => {}).then(() => { devNext = null; return refreshDevices(); }));
  devRun = scanDevices().finally(() => { devRun = null; renderDevices(); if (state) renderNetwork(); });
  renderDevices();
  return devRun;
}

// All Echos at once, each shown as soon as it answers: one at a time, a single dead address held the whole list back
async function scanDevices() {
  lastRound = Date.now();
  ({ values: mine, ring: myRing } = await valuesOf(echo));
  try { myArts = (await echo.call('GET', '/api/artifacts')).json(); } catch (e) { /* the last list stands: one lost answer must not take the models off the page */ }
  const ips = knownIps(), jobs = [];
  // no network, no beacons to say who is there: the Echos known stay, and go on being read
  if (!state.arbitration) for (const d of others.values()) ips.add(d.ip);
  for (const [base, d] of others) if (!ips.has(d.ip)) others.delete(base);     // moved, or added by hand and removed
  for (const ip of ips) {
    const base = baseOf(ip);
    if (base === location.origin || selfAt.has(base)) continue;
    if (!others.has(base)) others.set(base, { ip });
    jobs.push(probe(base).finally(() => { renderDevices(); renderAttention(); }));     // (the other Echos' notes of copied plugins: on every page that polls them)
  }
  renderDevices();
  await Promise.all(jobs);
}

async function probe(base) {
  const d = others.get(base);
  d.looking = true;
  try {
    if (!d.echo) {                       // also after a miss: an Echo that was off or rebooting comes back by itself
      const hello = await (await fetch(base + '/api/hello', { signal: within(5000) })).json();
      if (hello.pub === echo.hello.pub) { others.delete(base); selfAt.add(base); return; }
      d.echo = new Echo(base, hello);
    } else if (!d.logged) {
      // its note comes only from hello where this browser cannot read its state (issue #153): read it again, or a note
      // changed there showed here until a reload
      const hello = await (await fetch(base + '/api/hello', { signal: within(5000) })).json();
      if (hello.pub === d.echo.hello.pub) d.echo.hello.note = hello.note;
    }
    d.error = null;
    const read = async () => {
      ({ values: d.values, ring: d.ring } = await valuesOf(d.echo)); d.logged = true;
      rediff(d);
      // what its settings are (another model has some this one has not) and how it is doing
      try { d.state = (await d.echo.call('GET', '/api/state')).json(); Object.assign(d.echo.hello, d.state.device); } catch (e) { d.state = null; }    // hello says less to a page under another name (web.c hello_for)
      try { d.arts = (await d.echo.call('GET', '/api/artifacts')).json(); } catch (e) { d.arts = null; }
    };
    try { await read(); } catch (e) {
      d.logged = false;
      if (e.message === 'old') d.error = 'Older hassmic: update it';
      else if (e.message !== 'login') throw e;
      // a member of this Echo's network: this Echo vouches for us there, no button needed (tried once per page)
      else if ((arbOf(d.ip) || {}).member && !d.vouchTried) {
        d.vouchTried = true;
        if (await d.echo.through(echo).catch(() => 'refused') === 'approved') await read().catch(() => {});
      }
    }
  } catch (e) {
    // a page opened over HTTPS (a proxy) may not call plain HTTP, and the Echos speak nothing else (mixed content)
    d.error = location.protocol === 'https:' ? 'Not reachable over HTTPS' : 'Not reachable';
    d.hint = location.protocol === 'https:' ? `The browser blocks calls from an HTTPS page to plain HTTP: open this page at http://${(state.wifi && state.wifi.ip) || '<this Echo\'s IP>'}:${echoPort()} for the other Echos` : null;
  }
  finally { d.looking = false; }
}

const rediff = (d) => { d.diff = [...mine].filter(([k, v]) => valOf(d, k) !== undefined && valOf(d, k) !== v).map(([k]) => k); };

// This Echo's values only, between rounds: the other Echos are read every 30 s, but what is copied is what this one has now
async function refreshMine() {
  const { values: now, ring: nowRing } = await valuesOf(echo);
  if (devRun || (now.size === mine.size && [...now].every(([k, v]) => mine.get(k) === v))) return;
  mine = now; myRing = nowRing;
  for (const d of others.values()) if (d.values) rediff(d);
  renderDevices();
}

function arbOf(ip) {
  const a = state.arbitration; if (!a) return null;
  const host = ip.split(':')[0];
  const m = a.members.find((x) => x.ip === host); if (m) return { member: true, ...m };
  const o = (a.others || []).find((x) => x.ip === host); return o ? { member: false, ...o } : null;
}

function netBadge(r) {
  if (!r) return null;
  if (r.member) return h('span', { class: 'badge ok' }, 'In the network');
  if (r.state === 'none') return r.for_s > 60 ? h('span', { class: 'badge warn', title: 'It has not been handed the key' }, 'No key yet') : h('span', { class: 'badge' }, 'Joining…');
  if (r.state === 'younger') return h('span', { class: 'badge warn', title: 'It should move into this network' }, 'Other network');
  return h('span', { class: 'badge warn', title: 'This Echo should move into that network' }, 'Older network');
}

const echoName = (d) => (d.echo ? d.echo.hello.name : d.ip);
function peerLabel(node) {
  if (echo && echo.hello.node === node) return helloLabel(echo.hello, node);
  for (const d of others.values()) {
    if (d.echo && d.echo.hello.node === node) return helloLabel(d.state?.device || d.echo.hello, node);
  }
  return node;
}
// where is what to add: 'below', 'on the Echos page'
const noOthers = (where) => (state.arbitration ? `Echos running hassmic on the same network show up by themselves within a minute; one on another subnet you add ${where}.`
  : `This Echo is not in the Echo network, so other Echos do not show up by themselves: add them by address ${where}.`);
const ready = () => [...others.values()].filter((d) => d.echo && d.logged && !d.error).sort((a, b) => a.echo.hello.name.localeCompare(b.echo.hello.name));
const shortAddr = (base) => base.replace('http://', '').replace(`:${echoPort()}`, '');

function renderDevices() { drawSwitcher(); if (devBox) keepFocus(devBox, drawDevices); }
function drawDevices() {
  scanMark.classList.toggle('hidden', !devRun);
  devBox.innerHTML = '';
  const a = state.arbitration;
  devBox.append(h('div', { class: 'echo me' }, h('span', { class: 'mini-puck on' }),
    h('div', { class: 'echo-body' }, h('div', { class: 'echo-id' }, h('div', { class: 'echo-name' }, echo.hello.name), echo.hello.note ? h('div', { class: 'echo-note' }, echo.hello.note) : null, h('div', { class: 'echo-addr' }, location.host)),
      h('div', { class: 'echo-meta' }, h('span', { class: 'badge acc' }, 'This Echo'), a && !a.arbitrates ? h('span', { class: 'badge' }, 'Arbitration off')
        : a && a.mode === 'kiosk' ? h('span', { class: 'badge' }, 'Kiosk Satellite mode') : null,
        state.dropin && state.dropin.state !== 'idle' ? h('span', { class: 'badge ok' }, icon('talk'), `Drop In ${DROPIN_WORDS[state.dropin.state]} ${peerLabel(state.dropin.peer)}`) : null),
      h('div', { class: 'echo-acts' }, idButton(echo, echo.hello.name)))));
  for (const [base, d] of [...others].sort(([, p], [, q]) => echoName(p).localeCompare(echoName(q)))) {
    const r = arbOf(d.ip), name = echoName(d);
    const meta = [];
    if (!d.echo && d.looking) meta.push(h('span', { class: 'badge' }, h('span', { class: 'spin' }), 'Looking…'));
    else if (d.error) meta.push(h('span', { class: 'badge bad', title: d.hint }, d.error));
    else if (!d.logged) meta.push(h('span', { class: 'badge' }, 'Not logged in'));
    else if (d.diff.length) meta.push(h('a', { class: 'badge warn', href: '#/compare' }, `${plural(d.diff.length, 'setting')} differ${d.diff.length === 1 ? 's' : ''}`));
    else meta.push(h('span', { class: 'badge ok' }, icon('check'), 'Same settings'));
    if (d.state && !d.state.ha) meta.push(h('span', { class: 'badge warn', title: 'It cannot answer requests until it is' }, 'Home Assistant not connected'));
    meta.push(netBadge(r));
    if (r && r.member && r.arbitrates === false) meta.push(h('span', { class: 'badge', title: 'It answers every wake word itself' }, 'Arbitration off'));
    else if (r && r.member && r.mode === 'kiosk') meta.push(h('span', { class: 'badge', title: 'It settles wake words the Kiosk Satellite way' }, 'Kiosk Satellite mode'));
    if (r && r.member && r.muted) meta.push(h('span', { class: 'badge', title: 'It answers no wake word, so the other Echos do not wait for it' }, 'Muted'));
    const login = d.echo && d.logged && !d.error ? h('div', { class: 'echo-acts' }, idButton(d.echo, name))
      : d.echo && !d.logged && !d.error ? h('button', { class: 'small primary', disabled: !!d.asking, onclick: () => loginOther(d) }, icon('key'), d.asking === 'press' ? 'Press its button…' : d.asking ? 'Asking…' : 'Log in') : null;
    devBox.append(h('div', { class: 'echo' }, h('span', { class: 'mini-puck' + (r && r.member ? ' on' : '') }),
      h('div', { class: 'echo-body' }, h('div', { class: 'echo-id' }, h('div', { class: 'echo-name' }, name), noteOf(d) ? h('div', { class: 'echo-note' }, noteOf(d)) : null, h('div', { class: 'echo-addr' }, shortAddr(base))),
        h('div', { class: 'echo-meta' }, meta), login, dropButton(r, r ? peerLabel(r.node) : name, d.echo && d.echo.hello)),
      h('a', { class: 'echo-go', href: base + '/' + (location.hash.startsWith('#/') ? location.hash : ''), title: `${name}: its settings page`, 'aria-label': `Open the settings page of ${name}` }, icon('ext'))));
  }
  if (!others.size) devBox.append(h('div', { class: 'echo ghost' }, h('span', { class: 'mini-puck' }),
    h('div', { class: 'echo-body' }, h('div', { class: 'echo-name' }, 'No other Echo yet'),
      h('div', { class: 'help' }, noOthers('below'), state.arbitration ? ' You can then compare them and copy settings and models between them.' : ''))));
  renderSync(); renderDavs(); renderModels(); renderFile();
  renderOverview();
}

// Drop In (dropin.c) on a member of the network: from this Echo, which needs no login on the other one
const DROPIN_WORDS = { calling: 'calling', ringing: 'ringing from', connected: 'with' };
function dropButton(r, name, hello) {
  const dr = state.dropin;
  if (!dr || !r || !r.member || !settingValue('drop_in')) return null;
  const mine = dr.state !== 'idle' && dr.peer === r.node, busy = dr.state !== 'idle' && !mine;
  return h('div', { class: 'echo-acts' }, h('button', { class: 'small' + (mine ? '' : ' primary'), 'data-k': 'drop ' + r.node, disabled: busy,
    title: mine ? `End the Drop In with ${name}` : busy ? 'This Echo is in another Drop In' : act(`Talk to ${name}: it connects at once, or rings until its action button`, hello),
    onclick: () => dropIn(mine ? 'end' : r.node, name) }, icon('talk'), mine ? (dr.state === 'connected' ? 'End Drop In' : 'Cancel') : 'Drop In'));
}
// what came of a call that went out but did not connect (dropin.c dropin_results); refusals here come back as errors
const DROPIN_FAILED = { busy: 'is in another Drop In', do_not_disturb: 'has do not disturb on', microphones_off: 'has its microphones off',
  drop_in_off: 'has Drop In off', declined: 'declined', not_answered: 'did not answer', no_answer: 'did not answer: is it on?',
  cancelled: 'cancelled', failed: 'did not connect (this Echo\'s log says why)' };
async function dropIn(what, name) {
  const before = state.dropin ? state.dropin.attempt : 0;
  let sent = true;
  try { await echo.call('POST', '/api/dropin', what); toast(what === 'end' ? `Drop In with ${name} ended` : `Dropping in on ${name}…`); }
  catch (e) { toast(`Drop In: ${errText(e)}`); sent = false; }
  for (let i = 0; i < 12; i++) { await new Promise((ok) => setTimeout(ok, 500)); await load().catch(() => {}); renderDevices(); if (!state.dropin || state.dropin.state !== 'calling') break; }
  const dr = state.dropin;
  if (sent && what !== 'end' && dr && dr.attempt > before && dr.state === 'idle' && DROPIN_FAILED[dr.result]) toast(`Drop In: ${name} ${DROPIN_FAILED[dr.result]}`);
}

// The list is redrawn every 15 s and on every answer: the wait is kept on d, so a redraw neither resets the button nor
// lets a second click start a second wait
const idButton = (e, name) => h('button', { class: 'small', 'data-k': 'id ' + e.base, title: `Rainbow on ${name}'s ring for 10 s and a sound`,
  onclick: () => identify(e, name) }, icon('sparkle'), 'Identify');

async function loginOther(d) {
  d.asking = true; renderDevices();
  try {
    for (let i = 0; i < 70; i++) {
      let s;
      try { s = await d.echo.login(); } catch (e) { break; }
      if (s === 'approved') { d.asking = false; await refreshDevices(); toast(`Logged in to ${d.echo.hello.name}`); return; }
      if (s === 'refused') { toast(`${d.echo.hello.name}: ${loginRefused(d.echo.asked)}`); return; }
      // 'waiting', the Echo's word that the press is this login's: before it the button may be another wait's
      if (d.asking !== 'press') { d.asking = 'press'; renderDevices(); toast(act(`Press the action button on ${d.echo.hello.name}`, d.echo.hello)); }
      await new Promise((r) => setTimeout(r, 1000));
    }
    toast(`${d.echo.hello.name}: not approved`);
  } finally { d.asking = false; renderDevices(); }
}

// The cards below are redrawn whole (every 15 s, on every answer of another Echo, on a tick that changes what is listed):
// what had the keyboard focus gets it back, found by its data-k, or keyboard users start over at the top each time
function keepFocus(box, draw) {
  const a = document.activeElement, k = a && box.contains(a) ? a.dataset.k : null;
  draw();
  if (!k) return;
  const e = [...box.querySelectorAll('[data-k]')].find((x) => x.dataset.k === k);
  if (e && !e.disabled) { keepFocus.on = true; e.focus({ preventScroll: true }); keepFocus.on = false; }     // not back to it from where it was scrolled
}

// Words of a row: this Echo's table of settings first, another model's for what it has not got
const metaOf = (n) => state.settings.find((x) => x.name === n) || [...others.values()].map((d) => d.state && d.state.settings.find((x) => x.name === n)).find(Boolean);
// Rows of an export that are no setting of the table (settings.c settings_text): their words here
const EXTRA_ROWS = { internet_time_server: { label: 'Time server', page: 'system', pretty: (v) => v || 'pool.ntp.org (the default)' } };

// a row of the ring (ring.js): its group, words and values, resolved through every Echo's designs
const ringMeta = (n) => ringRowMeta(n, [myRing, ...[...others.values()].map((d) => d.ring)]);

function pretty(name, raw) {
  if (raw === undefined) return '—';
  const rm = ringMeta(name);
  if (rm) return rm.pretty(raw);
  if (EXTRA_ROWS[name]) return EXTRA_ROWS[name].pretty(raw);
  const s = metaOf(name);
  if (!s) return raw;
  if (s.type === 'bool') return raw === 'on' ? 'On' : 'Off';
  if (s.type === 'choice') return act((CHOICE_NAMES[name] || {})[raw] || raw);
  return fmt(s, +raw);
}

function checkbox(on, onchange, labelText, k) {
  const i = h('input', { type: 'checkbox', checked: on, 'aria-label': labelText, 'data-k': k }); i.onchange = () => onchange(i.checked); return i;
}

// Focus moved within a matrix: the browser brings a cell into the box, but not clear of the header and names that stay in
// view (a cell mostly visible it leaves where it is, half under them), and only the page knows how much those cover
document.addEventListener('focusin', (e) => {
  const c = e.target, s = c.closest && c.closest('.mx-scroll');
  if (!s || c === s || keepFocus.on) return;     // keepFocus.on: a redraw handing focus back, not someone moving it
  requestAnimationFrame(() => {
    const name = s.querySelector('tbody tr:not(.mx-grp) th'), head = s.querySelector('thead th');   // the cells stick, the thead does not
    if (!c.isConnected || !name || !head) return;
    const r = c.getBoundingClientRect(), left = name.getBoundingClientRect().right, top = head.getBoundingClientRect().bottom;
    if (r.left < left) s.scrollLeft -= left - r.left;
    if (r.top < top && !c.closest('th')) s.scrollTop -= top - r.top;
  });
});

// A list redrawn while it is scrolled: every 30 s, on each Echo that answers.  The matrices scroll inside themselves
function keepScroll(box, draw) {
  const a = box.querySelector('.mx-scroll'), top = a ? a.scrollTop : 0, left = a ? a.scrollLeft : 0;
  draw();
  const b = box.querySelector('.mx-scroll');
  if (b) { b.scrollTop = top; b.scrollLeft = left; }
}

// ---------------------------------------------------------------- Compare & copy: the settings matrix (matrix.js)

// plan, locked: what is picked (matrix.js), for as long as the page lasts.  only: rows with a difference (else all), remembered
const mx = { plan: new Map(), locked: new Set(), only: store('hm.mx.only') !== false, q: '', busy: false, notes: [], sig: '' };
let mxBody = null, mxStats = null, mxFoot = null, mxGroup = null;
// Group identical Echos: as picked; never picked, by how many there are: past six columns the table no longer fits
const grouping = (n) => { const v = store('hm.mx.group'); return typeof v === 'boolean' ? v : n > 6; };
const mxVal = (n, c) => c.values.get(n), mxTakes = (n, c) => c.values.has(n);
const modelOf = (e) => (e.hello.model || '').replace(/ \(.*\)$/, '');           // the Echo Dot 3 of "Echo Dot 3 (donut)"
const mxCols = () => [{ key: '', name: echo.hello.name, sub: `This Echo · ${modelOf(echo)}`, e: echo, values: mine, ring: myRing },
  ...ready().map((d) => ({ key: d.echo.base, name: d.echo.hello.name, sub: `${modelOf(d.echo)} · ${shortAddr(d.echo.base)}`, e: d.echo, values: d.values, ring: d.ring }))];

// Every row any Echo has, as the pages have them: a setting of a model this Echo is not is a row like any other
function mxNames(cols) {
  const names = [...new Set(cols.flatMap((c) => [...c.values.keys()]))];
  const pageAt = (n) => { const s = metaOf(n), m = ringMeta(n), id = s ? pageOf(s) : m ? 'lights' : EXTRA_ROWS[n] ? EXTRA_ROWS[n].page : ''; return { id, at: pages.findIndex((p) => p.id === id) }; };
  const order = new Map(names.map((n, i) => [n, [(pageAt(n).at + 99) % 99, ((state.settings.findIndex((x) => x.name === n) + 999) % 999), i]]));
  return names.sort((p, q) => { const a = order.get(p), b = order.get(q); return a[0] - b[0] || a[1] - b[1] || a[2] - b[2]; });
}
const mxLabel = (n) => { const rm = ringMeta(n), s = metaOf(n); return rm ? rm.label : s ? label(s) : EXTRA_ROWS[n] ? EXTRA_ROWS[n].label : n; };

function buildCompare(el) {
  const only = checkbox(mx.only, (v) => { mx.only = v; store('hm.mx.only', v); renderSync(); }, 'Only rows with a difference', 'mx only');
  mxGroup = checkbox(false, (v) => { store('hm.mx.group', v); renderSync(); renderModels(); }, 'Group Echos with the same settings', 'mx group');
  const filter = h('input', { type: 'search', placeholder: 'Filter settings', value: mx.q, 'aria-label': 'Show only settings with this text', oninput: () => { mx.q = filter.value.trim().toLowerCase(); renderSync(); } });
  mxStats = h('span', { class: 'mx-stats' });
  mxBody = h('div', { class: 'mx-body' });
  mxFoot = h('div', { class: 'card-foot sync-foot mx-foot' });
  mx.sig = '';
  syncBox = h('div', { class: 'card mx-card' },
    h('div', { class: 'mx-tools' }, h('label', { class: 'mx-t' }, only, 'Only differences'), h('label', { class: 'mx-t', title: 'Echos whose settings are the same become one column' }, mxGroup, 'Group identical Echos'),
      filter, mxStats), mxBody, mxFoot);
  el.append(syncBox);
}

function renderSync() { if (syncBox) keepFocus(syncBox, () => keepScroll(syncBox, drawSync)); }
function drawSync() {
  const cols = mxCols(), known = [...others.values()], wait = known.filter((d) => d.echo && !d.logged && !d.error), bad = known.filter((d) => d.error);
  const names = mxNames(cols);
  const diff = names.filter((n) => hmmatrix.distinct(n, cols, mxVal) > 1);
  const grouped = grouping(cols.length);
  const sig = JSON.stringify([cols.map((c) => [c.key, c.name, c.sub, [...c.values]]), mx.only, grouped, mx.q, mx.busy, mx.notes, [...mx.locked], [...mx.plan].map(([n, p]) => [n, p.from, [...p.skip]]),
    wait.map((d) => [d.echo.base, d.asking || false]), bad.map((d) => [d.ip, d.error]), known.map((d) => !!d.state)]);
  markCompare(cols.length > 1 ? diff.length : 0);
  if (sig === mx.sig) return;
  mx.sig = sig;
  const missing = [...wait.map((d) => h('div', { class: 'mx-out' }, h('span', { class: 'mini-puck' }), h('span', { class: 'grow' }, h('b', {}, d.echo.hello.name), ' is not logged in here'),
      h('button', { class: 'small primary', 'data-k': 'log ' + d.echo.base, disabled: !!d.asking, onclick: () => loginOther(d) }, icon('key'), d.asking === 'press' ? 'Press its button…' : d.asking ? 'Asking…' : 'Log in'))),
    ...bad.map((d) => h('div', { class: 'mx-out' }, h('span', { class: 'mini-puck' }), h('span', { class: 'grow' }, h('b', {}, d.ip), ': ', d.error, d.hint ? `. ${d.hint}` : '')))];
  const notes = mx.notes.length ? [callout('warn', mx.notes.map((t) => h('p', {}, t)), h('button', { class: 'link', onclick: () => { mx.notes = []; renderSync(); } }, 'Dismiss'))] : [];
  const tools = syncBox.querySelector('.mx-tools');
  tools.classList.toggle('hidden', cols.length < 2);
  if (cols.length < 2) {
    mxBody.replaceChildren(...missing, empty('net', wait.length ? act('Log in to another Echo to compare it with this one (its own action button, once).', wait[0].echo.hello)
      : bad.length ? 'No other Echo can be reached right now.'
      : `No other Echo found yet. ${noOthers('on the Echos page')}`));
    mxFoot.classList.add('hidden'); mxStats.textContent = '';
    return;
  }
  mxFoot.classList.remove('hidden');
  mxGroup.checked = grouped;
  const groups = hmmatrix.groups(cols, names, mxVal, grouped);
  const shown = names.filter((n) => mx.plan.has(n) || ((!mx.only || diff.includes(n)) && (!mx.q || mxLabel(n).toLowerCase().includes(mx.q) || n.includes(mx.q))));   // what is picked stays in view: Apply writes it
  mxStats.textContent = diff.length ? `${plural(diff.length, 'setting')} of ${names.length} differ${diff.length === 1 ? 's' : ''}` : `All ${names.length} settings the same`;
  const titleOf = (n) => { const s = metaOf(n), id = s ? pageOf(s) : ringMeta(n) ? 'lights' : EXTRA_ROWS[n] ? EXTRA_ROWS[n].page : ''; return (pages.find((p) => p.id === id) || { title: 'Other' }).title; };
  const rows = [];
  for (const n of shown) {
    const t = titleOf(n), last = rows[rows.length - 1];
    if (!last || last.page !== t) rows.push({ head: t, page: t });
    rows.push({ id: n, page: t, label: mxLabel(n), title: (HELP[n] || {}).help ? act(HELP[n].help) : undefined, rank: hmmatrix.rank(n, cols, mxVal) });
  }
  if (!shown.length) {
    mxBody.replaceChildren(...missing, ...notes, empty('check', mx.q ? h('span', {}, 'No setting by that name here.')
      : h('span', {}, h('b', {}, nameList(cols.map((c) => c.name))), ' have the same settings.'), !mx.q));
  } else {
    mxBody.replaceChildren(...missing, ...notes, h('div', { class: 'mx-scroll', tabindex: '0' },
      matrixTable({ groups, rows, cols, val: mxVal, takes: mxTakes, text: (n, c, v) => pretty(n, v), m: mx, busy: mx.busy, redraw: renderSync })));
  }
  const ch = hmmatrix.changes(mx.plan, cols, mxVal, mxTakes, mx.locked), who = new Map();
  for (const c of ch) who.set(c.to.name, (who.get(c.to.name) || 0) + 1);
  const rowsCh = new Set(ch.map((c) => c.row)).size;
  mxFoot.replaceChildren(...[
    h('div', { class: 'count grow' }, ch.length ? [h('b', {}, plural(rowsCh, 'setting')), who.size > 4 ? ` on ${who.size} Echos` : `: ${[...who].map(([n, k]) => `${n} ${k}`).join(', ')}`]
      : 'Click a value to copy it along its row, or Use all under an Echo\'s name.'),
    mx.plan.size ? h('button', { 'data-k': 'clear', disabled: mx.busy, onclick: () => { mx.plan.clear(); renderSync(); } }, 'Clear') : null,
    h('button', { class: 'primary', 'data-k': 'go', disabled: mx.busy || !ch.length, onclick: applySettings }, mx.busy ? [h('span', { class: 'spin' }), 'Applying…'] : ch.length ? `Apply ${plural(ch.length, 'change')}` : 'Apply')].filter(Boolean));
}

// The menu's count of settings that differ
function markCompare(n) {
  const b = $('nav').querySelector('[data-page=compare] .nav-n');
  if (b) { b.textContent = String(n); b.classList.toggle('hidden', !n); b.title = `${plural(n, 'setting')} differ${n === 1 ? 's' : ''} between your Echos`; }
}

// Settings through /api/set, each Echo's in one go; the ring's rows (ring.js ringCopy) as designs uploaded where missing,
// the animations assigned and applied there: an animation copied takes its design along when that Echo has not got it.
// To or from Home Assistant's wake word the satellite restarts: waited for, the next Echo's changes do not race it
async function applySettings() {
  const cols = mxCols(), ch = hmmatrix.changes(mx.plan, cols, mxVal, mxTakes, mx.locked), by = new Map();
  mx.busy = true; mx.notes = []; renderSync();
  for (const c of ch) {
    if (!by.has(c.to.key)) by.set(c.to.key, { to: c.to, lines: [], ring: new Map(), restart: false });
    const x = by.get(c.to.key);
    if (c.row.startsWith('ring:')) { if (!x.ring.has(c.from)) x.ring.set(c.from, []); x.ring.get(c.from).push(c.row); }
    else {
      x.lines.push(`${c.row}=${c.value}\n`);
      if (c.row === 'wake_engine' && (c.value === 'homeassistant' || mxVal(c.row, c.to) === 'homeassistant')) x.restart = true;
    }
  }
  const failed = new Set();
  for (const { to, lines, ring, restart } of by.values()) {
    const note = (t) => { mx.notes.push(`${to.name}: ${t}`); failed.add(to.key); };
    try {
      const was = restart ? await startOf(to.e) : null;
      let restarts = restart;
      if (lines.length) {
        const r = (await to.e.call('POST', '/api/set', lines.join(''))).json();
        // what that model has not got (Bluetooth, Wi-Fi motion) is no error worth showing
        const errs = r.errors.split('\n').filter((x) => x && !x.includes('no such setting'));
        if (errs.length) note(errs.join('; '));
        if (errs.some((x) => x.startsWith('wake_engine:'))) restarts = false;      // refused: nothing restarts
      }
      // first: root restarts it within seconds, and what reaches the process on its way out is lost
      if (restarts && !await waitBack(to.e, was)) note('its satellite did not restart (the log says why)');
      for (const x of await ringCopy(to.e, [...ring].filter(([from]) => from.ring).map(([from, rows]) => [from.ring, rows]), to.ring)) note(x);
    } catch (e) { note(errText(e)); }
  }
  toast(mx.notes.length ? 'Not everything was copied: the page says what' : `Copied to ${nameList([...by.values()].map((x) => x.to.name))}`);
  // what did not get there stays picked, to try again: rows that did reach that Echo stop being changes at the refresh
  for (const n of [...mx.plan.keys()]) if (!ch.some((c) => c.row === n && failed.has(c.to.key))) mx.plan.delete(n);
  mx.busy = false;
  if (by.has('')) { await load().catch(() => {}); ringLoad().catch(() => {}); }
  await refreshDevices();
  renderSync();
}

// ---------------------------------------------------------------- download Amazon's models on this Echo

// What Amazon hands out (scripts/lib/artifacts.sh's lists): wake words per language, whisper (one model, whatever the
// language), and the newer sound detection model (kept by region, not language).
const WW_KEYS = ['alexa', 'echo', 'computer', 'amazon', 'ziggy'];
const LOCALES = ['de-DE', 'en-US', 'en-GB', 'fr-FR', 'it-IT', 'es-ES', 'ja-JP', 'pt-BR', 'en-CA', 'fr-CA', 'en-AU', 'en-IN', 'es-MX'];
const WW_NAMES = { alexa: 'Alexa', echo: 'Echo', computer: 'Computer', amazon: 'Amazon', ziggy: 'Ziggy' };
// The Amazon sites with Alexa (davs.c has the same list).  An account lives in one region; any site of it takes the code.
const AMAZON_SITES = [
  ['North and South America', ['com', 'ca', 'com.mx', 'com.br']],
  ['Europe', ['co.uk', 'de', 'fr', 'it', 'es']],
  ['Asia and Pacific', ['co.jp', 'com.au', 'in']],
];
const SITE_OF = { 'en-GB': 'co.uk', 'en-IE': 'co.uk', 'en-CA': 'ca', 'fr-CA': 'ca', 'es-MX': 'com.mx', 'pt-BR': 'com.br', 'en-AU': 'com.au',
  'en-IN': 'in', de: 'de', fr: 'fr', it: 'it', es: 'es', pt: 'es', ja: 'co.jp' };
const defaultSite = () => { const l = navigator.language || ''; return store('hm.amazon') || SITE_OF[l] || SITE_OF[l.split('-')[0]] || 'com'; };
const davsLoc = () => dv.locale || store('hm.davsLocale') || LOCALES.find((l) => l === (navigator.language || '').replace('_', '-')) || 'de-DE';

let davsBox, davs = null, davsT = null, davsKey = '', davsUntil = 0, davsTotal = 0, davsClock = null;
// the user's picks, a run in progress (one row per pick), and the outcome of the last one (kept over the reload that
// follows an install, in sessionStorage)
const dv = { locale: null, ticks: new Map(), job: null, last: null };
try { dv.last = JSON.parse(sessionStorage.getItem('hm.davsResult')); sessionStorage.removeItem('hm.davsResult'); } catch (e) { /* none */ }

async function getDavs() {
  try { davs = await (await echo.call('GET', '/api/davs')).json(); } catch (e) { davs = null; }
  if (davs && davs.state === 'waiting') { davsUntil = Date.now() + davs.left_s * 1000; davsTotal = Math.max(davsTotal, davs.left_s); }
  else davsTotal = 0;
  return davs;
}

function davsCatalog() {
  const loc = davsLoc();
  return [
    ...WW_KEYS.map((k) => ({ key: k, locale: loc, id: `wake:${k}-${loc}`, group: 'Wake words', name: `${WW_NAMES[k]} (${loc})` })),
    { key: 'whisper', locale: 'en-US', id: 'whisper', group: 'Models', name: 'Whisper detection', note: 'Tells Home Assistant when a request was whispered' },
    { key: 'aed', locale: loc, id: 'sound', group: 'Models', name: 'Sound detection, newer model', note: 'Replaces the one in the firmware' },
  ];
}
const callout = (kind, ...kids) => h('div', { class: 'callout ' + kind }, icon(kind === 'ok' ? 'check' : kind === 'info' ? 'info' : 'warn'), h('div', { class: 'grow' }, ...kids));
const stepper = (cur) => h('ol', { class: 'stepper' }, ['Sign in', 'Enter the code', 'Pick and download'].map((t, i) =>
  h('li', { class: i + 1 < cur ? 'done' : i + 1 === cur ? 'cur' : '' }, h('span', { class: 'st-l' }, t))));

function renderDavs(force) { if (davsBox) keepFocus(davsBox, () => drawDavs(force)); }
function drawDavs(force) {
  // rebuilt only when something shown changed: a poll that finds all as it was leaves an open drop-down alone
  const key = JSON.stringify([davs && { ...davs, left_s: 0 }, dv, [...dv.ticks], myArts && myArts.artifacts.map((a) => a.id)]);
  if (!force && key === davsKey) return;
  davsKey = key;
  davsBox.innerHTML = '';
  davsBox.append(cardHead('Download from Amazon', 'More wake words and newer models, onto this Echo', 'ext', null, 'Straight from Amazon onto this Echo. Once here, Copy models takes them to your other Echos.'));
  if (!davs) { davsBox.append(empty('warn', 'This Echo did not say where its Amazon sign-in stands: it may be restarting.')); return; }
  const body = h('div', { class: 'card-body' });
  davsBox.append(body);
  if (!davs.dha) {
    body.append(callout('info', h('p', {}, 'This Echo cannot sign in to Amazon itself: its attestation key would not answer. Download on another Echo and copy the models here with Copy models.')));
    return;
  }
  if (davs.state === 'none') davsSignIn(body);
  else if (davs.state === 'waiting') davsCode(body);
  else davsPicker(body);
  davsTick();
}

function davsSignIn(body) {
  const site = h('select', { id: 'davs-site' }, AMAZON_SITES.map(([region, list]) => h('optgroup', { label: region },
    list.map((s) => h('option', { value: s, selected: s === defaultSite() }, `amazon.${s}`)))));
  site.onchange = () => store('hm.amazon', site.value);
  const go = h('button', { class: 'primary', onclick: async () => {
    go.disabled = true;
    try { await echo.call('POST', '/api/davs/login', site.value); } catch (e) { toast(errText(e)); }
    await getDavs(); renderDavs(true); davsPoll();
  } }, icon('key'), 'Get a sign-in code');
  body.append(...[stepper(1),
    davs.error ? callout('bad', h('p', {}, davs.error)) : null,
    h('div', { class: 'field' }, h('label', { for: 'davs-site' }, 'Your Amazon'), site,
      h('p', { class: 'help' }, 'The site you shop on. Any site in your account\'s region works.'))].filter(Boolean));
  davsBox.append(h('div', { class: 'card-foot' },
    h('span', { class: 'help grow' }, 'This Echo then shows up in your Alexa app, as Echos do, until you sign it out here.'), go));
}

function davsCode(body) {
  const site = davs.url.replace(/^https:\/\/www\./, '').replace(/\/code$/, '');
  const cancel = h('button', { onclick: async () => {
    cancel.disabled = true;
    try { await echo.call('POST', '/api/davs/cancel'); } catch (e) { toast(errText(e)); }
    await getDavs(); renderDavs(true);
  } }, 'Cancel');
  const code = davs.code;   // none yet: the Echo is still asking Amazon for one
  body.append(stepper(2),
    h('div', { class: 'davs-code' + (code ? '' : ' pending') },
      h('div', { class: 'code', title: 'The code to enter on Amazon' }, code || '······'),
      h('div', { class: 'davs-code-r' },
        h('p', {}, 'Enter this code on ', h('b', {}, `${site}/code`), ', signed in to your Amazon account. This page carries on by itself.'),
        h('div', { class: 'btns' }, code ? h('a', { class: 'btn primary', href: davs.url, target: '_blank', rel: 'noopener' }, `Open ${site}/code`, icon('ext')) : null, cancel))),
    h('div', { class: 'davs-wait' }, h('span', { class: 'spin' }), code ? 'Waiting for the code' : 'Getting a code from Amazon…', h('span', { class: 'grow' }),
      code ? [h('span', { class: 'davs-left' }), ' left'] : null),
    h('div', { class: 'progress thin' }, h('div', { class: 'davs-bar' })));
}

// the countdown, in place: a rebuild every second would be the flicker this card used to have
function davsTick() {
  const el = davsBox && davsBox.querySelector('.davs-left');
  if (!el) return;
  const s = Math.max(0, Math.round((davsUntil - Date.now()) / 1000));
  el.textContent = `${Math.floor(s / 60)}:${String(s % 60).padStart(2, '0')}`;
  const bar = davsBox.querySelector('.davs-bar');
  if (bar) bar.style.width = `${davsTotal ? (100 * s) / davsTotal : 0}%`;
}

function davsLast() {
  const r = dv.last;
  if (!r) return null;
  // what root's installer said (artifacts.c "result"): "OK <id> FAILED <id>: why ..."
  const rootBad = r.installed ? ((myArts && myArts.result) || '').split(/ (?=OK |FAILED )/).filter((l) => l.startsWith('FAILED ')).map((l) => l.slice(7)) : [];
  const bad = [...r.bad.map(([n, why]) => `${n}: ${why}`), ...rootBad, ...(r.install ? [`Installing: ${r.install}`] : [])];
  const dismiss = h('button', { class: 'link', onclick: () => { dv.last = null; renderDavs(); } }, 'Dismiss');
  return callout(bad.length ? (r.ok.length ? 'warn' : 'bad') : 'ok',
    r.ok.length ? h('p', {}, `${r.installed ? 'Installed' : 'Downloaded'}: ${nameList(r.ok)}.`) : null,
    bad.length ? h('p', {}, r.ok.length ? 'Not this time:' : 'Nothing arrived:') : null,
    bad.length ? h('ul', {}, bad.map((b) => h('li', {}, b))) : null, dismiss);
}

function davsPicker(body) {
  const job = dv.job, has = (id) => !!(myArts && myArts.artifacts.some((a) => a.id === id));
  const out = h('button', { class: 'small', disabled: !!job, onclick: async () => {
    if (!(await ask({ title: 'Sign out of Amazon?', ok: 'Sign out', danger: true, body: 'This Echo leaves your Alexa app; downloading again needs a new code.' }))) return;
    try { await echo.call('POST', '/api/davs/logout'); } catch (e) { toast(errText(e)); }
    await getDavs(); renderDavs(true);
  } }, 'Sign out');
  body.append(h('div', { class: 'davs-acct' }, h('span', { class: 'ic' }, icon('check')),
    h('div', { class: 'grow' }, h('b', {}, davs.device || 'Signed in'),
      h('div', { class: 'help' }, `Signed in to amazon.${davs.domain}; the Alexa app lists this Echo under that name.`)), out));
  const last = davsLast();
  if (last) body.append(last);
  else if (davs.error && !job) body.append(callout('bad', h('p', {}, davs.error)));
  const lang = h('select', { id: 'davs-lang', 'data-k': 'lang', disabled: !!job, onchange: () => { dv.locale = lang.value; store('hm.davsLocale', lang.value); renderDavs(); } },
    LOCALES.map((l) => h('option', { value: l, selected: l === davsLoc() }, l)));
  davsBox.append(h('div', { class: 'pickbar' }, h('label', { class: 'pick-l', for: 'davs-lang' }, 'Language'), lang,
    h('span', { class: 'pick-hint' }, 'Which wake words exist depends on it')));

  const list = h('div', { class: 'changes' }), refused = new Set(davs.refused || []);
  let group = '';
  for (const c of davsCatalog()) {
    if (c.group !== group) { group = c.group; list.append(h('div', { class: 'grp' }, group)); }
    const it = job && job.items.find((x) => x.id === c.id), on = !!dv.ticks.get(c.id);
    // refused before (the Echo Show 5's whisper model, issue #100): said up front, still tickable should Amazon change its mind
    const no = refused.has(c.id) && !it && !has(c.id) ? h('div', { class: 'ch-sub bad' }, 'Amazon does not hand this out to this model of Echo: copy it from another Echo with Copy models') : null;
    const cb = checkbox(on, (v) => { dv.ticks.set(c.id, v); dv.last = null; renderDavs(); }, c.name, 'art ' + c.id);
    cb.disabled = !!job;
    let st = has(c.id) ? h('span', { class: 'badge ok' }, icon('check'), 'Installed') : null;
    if (it) st = it.status === 'run' ? [h('span', { class: 'spin' }), it.pct ? `${it.pct} %` : 'Asking Amazon…']
      : it.status === 'ok' ? h('span', { class: 'badge ok' }, icon('check'), 'Downloaded')
      : it.status === 'bad' ? h('span', { class: 'badge bad' }, 'Failed') : h('span', { class: 'davs-none' }, 'Waiting');
    list.append(h('label', { class: `change davs-row ${on ? 'on' : 'off'}${job ? ' idle' : ''}` }, cb,
      h('div', { class: 'ch-name' }, c.name, c.note ? h('div', { class: 'ch-sub' }, c.note) : null, no,
        it && it.why ? h('div', { class: 'ch-sub bad' }, it.why) : null),
      h('div', { class: 'davs-st' }, st)));
  }
  davsBox.append(list);

  const n = davsCatalog().filter((c) => dv.ticks.get(c.id)).length;
  const now = job && job.items.find((x) => x.status === 'run'), elsewhere = !job && davs.state === 'busy';   // another browser's run
  davsBox.append(h('div', { class: 'card-foot sync-foot' },
    h('div', { class: 'count grow' }, job ? (job.phase === 'install' ? 'Installing: the satellite restarts for a few seconds…' : `Downloading ${now ? now.name : ''}…`)
      : elsewhere ? `Another browser is downloading ${davs.busy} (${davs.progress} %)`
      : n ? [h('b', {}, plural(n, 'download')), ', then the satellite restarts once to install them'] : 'Tick what to download'),
    h('button', { class: 'primary', disabled: !!job || elsewhere || !n, onclick: downloadAmazon },
      job ? [h('span', { class: 'spin' }), job.phase === 'install' ? 'Installing…' : 'Downloading…'] : 'Download and install')));
}

async function downloadAmazon() {
  const picks = davsCatalog().filter((c) => dv.ticks.get(c.id));
  if (!picks.length) return;
  dv.last = null;
  dv.job = { phase: 'download', items: picks.map((c) => ({ id: c.id, name: c.name, status: 'wait', pct: 0, why: '' })) };
  renderDavs();
  try {
    for (const [i, p] of picks.entries()) {
      const it = dv.job.items[i];
      it.status = 'run'; renderDavs();
      try { await echo.call('POST', '/api/davs/fetch', `${p.key} ${p.locale}`); }
      catch (e) { it.status = 'bad'; it.why = errText(e).replace(/^Error: /, ''); renderDavs(); continue; }
      for (let missed = 0; ;) {
        await new Promise((r) => setTimeout(r, 1000));
        const st = await getDavs();
        if (!st) {   // one lost answer (Wi-Fi) is no end; a minute of them is
          if (++missed < 60) continue;
          it.status = 'bad'; it.why = 'this Echo stopped answering'; break;
        }
        missed = 0;
        if (st.state === 'busy') { it.pct = st.progress || 0; renderDavs(); continue; }
        if (st.done) it.status = 'ok';            // each pick's own end: "done" only tells of the last one
        else { it.status = 'bad'; it.why = st.error || 'it did not arrive'; }
        break;
      }
      renderDavs();
    }
    const items = dv.job.items, ok = items.filter((x) => x.status === 'ok');
    const result = { ok: ok.map((x) => x.name), bad: items.filter((x) => x.status === 'bad').map((x) => [x.name, x.why]), installed: false };
    if (!ok.length) { dv.last = result; return; }
    dv.job.phase = 'install'; renderDavs();
    const was = await startOf(echo);
    try { await echo.call('POST', '/api/artifact/install'); }
    catch (e) { result.install = errText(e).replace(/^Error: /, ''); dv.last = result; return; }
    if (!await waitBack(echo, was)) { result.install = 'the satellite did not restart (the log says why)'; dv.last = result; return; }
    result.installed = true;
    dv.ticks.clear();
    // the satellite restarted with the new models: the page starts over (wake word lists), and shows the outcome then
    try { sessionStorage.setItem('hm.davsResult', JSON.stringify(result)); } catch (e) { dv.last = result; return; }
    location.reload();
  } finally {
    dv.job = null; renderDavs();
  }
}

function davsPoll() {
  clearTimeout(davsT);
  if (!davsClock) davsClock = setInterval(davsTick, 1000);
  const quick = davs && (davs.state === 'waiting' || davs.state === 'busy');
  davsT = setTimeout(async () => {
    if (!document.hidden && !dv.job) { await getDavs(); renderDavs(); }   // a run polls by itself
    davsPoll();
  }, quick ? 2000 : 15000);
}

// ---------------------------------------------------------------- copy models (Amazon's artifacts) between Echos

const CHUNK = 192 * 1024;
const mcopy = { plan: new Map(), locked: new Set(), sig: '' };   // as mx: the matrix's picks; the Echo with a model's value is where it comes from
let copying = null;                             // { text, done, total } while models travel

function artLabel(a) {
  if (a.kind === 'design') return `Light ring design "${a.name}"`;
  if (a.kind === 'pack') return `Light ring theme pack "${a.name}"`;
  if (a.kind === 'mww') return `microWakeWord model ${a.name}`;
  if (a.kind === 'sound') return 'Sound detection, newer model';
  if (a.kind === 'whisper') return 'Whisper detection';
  const [w, ...loc] = a.name.split('-');
  return `Wake word ${w[0].toUpperCase() + w.slice(1)}${loc.length ? ` (${loc.join('-')})` : ''}`;
}
const mb = (n) => n >= 1048576 ? `${(n / 1048576).toFixed(1)} MB` : `${Math.max(1, Math.round(n / 1024))} KB`;

function renderModels() { if (modelBox) keepFocus(modelBox, () => keepScroll(modelBox, drawModels)); }
function drawModels() {
  // each Echo's models, and its light ring designs as models of their own (ring.js): known by their text, the same
  // everywhere or missing, never "another version"; an Echo without designs (older hassmic) cannot take them
  const withDesigns = (arts, rs) => ({ artifacts: [...(arts ? arts.artifacts : []),
    // designs at the top level; those in a pack travel in it
    ...(rs ? [...rs.byMark].filter(([mark]) => !rs.inPack.has(mark)).map(([mark, x]) => ({ id: 'design:' + mark, kind: 'design', name: x.name, digest: mark, size: x.text.length, text: x.text })) : []),
    ...(rs && rs.packs ? [...rs.packs].map(([mark, x]) => ({ id: 'pack:' + mark, kind: 'pack', name: x.name, digest: mark, size: x.text.length, text: x.text })) : [])] });
  const echos = [{ name: echo.hello.name, sub: 'This Echo', key: '', e: echo, arts: withDesigns(myArts, myRing), ring: !!myRing, packs: !!(myRing && myRing.packs), snap: myRing },
    ...ready().filter((d) => d.arts || d.ring).map((d) => ({ name: d.echo.hello.name, sub: shortAddr(d.echo.base), key: d.echo.base, e: d.echo, arts: withDesigns(d.arts, d.ring), ring: !!d.ring, packs: !!(d.ring && d.ring.packs), snap: d.ring }))];
  const all = new Map();
  for (const x of echos) for (const a of x.arts.artifacts) if (!all.has(a.id)) all.set(a.id, a);
  const theirs = (x, id) => x.arts.artifacts.find((a) => a.id === id);
  const canTake = (id, x) => (id.startsWith('design:') ? x.ring : id.startsWith('pack:') ? x.packs : true);
  const val = (id, x) => (theirs(x, id) || {}).digest;
  // a model every Echo listed has, the same version everywhere, has nothing to copy: left out
  const open = (id) => echos.some((x) => canTake(id, x) && val(id, x) !== val(id, echos.find((y) => val(id, y) !== undefined)));
  const ids = [...all.keys()].filter(open).sort((p, q) => artLabel(all.get(p)).localeCompare(artLabel(all.get(q))));
  const grouped = grouping(echos.length);
  const sig = JSON.stringify([grouped, !!myArts, !!myRing, echos.map((x) => [x.key, x.name, x.ring, x.packs, x.arts.artifacts.map((a) => [a.id, a.digest])]), [...mcopy.locked], [...mcopy.plan].map(([n, p]) => [n, p.from, [...p.skip]]), copying]);
  if (sig === mcopy.sig) return;
  mcopy.sig = sig;
  modelBox.innerHTML = '';
  modelBox.append(cardHead('Copy models', 'Click the Echo a model should come from', 'box', null, 'Between any of your Echos, instead of adding them on each. A click on another one\'s copy turns it around. Models are tried on the receiving Echo first, and each Echo that gets one of Amazon\'s restarts its satellite once, for a few seconds. A light ring design goes into the other Echo\'s designs only: none of its animations shows it until picked there.'));
  if (!myArts && !myRing) { modelBox.append(empty('warn', 'This Echo cannot list its models.')); return; }
  if (!all.size) { modelBox.append(empty('box', 'None of these Echos has any of Amazon\'s extra models or a microWakeWord model yet: download or add them first, then copy from here.')); return; }
  if (!ids.length) {
    modelBox.append(empty('check', echos.length > 1 ? `Every Echo here has all ${plural(all.size, 'model')}, the same version: nothing to copy.`
      : `This Echo's ${plural(all.size, 'model')}: log in to another Echo on the Echos page to copy them to it.`, echos.length > 1));
    return;
  }
  const rows = ids.map((id) => ({ id, label: artLabel(all.get(id)), sub: mb(all.get(id).size), rank: hmmatrix.rank(id, echos, val) }));
  const text = (id, x, v) => { const n = hmmatrix.rank(id, echos, val).get(v); return n ? 'Another version' : 'Has it'; };
  const groups = hmmatrix.groups(echos, ids, (id, x) => val(id, x) || '-', grouped);
  if (echos.length > 2) modelBox.append(h('div', { class: 'mx-tools' }, h('label', { class: 'mx-t', title: 'Echos with the same models become one column' },
    checkbox(grouped, (v) => { store('hm.mx.group', v); renderModels(); renderSync(); }, 'Group Echos with the same models', 'mc group'), 'Group identical Echos')));
  modelBox.append(h('div', { class: 'mx-scroll mx-short', tabindex: '0' }, matrixTable({ groups, rows, cols: echos, val, takes: canTake, text, m: mcopy, busy: !!copying,
    redraw: renderModels, none: 'That Echo cannot take designs', missing: 'Not there' })));
  const everywhere = all.size - ids.length;
  if (everywhere) modelBox.append(h('p', { class: 'help copy-same' }, `${plural(everywhere, 'more model')} ${everywhere === 1 ? 'is' : 'are'} on every Echo here already, the same version.`));
  const jobs = hmmatrix.changes(mcopy.plan, echos, val, canTake, mcopy.locked).map((c) => ({ id: c.row, to: c.to, from: c.from, art: theirs(c.from, c.row) }));
  const bytes = jobs.reduce((n, j) => n + j.art.size, 0);
  // what no Echo here is short of beyond a missing model: a filled-in plan to start from
  const fill = () => {
    for (const id of ids) {
      if (mcopy.plan.has(id)) continue;
      const src = echos.find((x) => val(id, x) !== undefined);
      hmmatrix.pick(mcopy.plan, id, src.key);
      for (const x of echos) if (val(id, x) !== undefined && val(id, x) !== val(id, src)) mcopy.plan.get(id).skip.add(x.key);
    }
    renderModels();
  };
  modelBox.append(h('div', { class: 'card-foot sync-foot' },
    copying ? h('div', { class: 'busy' }, copying.text) : null,
    copying ? h('div', { class: 'progress', role: 'progressbar', 'aria-valuemin': '0', 'aria-valuemax': String(copying.total), 'aria-valuenow': String(copying.done) },
      h('div', { style: `width:${copying.total ? (100 * copying.done) / copying.total : 0}%` })) : null,
    h('div', { class: 'count grow' }, jobs.length ? h('b', {}, `${plural(jobs.length, 'copy', 'copies')}`) : 'Click the Echo a model comes from', jobs.length ? `, ${mb(bytes)}` : ''),
    h('button', { 'data-k': 'fill', disabled: !!copying, onclick: fill }, 'Fill in what is missing'),
    mcopy.plan.size ? h('button', { 'data-k': 'clear', disabled: !!copying, onclick: () => { mcopy.plan.clear(); renderModels(); } }, 'Clear') : null,
    h('button', { class: 'primary', 'data-k': 'go', disabled: !!copying || !jobs.length, onclick: () => copyModels(jobs) },
      copying ? [h('span', { class: 'spin' }), 'Copying…'] : jobs.length ? `Copy ${plural(jobs.length, 'model')} (${mb(bytes)})` : 'Copy')));
}

async function transfer(job, done0, total) {
  const { art, from, to } = job;
  if (art.kind === 'design' || art.kind === 'pack') {   // a light ring design or theme pack (ring.js), as a new one there
    if (!to.toId) to.toId = new Map(to.snap ? to.snap.toId : []);         // its designs, and those copied there now
    if (art.kind === 'design') to.toId.set(art.digest, (await to.e.call('POST', '/api/ring/design/0', art.text)).json().id);
    else await importPack(packParse(art.text), (path, body) => to.e.call('POST', path, body));   // its designs as a folder of its own
    copying = { text: `${artLabel(art)}: ${from.name} → ${to.name}`, done: done0 + art.size, total };
    renderModels();
    return;
  }
  await sendArt(to.e, art, (f, off, len) => artPiece(from.e, from.name, art, f, off, len), (done) => {
    copying = { text: `${artLabel(art)}: ${from.name} → ${to.name}, ${mb(done)} of ${mb(art.size)}`, done: done0 + done, total };
    renderModels();
  });
}

// a piece of one of a model's files, read from an Echo
async function artPiece(e, who, art, f, off, len) {
  const r = await e.call('GET', `/api/artifact/read/${art.id}/${encodeURIComponent(f.name)}/${off}/${len}`);
  if (r.bytes.length !== len) throw new Error(`${who} sent less of ${f.name} than asked`);
  return r.bytes;
}

// a model onto an Echo: begin, its files piece by piece from read(f, off, len) (another Echo, or a file), commit.
// step(bytes sent so far)
async function sendArt(to, art, read, step) {
  await to.call('POST', '/api/artifact/begin', `${art.id} ${art.digest}\n` + art.files.map((f) => `${f.name} ${f.size}\n`).join(''));
  let done = 0;
  for (const f of art.files) {
    for (let off = 0; off < f.size; off += CHUNK) {
      const len = Math.min(CHUNK, f.size - off);
      await to.call('POST', `/api/artifact/chunk/${art.id}/${encodeURIComponent(f.name)}/${off}`, await read(f, off, len));
      step(done += len);
    }
  }
  await to.call('POST', `/api/artifact/commit/${art.id}`);
}

// An Echo restarting its satellite: back once /api/hello names another start (web.c start_id).  Root's watcher looks
// every 2 s and installs before it restarts, so for seconds the old process still answers: taken for the new one, the
// page reloaded into its exit ("Failed to fetch", an Echo 2 on 2026-10-25).  A build without the id: 3 s, as before
async function startOf(e) {                     // the start that answers now, before something restarts it
  try { e.hello.start = (await (await fetch(e.base + '/api/hello', { signal: within(5000) })).json()).start; } catch (err) { /* the one known */ }
  return e.hello.start;
}
async function waitBack(e, was = e.hello.start) {
  await new Promise((r) => setTimeout(r, was ? 500 : 3000));
  for (let i = 0; i < (was ? 90 : 40); i++) {
    try {
      const h = await (await fetch(e.base + '/api/hello', { signal: within(5000) })).json();
      if (!was || (h.start && h.start !== was)) { e.hello.start = h.start; return true; }
    } catch (err) { /* still restarting */ }
    await new Promise((r) => setTimeout(r, 1000));
  }
  return false;
}

async function copyModels(jobs) {
  const total = jobs.reduce((n, j) => n + j.art.size, 0), notes = [], got = new Map(), failed = new Set();   // got: Echos that install and restart
  let done = 0, installed = 0;                                                            // microWakeWord's: in place at commit
  copying = { text: 'Starting…', done: 0, total }; renderModels();
  for (const j of jobs) {
    try { await transfer(j, done, total); if (j.art.kind !== 'mww' && j.art.kind !== 'design' && j.art.kind !== 'pack') got.set(j.to.key, j.to); else installed++; }
    catch (e) { failed.add(j.id); notes.push(`${artLabel(j.art)} → ${j.to.name}: ${errText(e).replace(/^Error: /, '')}`); }
    done += j.art.size;
  }
  for (const x of got.values()) {
    copying = { text: `Installing on ${x.name}; its satellite restarts…`, done: total, total }; renderModels();
    const was = await startOf(x.e);
    try { await x.e.call('POST', '/api/artifact/install'); if (!await waitBack(x.e, was)) notes.push(`${x.name}: its satellite did not restart (the log says why)`); }
    catch (e) { notes.push(`${x.name}: ${errText(e).replace(/^Error: /, '')}`); }
  }
  copying = null;
  for (const id of [...mcopy.plan.keys()]) if (!failed.has(id)) mcopy.plan.delete(id);     // what did not get there stays picked
  toast(notes.length ? notes.join(' · ') : `Copied: ${plural(installed + jobs.filter((j) => j.art.kind !== 'mww' && j.art.kind !== 'design' && j.art.kind !== 'pack').length, 'model')}`);
  if (jobs.some((j) => (j.art.kind === 'design' || j.art.kind === 'pack') && !j.to.key)) ringLoad().catch(() => {});      // designs came here: the cards
  if (got.has('')) { setTimeout(() => location.reload(), 500); return; }       // this Echo restarted: start the page over
  if (mwwBox) getMww().catch(() => {});
  await refreshDevices();
}

// ---------------------------------------------------------------- models on file: saved to the computer, put back later

// This Echo's models (Amazon's and microWakeWord's, as /api/artifacts lists them) in one tar (tar.js) any computer opens:
// hassmic-models.json first (each model's id, digest and files), then each model's files in a folder named after its
// id (wake:alexa-de-DE -> wake/alexa-de-DE/).  Put back the way Copy models copies, with the file as the other Echo.
// The digest comes from the file: the Echo checks every file against it at commit, and crypto.js's BLAKE2b (BigInt)
// would take minutes over a 24 MB set.  A copy of Amazon's models that no longer needs Amazon (forum #172)
const MODELS_FILE = 'hassmic-models.json';
const artDir = (id) => id.replace(':', '/');
const ticked = (m, k, dflt) => (m.has(k) ? m.get(k) : dflt);
const fpick = new Map();                        // ticks: what to save (default all), or, with a file read in, what to install (default what is new)
let fileBox, fileJob = null, fileIn = null;     // fileJob: { text, done, total } while models travel; fileIn: the file read in

function renderFile() { if (fileBox) keepFocus(fileBox, drawFile); }
const byLabel = (p, q) => artLabel(p).localeCompare(artLabel(q));
function drawFile() {
  fileBox.innerHTML = '';
  fileBox.append(cardHead('Models on file', 'Keep your models on your computer, put them back later', 'down', null, 'Amazon\'s extra models and your microWakeWord models, saved as one file on your computer, and put back from it on this Echo or another one. A copy that no longer needs Amazon to hand them out. Load only files you saved yourself or got from someone you trust: a model runs inside the Echo.'));
  if (!myArts) { fileBox.append(empty('warn', 'This Echo did not list its models yet.')); return; }
  const busy = !!fileJob, arts = [...myArts.artifacts].sort(byLabel), bytes = arts.reduce((n, a) => n + a.size, 0);
  const file = h('input', { type: 'file', accept: '.tar,application/x-tar', class: 'hidden', onchange: () => { const f = file.files[0]; file.value = ''; if (f) readModelsFile(f); } });
  fileBox.append(h('div', { class: 'card-foot sync-foot' },
    ...(busy ? [h('div', { class: 'busy' }, fileJob.text),
      h('div', { class: 'progress', role: 'progressbar', 'aria-valuemin': '0', 'aria-valuemax': String(fileJob.total), 'aria-valuenow': String(fileJob.done) },
        h('div', { style: `width:${fileJob.total ? (100 * fileJob.done) / fileJob.total : 0}%` }))] : []),
    h('div', { class: 'count grow' }, arts.length ? [h('b', {}, plural(arts.length, 'model')), `, ${mb(bytes)}`] : 'None on this Echo yet'),
    h('button', { 'data-k': 'load', disabled: busy, onclick: () => file.click() }, icon('up'), 'Load…'), file,
    arts.length ? h('button', { 'data-k': 'pick', disabled: busy, onclick: () => fileDialog() }, 'Choose…') : null,
    h('button', { class: 'primary', 'data-k': 'save', disabled: busy || !arts.length, onclick: () => saveModels(arts) },
      busy ? h('span', { class: 'spin' }) : icon('down'), 'Save all')));
}

// What to save, or with a file read in (fileIn) what of it to install: a list up to 15 models and more long, for a
// moment's choosing, on no page: it stood the card a screen tall beside a card a fifth of that
function fileDialog() {
  const load = fileIn, have = myArts ? myArts.artifacts : [], mineOf = (id) => have.find((a) => a.id === id);    // as it opened: a round that fails empties myArts
  const list = load ? load.arts : [...have].sort(byLabel);
  const idle = (a) => { if (!load) return false; const t = mineOf(a.id); return (t && t.digest === a.digest) || !a.whole; };
  const on = (a) => !idle(a) && ticked(fpick, a.id, load ? !mineOf(a.id) : true);
  const line = (a) => {
    if (!load) return null;
    const t = mineOf(a.id);
    return !a.whole ? h('div', { class: 'ch-line warn' }, icon('warn'), h('span', { class: 'new' }, 'files missing in the file'))
      : t && t.digest === a.digest ? h('div', { class: 'ch-line same' }, icon('check'), 'on this Echo already')
      : on(a) ? h('div', { class: 'ch-line' + (t ? ' warn' : '') }, icon('arrow'), h('span', { class: 'new' }, t ? 'replace the other version here' : 'install'))
      : h('div', { class: 'ch-line same' }, t ? 'another version here, left alone' : 'left out');
  };
  const m = modal(load ? 'Install from a file' : 'Save models', 'file-pick');
  const box = h('div', { class: 'changes' }), count = h('div', { class: 'count grow' });
  const go = h('button', { type: 'button', class: 'primary', onclick: () => {
    const picks = list.filter(on);
    m.going = true; m.dlg.close();
    if (load) loadModels(picks); else saveModels(picks);
  } });
  const draw = () => {
    box.replaceChildren(...list.map((a) => {
      const cb = checkbox(on(a), (v) => { fpick.set(a.id, v); paint(); }, artLabel(a), 'file ' + a.id);
      cb.disabled = idle(a);
      return h('label', { class: 'change ' + (idle(a) ? 'idle off' : on(a) ? 'on' : 'off') }, cb,
        h('div', { class: 'ch-name' }, artLabel(a), h('div', { class: 'ch-sub' }, mb(a.size))), h('div', { class: 'ch-to' }, line(a)));
    }));
    const picks = list.filter(on), bytes = picks.reduce((n, a) => n + a.size, 0);
    count.replaceChildren(...(picks.length ? [h('b', {}, plural(picks.length, 'model')), `, ${mb(bytes)}`] : ['Tick the models']));
    go.disabled = !picks.length;
    go.textContent = `${load ? 'Install' : 'Save'} ${plural(picks.length, 'model')}`;
  };
  const paint = () => keepFocus(box, draw);
  const all = (v) => { for (const a of list) if (!idle(a)) fpick.set(a.id, v); paint(); };
  m.body.append(h('div', { class: 'file-tools' },
    load ? h('span', { class: 'pick-hint grow' }, `${load.name}${load.from ? `, saved on ${load.from}` : ''}`) : h('span', { class: 'grow' }),
    h('button', { type: 'button', class: 'link', onclick: () => all(true) }, 'All'), h('button', { type: 'button', class: 'link', onclick: () => all(false) }, 'None')), box);
  m.foot.append(count, h('button', { type: 'button', onclick: () => m.dlg.close() }, 'Cancel'), go);
  m.onclose = () => { if (!m.going) { fileIn = null; fpick.clear(); } };
  draw();
  m.show();
}

async function saveModels(arts) {
  const total = arts.reduce((n, a) => n + a.size, 0), files = [];
  let done = 0;
  fileJob = { text: 'Starting…', done: 0, total }; renderFile();
  try {
    const head = { hassmic_models: 1, echo: echo.hello.name, model: echo.hello.model, version: echo.hello.version, saved: new Date().toISOString(),
      artifacts: arts.map(({ id, kind, name, digest, size, files: fs }) => ({ id, kind, name, digest, size, files: fs.map(({ name: n, size: s }) => ({ name: n, size: s })) })) };
    files.push({ path: MODELS_FILE, parts: [enc.encode(JSON.stringify(head, null, 1))] });
    for (const a of arts) {
      for (const f of a.files) {
        const parts = [];
        for (let off = 0; off < f.size; off += CHUNK) {
          const len = Math.min(CHUNK, f.size - off);
          parts.push(await artPiece(echo, 'The Echo', a, f, off, len));
          done += len;
          fileJob = { text: `${artLabel(a)}: ${mb(done)} of ${mb(total)}`, done, total }; renderFile();
        }
        files.push({ path: `${artDir(a.id)}/${f.name}`, parts: [new Blob(parts)] });  // the pieces can go: a Blob can live outside the page's memory
      }
    }
    const url = URL.createObjectURL(new Blob(hmtar.write(files), { type: 'application/x-tar' }));
    const link = h('a', { href: url, download: `hassmic-models-${echo.hello.node}-${new Date().toISOString().slice(0, 10)}.tar` });
    document.body.append(link); link.click(); link.remove(); setTimeout(() => URL.revokeObjectURL(url), 60000);   // big: let the download start
    toast(`Saved: ${plural(arts.length, 'model')}, ${mb(total)}`);
  } catch (e) { toast(`Saving: ${errText(e)}`); }
  finally { fileJob = null; renderFile(); }
}

// A file someone picked: its models as hassmic-models.json lists them, each whole only if every file is in the tar at
// its size.  The manifest may sit in a folder (the tar unpacked and packed again with its folder): the models are
// beside it.  Read in slices: the file stays on the disk.  Names as artifacts.c takes them (good_path), the kind from
// the id as the Echo installs by it: a file that breaks either is refused here, not half way through an install
const ART_ID = /^(?:(wake|mww):[\w.-]+|(sound|whisper))$/;
const ART_FILE = /^(?:[A-Za-z0-9][\w.-]{0,62}\/){0,2}[A-Za-z0-9][\w.-]{0,62}$/;
async function readModelsFile(file) {
  const read = async (off, len) => new Uint8Array(await file.slice(off, off + len).arrayBuffer());
  const no = (why) => toast(`${file.name}: ${why}`);
  let at, head = null;
  try { at = new Map((await hmtar.list(read, file.size)).map((x) => [x.path, x])); } catch (e) { no(e.message); return; }
  const mp = [...at.keys()].filter((p) => p === MODELS_FILE || p.endsWith('/' + MODELS_FILE)).sort((p, q) => p.length - q.length)[0];
  const m = mp && at.get(mp), base = mp ? mp.slice(0, -MODELS_FILE.length) : '';
  if (m && m.size < 1048576) try { head = JSON.parse(dec.decode(await read(m.off, m.size))); } catch (e) { head = null; }
  if (!head || head.hassmic_models !== 1 || !Array.isArray(head.artifacts)) { no('not a models file saved from an Echo'); return; }
  const kindOf = (id) => { const k = ART_ID.exec(id); return k && (k[1] || k[2]); };
  const good = (a) => a && typeof a.id === 'string' && kindOf(a.id) && a.kind === kindOf(a.id)
    && typeof a.name === 'string' && /^[^\s-]/.test(a.name) && /^[0-9a-f]{64}$/.test(a.digest) && Array.isArray(a.files) && a.files.length
    && a.files.every((f) => f && typeof f.name === 'string' && f.name.length <= 127 && ART_FILE.test(f.name) && Number.isSafeInteger(f.size) && f.size >= 0);
  const arts = head.artifacts.filter(good).map((a) => {
    const src = new Map(a.files.map((f) => [f.name, at.get(`${base}${artDir(a.id)}/${f.name}`)]));
    return { ...a, src, size: a.files.reduce((n, f) => n + f.size, 0), whole: a.files.every((f) => src.get(f.name) && src.get(f.name).size === f.size) };
  });
  if (!arts.length) { no('no models in it'); return; }
  fpick.clear();
  fileIn = { name: file.name, from: typeof head.echo === 'string' ? head.echo : '', arts, read };
  fileDialog();
}

async function loadModels(arts) {
  const total = arts.reduce((n, a) => n + a.size, 0), notes = [], { read } = fileIn;
  let done = 0, sent = 0, restart = false;
  fileJob = { text: 'Starting…', done: 0, total }; renderFile();
  for (const a of arts) {
    try {
      await sendArt(echo, a, async (f, off, len) => {
        const b = await read(a.src.get(f.name).off + off, len);
        if (b.length !== len) throw new Error(`the file changed: ${f.name} is shorter now`);    // changed on the disk since it was picked
        return b;
      }, (k) => {
        fileJob = { text: `${artLabel(a)}: ${mb(done + k)} of ${mb(total)}`, done: done + k, total }; renderFile();
      });
      sent++; if (a.kind !== 'mww') restart = true;       // microWakeWord's are in place at commit; Amazon's wait for root
    } catch (e) { notes.push(`${artLabel(a)}: ${errText(e).replace(/^Error: /, '')}`); }
    done += a.size;
  }
  if (restart) {
    fileJob = { text: 'Installing; the satellite restarts…', done: total, total }; renderFile();
    const was = await startOf(echo);
    try { await echo.call('POST', '/api/artifact/install'); if (!await waitBack(echo, was)) notes.push('the satellite did not restart (the log says why)'); }
    catch (e) { notes.push(errText(e).replace(/^Error: /, '')); restart = false; }
  }
  fileJob = null; fileIn = null; fpick.clear();
  toast(notes.length ? notes.join(' · ') : `Installed: ${plural(sent, 'model')}`);
  if (restart) { setTimeout(() => location.reload(), 500); return; }   // the satellite restarted: start the page over
  if (mwwBox) getMww().catch(() => {});
  await refreshDevices();
}

// ---------------------------------------------------------------- System: settings file, debug access, browsers

let adbBox, clientsBox, importMsg, nameCtl, noteCtl, wifiCtl, sourcesBox;

// The name: the model and the end of its MAC address (main.c name_make), never set here.  What people call it is the name
// given in Home Assistant when the Echo was added.
function nameRow() {
  const now = h('div', { class: 'row-val' });
  nameCtl = { paint: () => {
    now.replaceChildren(echo.hello.name, ' ', h('code', { title: 'Node name: ESPHome device name, host name' }, echo.hello.node));
  } };
  return infoRow('Name', 'Made from the model and its MAC address', 'Made from the model and the end of its MAC address, so no two Echos share it and a reset keeps it. Name it in Home Assistant: on the device\'s page there (the pencil), which is where everything else picks names up from.',
    null, null, now);
}

// The note (web.c, issue #153), as in the menu's head: there for the search, and for whoever looks for it here
function noteRow() {
  const now = h('div', { class: 'row-val' });
  noteCtl = { paint: () => now.replaceChildren(echo.hello.note || h('span', { class: 'help' }, 'None')) };
  return infoRow('Note', 'A few words of your own to tell it from your other Echos', 'A few words to tell this Echo from your others, where it stands say: they show under its name at the top of the menu, on your other Echos\' pages and on the login page. Also there: click the line under the name. Anyone on your network can read it, as the name. It stays with this Echo: not in the settings file, gone after a factory reset.',
    h('button', { onclick: editNote }, icon('pen'), 'Edit…'), null, now);
}

// A dialog of the page's own, as the Wi-Fi one: title, a body that scrolls, a foot for its buttons.  cls names it for
// its size (logs).  onclose: when it is gone.
function modal(title, cls) {
  const t = h('h2', { id: 'm-title-' + cls }, title), body = h('div', { class: 'modal-body' }), foot = h('div', { class: 'modal-foot' });
  const m = { body, foot, onclose: null };
  const close = h('button', { type: 'button', class: 'icon-btn', title: 'Close', 'aria-label': 'Close', onclick: () => m.dlg.close() }, icon('x'));
  m.head = h('div', { class: 'modal-head' }, t, close);
  m.dlg = h('dialog', { class: 'modal ' + cls, 'aria-labelledby': 'm-title-' + cls }, m.head, body, foot);
  m.dlg.onclose = () => { m.dlg.remove(); if (m.onclose) m.onclose(); };
  m.show = () => { document.body.append(m.dlg); m.dlg.showModal(); };
  return m;
}

// A row of the System cards: what it is (and what it is now), what it does, its buttons; extra (a form, the log) under it all
function infoRow(title, sub, help, ctl, extra, val) {
  const more = help ? moreOf('i ' + title, h('p', {}, help)) : null;
  return h('div', { class: 'row info' },
    h('div', { class: 'row-t' }, h('div', { class: 'row-label' }, h('span', {}, title), more ? more.btn : null), val || null, h('p', { class: 'help' }, sub)),
    h('div', { class: 'ctl btns' }, ctl), more ? more.panel : null, extra || null);
}

// ---------------------------------------------------------------- the Echo Wall Clock (a2dp.c, wallclock.c)

let wcBox = null, wcPoll = null;
function wallClockBox() {
  const w = state.wall_clock;
  if (!w || !w.present || !settingValue('wall_clock')) return null;
  if (!wcBox) wcBox = h('div', { class: 'wc' });
  const busy = w.searching;
  // redrawn every 2 s while it looks, 15 s otherwise: keepFocus (here and in the card's status), or a keyboard's place
  // on its buttons went at every redraw
  keepFocus(wcBox, () => wcBox.replaceChildren(...[  // replaceChildren writes a null out as "null": filtered
    h('p', { class: 'f-model' }, w.paired || busy ? w.status : 'No clock paired yet.'),
    busy ? h('div', { class: 'callout info' }, icon('timer'), h('p', {}, 'Hold the button on the back of the clock until its light pulses orange (about 6 seconds). The Echo looks for a minute and pairs with the nearest one.')) : null,
    h('div', { class: 'btns' },
      h('button', { 'data-k': 'wc-search', onclick: () => wallClock(busy ? 'stop' : 'search') }, icon(busy ? 'x' : 'plus'), busy ? 'Stop looking' : w.paired ? 'Pair another clock' : 'Pair a clock'),
      w.paired && !busy ? h('button', { 'data-k': 'wc-forget', onclick: async () => {
        if (await ask({ title: 'Forget the clock?', body: 'The Echo unpairs it and stops showing the time and timers on it. To use it again, pair it here or with another Echo.', ok: 'Forget', danger: true })) wallClock('forget');
      } }, 'Forget…') : null)].filter(Boolean)));
  return wcBox;
}

async function wallClock(cmd) {
  try { await echo.call('POST', '/api/wallclock', cmd); } catch (e) { toast(errText(e)); return; }
  toast(cmd === 'search' ? 'Looking for a clock: hold its button until it pulses orange' : cmd === 'stop' ? 'Stopped looking' : 'Forgotten');
  clearInterval(wcPoll);
  let n = 0;          // the status while it searches and connects: every 2 s, for 90 s at most
  const tick = async () => {
    try { await load(); } catch (e) { /* the next tick */ }
    const w = state.wall_clock;
    if (++n > 45 || (n > 2 && w && !w.searching && !/Connecting/.test(w.status))) clearInterval(wcPoll);
  };
  tick(); wcPoll = setInterval(tick, 2000);
}

// ---------------------------------------------------------------- Music Assistant's API (mass.c: the screen's music pages)

let massCtl = null, homeCtl = null;

// What the screen shows when nothing else does (screen.c): Kiosk Satellite until another is picked, the face, or any app
// installed (Android's own are left out: the firmware's Music, Downloads and Settings were never meant for this)
function homeRow() {
  const sel = h('select', { id: 'home-sel', onchange: async () => {
    try { state.screen = (await echo.call('POST', '/api/screen', `home ${sel.value}`.trim())).json(); toast('Saved: the screen shows it now'); }
    catch (e) { toast(errText(e)); }
    homeCtl.paint();
  } });
  let built = '';
  homeCtl = { paint: () => {
    const sc = state.screen; if (!sc) return;
    const ksLabel = sc.kiosk ? ((sc.apps.find((a) => a.pkg === sc.kiosk) || {}).label || 'Kiosk Satellite') : '';
    const mine = sc.apps.filter((a) => !a.system && a.pkg !== sc.kiosk);
    const v = sc.home === null ? '-' : sc.home;
    const opts = [['-', ksLabel ? `${ksLabel} (default)` : 'The face (default)'], ['', 'The face'], ['@music', 'The music page'],
      ...(ksLabel ? [[sc.kiosk, ksLabel]] : []), ...mine.map((a) => [a.pkg, a.label])];
    if (v && v !== '-' && !opts.some(([p]) => p === v)) opts.push([v, `${v} (not installed)`]);
    const sig = JSON.stringify(opts);
    if (sig !== built && document.activeElement !== sel) {   // rebuilt only when it changed, never under an open list
      built = sig; sel.replaceChildren(...opts.map(([p, t]) => h('option', { value: p }, t)));
    }
    if (document.activeElement !== sel) sel.value = v;
  } };
  homeCtl.paint();
  return h('div', { class: 'row val' },
    h('div', { class: 'row-t' }, h('div', { class: 'row-label' }, h('label', { for: 'home-sel' }, 'Home app')),
      h('p', { class: 'help' }, 'What the screen shows at start and goes back to when an app ends. The face and the music page are hassmic\'s own: on the music page the face still comes for requests, timers and calls, and gives way to the page again 15 s after.')),
    h('div', { class: 'ctl' }, sel));
}

const MASS_STATE = { off: 'Not connected', connecting: 'Connecting…', up: 'Connected', auth: 'Token refused', error: 'Not reachable' };

function massRow() {
  const now = h('div', { class: 'row-val' }), btns = h('span', { class: 'btns' });
  massCtl = { paint: () => {
    const m = state.mass; if (!m) return;
    const where = m.url || m.found;
    const what = m.state === 'off' && !m.token ? 'Not connected' : m.state === 'off' ? 'Waiting for Music Assistant' : MASS_STATE[m.state] || m.state;
    const sub = m.state === 'up' ? [m.text, !m.self ? 'this Echo is not one of its players yet' : null]
      : m.state === 'auth' ? ['make a new token in Music Assistant']
      : m.state === 'error' ? [m.text]
      : [!m.token ? 'needs a token' : null, where || 'its address comes when it plays here'];
    now.replaceChildren(what, h('span', { class: 'row-val-sub' }, sub.filter(Boolean).join(' · ')));
    btns.replaceChildren(...[h('button', { onclick: massDialog }, icon('music'), m.token ? 'Change…' : 'Connect…'),
      m.token ? h('button', { onclick: () => massSend('-', '-') }, 'Disconnect') : null].filter(Boolean));
  } };
  massCtl.paint();
  return infoRow('Music Assistant on the screen', 'The library, queue, search and speakers',
    'Playing, and what plays, need nothing more: they come over Sendspin. Browsing the library, searching, the queue and grouping speakers go through Music Assistant\'s own API, which wants a long-lived token: in Music Assistant, open your profile (the person icon), Long-lived tokens, Create, and paste it here. It is sent sealed for this Echo and kept on it; the page never shows it again. Left empty, the address is taken from the Music Assistant that plays here when you save (port 8095), and kept: the token only ever goes there. Behind a proxy that serves HTTPS, give its https:// address: the Echo then talks to it over TLS, the certificate checked as \'Check HTTPS certificates\' says.',
    btns, null, now);
}

async function massSend(url, token) {
  try {
    const r = (await echo.call('POST', '/api/mass', (ctr) => {
      const u = url === '-' ? '-' : hex(enc.encode(url));
      if (token === '-' || token === '=') return `${u} ${token}`;
      const t = enc.encode(token), b = new Uint8Array(Math.ceil((t.length + 1) / 64) * 64); b.set(t);   // padded: its length stays inside
      return `${u} ${hex(seal(echo.k, ctr, b))}`;
    })).json();
    state.mass = r; if (massCtl) massCtl.paint();
    toast(token === '-' ? 'Music Assistant disconnected' : 'Saved: the Echo connects now');
  } catch (e) { toast(errText(e)); }
}

function massDialog() {
  const m = modal('Connect Music Assistant', 'mass'), mst = state.mass || {};
  const url = h('input', { id: 'mass-url', type: 'text', placeholder: mst.found || 'http://music-assistant:8095', value: mst.url || '', autocomplete: 'off', spellcheck: 'false' });
  const tok = h('textarea', { id: 'mass-tok', rows: 4, placeholder: mst.token ? 'Leave empty to keep the token it has (same address only)' : 'Paste the long-lived token here', spellcheck: 'false', autocomplete: 'off' });
  const go = h('button', { class: 'primary', onclick: async () => {
    const t = tok.value.trim();
    if (!t && !mst.token) { toast('A token is needed: Music Assistant 2.7 and later ask for one'); return; }
    if (t && !/^[\x21-\x7e]+$/.test(t)) { toast('That is not a token: no spaces or other characters'); return; }
    if (t.length > 2000) { toast('That token is longer than any Music Assistant makes'); return; }
    // empty: the address shown, not whichever server plays here by the time it arrives
    const where = url.value.trim() || (mst.found ? `http://${mst.found}` : '-');
    // a token only ever goes where it was given: another address takes it again (the Echo refuses it too)
    if (!t && mst.token && where !== (mst.url || '-')) { toast('A new address takes the token again'); tok.focus(); return; }
    go.disabled = true; await massSend(where, t || '='); m.dlg.close();
  } }, 'Save');
  m.body.append(
    h('p', { class: 'help' }, 'In Music Assistant: your profile (the person icon), Long-lived tokens, Create. Copy it and paste it below.'),
    h('div', { class: 'field' }, h('label', { for: 'mass-tok' }, 'Token'), tok),
    h('div', { class: 'field' }, h('label', { for: 'mass-url' }, 'Address'), url,
      h('p', { class: 'help' }, mst.found ? `Empty: ${mst.found}, the Music Assistant that plays here, kept` : 'None has played here yet: give its address'),
      h('p', { class: 'help' }, 'The token goes only there. An IP address is surer than a name: a name (a .local one above all) goes to whoever answers to it on the network.')));
  m.foot.append(h('button', { onclick: () => m.dlg.close() }, 'Cancel'), go);
  m.show(); tok.focus();
}

// ---------------------------------------------------------------- Wi-Fi (wifi.c; root's scripts/device/wifi.sh scans and switches)

// Why a switch did not work, from wifi.sh's word for how far the Echo got
const WIFI_WHY = {
  notfound: (n) => `The Echo could not find ${n}: out of reach, or the name is not exactly right (capitals count).`,
  noassoc: (n) => `${n} did not let the Echo in. Routers that take only WPA3, or only devices they know, refuse it.`,
  wrongkey: () => 'The password was not accepted.',
  noaddress: (n) => `The Echo got on ${n}, but no address from it (no answer from its DHCP server).`,
  nogateway: (n) => `The Echo got an address on ${n}, but the router there did not answer.`,
  bad: () => 'The Echo\'s Wi-Fi did not take the new network\'s settings.',
};
// what the Echo cannot join (its wpa_supplicant takes WPA2 with a password, or open networks)
const WIFI_NO = { sae: 'WPA3 only: the Echo cannot join it', wep: 'WEP: too old for the Echo', eap: 'Enterprise login: not supported', owe: 'Enhanced Open: not supported' };
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
// signal strength as the Wi-Fi fan: the dot and up to three arcs
const wifiSig = (dbm) => {
  const n = dbm >= -55 ? 4 : dbm >= -65 ? 3 : dbm >= -75 ? 2 : 1, on = (i) => (i <= n ? 'on' : 'off');
  return h('span', { class: 'wsig', title: `${dbm} dBm`, role: 'img', 'aria-label': `Signal ${n} of 4`,
    html: `<svg viewBox="0 0 24 24" aria-hidden="true"><path class="${on(4)}" d="M2.5 9.5a13.5 13.5 0 0 1 19 0"/><path class="${on(3)}" d="M5.6 12.8a9 9 0 0 1 12.8 0"/>`
      + `<path class="${on(2)}" d="M8.7 16.1a4.6 4.6 0 0 1 6.6 0"/><circle class="on" cx="12" cy="19.2" r="1.3"/></svg>` });
};
// as wifi.c takes it: 8 to 63 printable ASCII characters, or the PSK as 64 hex digits; empty for an open network
const wifiPassProblem = (p) => !p || /^[0-9a-fA-F]{64}$/.test(p) ? null
  : !/^[\x20-\x7e]*$/.test(p) ? 'A Wi-Fi password has only the characters of an English keyboard.'
  : p.length < 8 || p.length > 63 ? 'A Wi-Fi password has 8 to 63 characters.' : null;

// The access point the Echo is on and its last move between those of the network (root's roam.sh, issue #234)
const wifiBand = (f) => (f >= 5925 ? '6 GHz' : f >= 4900 ? '5 GHz' : '2.4 GHz');
// the Echo's clock before Home Assistant set it says 1970 or so: no time then
const wifiWhen = (t) => { const d = new Date(t * 1000); return t < 1767225600 ? 'earlier' : d.toDateString() === new Date().toDateString()
  ? `at ${d.toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })}` : `on ${d.toLocaleString([], { day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit' })}`; };
const WIFI_HOW = { roam: 'Moved here', ap: 'Moved here by the access point', self: 'Joined again' };
function wifiAp(w) {
  const ap = w.ap, last = (w.moves || []).slice(-1)[0];
  if (!ap) return [];
  const out = [h('span', { class: 'row-val-sub' }, ap.signal ? wifiSig(ap.signal) : null,
    `${ap.bssid} · ${wifiBand(ap.freq)}${ap.signal ? ` · ${ap.signal} dBm` : ''}`)];
  if (last) out.push(h('span', { class: 'row-val-sub', title: last.ms >= 0 ? `The move took ${last.ms} ms` : null },
    `${WIFI_HOW[last.how]} ${wifiWhen(last.at)}, from ${last.from_signal} dBm (${wifiBand(last.from_freq)})`));
  return out;
}

function wifiRow() {
  const now = h('div', { class: 'row-val' });
  wifiCtl = { paint: () => {
    const w = state.wifi, ip = (w && w.ip) || location.hostname;
    now.replaceChildren(...(w ? [w.ssid, h('span', { class: 'row-val-sub' }, ip), ...wifiAp(w)]
      : [h('span', { class: 'row-val-sub' }, `Network not known yet: it shows once the Echo has looked for networks · ${ip}`)]));
  } };
  return infoRow('Wi-Fi', 'A new network is tried before it is kept', 'A switch tries the new network first and keeps it only once the Echo is on it; if the Echo does not get on it within about a minute, it goes back to this one by itself.',
    h('button', { onclick: wifiDialog }, icon('wifi'), 'Switch network…'), null, now);
}

// The dialog: the password first if you like, then a network from the scan or one typed by hand, a last look at what
// the switch costs (most likely a new address), then the switch, followed from here as long as the Echo answers here.
function wifiDialog() {
  const d = { w: null, scanning: false, scanErr: '', busy: false, closed: false, net: null };
  const title = h('h2', { id: 'wifi-title' }), body = h('div', { class: 'modal-body' }), foot = h('div', { class: 'modal-foot' });
  const dock = h('div', { class: 'modal-dock' });     // below what scrolls: the password, in reach however long the list
  const close = h('button', { type: 'button', class: 'icon-btn', title: 'Close', 'aria-label': 'Close', onclick: () => dlg.close() }, icon('x'));
  const dlg = h('dialog', { class: 'modal', 'aria-labelledby': 'wifi-title' }, h('div', { class: 'modal-head' }, title, close), body, dock, foot);
  dlg.oncancel = (e) => { if (d.busy) e.preventDefault(); };          // Escape: not while a switch runs
  dlg.onclose = () => { d.closed = true; dlg.remove(); load().catch(() => {}); };

  const pass = h('input', { type: 'password', id: 'wifi-pass', autocomplete: 'off', spellcheck: 'false', maxlength: '64' });
  const eye = h('button', { type: 'button', class: 'icon-btn', title: 'Show the password', 'aria-label': 'Show the password', 'aria-pressed': 'false' }, icon('eye'));
  eye.onclick = () => { const show = pass.type === 'password'; pass.type = show ? 'text' : 'password'; eye.setAttribute('aria-pressed', String(show)); };
  const passMsg = h('p', { class: 'help' });
  const passField = h('div', { class: 'field wifi-pass' }, h('label', { for: 'wifi-pass' }, 'Password'), h('div', { class: 'pass-wrap' }, pass, eye), passMsg);
  const list = h('div', { class: 'net-list', role: 'list' }), scanInfo = h('span', { class: 'net-count' });
  const rescan = h('button', { type: 'button', class: 'icon-btn', title: 'Scan again', 'aria-label': 'Scan again', onclick: () => scan() }, icon('refresh'));
  const manual = h('input', { type: 'text', id: 'wifi-ssid', maxlength: '32', autocomplete: 'off', spellcheck: 'false', placeholder: 'Network name', 'aria-label': 'Network name' });
  const manualGo = h('button', { type: 'button', class: 'primary' }, 'Next');
  const newAddress = (n) => callout('info', h('p', {}, h('b', {}, 'The Echo will most likely get a new IP address'), ` on ${n || 'the other network'}, and this page cannot follow it there. `,
    'Find the new address in Home Assistant afterwards: on the Echo\'s device page, under ', h('b', {}, 'Web UI address'), '. ',
    act('At the new address this browser needs the action button once more.')));
  let repaint = () => {};
  pass.oninput = () => repaint();
  manual.oninput = () => { manualGo.disabled = !manual.value || enc.encode(manual.value).length > 32; };
  manual.onkeydown = (e) => { if (e.key === 'Enter' && !manualGo.disabled) manualGo.click(); };
  manualGo.onclick = () => confirmView({ ssid: manual.value, hex: hex(enc.encode(manual.value)), sec: null });
  manualGo.disabled = true;

  function paintList() {
    const w = d.w, here = w && w.current && w.current.hex, nets = (w && w.scan && w.scan.networks) || [];
    const rows = nets.map((n) => {
      const no = WIFI_NO[n.sec], cur = n.hex === here;
      return h('button', { type: 'button', role: 'listitem', class: 'net-row' + (cur ? ' here' : '') + (no ? ' no' : ''), disabled: !!no || cur,
        onclick: () => confirmView(n) },
        wifiSig(n.signal),
        h('span', { class: 'grow' }, h('span', { class: 'net-name' }, n.ssid),
          h('span', { class: 'net-sub' }, no || `${n.band === 'both' ? '2.4 and 5' : n.band} GHz${n.sec === 'open' ? ' · open' : ''}`)),
        cur ? h('span', { class: 'net-end ok' }, icon('check'), 'Connected') : n.sec === 'psk' ? h('span', { class: 'net-end', title: 'Needs a password' }, icon('lock')) : null);
    });
    if (!nets.length) rows.push(h('div', { class: 'net-empty' }, d.scanning ? [h('span', { class: 'spin' }), 'Looking for networks…'] : d.scanErr ? '' : 'No networks seen.'));
    // a network that is hidden, or out of reach right now: typed by hand
    rows.push(d.other ? h('div', { class: 'net-row net-form' }, manual, manualGo)
      : h('button', { type: 'button', class: 'net-row net-other', onclick: () => { d.other = true; paintList(); manual.focus(); } },
        h('span', { class: 'wsig' }, icon('plus')), h('span', { class: 'grow' }, h('span', { class: 'net-name' }, 'Other network…'),
          h('span', { class: 'net-sub' }, 'Hidden, or not in reach right now'))));
    list.replaceChildren(...rows);
    scanInfo.replaceChildren(d.scanErr ? h('span', { class: 'f-bad' }, d.scanErr) : nets.length ? String(nets.length) : '');
    rescan.disabled = d.scanning; rescan.classList.toggle('spinning', d.scanning);
  }

  async function scan() {
    if (d.scanning) return;
    d.scanning = true; d.scanErr = ''; paintList();
    try {
      let id = null;
      for (let i = 0; id === null; i++) {          // 409: a request waits, or a switch runs: wait for it
        try { id = (await echo.call('POST', '/api/wifi/scan')).json().id; } catch (e) { if (!/switching|not taken/.test(e.message) || i >= 15) throw e; await sleep(2000); }
      }
      for (let i = 0; i < 20 && !d.closed; i++) {
        await sleep(1500);
        d.w = (await echo.call('GET', '/api/wifi')).json();
        if (d.w.pending && d.w.pending.stale) throw new Error('The Echo\'s system side did not take the request: is it installed with this version (scripts/install-system.sh, or an update)?');
        if (d.w.scan && d.w.scan.id === id) break;
        if (i === 19) throw new Error('No scan came back');
      }
    } catch (e) { d.scanErr = e.message.startsWith('The Echo') || e.message === 'No scan came back' ? e.message : errText(e); }
    d.scanning = false;
    if (!d.closed) paintList();
  }

  // only what is wrong with the password, nothing while it is fine
  const passCheck = () => { const bad = wifiPassProblem(pass.value); passMsg.textContent = bad || ''; passMsg.classList.toggle('f-bad', !!bad); };

  function pickView() {
    d.net = null; repaint = passCheck;
    title.textContent = 'Switch Wi-Fi network';
    body.replaceChildren(
      h('div', { class: 'net-head' }, h('span', { class: 'net-label' }, 'Networks', scanInfo), rescan),
      list);
    dock.replaceChildren(passField);
    foot.replaceChildren(h('button', { type: 'button', onclick: () => dlg.close() }, 'Cancel'));
    repaint(); paintList();
  }

  function confirmView(net) {
    d.net = net;
    const open = net.sec === 'open', go = h('button', { type: 'button', class: 'primary', onclick: () => run(net) }, 'Switch now');
    repaint = () => {
      const bad = wifiPassProblem(pass.value), need = net.sec === 'psk' && !pass.value;
      passMsg.textContent = bad || (need ? 'This network needs its password.' : !pass.value && !net.sec ? 'Without a password the Echo joins it as an open network.' : '');
      passMsg.classList.toggle('f-bad', !!(bad || need));
      go.disabled = !!(bad || need);
    };
    title.textContent = `Switch to ${net.ssid}?`;
    dock.replaceChildren();
    body.replaceChildren(
      newAddress(net.ssid),
      open ? null : passField,
      h('p', { class: 'help' }, 'If the Echo does not get on it within about a minute, it goes back to the network it is on now, and this page tells you why. Once it works, the Echo forgets the networks it knew before.'));
    foot.replaceChildren(h('button', { type: 'button', onclick: pickView }, 'Back'), go);
    repaint();
    if (!open && !pass.value) pass.focus();
  }

  const step = h('div', { class: 'wifi-step' });
  function workView(net) {
    title.textContent = `Switching to ${net.ssid}`;
    close.classList.add('hidden'); dock.replaceChildren();
    body.replaceChildren(step, newAddress(net.ssid));
    foot.replaceChildren(h('span', { class: 'help' }, 'Keep this open: it shows what happened if the Echo comes back here.'));
  }
  const setStep = (text) => step.replaceChildren(h('span', { class: 'spin' }), h('span', {}, text));

  function doneView(kind, net, r) {
    d.busy = false; close.classList.remove('hidden');
    const again = h('button', { type: 'button', onclick: () => { pickView(); scan(); } }, 'Try again');
    const done = h('button', { type: 'button', class: 'primary', onclick: () => dlg.close() }, 'Close');
    if (kind === 'ok') {
      const moved = r.ip && r.ip !== location.hostname, url = `http://${r.ip}:${echoPort()}/`;
      title.textContent = `On ${r.ssid || net.ssid}`;
      body.replaceChildren(callout('ok', h('p', {}, `The Echo is on ${r.ssid || net.ssid} now, at ${r.ip || 'a new address'}.`),
        moved ? h('p', {}, h('a', { href: url }, 'Open its settings page there'), act(' (the action button approves this browser there once more).')) : null,
        r.saved ? null : h('p', {}, 'It could not save the network, though: after a restart it goes back to the one before.')),
        h('p', { class: 'help' }, 'Home Assistant finds it again on its own when it can reach that network; otherwise enter the new address in the ESPHome integration.'));
      foot.replaceChildren(done);
    } else if (kind === 'failed') {
      title.textContent = `Not switched to ${net.ssid}`;
      const why = (WIFI_WHY[r.reason] || (() => 'It did not work.'))(r.ssid || net.ssid);
      body.replaceChildren(callout('bad', h('p', {}, why),
        h('p', {}, r.state === 'interrupted' ? 'The switch was cut short (did the Echo restart?). It is on its saved network.'
          : r.back ? `The Echo is back on ${r.back}.` : 'The Echo is on no network right now; a restart brings it back on its saved one.')));
      foot.replaceChildren(again, done);
    } else if (kind === 'lost') {
      title.textContent = `Most likely on ${net.ssid}`;
      body.replaceChildren(callout('info', h('p', {}, `The Echo has not come back to this address, so it is most likely on ${net.ssid} now, with a new address. `,
        'Find it in Home Assistant: on the Echo\'s device page, under ', h('b', {}, 'Web UI address'), '. ',
        'If Home Assistant cannot reach that network, it shows the Echo as unavailable: enter the new address in the ESPHome integration.')),
        h('p', { class: 'help' }, 'If it could not get on the network, it would have come back here within two minutes.'));
      foot.replaceChildren(done);
    } else {
      title.textContent = 'Not switched';
      body.replaceChildren(callout('bad', h('p', {}, r)));
      foot.replaceChildren(again, done);
    }
  }

  async function run(net) {
    const p = net.sec === 'open' ? '' : pass.value;
    d.busy = true; workView(net); setStep('Asking the Echo…');
    let id;
    for (let i = 0; !id; i++) {                     // 409: a scan still runs or waits (picked while it looked): wait for it
      try {
        id = (await echo.call('POST', '/api/wifi/join', (ctr) => {
          if (!p) return `${net.hex} -`;
          const b = new Uint8Array(64); b.set(enc.encode(p));        // padded: the length of the password stays inside
          return `${net.hex} ${hex(seal(echo.k, ctr, b))}`;
        })).json().id;
      } catch (e) {
        if (!/not taken/.test(e.message) || i >= 15 || d.closed) { doneView('error', net, errText(e).replace(/^Error: /, '')); return; }
        setStep('Waiting for the scan to finish…');
        await sleep(2000);
      }
    }
    setStep(`Waiting for the Echo to start…`);
    // wifi.sh decides within a minute and needs up to 45 s more to get back: an Echo that does not answer here after
    // that is on the new network
    const t0 = Date.now();
    while (Date.now() - t0 < 150000 && !d.closed) {
      await sleep(2000);
      let w;
      try { w = (await echo.call('GET', '/api/wifi')).json(); } catch (e) {
        if (e.message === 'login' || e.message === 'forged') { doneView('error', net, errText(e)); return; }
        setStep(`Joining ${net.ssid}… The Echo does not answer here any more: that is expected once it is on the new network. If it cannot get on it, it comes back here.`);
        continue;
      }
      const r = w.result && w.result.id === id ? w.result : null;
      if (w.pending && w.pending.stale) { doneView('error', net, 'The Echo\'s system side did not take the request: is it installed with this version (scripts/install-system.sh, or an update)?'); return; }
      if (r && r.state !== 'switching') { doneView(r.state === 'ok' ? 'ok' : 'failed', net, r); return; }
      if (r) setStep(`Joining ${net.ssid}…`);
    }
    if (!d.closed) doneView('lost', net);
  }

  document.body.append(dlg);
  dlg.showModal();
  pickView();
  echo.call('GET', '/api/wifi').then((r) => { d.w = r.json(); paintList(); }).catch(() => {}).finally(() => scan());
}

// ---------------------------------------------------------------- the address (wifi.c; root's wifi.sh tries it: issue #191)

// what wifi.c and root take: four numbers 0 to 255, no leading zeros
const ipNum = (s) => {
  const p = String(s).trim().split('.');
  if (p.length !== 4 || p.some((x) => !/^(0|[1-9]\d{0,2})$/.test(x) || +x > 255)) return null;
  return ((+p[0] << 24) | (+p[1] << 16) | (+p[2] << 8) | +p[3]) >>> 0;
};
const unicastIp = (n) => n !== null && (n >>> 24) !== 0 && (n >>> 24) !== 127 && (n >>> 24) < 224;
// a subnet mask as its prefix (255.255.255.0 is 24; "/24" and "24" are taken too); null where it is no home network's
const prefixOf = (s) => {
  const t = String(s).trim().replace(/^\//, '');
  if (/^\d{1,2}$/.test(t)) return +t >= 8 && +t <= 30 ? +t : null;
  const n = ipNum(t); if (n === null) return null;
  const p = 32 - Math.log2(((~n) >>> 0) + 1);
  return Number.isInteger(p) && p >= 8 && p <= 30 ? p : null;
};
const maskOf = (p) => { const m = (0xffffffff << (32 - p)) >>> 0; return [24, 16, 8, 0].map((x) => (m >>> x) & 255).join('.'); };
// what is wrong with a fixed address, in wifi.c's words (it checks again, and root after it); null when nothing is
function addrProblem(f) {
  const ip = ipNum(f.ip), pre = prefixOf(f.mask), gw = ipNum(f.gw), d1 = ipNum(f.dns1), d2 = f.dns2 ? ipNum(f.dns2) : undefined;
  if (!unicastIp(ip)) return 'The address is not one a device can have (four numbers 0 to 255, as 192.168.1.50).';
  if (pre === null) return 'The subnet mask is not one of a home network (255.0.0.0 to 255.255.255.252).';
  if (!unicastIp(gw)) return 'The router\'s address is not one a device can have.';
  if (!unicastIp(d1) || (d2 !== undefined && !unicastIp(d2))) return 'A DNS server\'s address is not one a device can have.';
  const m = (0xffffffff << (32 - pre)) >>> 0, host = (~m) >>> 0, hi = (ip & host) >>> 0, hg = (gw & host) >>> 0;
  if (((ip & m) >>> 0) !== ((gw & m) >>> 0)) return 'The router is not in the Echo\'s network: with that subnet mask the two addresses must begin alike.';
  if (ip === gw) return 'That is the router\'s own address.';
  if (!hi || hi === host) return 'That address is the network\'s own (the first or the last of it): no device can have it.';
  if (!hg || hg === host) return 'The router\'s address is the network\'s own (the first or the last of it).';
  return null;
}
// why root went back (wifi.sh address()), for a fixed address and for DHCP
const ADDR_WHY = {
  offline: () => 'The Echo is on no Wi-Fi network right now.',
  inuse: (f) => `Another device answers at ${f.ip} already. Pick an address nobody has: one outside the range your router hands out.`,
  noaddress: (f) => f ? `The Echo could not take ${f.ip}.` : 'No address came from the router (DHCP).',
  nogateway: (f) => f ? `On ${f.ip}, the router at ${f.gw} did not answer: is that its address, and is the subnet mask right?` : 'The Echo got an address, but the router did not answer.',
  unreached: (f) => `Nothing reached the Echo at ${f.ip} within two minutes: neither this page nor Home Assistant.`,
  bad: () => 'The Echo did not take the settings.',
};

// ---------------------------------------------------------------- the clock (sntp.c, discussion #268)

// What does not work while nobody set the Echo's clock: a Dot has no battery for it, so it starts at 1970 after every
// power cut, and only Home Assistant (over ESPHome) or, where the owner switched it on, an NTP server sets it
const CLOCK_LOSES = ['Online updates, the plugin index and Download from Amazon: every certificate looks "not yet valid"',
  'Replies, announcements and media from https:// addresses, and Music Assistant over https:// or wss://',
  'The log\'s times: seconds since start in place of the date'];

function clockCallout(c) {
  const server = c.server || c.default;
  // Home Assistant connected without having given the Echo its key: its time does not count (proto_esphome.c ask_time:
  // the clock decides which certificates are taken, so only the keyed link may move it)
  const k = state && state.ha_key, linked = !((state && state.warnings) || []).some((t) => /Home Assistant is not connected/.test(t));
  const why = k && k.refused ? 'Home Assistant is connected, but its time sets the clock only over the encrypted link, and this Home Assistant is too old to give the Echo its encryption key (see above). '
    : k && k.keyed === 0 && linked ? 'Home Assistant is connected, but its time sets the clock only over the encrypted link, and it has not given the Echo its encryption key yet. '
    : 'It has no battery for its clock and gets the time from Home Assistant, which has not given it since the Echo started (over Wyoming it never does). ';
  return h('div', { class: 'callout bad big' }, icon('warn'), h('div', { class: 'grow' },
    h('p', {}, h('b', {}, 'This Echo does not know the time.')),
    h('p', {}, !c.on ? why
      : c.state === 'failed' ? ['Time from the internet is on, but ', h('code', {}, server), ' gave none: ', h('code', {}, c.error), '. ']
      : ['Time from the internet is on: asking ', h('code', {}, server), '. '],
      'Until it has the time, these do not work:'),
    h('ul', {}, CLOCK_LOSES.map((t) => h('li', {}, t))),
    h('p', {}, h('a', { href: '#/system/internet_time' }, c.on ? 'Time from the internet' : 'Turn on time from the internet'),
      c.on ? [' · ', h('a', { href: '#/system/time-server' }, 'Time server')] : null)));
}

// Home Assistant before 2026.8 gives an ESPHome device its key over the plaintext link (anyone on the network could
// read it); the Echo takes it only over an encrypted one, as Home Assistant 2026.8 and later send it (issue #310)
function keyCallout() {
  return h('div', { class: 'callout' }, icon('warn'), h('div', { class: 'grow' },
    h('p', {}, h('b', {}, 'Home Assistant could not give this Echo its encryption key.')),
    h('p', {}, 'Home Assistant older than 2026.8 sends the key unencrypted, where anyone on the network could read it, and the Echo refuses it that way. ',
      'Voice works, but the link stays unencrypted and Home Assistant\'s time does not set the Echo\'s clock (online updates, the plugin index and Download from Amazon need that clock). ',
      'Plugins\' switches and actions and Music Assistant\'s pairing token wait for the key too.'),
    h('p', {}, 'Update Home Assistant to 2026.8 or later: it gives the key by itself at its next connection. Or set a key by hand over adb, as the user guide\'s "The encryption key" says. ',
      'Until then ', h('a', { href: '#/system/internet_time' }, 'Time from the internet'), ' can set the clock.')));
}

let timeCtl;            // paints the Time card's rows (renderSystem)
const timePaints = [];
function clockRow() {
  const now = h('div', { class: 'row-val' });
  timePaints.push(() => {
    const c = state.clock || {};
    now.replaceChildren(...(c.from === 'ha' ? ['Set by Home Assistant'] : c.from === 'ntp' ? ['Set from the internet', h('span', { class: 'row-val-sub' }, c.server || c.default)]
      : [h('span', { class: 'badge bad' }, 'Not set'), h('span', { class: 'row-val-sub' }, 'Nothing has given it the time since it started')]));
  });
  timeCtl = { paint: () => timePaints.forEach((f) => f()) };
  return infoRow('Clock', 'Who set this Echo\'s time', 'A Dot has no battery for its clock: after a power cut it starts at 1970 until something sets it. Home Assistant does, over the ESPHome link; where Time from the internet is on, an NTP server does while Home Assistant has not.', null, null, now);
}

function timeServerRow() {
  const val = h('div', { class: 'row-val' });
  timePaints.push(() => { const c = state.clock || {}; val.replaceChildren(c.server ? c.server : `${c.default || 'pool.ntp.org'} (the default)`); });
  return infoRow('Time server', 'Where Time from the internet asks', 'The NTP server the Echo asks when Time from the internet is on: pool.ntp.org by default, the public NTP pool. On a network kept off the internet, name your router or another NTP server on it (a host name or an IPv4 address). In the settings file and Compare & copy, with the switch.',
    h('button', { onclick: timeServerDialog }, icon('pen'), 'Change…'), null, val);
}

function timeServerDialog() {
  const c = state.clock || {};
  const m = modal('Time server', 'time-server');
  const i = h('input', { type: 'text', id: 'ntp-server', value: c.server || '', placeholder: c.default || 'pool.ntp.org', autocomplete: 'off', spellcheck: 'false', maxlength: '253' });
  const msg = h('p', { class: 'help ask-msg' });
  m.body.append(h('p', { class: 'help' }, 'A host name or an IPv4 address. Empty: the default, ', h('code', {}, c.default || 'pool.ntp.org'), '.'),
    h('div', { class: 'field' }, h('label', { for: 'ntp-server' }, 'Server'), i), msg);
  const save = h('button', { class: 'primary', onclick: async () => {
    msg.textContent = '';
    try {
      const r = (await echo.call('POST', '/api/time', `server ${i.value.trim()}`)).json();
      if (r.time !== 'saved') { msg.textContent = `Not saved: ${r.why || 'refused'}`; return; }
      m.dlg.close(); toast('Saved'); await load();
    } catch (e) { msg.textContent = errText(e); }
  } }, 'Save');
  m.foot.append(h('button', { type: 'button', onclick: () => m.dlg.close() }, 'Cancel'), save);
  m.show(); i.focus();
}

let addrCtl;
function addressRow() {
  const now = h('div', { class: 'row-val' }), btn = h('button', { onclick: addressDialog }, icon('pen'), 'Change…');
  addrCtl = { paint: () => {
    const w = state.wifi;
    btn.disabled = !w;
    now.replaceChildren(...(w ? [w.fixed ? 'Fixed' : 'Automatic (DHCP)', h('span', { class: 'row-val-sub' }, w.ip || location.hostname)]
      : [h('span', { class: 'row-val-sub' }, 'Shows once the Echo has looked for networks')]));
  } };
  return infoRow('Network address', 'From your router, or one you fix', 'Automatic: your router hands the Echo its address (DHCP), as it does for most devices; a reservation in the router keeps it the same. Fixed: the Echo takes the address you give it on this Wi-Fi network, without asking the router. Pick one outside the range the router hands out, or two devices may end up with the same address. A new address is tried first: the Echo keeps it only once this page or Home Assistant reaches it there within two minutes, and goes back to what it had otherwise. A fixed address belongs to its network: a switch to another one goes back to automatic.',
    btn, null, now);
}

// The dialog: automatic or fixed (filled in with what the Echo has now), then the change, followed from here: at the
// old address while it answers, at the new one once it does there (the same browser key, so signed calls work there;
// asking there is also what tells the Echo it was reached).
function addressDialog() {
  const m = modal('Network address', 'address');
  const d = { w: null, fixed: false, busy: false, closed: false };
  m.dlg.oncancel = (e) => { if (d.busy) e.preventDefault(); };
  m.onclose = () => { d.closed = true; load().catch(() => {}); };
  const field = (id, label, ph) => {
    const i = h('input', { type: 'text', id, inputmode: 'decimal', autocomplete: 'off', spellcheck: 'false', maxlength: '15', placeholder: ph || '' });
    i.oninput = () => paint();
    return { i, el: h('div', { class: 'field' }, h('label', { for: id }, label), i) };
  };
  const F = { ip: field('addr-ip', 'Address', '192.168.1.50'), mask: field('addr-mask', 'Subnet mask', '255.255.255.0'),
    gw: field('addr-gw', 'Router (gateway)', '192.168.1.1'), dns1: field('addr-dns1', 'DNS server', '192.168.1.1'), dns2: field('addr-dns2', 'Second DNS server', 'Optional') };
  const vals = () => Object.fromEntries(Object.entries(F).map(([k, f]) => [k, f.i.value.trim()]));
  const msg = h('p', { class: 'help ask-msg' });
  const seg = ['Automatic (DHCP)', 'Fixed'].map((t, i) => h('button', { type: 'button', onclick: () => { d.fixed = !!i; paint(); if (i) F.ip.i.focus(); } }, t));
  const save = h('button', { type: 'button', class: 'primary', onclick: () => run() }, 'Save');
  const pool = (
    callout('info', h('p', {}, 'Pick an address outside the range your router hands out (its DHCP pool, in the router\'s settings), or two devices may end up with the same one. The other fields are what the Echo has now: they rarely need a change.')));
  const segBox = h('div', { class: 'seg', role: 'group', 'aria-label': 'Network address' }, seg);
  const toAuto = h('p', { class: 'help', style: 'margin:0' }, 'The router hands the Echo its address again: it may be another one than now.');
  const intro = h('p', { class: 'help', style: 'margin:0' }, 'The Echo tries a new address first and keeps it only once this page or Home Assistant reaches it there; if nothing does within two minutes, it goes back to what it has now by itself.');
  function paint() {
    const a = (d.w && d.w.address) || { mode: 'auto' }, here = a.mode === 'fixed' && a.here;
    seg.forEach((b, i) => { const on = i === +d.fixed; b.classList.toggle('on', on); b.setAttribute('aria-pressed', String(on)); });
    const v = vals(), bad = d.fixed ? addrProblem(v) : null;
    const same = d.fixed ? here && v.ip === a.ip && prefixOf(v.mask) === a.prefix && v.gw === a.gateway && v.dns1 === a.dns[0] && (v.dns2 || undefined) === a.dns[1] : !here;
    msg.textContent = d.fixed && Object.values(v).slice(0, 4).every(Boolean) ? bad || '' : '';
    msg.classList.toggle('f-bad', !!bad);
    save.disabled = !d.w || !!bad || same || (d.fixed && !Object.values(v).slice(0, 4).every(Boolean));
    form.replaceChildren(...[intro, segBox, ...(d.fixed ? [...Object.values(F).map((f) => f.el), msg, pool] : [here ? toAuto : null, msg])].filter(Boolean));
  }
  const form = h('div', { style: 'display:grid;gap:14px' });
  m.body.append(form);
  m.foot.append(h('button', { type: 'button', onclick: () => m.dlg.close() }, 'Cancel'), save);
  echo.call('GET', '/api/wifi').then((r) => {
    d.w = r.json();
    const a = d.w.address || {}, c = d.w.current || {}, fx = a.mode === 'fixed' && a.here;
    d.fixed = fx;
    F.ip.i.value = fx ? a.ip : c.ip || ''; F.mask.i.value = fx ? maskOf(a.prefix) : c.netmask || '';
    F.gw.i.value = fx ? a.gateway : c.gateway || ''; F.dns1.i.value = (fx ? a.dns[0] : (c.dns || [])[0]) || c.gateway || '';
    F.dns2.i.value = (fx ? a.dns[1] : (c.dns || [])[1]) || '';
    paint();
  }).catch((e) => { msg.textContent = errText(e); });
  paint();
  m.show();

  const step = h('div', { class: 'wifi-step' }), setStep = (t) => step.replaceChildren(h('span', { class: 'spin' }), h('span', {}, t));
  function done(kind, r, f) {
    d.busy = false; m.head.querySelector('.icon-btn').classList.remove('hidden');
    const close = h('button', { type: 'button', class: 'primary', onclick: () => m.dlg.close() }, 'Close');
    const link = (ip) => ip && ip !== location.hostname ? h('p', {}, h('a', { href: `http://${ip}:${echoPort()}/` }, 'Open its settings page there'), act(' (the action button approves this browser there once more).')) : null;
    if (kind === 'ok') {
      m.body.replaceChildren(callout('ok', h('p', {}, f ? `The Echo keeps ${f.ip} on this network now.` : `The Echo takes its address from the router again${r.ip ? `: ${r.ip} now` : ''}.`), link(f ? f.ip : r.ip)),
        h('p', { class: 'help' }, 'Home Assistant finds it at a new address by itself: the Echo announces it on the network.'));
    } else if (kind === 'failed') {
      const why = (ADDR_WHY[r.reason] || (() => r.state === 'interrupted' ? 'It was cut short (did the Echo restart?).' : 'It did not work.'))(f);
      m.body.replaceChildren(...[callout('bad', h('p', {}, why), h('p', {}, r.ip ? `The Echo is back on ${r.ip}, as before.` : 'The Echo went back to what it had before.')), link(r.ip)].filter(Boolean));
    } else if (kind === 'lost') {
      m.body.replaceChildren(callout('info', h('p', {}, f ? `The Echo has not answered here nor at ${f.ip} for a while. `
        : 'The Echo has most likely taken another address from your router, and this page cannot follow it there. ',
        'Find its address in Home Assistant: on the Echo\'s device page, under ', h('b', {}, 'Web UI address'), '.')));
    } else m.body.replaceChildren(callout('bad', h('p', {}, r)));
    m.foot.replaceChildren(close);
  }
  // the Echo at ip, if it is this one there: the answer to GET /api/wifi, else null
  async function at(ip) {
    try {
      const base = baseOf(ip), hello = await (await fetch(base + '/api/hello', { cache: 'no-store', signal: within(3000) })).json();
      if (hello.pub !== echo.hello.pub) return null;                // another device there: not this Echo
      return (await new Echo(base, hello).call('GET', '/api/wifi', '', within(3000))).json();
    } catch (e) { return null; }
  }
  // Where DHCP put it: the other Echos of its network hear its beacons (every 20 to 40 s) from the new address and
  // list it in their hello
  async function found() {
    for (const ip of knownIps()) {
      if (ip === location.hostname) continue;
      try {
        const hello = await (await fetch(baseOf(ip) + '/api/hello', { cache: 'no-store', signal: within(3000) })).json();
        const me = (hello.members || []).find((x) => x.node === echo.hello.node);
        if (me && me.ip && me.ip !== location.hostname) return me.ip;
      } catch (e) { /* that one is away */ }
    }
    return null;
  }
  // the Echo, here or at its new address: the answer to GET /api/wifi, or null where it answers nowhere
  async function look(f) {
    try { return (await echo.call('GET', '/api/wifi', '', within(3000))).json(); } catch (e) { if (e.message === 'forged') throw e; }
    if (f) return f.ip === location.hostname ? null : at(f.ip);
    d.moved = d.moved || await found();
    return d.moved ? at(d.moved) : null;
  }
  async function run() {
    const v = vals(), f = d.fixed ? { ...v, prefix: prefixOf(v.mask) } : null;
    d.busy = true; m.head.querySelector('.icon-btn').classList.add('hidden');
    m.body.replaceChildren(step);
    m.foot.replaceChildren(h('span', { class: 'help' }, 'Keep this open: the Echo keeps a new address only once something reaches it there, and this page asks there.'));
    setStep('Asking the Echo…');
    let id;
    try { id = (await echo.call('POST', '/api/wifi/address', f ? `fixed ${f.ip} ${f.prefix} ${f.gw} ${f.dns1} ${f.dns2 || '-'}` : 'auto')).json().id; }
    catch (e) { done('error', errText(e).replace(/^Error: /, '')); return; }
    // wifi.sh: 30 s for the address and the router, 2 min to be reached, 45 s back
    const t0 = Date.now();
    let quiet = 0;
    while (Date.now() - t0 < 240000 && !d.closed) {
      await sleep(2000);
      let w;
      try { w = await look(f); } catch (e) { done('error', errText(e)); return; }
      const r = w && w.address_result && w.address_result.id === id ? w.address_result : null;
      if (!w) { if (++quiet > 3) setStep('The Echo does not answer right now: it is changing its address.'); continue; }
      quiet = 0;
      if (!r || r.state === 'applying') setStep(f ? `Setting ${f.ip}…` : 'Asking the router for an address…');
      else if (r.state === 'waiting') setStep(`On ${f.ip} now: waiting for this page or Home Assistant to reach it there…`);
      else { done(r.state === 'ok' ? 'ok' : 'failed', r, f); return; }
    }
    if (!d.closed) done('lost', null, f);
  }
}

function mediaCaRow() {
  const file = h('input', { type: 'file', accept: '.pem,.crt', class: 'hidden' });
  const status = h('p', { class: 'help', style: 'overflow-wrap:anywhere' }, 'Reading…');
  const pick = h('button', { disabled: true, onclick: () => file.click() }, 'Import…');
  const remove = h('button', { disabled: true, class: 'danger' }, 'Remove…');
  const path = '/api/media-ca';
  let origin = '';
  function show(ca) {
    const host = ca.host.includes(':') ? `[${ca.host}]` : ca.host;
    origin = host ? `https://${host}:${ca.port}` : '';
    status.textContent = origin ? `${origin} · SHA-256: ${ca.sha256}` : 'Using the system authorities.';
    pick.textContent = origin ? 'Replace…' : 'Import…';
    remove.disabled = !origin;
  }
  async function change(action) {
    const disabled = remove.disabled;
    pick.disabled = remove.disabled = true;
    try {
      const body = await action();
      if (body) { show((await echo.call('POST', path, body)).json()); return; }
    } catch (e) { toast(errText(e)); }
    finally { pick.disabled = false; file.value = ''; }
    remove.disabled = disabled;
  }
  file.onchange = () => change(async () => {
    const f = file.files[0]; if (!f) return;
    if (f.size > 16384) throw new Error('Choose a single PEM file under 16 KiB.');
    // The page is plain HTTP: a private key never leaves the browser, not even for the preview. Of the rest only the
    // certificate is sent, without the text that openssl and easy-rsa put before it.
    const text = await f.text(), begins = text.match(/-----BEGIN [^-]*-----/g) || [];
    if (begins.some((b) => /PRIVATE KEY/.test(b))) throw new Error('This file has a private key in it. Choose the CA\'s public certificate alone.');
    if (begins.filter((b) => /CERTIFICATE/.test(b)).length > 1) throw new Error('This file has more than one certificate in it. Choose the CA\'s alone.');
    const pem = (text.match(/-----BEGIN CERTIFICATE-----\r?\n[A-Za-z0-9+/=\r\n]+\r?\n-----END CERTIFICATE-----/) || [])[0];
    if (!pem) throw new Error('Choose a CA certificate in PEM format (it begins with -----BEGIN CERTIFICATE-----).');
    const address = await ask({ title: 'Home Assistant media', input: { label: 'HTTPS address including the port', value: origin || 'https://', max: 270 },
      check: (v) => {
        try { if (/^https:\/\/(?:[a-z0-9.-]+|\[[a-f0-9:]+\])(?::\d+)?\/?$/i.test(v) && new URL(v).port !== '0') return null; } catch (e) { /* invalid URL */ }
        return 'Enter the HTTPS address without a path, user or password.';
      } });
    if (!address) return;
    const u = new URL(address);
    const body = `${u.hostname.replace(/^\[|\]$/g, '')}\n${u.port || '443'}\n${pem}\n`;
    if (enc.encode(body).length > 16384) throw new Error('The address and certificate together exceed 16 KiB.');
    const ca = (await echo.call('POST', path + '/check', body)).json();
    return await ask({ title: `Trust this CA for ${u.origin}?`, ok: 'Trust for media',
      body: ['Check this SHA-256 fingerprint against the one from your CA. This replaces any previous media CA.',
        h('code', { style: 'overflow-wrap:anywhere' }, ca.sha256)] }) ? body : null;
  });
  remove.onclick = () => change(async () => await ask({ title: 'Remove the local CA?', danger: true, ok: 'Remove',
    body: 'New media requests will use the usual HTTPS settings again.' }) ? 'remove' : null);
  echo.call('GET', path).then((r) => show(r.json())).catch((e) => {
    status.textContent = errText(e); remove.disabled = false;
  }).finally(() => { pick.disabled = false; });
  return infoRow('Home Assistant media CA', 'One HTTPS address for replies, announcements and playback',
    'For a Home Assistant whose certificate your own authority (CA) signed. The Echo always checks this address against the imported authority. Keep Check HTTPS certificates on for other servers. This CA stays on this Echo and is left out of settings exports.',
    [pick, remove, file], h('div', { class: 'row-x' }, status));
}

function buildSystem(el, list) {
  timePaints.length = 0;
  const file = h('input', { type: 'file', accept: '.conf,.txt,text/plain', class: 'hidden' });
  importMsg = h('pre', { class: 'help import-msg' });
  file.onchange = async () => {
    const f = file.files[0]; if (!f) return;
    try {
      const r = await (await echo.call('POST', '/api/set', await f.text())).json();
      importMsg.textContent = `${r.applied} setting${r.applied === 1 ? '' : 's'} applied.` + (r.errors ? `\nNot applied:\n${r.errors}` : '');
      await load();
    } catch (e) { toast(errText(e)); }
    file.value = '';
  };
  adbBox = h('div', { class: 'btns' });
  clientsBox = h('div');
  sourcesBox = h('div');
  const named = (id, row) => { row.id = id; return row; };
  el.append(flow([
    titled('This Echo', nameRow(), named('note', noteRow()), state.wifi !== undefined ? named('wifi', wifiRow()) : null,
      state.wifi !== undefined ? named('address', addressRow()) : null,
      list.filter((s) => s.group === 'System' && (!s.name.startsWith('kiosk_') || state.kiosk_app) && s.name !== 'internet_time').map(settingRow)),
    titled('Time', named('clock', clockRow()), list.filter((s) => s.name === 'internet_time').map(settingRow), named('time-server', timeServerRow())),
    titled('Home Assistant media', named('media-ca', mediaCaRow())),
    titled('Where software comes from', named('sources', sourcesBox)),
    titled('When something is wrong', named('log', logRow()),
      named('debug', infoRow('Debug access', 'A root shell over Wi-Fi for 30 minutes', act('Opens adb over Wi-Fi for 30 minutes: a root shell on this Echo for anyone on your network while it is open. Only for troubleshooting. Opening needs a press of the action button, even from an approved browser.'), adbBox)),
      named('restart', infoRow('Restart', 'Back in about a minute, nothing is forgotten', HELP.restart.help, h('button', { onclick: restartEcho }, 'Restart…'))),
      named('factory-reset', infoRow('Factory reset', 'Forgets everything this Echo was told', ('Forgets everything this Echo was told: settings, name, Home Assistant\'s key, approved browsers, Bluetooth pairings, and its Wi-Fi networks. It then waits to be set up again, like after the install: the Home Assistant app finds it over Bluetooth. The same as holding the action button for 10 seconds.'.replace(echo.hello.action === 'volume_keys' ? / The same as holding.*$/ : /^$/, '')),
        h('button', { class: 'danger', onclick: factoryReset }, 'Factory reset…')))),
    titled('What the log keeps', named('log-detail', logDetailRow()), list.filter((s) => s.group === 'Log').map(settingRow)),
    titled('Backup', named('settings-file', infoRow('Settings file', 'All settings as a text file', ['All settings except what belongs to this one Echo (its name, keys, pairings), as a text file. Import it on another Echo, keep it as a backup, or give it to ', h('code', {}, 'scripts/setup.sh --preset'), ' so the next Echo you install starts with these settings.'],
      [h('button', { onclick: exportFile }, icon('down'), 'Export'), h('button', { onclick: () => file.click() }, icon('up'), 'Import…'), file], h('div', { class: 'row-x' }, importMsg)))),
    h('div', { class: 'card', id: 'browsers' },
      infoRow('Approved browsers', 'Browsers that may change settings on this Echo', null, null),
      h('div', { class: 'clients' }, clientsBox))]));
}

// ---------------------------------------------------------------- Sources (sources.c, issue #175)

// Where online updates and plugins come from: the project's (the default) or a server of the owner's, with a key of
// the owner's beside the project's or no signature check (each of those two only with the action button: web.c W_SOURCE)
const SRC_NAME = { updates: 'Updates', plugins: 'Plugin index' };
const SRC_SUB = { updates: 'Where online updates come from', plugins: 'Where plugins are browsed and installed from' };
const SRC_HELP = {
  updates: 'The server online updates look at: the project\'s releases on GitHub (the default), or a repository of your own on GitHub, Forgejo or Gitea, given as https://<server>/<owner>/<repository>. For example a mirror on your network for an Echo kept off the internet, or a fork\'s own releases. Its bundles are still checked against the project\'s release key and your update key, so a server alone changes nothing of what may be installed. Many Echos cannot check certificates of newer authorities (Let\'s Encrypt among them), so a server on your own network may have to be plain http://: the signature is what counts. For a server of your own you can also name a signing key of yours, trusted beside the project\'s, or switch the signature check off. Either needs the action button, and the page warns in red on every page while it stands: whoever holds that key (with no check: whoever controls the server, or the network on the way to it) can install anything on this Echo, as root.',
  plugins: 'The site plugins are browsed and installed from: the project\'s plugin index (the default), or one of your own, laid out as the index\'s own tool builds it (index.json, revoked.json, packages/). Its lists still count only under the project\'s index key, so a mirror changes nothing of what is trusted. For a site of your own you can also name a signing key of yours, trusted beside the project\'s, or switch the signature check off. Either needs the action button, and the page warns in red while it stands: what that site lists as official is taken as official here, and what it withdraws (or does not) is what is withdrawn. Plugins still run in their sandbox, and every install still takes the action button. A change restarts the satellite (a few seconds) and forgets what was kept of the index before.',
};
// the dialog's own short words (the row's ⓘ has SRC_HELP)
const SRC_INTRO = {
  updates: 'A repository on GitHub, Forgejo or Gitea: https://<server>/<owner>/<repository>. Its releases are still checked against the project\'s release key and your update key. On your own network it may have to be plain http://: many Echos do not know newer certificate authorities.',
  plugins: 'A site laid out as the plugin index\'s own tool builds it. Its lists still count only under the project\'s index key. A change restarts the satellite.',
};
const srcKeyMark = (k) => k ? `${k.slice(0, 8)} ${k.slice(8, 16)}…` : '';

function sourcesCallout(src) {
  const red = src.level >= 2, lines = [];
  for (const w of ['updates', 'plugins']) {
    const o = src[w]; if (!o || !o.url) continue;
    const what = w === 'updates' ? 'Updates come from' : 'Plugins come from';
    lines.push(h('p', {}, `${what} `, h('code', {}, o.url),
      o.unchecked ? h('b', {}, ' with NO signature check') : o.key ? [' with your own signing key ', h('code', {}, srcKeyMark(o.key)), ' trusted beside the project\'s'] : ', checked against the project\'s keys', '.'));
  }
  lines.push(h('p', {}, red
    ? (src.updates && src.updates.unchecked ? 'Whoever controls that update server, or the network on the way to it, can install anything on this Echo, as root. '
      : src.updates && src.updates.key ? 'Whoever holds that update key can install anything on this Echo, as root. ' : '')
      + (src.plugins && (src.plugins.unchecked || src.plugins.key) ? 'The plugin index of your own decides which plugins count as official and which are withdrawn. ' : '')
      + 'Only if you meant this: '
    : 'Not the project\'s own server. ', h('a', { href: '#/system/sources' }, 'Where software comes from')));
  return h('div', { class: 'callout' + (red ? ' bad' : '') }, icon('warn'), h('div', { class: 'grow' }, ...lines));
}

function sourceRows() {
  const s = state.sources;
  return ['updates', 'plugins'].map((w) => {
    const o = s[w] || {}, badges = [];
    if (o.unchecked) badges.push(h('span', { class: 'badge bad' }, 'No signature check'));
    else if (o.key) badges.push(h('span', { class: 'badge bad', title: o.key }, `Your key ${srcKeyMark(o.key)}`));
    else if (o.url) badges.push(h('span', { class: 'badge warn' }, 'Your server'));
    // root holds the key the page named (main.sh takes it within seconds; an older main.sh never: update first)
    if (w === 'updates' && (o.key || o.unchecked) && o.root !== 'held') badges.push(h('span', { class: 'badge', title: 'Root takes it within seconds. If this stays, the installed copy\'s root script is older than hassmic: an update pushed from the PC brings it' }, 'Root has not taken the key yet'));
    const val = h('div', { class: 'row-val' }, h('span', {}, o.url || `The project's (${o.default || 'default'})`), ...badges);
    return infoRow(SRC_NAME[w], SRC_SUB[w], SRC_HELP[w], h('button', { onclick: () => sourceDialog(w) }, 'Change…'), null, val);
  });
}

// The dialog for one source: the server, a key of the owner's, no check.  A choice that trusts more asks first, then
// waits for the action button (as adb does: the page polls until the Echo no longer holds it)
function sourceDialog(w) {
  const o = (state.sources || {})[w] || {};
  const m = modal(`${SRC_NAME[w]}: where from`, 'sources');
  const url = h('input', { type: 'text', id: 'src-url', value: o.url || '', placeholder: o.default || '', autocomplete: 'off', spellcheck: 'false' });
  const key = h('input', { type: 'text', id: 'src-key', value: o.key || '', placeholder: '64 hex digits; empty: the project\'s key only', autocomplete: 'off', spellcheck: 'false', maxlength: '64' });
  const off = h('input', { type: 'checkbox', id: 'src-off', role: 'switch' }); off.checked = !!o.unchecked;
  const msg = h('p', { class: 'help ask-msg' });
  const risk = h('div');
  const paint = () => {
    const custom = !!url.value.trim();
    key.disabled = off.disabled = !custom; if (!custom) { key.value = ''; off.checked = false; }
    key.disabled = key.disabled || off.checked;
    const red = custom && (off.checked || key.value.trim());
    risk.replaceChildren(...!red ? [] : [h('div', { class: 'callout bad' }, icon('warn'), h('p', {}, off.checked
      ? (w === 'updates' ? 'No signature check: whatever that server (or anyone on the network on the way to it) hands out is installed on this Echo, as root.' : 'No signature check: whatever that site (or anyone on the way to it) lists is taken, official plugins and withdrawals included.')
      : (w === 'updates' ? 'Whoever holds that key can install anything on this Echo, as root.' : 'Plugins that key lists as official are official here.')))]);
  };
  url.oninput = key.oninput = off.onchange = () => { msg.textContent = ''; paint(); };
  paint();
  const send = async (body) => {
    msg.textContent = '';
    try {
      const r = (await echo.call('POST', '/api/sources', body)).json();
      if (r.sources === 'refused') { msg.textContent = r.why || 'Refused'; return; }
      if (r.sources === 'busy') { msg.textContent = `Not asked: ${WAIT_KIND[r.holds] || 'something else'} waits for the action button first. Try again when it is done.`; return; }
      m.dlg.close();
      if (r.sources === 'applied') {
        toast(r.why ? `Saved: ${r.why}` : w === 'plugins' ? 'Saved. The satellite restarts to read the new plugin index' : 'Saved');
        await load(); return;
      }
      toast(act('Press the action button on the Echo'));
      for (let i = 0; i < 65; i++) {
        await new Promise((res) => setTimeout(res, 1000));
        await load();
        const b = state.button || {};
        if (!(b.holds === 'sources' && b.mine)) break;
      }
      // in force only where the Echo now says what this dialog asked for (a key it had before is not this one)
      const now = (state.sources || {})[w] || {}, k = body.match(new RegExp(`^${w}_key=(.*)$`, 'm'))[1], x = /_unchecked=1/.test(body);
      toast(now.url === body.match(new RegExp(`^${w}_url=(.*)$`, 'm'))[1].replace(/\/*$/, w === 'updates' ? '' : '/') && !!now.unchecked === x && (x || now.key === k)
        ? 'In force: the Echo trusts it now' : 'Not in force: the action button was not pressed in time, or something else changed it');
    } catch (e) { toast(errText(e)); }
  };
  const save = h('button', { type: 'button', class: 'primary' }, 'Save');
  save.onclick = async () => {
    const u = url.value.trim(), k = key.disabled ? '' : key.value.trim().toLowerCase(), x = !off.disabled && off.checked;
    if ((k || x) && !await ask({ title: x ? 'Switch the signature check off?' : 'Trust your own key?', ok: x ? 'Switch it off' : 'Trust it', danger: true, body: [
      x ? (w === 'updates' ? 'Whatever that server hands out is installed as root, unchecked: the server, and anyone who can change what reaches the Echo on the way (on plain http:// anyone on the network), can take the Echo over.' : 'Whatever that site lists is taken unchecked: which plugins count as official, and what is withdrawn.')
        : (w === 'updates' ? 'Bundles signed with that key are installed as root, beside the project\'s. Whoever holds the key can take the Echo over.' : 'Lists signed with that key count beside the project\'s index: what it lists as official is official here.'),
      act('It also takes a press of the action button, and every page of this Echo warns in red for as long as it stands.')] })) return;
    send(`${w}_url=${u}\n${w}_key=${k}\n${w}_unchecked=${x ? 1 : 0}\n`);
  };
  const back = h('button', { type: 'button', onclick: () => send(`${w}_url=\n${w}_key=\n${w}_unchecked=0\n`) }, 'The project\'s');
  if (!o.url) back.disabled = true;
  m.body.append(h('div', { style: 'display:grid;gap:14px' },
    h('p', { class: 'help', style: 'margin:0' }, SRC_INTRO[w]),
    h('div', { class: 'field' }, h('label', { for: 'src-url' }, w === 'updates' ? 'Repository (empty: the project\'s)' : 'Site (empty: the project\'s)'), url),
    h('p', { class: 'help', style: 'margin:0' }, act('Only for a server of your own, and only with a press of the action button:')),
    h('div', { class: 'field' }, h('label', { for: 'src-key' }, 'Your signing key (public, 64 hex digits)'), key),
    h('div', { class: 'field' }, h('label', { for: 'src-off' }, 'No signature check'), h('label', { class: 'switch' }, off, h('span'))),
    risk, msg));
  m.foot.append(back, h('button', { type: 'button', onclick: () => m.dlg.close() }, 'Cancel'), save);
  m.show();
}

// Restart (main.c core_reboot): root reboots the Echo, as a power cycle does; this page is back once it is up again
async function restartEcho() {
  if (!await ask({ title: 'Restart?', ok: 'Restart', body: [
    `${echo.hello.name} restarts and is gone for about a minute. Nothing is forgotten.`] })) return;
  try { await echo.call('POST', '/api/reboot', 'reboot'); toast(`${echo.hello.name} is restarting: back in about a minute`); }
  catch (e) { toast(errText(e)); }
}

// Factory reset (main.c core_reset): root wipes state/ and the Wi-Fi networks, the Echo leaves the network
async function factoryReset() {
  if (!await ask({ title: 'Factory reset?', ok: 'Reset', danger: true, body: [
    `${echo.hello.name} forgets its settings, its note, Home Assistant's key, its plugins, your own sounds and light ring designs, the browsers approved here, its Bluetooth pairings and its Wi-Fi networks, and leaves the network.`,
    'Then it waits with the orange setup spinner on the ring: set it up again with the Home Assistant app (Settings, Devices, Add device), which finds it over Bluetooth. Home Assistant has to add it again too.'] })) return;
  try { await echo.call('POST', '/api/reset', 'reset'); toast(`${echo.hello.name} is resetting and leaves the network: set it up again with the Home Assistant app`); }
  catch (e) { toast(errText(e)); }
}

function renderSystem() {
  if (!adbBox) return;
  if (sourcesBox && state.sources) sourcesBox.replaceChildren(...sourceRows());
  if (nameCtl) nameCtl.paint();
  if (noteCtl) noteCtl.paint();
  if (wifiCtl) wifiCtl.paint();
  if (addrCtl) addrCtl.paint();
  if (timeCtl) timeCtl.paint();
  const s = state.adb;
  // what the Echo says a press would serve now (state.button): this page's adb, or it is not said to wait
  const b = state.button || { holds: s.waiting ? 'adb' : 'none', mine: s.waiting, left_s: 0 }, own = s.waiting && b.holds === 'adb' && b.mine;
  const status = own ? h('span', { class: 'badge acc' }, act(`Waiting for the action button: a press opens adb${b.left_s ? ` (${b.left_s} s)` : ''}…`))
    : s.waiting ? h('span', { class: 'badge acc' }, 'Another browser asked to open adb: a press of the action button opens it')
    : s.open ? h('span', { class: 'badge bad' }, 'Open: closes by itself after 30 min') : h('span', { class: 'badge' }, 'Closed');
  adbBox.replaceChildren(status,
    s.open ? h('button', { onclick: adbClose }, 'Close now') : h('button', { class: 'danger', disabled: s.waiting, onclick: adbOpen }, icon('term'), 'Open'));

  clientsBox.innerHTML = '';
  for (const k of state.clients) {
    const b = h('button', { class: 'small' + (k.me ? '' : ' danger') }, k.me ? 'Log out' : 'Revoke');
    b.onclick = async () => {
      if (!(await ask(k.me ? { title: 'Log out?', ok: 'Log out', danger: true, body: act('This browser leaves this Echo. Logging in again needs the action button.') }
        : { title: `Revoke ${k.label}?`, ok: 'Revoke', danger: true, body: act('That browser can no longer change settings here. Logging in again needs the action button.') }))) return;
      try { await echo.call('POST', '/api/revoke', k.pub); } catch (e) { toast(errText(e)); return; }
      if (k.me) showLogin(); else load();
    };
    clientsBox.append(h('div', { class: 'row client' }, h('div', { class: 'row-label' }, icon('key'), k.label, h('span', { class: 'f-model', style: 'margin-left:8px', title: 'The first digits of this browser\'s key. The name is what the browser called itself; the key is what the Echo knows it by' }, keyMark(k.pub)), k.me ? h('span', { class: 'badge acc' }, 'This browser') : null), h('div', { class: 'ctl' }, b)));
  }
}

// ---------------------------------------------------------------- the log (boot.log: hassmic, the firewall, updates)

// Each line starts with when (clock.c): "2026-10-06 15:18:02.417Z" (UTC, shown here in the browser's zone) once the
// Echo has the time from Home Assistant, "boot+29935.512" (seconds since boot) before.  Lines of older versions have none.
const LOG_UTC = /^(\d{4})-(\d\d)-(\d\d) (\d\d):(\d\d):(\d\d)(\.\d{3})?Z /, LOG_BOOT = /^boot\+\d+(\.\d+)? /;
const pad2 = (n) => String(n).padStart(2, '0');
function logLine(l) {
  let ts = '', rest = l; const m = LOG_UTC.exec(l);
  if (m) {
    const d = new Date(Date.UTC(+m[1], m[2] - 1, +m[3], +m[4], +m[5], +m[6]));
    ts = `${d.getFullYear()}-${pad2(d.getMonth() + 1)}-${pad2(d.getDate())} ${pad2(d.getHours())}:${pad2(d.getMinutes())}:${pad2(d.getSeconds())}${m[7] || ''}`;
    rest = l.slice(m[0].length);
  } else { const b = LOG_BOOT.exec(l); if (b) { ts = b[0].trim(); rest = l.slice(b[0].length); } }
  const cls = /^!!|\b(error|failed|cannot|refused)\b/i.test(rest) ? 'bad' : /^==/.test(rest) ? 'mark' : null;
  return h('span', { class: cls }, ts ? h('span', { class: 'ts', title: m ? l.slice(0, m[0].length - 1) + ' (UTC)' : 'Seconds since the Echo started: it did not have the time from Home Assistant yet' }, ts + ' ') : null, rest + '\n');
}

// Loaded on demand only: up to 2 MB, and the Echo reads it from flash.  Part 1 is the rotated older part (main.sh keeps one).
// Shown in a dialog of its own, as big as the window allows: log lines are long.
function logRow() {
  return infoRow('Log', 'What the Echo did: the first place to look', 'What hassmic, the firewall and updates wrote, newest at the bottom: the first place to look when something does not work, and what to attach to a bug report. It travels unencrypted, like everything on this page, so someone watching your network can read it: names, addresses and when the Echo was spoken to.',
    h('button', { onclick: logDialog }, icon('file'), 'Show log…'));
}

// What the log keeps (settings.c, issue #363): the words, and the detail of each part, off again a day after it was
// switched on (state.log_left: seconds, -1 none on)
function logDetailRow() {
  const val = h('div', { class: 'row-val' });
  timePaints.push(() => {
    const l = state.log_left;
    val.replaceChildren(l === undefined || l === -1 ? 'Slim: no detail switched on'
      : l === -2 ? 'Detail stays on until the Echo has the time again, then for what is left of its day (a day of running at most)'
      : l === 0 ? 'Detail goes off in a moment' : `Detail goes off in ${l >= 5400 ? `${Math.round(l / 3600)} h` : `${Math.max(1, Math.round(l / 60))} min`}`);
  });
  return infoRow('Log detail', 'Slim by default; detail for troubleshooting', 'By default the log keeps what an owner needs: the start, errors, what changed, and a line for each request. Each part below adds its detail while it is on, and all of it goes off again a day after the last one was switched on.', null, null, val);
}

function logDialog() {
  const parts = [null, null];           // [boot.log, boot.log.1] as text once fetched
  const m = modal('Log', 'logs');
  const pre = h('pre', { class: 'log', tabindex: '0', 'aria-label': 'Log' });
  const filter = h('input', { type: 'search', placeholder: 'Filter', 'aria-label': 'Show only lines with this text' });
  const older = h('input', { type: 'checkbox' });
  const olderBox = h('label', { class: 'log-older hidden' }, older, 'With the older part');
  const info = h('p', { class: 'help log-info grow' });
  const refresh = h('button', { type: 'button', class: 'icon-btn', title: 'Load again', 'aria-label': 'Load again' }, icon('refresh'));
  const save = h('button', { type: 'button', disabled: true }, icon('down'), 'Download');
  const text = () => (older.checked && parts[1] ? parts[1] : '') + (parts[0] || '');
  const paint = (toEnd) => {
    const q = filter.value.trim().toLowerCase(), all = text().split('\n');
    if (all[all.length - 1] === '') all.pop();
    const lines = q ? all.filter((l) => l.toLowerCase().includes(q)) : all;
    const end = toEnd || pre.scrollTop + pre.clientHeight >= pre.scrollHeight - 20;    // stay at the end if there already
    pre.replaceChildren(...lines.map(logLine));
    if (end) pre.scrollTop = pre.scrollHeight;
    if (!all.length) { info.textContent = 'The log is empty.'; return; }
    info.textContent = (q ? `${lines.length} of ${all.length} lines` : `${all.length} lines`)
      + (parts[1] === '' ? '' : older.checked ? ', older part included' : '') + '. Times in this browser\'s time zone; "boot+" is seconds since the Echo started, before it had the time from Home Assistant. Secrets (the Sendspin pairing token) are blanked.';
  };
  const fetchPart = async (i) => { parts[i] = (await echo.call('GET', `/api/log/${i}`)).text(); };
  const load = async () => {
    refresh.disabled = true; refresh.classList.add('spinning');
    try {
      await fetchPart(0);
      if (older.checked || parts[1] === null) await fetchPart(1);
      olderBox.classList.toggle('hidden', !parts[1]);
      save.disabled = false;
      paint(true);
    } catch (e) { toast(errText(e)); if (parts[0] === null) m.dlg.close(); }
    refresh.disabled = false; refresh.classList.remove('spinning');
  };
  refresh.onclick = load;
  filter.oninput = () => paint(true);
  older.onchange = () => paint(false);
  save.onclick = () => {
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([text()], { type: 'text/plain' }));
    a.download = `hassmic-${echo.hello.name.toLowerCase().replace(/[^a-z0-9]+/g, '-')}-boot.log`; a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  };
  m.head.insertBefore(refresh, m.head.lastChild);
  pre.append(h('span', { class: 'log-wait' }, h('span', { class: 'spin' }), 'Loading…'));
  m.body.append(h('div', { class: 'btns log-tools' }, filter, olderBox), pre);
  m.foot.append(info, save, h('button', { type: 'button', class: 'primary', onclick: () => m.dlg.close() }, 'Close'));
  m.show();
  load();
}

// Until e's button no longer holds a login (true), for a wait of this page's that was told "busy" for one: a login's
// minute at the most, and a little.  Every two seconds: the Echo keeps strangers back for 30 s after that login
async function waitNoLogin(e) {
  for (let i = 0; i < 40; i++) {
    await new Promise((res) => setTimeout(res, 2000));
    const b = (await e.call('GET', '/api/state')).json().button;
    if (!b || b.holds !== 'login') return true;
  }
  return false;
}

async function adbOpen() {
  try {
    let r = await (await echo.call('POST', '/api/adb', 'on')).json();
    // a login waits for the button first: asked again by itself once the Echo no longer holds it (web.c keeps
    // browsers that are not let in back for half a minute then, for this ask to come first)
    if (r.adb === 'busy' && r.holds === 'login') {
      toast(act('Not asked yet: a login waits for the action button first. Do not press for adb now. This page asks again by itself when that is over'));
      if (await waitNoLogin(echo)) r = await (await echo.call('POST', '/api/adb', 'on')).json();
    }
    if (r.adb === 'busy') { toast(`Not asked: ${WAIT_KIND[r.holds] || 'something else'} waits for the action button first. A press now serves that, not adb: try again when it is done`); return; }
    toast(act('Press the action button on the Echo'));
    for (let i = 0; i < 65; i++) {
      await new Promise((res) => setTimeout(res, 1000));
      await load();
      if (!state.adb.waiting) break;
    }
  } catch (e) { toast(errText(e)); }
}
async function adbClose() { try { await echo.call('POST', '/api/adb', 'off'); } catch (e) { toast(errText(e)); } await load(); }

async function exportFile() {
  try {
    const text = await exportOf(echo);
    const a = document.createElement('a');
    a.href = URL.createObjectURL(new Blob([text], { type: 'text/plain' }));
    a.download = 'hassmic-settings.conf'; a.click();
    setTimeout(() => URL.revokeObjectURL(a.href), 1000);
  } catch (e) { toast(errText(e)); }
}

// Not before ring.js and matrix.js are in: build() calls them, and on a quick network the first answers came first
document.addEventListener('DOMContentLoaded', start);
