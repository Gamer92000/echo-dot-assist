// Echo Local's sidebar panel (/echo-local, registered in __init__.py): every Echo's own settings page, framed.
//
//   - left: the Echos added (config entries of echo_local) and those found on the network, not added yet
//   - right: what Echo Local set up on the one picked (ESPHome, Drop In by voice, Kiosk Satellite) and its settings
//     page (web.c's) in a frame, through Home Assistant (proxy.py: /api/echo_local/ui/<session>/, a session asked for
//     over the websocket), so it shows over HTTPS and in the app too
//
// The framed page keeps its browser key in the frame's own storage, which no button press let in yet: it asks this
// panel (web/app.js askFrame, postMessage 'hm-frame-login' with its key), the panel asks Echo Local over the websocket
// (panel.py echo_local/let_in -> web.c /api/clients/add) and answers 'hm-frame-approved'; the page then loads.  A
// message counts only from the frame of the Echo picked, and only that Echo's key is let in.  The frame is sandboxed
// without allow-same-origin: the Echo's page (unsigned HTML and script over plain HTTP) runs in an opaque origin of
// its own and can reach nothing of Home Assistant's (its login, its storage, this window), as a frame straight from
// the Echo could not either.
// Only Home Assistant's websocket (this.hass.connection).  Plain custom element, no build step.
'use strict';

const h = (tag, props, ...kids) => {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props || {})) {
    if (v == null || v === false) continue;
    if (k === 'class') e.className = v;
    else if (k === 'style') e.style.cssText = v;
    else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k in e && typeof v !== 'string') e[k] = v;
    else e.setAttribute(k, v === true ? '' : v);
  }
  for (const c of kids.flat(Infinity)) if (c != null && c !== false) e.append(c.nodeType ? c : document.createTextNode(String(c)));
  return e;
};

const CSS = `
:host { display: block; height: 100%; background: var(--primary-background-color); color: var(--primary-text-color);
  font-family: var(--ha-font-family-body, Roboto, sans-serif);
  --line: var(--divider-color, rgba(127,127,127,.25)); --accent: var(--primary-color, #03a9f4); --muted: var(--secondary-text-color, #888);
  --ok: var(--success-color, #43a047); --warn: var(--warning-color, #ffa600); --bad: var(--error-color, #db4437); }
* { box-sizing: border-box; }
header { height: var(--header-height, 56px); display: flex; align-items: center; gap: 8px; padding: 0 12px;
  background: var(--app-header-background-color, var(--primary-color)); color: var(--app-header-text-color, #fff);
  border-bottom: var(--app-header-border-bottom, none); }
header h1 { font-size: 20px; font-weight: 400; margin: 0 0 0 4px; flex: 1; }
header .menu { display: none; }
:host([narrow]) header .menu { display: inline-flex; }
.iconbtn { background: none; border: 0; color: inherit; width: 40px; height: 40px; border-radius: 50%; cursor: pointer; font-size: 22px; }
.iconbtn:hover { background: rgba(127,127,127,.15); }
.wrap { display: grid; grid-template-columns: 260px 1fr; height: calc(100vh - var(--header-height, 56px)); }
:host([narrow]) .wrap { grid-template-columns: 1fr; grid-template-rows: auto 1fr; }
nav { border-right: 1px solid var(--line); padding: 12px 8px; background: var(--card-background-color); overflow-y: auto; }
:host([narrow]) nav { border-right: 0; border-bottom: 1px solid var(--line); display: flex; overflow-x: auto; gap: 6px; padding: 8px; }
nav .lbl { font-size: 12px; text-transform: uppercase; letter-spacing: .06em; color: var(--muted); margin: 10px 10px 8px; }
:host([narrow]) nav .lbl { display: none; }
.echo { display: block; width: 100%; text-align: left; padding: 10px; border-radius: 10px; border: 0; background: none;
  color: inherit; cursor: pointer; font: inherit; }
:host([narrow]) .echo { width: auto; flex: none; border: 1px solid var(--line); }
.echo:hover { background: rgba(127,127,127,.1); }
.echo.on { background: rgba(3,169,244,.14); color: var(--accent); }
.echo .sub { display: block; font-size: 12px; color: var(--muted); margin-top: 2px; }
a.echo { text-decoration: none; }
main { display: flex; flex-direction: column; min-width: 0; min-height: 0; }
.bar { display: flex; flex-wrap: wrap; align-items: center; gap: 8px; padding: 10px 14px; border-bottom: 1px solid var(--line);
  background: var(--card-background-color); }
.bar .title { font-size: 16px; margin-right: 6px; }
.chip { font-size: 12px; padding: 3px 9px; border-radius: 12px; border: 1px solid var(--line); white-space: nowrap; }
.chip.ok { border-color: var(--ok); color: var(--ok); }
.chip.warn { border-color: var(--warn); color: var(--warn); }
.chip.bad { border-color: var(--bad); color: var(--bad); }
.spacer { flex: 1; }
button.act, a.act { font: inherit; font-size: 13px; padding: 6px 12px; border-radius: 8px; border: 1px solid var(--line);
  background: none; color: var(--accent); cursor: pointer; text-decoration: none; }
button.act:disabled { opacity: .5; cursor: default; }
iframe { flex: 1; width: 100%; border: 0; background: var(--primary-background-color); min-height: 0; }
.empty { padding: 32px; color: var(--muted); line-height: 1.5; max-width: 640px; }
.empty b { color: var(--primary-text-color); }
`;

