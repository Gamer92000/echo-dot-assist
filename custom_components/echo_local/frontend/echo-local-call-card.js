// Drop In on an Echo from a dashboard: the Echo's sound here, this device's microphone there (muted until pressed).
// custom_components/echo_local/call.py is the other end of the websocket (its comment has the frames), web.c
// GET /api/call the Echo's.
//
//   type: custom:echo-local-call-card
//   echo: echo-show-5-5695c4          # the Echo's node (Echo Local's panel lists them; its ESPHome device's name, slugged)
//
// Sound: 16 kHz PCM both ways, through AudioWorklets (a ScriptProcessor where there are none).  The microphone needs a
// secure page (https, or the Companion app); over plain http the call is the Echo's sound only and says so.
// The sound's two ends, as plain classes: run in an AudioWorklet where there is one, else on the page's own thread
// through a ScriptProcessorNode.  AudioWorklet exists only on secure pages: over plain http Firefox and Chrome both
// leave ctx.audioWorklet undefined ("No sound here: can't access property addModule"), so the Echo's side would not
// play at all.  The context runs at the browser's own rate and these resample to the call's 16 kHz: Firefox refuses to
// connect a microphone to a context of another rate (NotSupportedError), the call was listen-only there.
function core() {
  // The Echo's frames, behind a jitter buffer: they come over TCP through Home Assistant, beside the picture's key
  // frames, in bursts.  Played the moment each came (the first version), every late frame was a hole: the wave cut to
  // zero and back, a pop, many a second.  So: PRE frames (60 ms) before it plays; when it runs dry it fades out over
  // FADE and waits for PRE again, then fades in; more than MAX waiting (the two clocks drift, a stall caught up) drops
  // one frame at a time, crossfaded, never a jump of hundreds of ms.  16 kHz up to the output's rate: linear.
  const PRE = 3, MAX = 8, FADE = 80;                     // frames (20 ms), frames, samples at 16 kHz (5 ms)
  class PlayerCore {
    constructor(rate) { this.q = []; this.cur = null; this.at = 0; this.g = 0; this.on = false;
      this.step = 16000 / rate; this.ph = 0; this.prev = 0; this.last = 0; this.dg = 1 / (FADE / this.step); }
    push(f) { this.q.push(f); }
    next() {                                             // the next frame; one dropped, crossfaded, when too many wait
      let f = this.q.shift() || null;
      if (f && this.q.length > MAX) {
        const n = this.q.shift(), x = new Int16Array(f.length);
        for (let i = 0; i < f.length; i++) { const t = i / f.length; x[i] = f[i] * (1 - t) + n[i] * t; }
        f = x;
      }
      return f;
    }
    fill(o) {
      if (!this.on && this.q.length >= PRE) this.on = true;
      for (let i = 0; i < o.length; i++) {
        if (this.on) {
          this.ph += this.step;
          while (this.ph >= 1) {                         // the next 16 kHz sample is due
            if (!this.cur || this.at >= this.cur.length) { this.cur = this.next(); this.at = 0; }
            if (!this.cur) { this.on = false; this.prev = this.last; this.ph = 0; break; }
            this.prev = this.last; this.last = this.cur[this.at++] / 32768; this.ph -= 1;
          }
        }
        // dry: the last sample fades out, no step to zero
        this.g = this.on ? Math.min(1, this.g + this.dg) : Math.max(0, this.g - this.dg);
        o[i] = (this.prev + (this.last - this.prev) * this.ph) * this.g;
      }
    }
  }
  // this side's microphone in 20 ms frames of 16 kHz: each output sample the mean of the input samples since the last
  // (3 at 48 kHz): a crude low-pass, enough for a voice the browser already cleaned up
  class MicCore {
    constructor(rate, out) { this.buf = new Int16Array(320); this.n = 0; this.step = 16000 / rate; this.ph = 0;
      this.acc = 0; this.k = 0; this.out = out; }
    feed(x) {
      for (let i = 0; i < x.length; i++) {
        this.acc += x[i]; this.k++; this.ph += this.step;
        if (this.ph < 1) continue;
        this.ph -= 1;
        this.buf[this.n++] = Math.max(-32768, Math.min(32767, Math.round(this.acc / this.k * 32767)));
        this.acc = 0; this.k = 0;
        if (this.n === 320) { this.out(this.buf.buffer.slice(0)); this.n = 0; }
      }
    }
  }
  return { PlayerCore, MicCore };
}
const WORKLET = `
const { PlayerCore, MicCore } = (${core.toString()})();
class Player extends AudioWorkletProcessor {
  constructor() { super(); this.c = new PlayerCore(sampleRate); this.port.onmessage = (e) => this.c.push(e.data); }
  process(_, outs) { this.c.fill(outs[0][0]); return true; }
}
class Mic extends AudioWorkletProcessor {
  constructor() { super(); this.c = new MicCore(sampleRate, (b) => this.port.postMessage(b)); }
  process(ins) { const x = ins[0] && ins[0][0]; if (x) this.c.feed(x); return true; }
}
registerProcessor('echo-local-player', Player);
registerProcessor('echo-local-mic', Mic);
`;


