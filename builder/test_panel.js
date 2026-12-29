'use strict';

// Run with node --test builder/test_panel.js. Exercise the actual button
// handlers without a browser, native dialogs or a gameplay program.
const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {join} = require('node:path');
const test = require('node:test');
const vm = require('node:vm');

const script = readFileSync(join(__dirname, 'panel.js'), 'ascii');
const html = readFileSync(join(__dirname, 'index.html'), 'ascii');
const release = html.match(/id="release">(\d+)</)[1];

function element(dataset = {}) {
  const children = new Map();
  return {
    dataset, classList: {toggle() {}}, innerHTML: '',
    setAttribute(name, value) { this[name] = value; },
    removeAttribute(name) { delete this[name]; },
    scrollIntoView() {},
    querySelector(selector) {
      if (!children.has(selector)) children.set(selector, element());
      return children.get(selector);
    }
  };
}

async function panel(state, hasOutput = true) {
  const document = element();
  const find = q => document.querySelector(q);
  find('#release').textContent = release;
  const targets = ['switch', 'vita', '3ds'].map(target => element({target}));
  const formats = ['no', 'yes'].map(zip => element({zip}));
  const rows = ['pc', 'mw', 'output'].map(role => {
    const row = element({role});
    row.pickers = (role === 'output' ? ['folder'] : ['file', 'folder']).map(mode => element({mode}));
    row.querySelectorAll = q => q === '[data-mode]' ? row.pickers : [];
    return row;
  });
  const groups = {'.entry': rows, '[data-target]': targets, '[data-zip]': formats};
  document.querySelectorAll = q => groups[q] || [];
  const server = {state, target: 'switch', zip: false, elapsed: 1, fields: {pc: {label: 'PC'}}};
  if (hasOutput) server.fields.output = {path: 'out', free: 1};
  const builds = [];
  async function fetch(path, request) {
    const body = JSON.parse(request.body);
    let result = null;
    if (path === '/status') result = structuredClone(server);
    else if (path === '/choose') {
      if (server.pick) {
        server.state = 'idle';
        result = server.fields[body.role] = server.pick;
      }
    } else if (path === '/select') {
      delete server.fields[body.role];
      server.state = 'idle';
    } else if (path === '/build') {
      builds.push(body);
      Object.assign(server, body, {state: 'running'});
    } else throw new Error(path);
    return {ok: true, json: async () => result};
  }
  vm.runInNewContext(script, {document, window: {}, location: {protocol: 'http:'}, fetch, setTimeout() {}});
  await new Promise(resolve => setImmediate(resolve));
  targets[1].onclick();
  formats[1].onclick();
  return {server, rows, find, builds};
}

for (const state of ['done', 'error']) {
  test('cancel after ' + state + ' preserves the next target and format', async () => {
    const {rows, find, builds} = await panel(state);
    for (const row of rows.slice(1)) {
      for (const picker of row.pickers) {
        await picker.onclick();
        assert.equal(find('#out-name').textContent, 'UG-vita-' + release + '.zip');
        assert.equal(find('#progress').hidden, true);
      }
    }
    await find('#build').onclick();
    assert.deepEqual(builds, [{target: 'vita', zip: true}]);
  });
}

test('cancel in Build keeps the pending selection and starts no job', async () => {
  const {find, builds} = await panel('error', false);
  await find('#build').onclick();
  assert.deepEqual(builds, []);
  assert.equal(find('#out-name').textContent, 'UG-vita-' + release + '.zip');
  assert.equal(find('#progress').hidden, true);
});

test('choosing and explicitly clearing a donor both refresh the input', async () => {
  const {server, rows, find} = await panel('done');
  const donor = rows[1];
  server.pick = {label: 'MW', path: 'mw.iso'};
  await donor.pickers[0].onclick();
  const clear = donor.querySelector('.clear');
  assert.equal(clear.hidden, false);
  await clear.onclick();
  assert.equal(clear.hidden, true);
  assert.equal(find('#out-name').textContent, 'UG-vita-' + release + '.zip');
});