class EchoLocalPanel extends HTMLElement {
  constructor() {
    super();
    this.attachShadow({ mode: 'open' });
    this.state = { echos: [], found: [], loaded: false, error: '' };
    this.echo = null;
    this.frame = null;
    this.onMessage = (ev) => this.message(ev);
  }

  set hass(hs) { const first = !this._hass; this._hass = hs; if (first) this.load(); }
  get hass() { return this._hass; }
  set narrow(n) { this.toggleAttribute('narrow', !!n); }

  connectedCallback() { window.addEventListener('message', this.onMessage); this.render(); this._poll = setInterval(() => this.refresh(), 10000); }
  disconnectedCallback() { window.removeEventListener('message', this.onMessage); clearInterval(this._poll); }

  ws(msg) { return this._hass.connection.sendMessagePromise(msg); }
  cur() { return this.state.echos.find((e) => e.echo === this.echo); }

  async load() {
    await this.refresh();
    if (!this.echo && this.state.echos[0]) this.echo = this.state.echos[0].echo;
    this.render();
  }

  async refresh() {
    if (!this._hass) return;
    try {
      const r = await this.ws({ type: 'echo_local/list' });
      const before = JSON.stringify([this.state.echos, this.state.found]);
      this.state = { echos: r.echos, found: r.found, loaded: true, error: '' };
      if (before !== JSON.stringify([r.echos, r.found])) { this.renderNav(); this.renderBar(); }
    } catch (e) {
      this.state = { ...this.state, loaded: true, error: (e && e.message) || String(e) };
      this.renderNav();
    }
  }

  // the framed page asks to be let in: only from the frame of the Echo picked, only for that Echo
  async message(ev) {
    const d = ev.data, e = this.cur();
    if (!d || d.type !== 'hm-frame-login' || !this.frame || ev.source !== this.frame.contentWindow || !e) return;
    // the sandboxed frame's origin is opaque: 'null' is all a message from it can say (its window is the check above)
    if (ev.origin !== 'null') return;
    if (d.node !== e.echo || !/^[0-9a-f]{64}$/.test(d.pub || '')) return;
    try {
      await this.ws({ type: 'echo_local/let_in', echo: e.echo, pub: d.pub });
      // '*': an opaque origin cannot be named as a target, and the target is the frame's own window; the message
      // carries nothing (it only makes the page look again)
      this.frame.contentWindow.postMessage({ type: 'hm-frame-approved' }, '*');
    } catch (err) {
      this.note(`${e.title}: ${(err && err.message) || err}. Its page waits for the button on the Echo instead.`);
    }
  }

  note(t) { const n = this.shadowRoot.querySelector('.note'); if (n) n.textContent = t; }

  select(node) { this.echo = node; this.render(); }

  async again() {
    const e = this.cur(); if (!e) return;
    const b = this.shadowRoot.querySelector('#again'); if (b) { b.disabled = true; b.textContent = 'Setting up…'; }
    try { await this.ws({ type: 'echo_local/setup', echo: e.echo }); } catch (err) { this.note((err && err.message) || String(err)); }
    await this.refresh(); this.renderBar();
  }

  render() {
    const root = this.shadowRoot;
    root.replaceChildren(
      h('style', {}, CSS),
      h('header', {},
        h('button', { class: 'iconbtn menu', title: 'Menu', onclick: () => this.dispatchEvent(new Event('hass-toggle-menu', { bubbles: true, composed: true })) }, '☰'),
        h('h1', {}, 'Echo Local')),
      h('div', { class: 'wrap' }, h('nav', {}), h('main', {}, h('div', { class: 'bar' }), this.body())));
    this.renderNav(); this.renderBar();
  }