class EchoLocalCallCard extends HTMLElement {
  setConfig(config) {
    if (!config.echo) throw new Error('echo: the Echo\'s node (echo-show-5-5695c4; Echo Local\'s panel lists them)');
    this.config = config;
    if (!this.shadowRoot) this.attachShadow({ mode: 'open' });
    this.render();
  }

  set hass(h) { this._hass = h; if (!this.rendered) this.render(); }
  getCardSize() { return 2; }
  // an Echo's node from its "Drop In" sensor (sensor.echo_show_5_5695c4_drop_in: ESPHome's entity, node slugged)
  static getStubConfig(hass) {
    const s = Object.keys(hass.states).find((k) => /^sensor\..*_drop_in$/.test(k));
    return { echo: s ? s.slice(7, -8).replace(/_/g, '-') : 'echo-dot-3-000000' };
  }

  name() {
    const s = this._hass && this._hass.states[`sensor.${this.config.echo.replace(/-/g, '_')}_drop_in`];
    return this.config.name || (s && s.attributes.friendly_name ? s.attributes.friendly_name.replace(/ Drop In$/, '') : this.config.echo);
  }

  render() {
    if (!this._hass || !this.config) return;
    this.rendered = true;
    this.shadowRoot.innerHTML = `
      <style>
        .msg { padding: 0 16px; color: var(--secondary-text-color); font-size: 14px; min-height: 20px; }
        .bar { display: flex; gap: 8px; align-items: center; padding: 12px 16px; }
        .name { flex: 1; font-weight: 500; font-size: 16px; }
        button { border: 0; border-radius: 18px; padding: 8px 16px; font: inherit; cursor: pointer; color: #fff; background: var(--success-color, #2e7d32); display: inline-flex; align-items: center; gap: 6px; }
        button.end { background: var(--error-color, #c62828); }
        button.mute { background: var(--secondary-background-color, #555); color: var(--primary-text-color); }
        button.mute.on { background: var(--success-color, #2e7d32); color: #fff; }
        button ha-icon { --mdc-icon-size: 20px; }
        button[hidden] { display: none !important; }
      </style>
      <ha-card>
        <div class="bar"><ha-icon icon="mdi:phone-in-talk"></ha-icon><span class="name"></span>
          <button class="mute" hidden><ha-icon icon="mdi:microphone-off"></ha-icon><span>Unmute</span></button>
          <button class="go">Drop In</button><button class="end" hidden>Hang up</button></div>
        <div class="msg"></div><div style="height:12px"></div>
      </ha-card>`;
    const $ = (s) => this.shadowRoot.querySelector(s);
    this.$ = { msg: $('.msg'), go: $('.go'), end: $('.end'), mute: $('.mute'), name: $('.name') };
    this.$.name.textContent = this.name();
    this.$.go.onclick = () => this.start();
    this.$.end.onclick = () => this.stop('');
    this.$.mute.onclick = () => this.setMuted(!this.muted);
  }

  setMuted(m) {
    this.muted = m;
    this.$.mute.classList.toggle('on', !m);
    this.$.mute.querySelector('ha-icon').setAttribute('icon', m ? 'mdi:microphone-off' : 'mdi:microphone');
    this.$.mute.querySelector('span').textContent = m ? 'Unmute' : 'Mute';
  }

  say(t) { this.$.msg.textContent = t || ''; }
  live(on) { this.$.go.hidden = on; this.$.end.hidden = !on; this.$.mute.hidden = !on || !this.mic; }

