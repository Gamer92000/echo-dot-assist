// The Thread card and modal with a recording settings endpoint and a minimal DOM.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

let pd = false, dialog, rejected = false;
const posts = [];
function h(tag, props, ...kids) {
  return { tag, ...props, kids, append(...nodes) { kids.push(...nodes); } };
}
const page = vm.createContext({
  h, state: {}, toast() {}, errText: e => e.message,
  infoRow: (title, sub, help, controls) => ({ title, sub, controls }),
  settingValue: key => key === 'thread_pd' && pd,
  modal() {
    dialog = { body: h('section'), foot: h('footer'), show() {}, dlg: { close() { dialog.closed = true; } } };
    return dialog;
  },
  echo: { async call(...args) {
    posts.push(args);
    if (rejected) throw Error('Invalid prefix');
    return { json: () => ({}) };
  } },
});
vm.runInContext(fs.readFileSync(path.join(__dirname, '../../web/radio.js'), 'utf8'), page);

const prefix = 'fd12:3456:789a:1::/64', id = 'dead00beef00cafe';
const br = { mode: 'thread', thread_role: 'border_router', thread: { up: true, state: 'router', extpanid: id.toUpperCase() },
  omr: null, omr_applied: 'auto', omr_favored: prefix };
const row = r => page.radioRows(r).find(x => x.title.includes('OMR'));
const open = r => row(r).controls[0].onclick();
const button = text => [...dialog.body.kids, ...dialog.foot.kids].find(x => x.kids[0] === text);

async function test() {
  assert.equal(row({ ...br, thread_role: 'router' }), undefined);
  assert.equal(row({ ...br, thread_role: 'remote' }), undefined);
  assert.equal(row({ ...br, mode: 'off' }), undefined);
  assert.ok(row({ ...br, thread: null }).controls[0].disabled);
  assert.match(row(br).sub, /Automatic.*network uses fd12/);
  open(br);
  assert.equal(button('Use automatic'), undefined);
  button('Fill in ' + prefix).onclick();
  rejected = true;
  await button('Save prefix').onclick();
  assert.equal(dialog.closed, undefined);
  assert.equal(dialog.body.kids.find(x => x.role === 'alert').textContent, 'Invalid prefix');
  rejected = false;
  await button('Save prefix').onclick();
  assert.equal(dialog.closed, true);
  assert.deepEqual(posts.pop(), ['POST', '/api/radio', 'omr ' + prefix]);
  const saved = { ...br, omr: prefix, omr_network: id, omr_applied: prefix, omr_favored: 'fd75::/64' };
  assert.match(row(saved).sub, /applied.*network uses fd75/);
  assert.match(row({ ...saved, omr_applied: null }).sub, /waiting/);
  assert.match(row({ ...saved, omr_network: '0102030405060708' }).sub, /another Thread network/);
  open({ ...saved, thread: null });
  assert.ok(button('Use automatic') && !button('Save prefix'));
  pd = true;
  assert.ok(row(br).controls[0].disabled);
  open(saved);
  assert.equal(button('Save prefix'), undefined);
  await button('Use automatic').onclick();
  assert.deepEqual(posts.pop(), ['POST', '/api/radio', 'omr auto']);
  console.log('Thread OMR editor passed');
}
test().catch(e => { console.error(e); process.exitCode = 1; });