  renderNav() {
    const nav = this.shadowRoot.querySelector('nav'); if (!nav) return;
    const { echos, found, loaded, error } = this.state;
    nav.replaceChildren(...[
      h('div', { class: 'lbl' }, 'Echos'),
      echos.map((e) => h('button', { class: `echo${e.echo === this.echo ? ' on' : ''}`, onclick: () => this.select(e.echo) },
        e.title, h('span', { class: 'sub' }, e.host))),
      loaded && !echos.length ? h('div', { class: 'echo sub' }, error || 'None added yet.') : null,
      found.length ? h('div', { class: 'lbl' }, 'Found on your network') : null,
      // the zeroconf flows wait under Settings › Devices & services; there "Add" asks for the Echo's button
      found.map((f) => h('a', { class: 'echo', href: '/config/integrations/dashboard', title: 'Add it under Devices & services' },
        f.name || 'An Echo', h('span', { class: 'sub' }, 'Add: Settings › Devices & services')))].flat(Infinity).filter((x) => x != null && x !== false));
  }

  renderBar() {
    const bar = this.shadowRoot.querySelector('.bar'), e = this.cur(); if (!bar) return;
    if (!e) { bar.replaceChildren(h('span', { class: 'title' }, 'No Echo picked')); return; }
    const s = e.setup || {}, k = e.kiosk_satellite || {};
    const chip = (label, cls, title) => h('span', { class: `chip ${cls}`, title: title || '' }, label);
    const ks = !k.step ? null
      : k.ok ? chip('Kiosk Satellite ✓', 'ok')
        : k.step === 'provisioning' ? chip('Kiosk Satellite: switching on…', 'warn')
          : chip('Kiosk Satellite ✗', 'bad', k.error);
    const dropin = s.drop_in || '';
    bar.replaceChildren(...[
      h('span', { class: 'title' }, e.title),
      e.esphome ? chip('ESPHome ✓', 'ok') : chip(s.esphome ? `ESPHome: ${s.esphome}` : 'ESPHome: not yet', 'warn'),
      dropin ? chip(/^(added|there|set up before)$/.test(dropin) ? 'Drop In by voice ✓' : `Drop In: ${dropin}`, /^(added|there|set up before)$/.test(dropin) ? 'ok' : 'bad') : null,
      ks,
      h('span', { class: 'spacer' }),
      h('span', { class: 'note', style: 'font-size:12px;color:var(--muted)' }),
      h('button', { class: 'act', id: 'again', onclick: () => this.again(), disabled: !e.loaded }, 'Set up again'),
      h('a', { class: 'act', href: e.page, target: '_blank', rel: 'noopener' }, 'Open in a tab ↗')].filter((x) => x != null && x !== false));
  }

  body() {
    const e = this.cur();
    this.frame = null;
    if (!e) {
      return h('div', { class: 'empty' },
        h('p', {}, h('b', {}, 'No Echo added yet.'), ' Echos running hassmic announce themselves on your network: Home Assistant lists them under ',
          h('a', { href: '/config/integrations/dashboard' }, 'Settings › Devices & services'), ' as “Echo Local”. ',
          'Press Add and then the button on the Echo once: Echo Local adds it to ESPHome (Music Assistant pairs with it by itself), ',
          'sets up Drop In by voice and, on an Echo Show with Kiosk Satellite, connects the app to Home Assistant.'));
    }
    this.frame = h('iframe', { title: `${e.title} settings`, allow: 'clipboard-write',
      sandbox: 'allow-scripts allow-forms allow-popups allow-popups-to-escape-sandbox allow-downloads allow-modals' });
    this.openFrame(e, this.frame);
    return this.frame;
  }

  // a session of the proxy's for this Echo (proxy.py), kept per Echo while it answers; a new one where it ended (12 h
  // unused, Home Assistant restarted: its 404)
  async openFrame(e, frame) {
    this.sessions = this.sessions || {};
    try {
      let p = this.sessions[e.echo];
      if (p && !(await fetch(p + 'api/hello', { cache: 'no-store' }).then((r) => r.ok, () => false))) p = null;
      if (!p) p = this.sessions[e.echo] = (await this.ws({ type: 'echo_local/ui_session', echo: e.echo })).path;
      if (this.frame === frame) frame.src = p;
    } catch (err) {
      if (this.frame === frame) frame.replaceWith(h('div', { class: 'empty' }, h('p', {}, `${e.title}: ${(err && err.message) || err}`)));
    }
  }
}

customElements.get('echo-local-panel') || customElements.define('echo-local-panel', EchoLocalPanel);