  async start() {
    if (this.ws) return;
    this.listenOnly = ''; this.mic = null;
    this.live(true); this.setMuted(true); this.say('Calling…');
    try {
      this.ctx = new AudioContext();
      if (this.ctx.audioWorklet) {
        await this.ctx.audioWorklet.addModule(URL.createObjectURL(new Blob([WORKLET], { type: 'application/javascript' })));
        const n = new AudioWorkletNode(this.ctx, 'echo-local-player');
        this.player = { push: (f) => n.port.postMessage(f) };
        n.connect(this.ctx.destination);
      } else {                                                   // plain http: no worklets, the page's own thread
        const { PlayerCore } = core(), c = new PlayerCore(this.ctx.sampleRate), n = this.ctx.createScriptProcessor(1024, 0, 1);
        n.onaudioprocess = (e) => c.fill(e.outputBuffer.getChannelData(0));
        this.player = { push: (f) => c.push(f) };
        n.connect(this.ctx.destination); this.nodes = [n];
      }
    } catch (e) { this.stop('No sound here: ' + e.message); return; }
    if (navigator.mediaDevices && navigator.mediaDevices.getUserMedia) {
      try {
        this.stream = await navigator.mediaDevices.getUserMedia({ audio: { echoCancellation: true, noiseSuppression: true, autoGainControl: true } });
        const src = this.ctx.createMediaStreamSource(this.stream);
        if (this.ctx.audioWorklet) {
          this.mic = new AudioWorkletNode(this.ctx, 'echo-local-mic');
          this.mic.port.onmessage = (e) => this.send(e.data);
        } else {
          const { MicCore } = core(), c = new MicCore(this.ctx.sampleRate, (b) => this.send(b));
          this.mic = this.ctx.createScriptProcessor(1024, 1, 1);
          this.mic.onaudioprocess = (e) => c.feed(e.inputBuffer.getChannelData(0));
          this.mic.connect(this.ctx.destination);                // it runs only when connected; its output is silence
        }
        src.connect(this.mic);
      } catch (e) { this.listenOnly = 'Your microphone is off for this page (' + e.name + '): listening only'; }
    } else if (!window.isSecureContext) this.listenOnly = 'Plain http: the Echo\'s sound only. Your microphone needs Home Assistant over https, or the app';
    else this.listenOnly = 'This browser has no microphone for the page: listening only';
    this.live(true);
    if (!this.mic) this.keep = setInterval(() => this.send(new ArrayBuffer(640)), 20);   // silence: the call's keepalive
    let signed;
    try { signed = await this._hass.callWS({ type: 'auth/sign_path', path: `/api/echo_local/call/${encodeURIComponent(this.config.echo)}`, expires: 30 }); }
    catch (e) { this.stop('Home Assistant refused: ' + (e.message || e.code)); return; }
    const url = new URL(signed.path, location.href); url.protocol = url.protocol === 'https:' ? 'wss:' : 'ws:';
    const ws = this.ws = new WebSocket(url.href); ws.binaryType = 'arraybuffer';
    ws.onmessage = (e) => this.onMessage(e.data);
    ws.onclose = () => { if (this.ws === ws) this.stop(this.ended || 'The call ended'); };
  }

  send(buf) {
    if (!this.ws || this.ws.readyState !== 1 || this.state !== 'connected') return;
    const out = new Uint8Array(641); out[0] = 65;                // 'A'
    if (!this.muted) out.set(new Uint8Array(buf), 1);
    this.ws.send(out);
  }

  onMessage(d) {
    if (typeof d === 'string') {
      const m = JSON.parse(d);
      if (m.error) { this.ended = 'The Echo said no: ' + m.error; return; }
      if (m.state) {
        this.state = m.state;
        if (m.state === 'ringing') this.say('Ringing: someone presses the button on the Echo…');
        else if (m.state === 'connected') this.say(this.listenOnly || 'Connected');
        else if (m.state === 'idle') this.ended = 'The call ended';
      }
      return;
    }
    const b = new Uint8Array(d);
    if (b[0] === 65 && this.player) this.player.push(new Int16Array(d.slice(1)));     // 'A'
  }

  stop(why) {
    const ws = this.ws; this.ws = null;
    if (ws) { try { if (ws.readyState === 1) ws.send(JSON.stringify({ hangup: true })); ws.close(); } catch (e) { /* gone */ } }
    clearInterval(this.keep);
    if (this.stream) this.stream.getTracks().forEach((t) => t.stop());
    if (this.ctx) this.ctx.close();
    this.stream = this.ctx = this.mic = this.player = null; this.nodes = []; this.state = ''; this.ended = '';
    this.live(false);
    this.say(why || '');
  }

  disconnectedCallback() { if (this.ws) this.stop(''); }
}

// once Home Assistant's root element is (Firefox: a card defined before it is not upgraded in its registry)
customElements.whenDefined('home-assistant').then(() => {
  if (!window.customElements.get('echo-local-call-card')) window.customElements.define('echo-local-call-card', EchoLocalCallCard);
});
window.customCards = window.customCards || [];
if (!window.customCards.some((c) => c.type === 'echo-local-call-card'))
  window.customCards.push({ type: 'echo-local-call-card', name: 'Echo Drop In', description: 'Talk to an Echo running hassmic (Echo Local)' });
