// The Thread card and modal with a recording settings endpoint and a minimal DOM.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

let pd = false, dialog, rejected = false, asked, answer, message;
const posts = [];
function h(tag, props, ...kids) {
  return { tag, ...props, kids, append(...nodes) { kids.push(...nodes); } };
}
const page = vm.createContext({
  h, state: {}, toast(text) { message = text; }, errText: e => e.message,
  ask(options) { asked = options; return new Promise(resolve => { answer = resolve; }); },
  infoRow: (title, sub, help, controls, extra) => ({ title, sub, controls, extra }),
  settingValue: key => key === 'thread_pd' && pd,
  modal() {
    dialog = { body: h('section'), foot: h('footer'), show() {}, dlg: { close() { dialog.closed = true; } } };
    return dialog;
  },
  echo: { async call(...args) {
    if (args[0] === 'GET') return { json: () => br };
    posts.push(args);
    if (rejected) throw Error('Invalid prefix');
    return { json: () => ({}) };
  } },
});
vm.runInContext(fs.readFileSync(path.join(__dirname, '../../web/radio.js'), 'utf8'), page);

const prefix = 'fd12:3456:789a:1::/64', id = 'dead00beef00cafe';
const br = { mode: 'thread', thread_role: 'border_router',
  thread: { up: true, state: 'router', network: 'Test mesh', extpanid: id.toUpperCase() },
  omr: null, omr_applied: 'auto', omr_favored: prefix };
const row = r => page.radioRows(r).find(x => x.title.includes('OMR'));
const use = r => row(r).extra.kids.find(x => x && x.kids[0] === 'Use current network prefix');
const open = r => row(r).extra.kids[1].onclick();
const button = text => [...dialog.body.kids, ...dialog.foot.kids].find(x => x.kids[0] === text);

async function test() {
  assert.equal(row({ ...br, thread_role: 'router' }), undefined);
  assert.equal(row({ ...br, thread_role: 'remote' }), undefined);
  assert.equal(row({ ...br, mode: 'off' }), undefined);
  assert.equal(row({ ...br, thread: null }).extra.kids[1].disabled, true);
  assert.match(row(br).sub, /Automatic.*network uses fd12/);
  assert.equal(use(br).class, 'primary');
  for (const state of ['router', 'child', 'leader']) assert.ok(use({ ...br, thread: { ...br.thread, state } }));
  for (const props of [{ thread: null }, { thread: { ...br.thread, state: 'detached' } },
    { thread: { ...br.thread, extpanid: '' } }, { omr_favored: null }, { omr_favored: '2001:db8::/64' }])
    assert.equal(use({ ...br, ...props }), undefined);

  const pending = use(br).onclick();
  assert.equal(asked.ok, 'Save prefix');
  const question = JSON.stringify(asked.body);
  for (const text of [br.thread.network, br.thread.extpanid, prefix, 'Only this Echo']) assert.ok(question.includes(text));
  assert.equal(posts.length, 0);
  answer(null);
  await pending;
  assert.equal(posts.length, 0);
  const confirm = use(br).onclick();
  page.radioShow({ ...br, omr_favored: 'fd75::/64' });
  answer(true);
  await confirm;
  assert.deepEqual(posts.pop(), ['POST', '/api/radio', 'omr_current ' + id + ' ' + prefix]);

  const saved = { ...br, omr: prefix, omr_network: id, omr_applied: prefix, omr_favored: 'fd75::/64' };
  assert.match(row(saved).sub, /applied.*network uses fd75/);
  assert.equal(use({ ...saved, omr_favored: prefix }), undefined);
  assert.match(row({ ...saved, omr_applied: null }).sub, /waiting/);
  const other = { ...saved, omr_network: '0102030405060708' };
  assert.match(row(other).sub, /another Thread network/);
  const replace = use(other).onclick();
  assert.match(JSON.stringify(asked.body), /replaces.*another network/);
  rejected = true;
  answer(true);
  await replace;
  assert.equal(message, 'Invalid prefix');
  assert.deepEqual(posts.pop(), ['POST', '/api/radio', 'omr_current ' + id + ' ' + saved.omr_favored]);

  open(br);
  assert.equal(button('Use automatic'), undefined);
  dialog.body.kids.find(x => x.tag === 'label').kids[1].value = prefix;
  await button('Save prefix').onclick();
  assert.equal(dialog.closed, undefined);
  assert.equal(dialog.body.kids.find(x => x.role === 'alert').textContent, 'Invalid prefix');
  rejected = false;
  await button('Save prefix').onclick();
  assert.equal(dialog.closed, true);
  assert.deepEqual(posts.pop(), ['POST', '/api/radio', 'omr ' + prefix]);
  open({ ...saved, thread: null });
  assert.ok(button('Use automatic') && !button('Save prefix'));
  pd = true;
  assert.equal(use(br), undefined);
  assert.ok(row(br).extra.kids[1].disabled);
  open(saved);
  assert.equal(button('Save prefix'), undefined);
  await button('Use automatic').onclick();
  assert.deepEqual(posts.pop(), ['POST', '/api/radio', 'omr auto']);
  console.log('Thread OMR editor passed');
}
test().catch(e => { console.error(e); process.exitCode = 1; });
