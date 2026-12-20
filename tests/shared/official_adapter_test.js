'use strict';

// Run with node tests/shared/official_adapter_test.js. No browser, client or server is needed.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const source = fs.readFileSync(path.join(__dirname, '../../web/control/official-adapter.js'), 'utf8');
const visuals = ['anti_bot.apply_to_radar', 'player_esp.world_box_excluded', 'player_esp.skeleton_excluded',
  'player_esp.screen_excluded', 'outlines.hide_excluded', 'tracers.hide_excluded',
  'name_tags.hide_excluded', 'chams.hide_excluded'];
const invisibles = ['player_esp.world_box_invisible', 'player_esp.skeleton_invisible',
  'player_esp.screen_invisible', 'outlines.show_invisible'];
const ranges = ['player_esp.world_box_range', 'player_esp.skeleton_range', 'player_esp.screen_range', 'outlines.range'];

function element(children = {}) {
  const attributes = new Map(), handlers = {};
  return {
    children, dataset: {}, style: {}, classList: {toggle() {}},
    closest() { return null; },
    matches() { return false; },
    getAttribute(key) { return attributes.get(key) ?? null; },
    setAttribute(key, value) { attributes.set(key, String(value)); },
    removeAttribute(key) { attributes.delete(key); },
    hasAttribute(key) { return attributes.has(key); },
    querySelector(selector) { return children[selector] ?? null; },
    querySelectorAll(selector) { return children[selector] ?? []; },
    addEventListener(event, callback) { handlers[event] = callback; },
    emit(event, args) { handlers[event](args); },
  };
}

function row(label, slider = false) {
  const control = element();
  if (slider) {
    control.setAttribute('min', 0);
    control.setAttribute('max', 64);
    control.setAttribute('step', 1);
  }
  const result = element({
    'span[module]': {...element(), textContent: label},
    '.setting-info-icon': element(),
    '.module-warning-icon': {remove() { delete result.children['.module-warning-icon']; }},
    [slider ? '.setting-slider' : 'input[type=checkbox].setting-checkbox']: control,
  });
  result.control = control;
  return result;
}

function card(name, ...rows) {
  const result = element({'.module-setting': rows});
  result.setAttribute('module', name);
  return result;
}

async function check(version) {
  const filter = row('Ignore for visuals'), invisible = row('Invisibles'), range = row('Range', true);
  const tags = row('Remove player tags'), fps = row('FPS counter');
  const cards = [card('anti-bot', filter), card('player-esp', invisible, range),
    card('name-tags', tags), card('hud', fps)];
  const requests = [], online = element();
  const context = {
    location: {hash: ''},
    document: {...element({'.module-card': cards}), getElementById: id => id === 'status-online' ? online : element()},
    async fetch(url, {body}) {
      assert.equal(url, '/api/settings');
      const [header, ...changes] = body.split('\n');
      assert.equal(header, '17 ' + state.session + ' ' + version);
      requests.push(changes);
      for (const change of changes) {
        const [id, text] = change.split(' ');
        const field = fields.find(f => f.id === id);
        assert.ok(field.supported);
        field.saved = true;
        field.desired = field.type === 'boolean' ? Boolean(+text) : +text;
        if (state.connected) field.value = field.desired;
      }
      return {ok: true, text: async () => JSON.stringify(state)};
    },
  };
  // Keep the real card event handlers, state reconciliation, save queue and request encoding.
  const startup = source.lastIndexOf('\n  attach();');
  assert.ok(startup > 0);
  vm.runInNewContext(source.slice(0, startup) + `
    attachNavigation = attachPresets = attachChat = showCategory = updatePresets = updateChat = () => {};
    attach();
    globalThis.ui = {applyState, applyPreset, currentPresetValues, saved: () => saves};
  })();`, context);
  const {ui} = context;
  const fields = [...visuals, ...invisibles, ...ranges, 'hud.show_fps'].map(id => ({
    id, type: ranges.includes(id) ? 'integer' : 'boolean', value: ranges.includes(id) ? 64 : false,
    supported: version === 0 || id !== 'chams.hide_excluded',
  }));
  const state = {fields, version, pid: 17, session: '1', connected: true};
  ui.applyState({...state, host_selection: 47, host_mapping: 'modern_intermediary', host_selection_source: 'shared'});
  assert.equal(online.textContent, 'ONLINE #47');
  assert.match(online.title, /#47.*modern_intermediary.*shared layout/);
  ui.applyState(state);
  assert.equal(online.textContent, 'ONLINE');
  assert.equal(online.title, '');
  assert.equal(requests.length, 0);
  assert.equal(tags.querySelector('span[module]').textContent, 'Remove player tags');
  assert.ok(tags.querySelector('.module-warning-icon'));
  async function toggle(setting, checked, expected) {
    setting.control.checked = checked;
    setting.control.emit('change');
    await ui.saved();
    assert.deepEqual(requests.shift().sort(), expected.map(id => id + ' ' + Number(checked)).sort());
  }
  await toggle(filter, true, version === 0 ? visuals : visuals.slice(0, -1));
  assert.equal(tags.control.checked, true);
  await toggle(tags, false, ['name_tags.hide_excluded']);
  assert.equal(filter.control.indeterminate, true);
  await toggle(invisible, true, invisibles);
  range.control.emit('keydown', {key: 'Home', preventDefault() {}});
  await ui.saved();
  assert.deepEqual(requests.shift(), ranges.map(id => id + ' 0'));

  ui.applyPreset({values: [[ranges[0], 24], [ranges[1], 48], [invisibles[2], 0]]}, false);
  await ui.saved();
  assert.deepEqual(requests.shift(), [ranges[0] + ' 24', ranges[1] + ' 48', invisibles[2] + ' 0']);
  assert.equal(invisible.control.indeterminate, true);
  assert.match(range.title, /各叠层距离不同/);

  // A host can change a previously acknowledged setting in the same live session.
  Object.assign(fields.at(-1), {value: false, desired: true, saved: true, applied: false});
  ui.applyState(state);
  assert.equal(fps.control.checked, false);
  assert.equal(new Map(ui.currentPresetValues()).get('hud.show_fps'), 0);
  ui.applyPreset({values: [['hud.show_fps', 1]]}, false);
  await ui.saved();
  assert.deepEqual(requests.shift(), ['hud.show_fps 1']);
  state.connected = false;
  state.session = '0';
  fields.at(-1).value = null;
  ui.applyState(state);
  assert.equal(fps.control.checked, true);
  assert.equal(new Map(ui.currentPresetValues()).get('hud.show_fps'), 1);
  assert.equal(requests.length, 0);
}

async function checkCompositeColorRow() {
  const holder = element(), swatch = element(), picker = element();
  const inner = element(), hue = element();
  inner.getBoundingClientRect = () => ({left: 0, top: 0, width: 100, height: 100});
  inner.setPointerCapture = () => {};
  hue.getBoundingClientRect = () => ({left: 0, top: 0, width: 100, height: 100});
  hue.setPointerCapture = () => {};
  picker.children['.color-picker-inner'] = inner;
  picker.children['.color-picker-selector'] = element();
  picker.children['.hue-slider-selector'] = element();
  picker.children['.hue-slider-bg'] = hue;
  swatch.setAttribute('aria-disabled', 'false');
  const checkbox = element();
  const label = element();
  label.closest = () => label;
  const setting = element({
    'span[module]': {...element(), textContent: 'Beds'},
    'input[type=checkbox].setting-checkbox': checkbox,
    '.color-picker-holder': holder,
    '.color-picker-button': swatch,
    '.color-picker': picker,
  });
  checkbox.closest = () => label;
  const card = element({'.module-setting': [setting]});
  card.setAttribute('module', 'block-esp');
  const requests = [];
  const fields = [
    {id: 'block_esp.bed', ordinal: 12, type: 'boolean', value: false, supported: true},
    {id: 'block_esp.bed_red', ordinal: 12, type: 'number', value: 1, supported: true},
    {id: 'block_esp.bed_green', ordinal: 12, type: 'number', value: 0, supported: true},
    {id: 'block_esp.bed_blue', ordinal: 12, type: 'number', value: 0, supported: true},
  ];
  const state = {fields, version: 0, pid: 17, session: '1', connected: true};
  const context = {
    location: {hash: ''},
    document: {...element({'.module-card': [card]}), getElementById: () => element()},
    async fetch(url, {body}) {
      assert.equal(url, '/api/settings');
      const [header, ...changes] = body.split('\n');
      assert.equal(header, '17 ' + state.session + ' 0');
      requests.push(changes);
      for (const change of changes) {
        const [id, text] = change.split(' ');
        const field = fields.find(f => f.id === id);
        assert.ok(field, id);
        field.saved = true;
        field.desired = field.type === 'boolean' ? Boolean(+text) : +text;
        field.value = field.desired;
      }
      return {ok: true, text: async () => JSON.stringify(state)};
    },
  };
  const startup = source.lastIndexOf('\n  attach();');
  vm.runInNewContext(source.slice(0, startup) + `
    attachNavigation = attachPresets = attachChat = showCategory = updatePresets = updateChat = () => {};
    attach();
    globalThis.ui = {applyState, saved: () => saves};
  })();`, context);
  const {ui} = context;
  ui.applyState(state);
  assert.equal(checkbox.disabled, false);
  assert.equal(checkbox.checked, false);
  assert.equal(setting.dataset.colorIds, 'block_esp.bed_red block_esp.bed_green block_esp.bed_blue');
  assert.equal(setting.dataset.colorEnable, 'block_esp.bed');
  checkbox.checked = true;
  checkbox.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), ['block_esp.bed 1']);
  assert.equal(swatch.getAttribute('aria-disabled'), 'false');
  swatch.emit('click');
  assert.equal(swatch.getAttribute('aria-expanded'), 'true');
  inner.emit('pointerdown', {type: 'pointerdown', pointerId: 1, button: 0, clientX: 100, clientY: 50});
  inner.emit('pointerup', {type: 'pointerup', pointerId: 1, clientX: 100, clientY: 50});
  await ui.saved();
  assert.deepEqual(requests.shift(), ['block_esp.bed_red 0.5019607843137255', 'block_esp.bed_green 0', 'block_esp.bed_blue 0']);
  assert.equal(swatch.style.backgroundColor, 'rgb(128, 0, 0)');
  checkbox.checked = false;
  checkbox.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), ['block_esp.bed 0']);
}

function uiNode(children = {}) {
  const node = element(children);
  const classes = new Set();
  node.classList = {
    add(...names) { names.forEach(name => classes.add(name)); },
    remove(...names) { names.forEach(name => classes.delete(name)); },
    contains(name) { return classes.has(name); },
    toggle(name, force) {
      const on = force === undefined ? !classes.has(name) : !!force;
      if (on) classes.add(name); else classes.delete(name);
      return on;
    },
  };
  return node;
}

function colorRow(label, settingId) {
  const holder = element(), swatch = element(), picker = uiNode();
  const inner = uiNode(), hue = uiNode();
  inner.getBoundingClientRect = () => ({left: 0, top: 0, width: 100, height: 100});
  inner.setPointerCapture = () => {};
  hue.getBoundingClientRect = () => ({left: 0, top: 0, width: 100, height: 100});
  hue.setPointerCapture = () => {};
  picker.children['.color-picker-inner'] = inner;
  picker.children['.color-picker-selector'] = element();
  picker.children['.hue-slider-selector'] = element();
  picker.children['.hue-slider-bg'] = hue;
  swatch.setAttribute('aria-disabled', 'false');
  const checkbox = uiNode();
  const labelEl = uiNode();
  labelEl.closest = () => labelEl;
  checkbox.closest = () => labelEl;
  const row = uiNode({
    'span[module]': {...element(), textContent: label},
    '.module-warning-icon': {remove() {}},
    'input[type=checkbox].setting-checkbox': checkbox,
    '.color-picker-holder': holder,
    '.color-picker-button': swatch,
    '.color-picker': picker,
  });
  row.control = checkbox;
  row.holder = holder;
  row.swatch = swatch;
  row.inner = inner;
  row.picker = picker;
  row.labelEl = labelEl;
  row.settingId = settingId;
  return row;
}

function sliderRow(label, min, max, step, decimals) {
  const slider = uiNode();
  slider.setAttribute('min', min);
  slider.setAttribute('max', max);
  slider.setAttribute('step', step);
  slider.setAttribute('decimals', decimals);
  slider.setAttribute('data-val', '');
  const row = uiNode({
    'span[module]': {...element(), textContent: label},
    '.module-warning-icon': {remove() {}},
    '.setting-slider': slider,
  });
  row.slider = slider;
  return row;
}

function selectRow(label, id, texts) {
  const select = uiNode();
  select.id = id;
  const labelEl = uiNode();
  labelEl.setAttribute('data-val', '');
  labelEl.textContent = '';
  const hidden = uiNode();
  const menu = uiNode();
  menu.parentElement = uiNode();
  const options = texts.map((textContent, value) => {
    const option = uiNode();
    option.dataset.val = String(value);
    option.setAttribute('data-val', String(value));
    option.textContent = textContent;
    option.setAttribute('for', id);
    option.closest = selector => (selector && selector.includes('.mdl-menu__item') && !option.hidden) ? option : null;
    return option;
  });
  menu.children['.mdl-menu__item'] = options;
  const row = uiNode({
    'span[module]': {...element(), textContent: label},
    '.module-warning-icon': {remove() {}},
    'input.mdl-textfield__input[readonly]': select,
    '.mdl-menu': menu,
  });
  row.select = select;
  row.label = labelEl;
  row.hiddenInput = hidden;
  row.menu = menu;
  row.options = options;
  return row;
}

async function checkGraphics(version) {
  const graphics = selectRow('Graphics', 'options-graphics', ['Fancy', 'Fast']);
  const bloom = sliderRow('Bloom', 0, 1, 0.1, 1);
  const track = uiNode();
  track.getBoundingClientRect = () => ({left: 10, width: 100});
  bloom.slider.children['.setting-slider-bg'] = track;
  bloom.slider.setAttribute('data-val', '0.5');
  const modes = ['block_esp.effect_mode', 'item_esp.effect_mode', 'player_esp.world_box_effect',
    'player_esp.skeleton_effect', 'hud.mode'];
  const strengths = ['block_esp.effect_strength', 'item_esp.effect_strength', 'player_esp.world_box_strength'];
  const fields = [...modes, ...strengths].map(id => ({
    id, type: modes.includes(id) ? 'integer' : 'number', supported: true,
    minimum: 0, maximum: modes.includes(id) ? 1 : 5, value: modes.includes(id) ? 0 : 0.5,
  }));
  const requests = [];
  const state = {fields, version, pid: 17, session: '1', connected: true};
  const document = uiNode({'.module-card': [card('options', graphics, bloom)],
    'label[for="options-graphics"]': graphics.label,
    'input[type=hidden][name="options-graphics"]': graphics.hiddenInput,
    '.mdl-menu__item[for="options-graphics"]': graphics.options});
  const context = {
    location: {hash: ''},
    document: {...document, getElementById: () => uiNode()},
    async fetch(url, {body}) {
      assert.equal(url, '/api/settings');
      const [header, ...changes] = body.split('\n');
      assert.equal(header, '17 ' + state.session + ' ' + version);
      requests.push(changes);
      for (const change of changes) {
        const [id, text] = change.split(' ');
        const field = fields.find(f => f.id === id);
        assert.ok(field?.supported, id);
        field.saved = true;
        field.desired = Number(text);
        if (state.connected) field.value = field.desired;
      }
      return {ok: true, text: async () => JSON.stringify(state)};
    },
  };
  const startup = source.lastIndexOf('\n  attach();');
  vm.runInNewContext(source.slice(0, startup) + `
    attachNavigation = attachPresets = attachChat = showCategory = updatePresets = updateChat = () => {};
    attach();
    globalThis.ui = {applyState, applyPreset, currentPresetValues, saved: () => saves};
  })();`, context);
  const {ui} = context;
  ui.applyState(state);
  assert.equal(graphics.select.disabled, false);
  assert.equal(graphics.title, '');
  assert.equal(bloom.title, '');
  assert.equal(graphics.label.textContent, 'Fancy');
  assert.equal(bloom.slider.getAttribute('data-val'), '0.5');
  assert.equal(bloom.slider.getAttribute('aria-valuemax'), '1');
  assert.equal(requests.length, 0);
  async function choose(mode) {
    graphics.select.emit('click', {});
    assert.ok(graphics.options.every(option => !option.hidden));
    graphics.menu.emit('click', {target: graphics.options[mode]});
    await ui.saved();
    assert.deepEqual(requests.shift(), modes.map(id => id + ' ' + mode));
    assert.equal(graphics.label.textContent, mode ? 'Fast' : 'Fancy');
  }
  const key = async (key, amount) => {
    bloom.slider.emit('keydown', {key, preventDefault() {}});
    await ui.saved();
    assert.deepEqual(requests.shift(), strengths.map(id => id + ' ' + amount));
    assert.equal(bloom.slider.getAttribute('data-val'), amount.toFixed(1));
  };
  await choose(1);
  assert.equal(bloom.slider.getAttribute('data-val'), '0.5');
  await choose(0);
  // A poll can arrive during the wheel debounce. Returning to the value
  // in the HTML snapshot must still save after a drag.
  const pointer = {pointerId: 0, button: 0, clientX: 50};
  track.emit('pointerdown', pointer);
  track.emit('pointerup', pointer);
  await ui.saved();
  assert.deepEqual(requests.shift(), strengths.map(id => id + ' 0.4'));
  const timers = new Set();
  context.setTimeout = callback => { timers.add(callback); return callback; };
  context.clearTimeout = callback => { timers.delete(callback); };
  const flushTimers = async () => {
    for (const callback of timers) callback();
    timers.clear();
    await ui.saved();
  };
  const wheel = deltaY => bloom.slider.emit('wheel', {deltaY, preventDefault() {}});
  wheel(1);
  ui.applyState(state);
  assert.equal(bloom.slider.getAttribute('data-val'), '0.5');
  assert.equal(requests.length, 0);
  await flushTimers();
  assert.deepEqual(requests.shift(), strengths.map(id => id + ' 0.5'));
  wheel(-1);
  wheel(-1);
  assert.equal(bloom.slider.getAttribute('data-val'), '0.3');
  await flushTimers();
  assert.deepEqual(requests.shift(), strengths.map(id => id + ' 0.3'));
  wheel(1);
  await key('Home', 0);
  await flushTimers();
  assert.equal(requests.length, 0);
  await key('End', 1);
  // Importing a mixed preset must not make the visible selection overwrite
  // individual layer settings.
  ui.applyPreset({values: [[modes[1], 1], [strengths[0], 0.3], [strengths[2], 0.7]]}, false);
  await ui.saved();
  assert.deepEqual(requests.shift(), [modes[1] + ' 1', strengths[0] + ' 0.3', strengths[2] + ' 0.7']);
  assert.equal(graphics.label.textContent, 'Fancy');
  assert.match(graphics.title, /Block ESP/);
  assert.match(bloom.title, /Block ESP/);
  assert.equal(new Map(ui.currentPresetValues()).get(strengths[2]), 0.7);
  wheel(1);
  state.connected = false;
  state.session = '0';
  for (const field of fields) field.value = null;
  ui.applyState(state);
  await flushTimers();
  assert.equal(requests.length, 0);
  assert.equal(bloom.slider.getAttribute('data-val'), '0.3');
  await choose(1);
  assert.equal(graphics.title, '');
  await choose(0);
  await key('Home', 0);
  assert.equal(bloom.title, '');
  assert.equal(requests.length, 0);
}

async function checkPlayerBoxAndSkeletonColor() {
  const boxToggle = uiNode({
    'span[module]': {...element(), textContent: 'Box'},
    '.module-warning-icon': {remove() {}},
    'input[type=checkbox].setting-checkbox': uiNode(),
  });
  boxToggle.control = boxToggle.children['input[type=checkbox].setting-checkbox'];
  boxToggle.control.closest = () => uiNode();
  const mode = selectRow('Box mode', 'player-esp-box-mode', ['2D fill', '2D outline', '3D fill', '3D outline']);
  const boxColor = colorRow('Box color', 'player-esp-box-color');
  const thickness = sliderRow('Box thickness', 0.2, 2, 0.01, 2);
  const skeletonColor = colorRow('Skeleton color', 'player-esp-skeleton-color');
  const card = uiNode({
    '.module-setting': [boxToggle, mode, boxColor, thickness, skeletonColor],
  });
  card.setAttribute('module', 'player-esp');
  const specs = [
    ['player_esp.enabled', 'boolean', true],
    ['player_esp.world_boxes', 'boolean', true],
    ['player_esp.world_box_mode', 'integer', 3, 2, 3],
    ['player_esp.world_box_fixed_rgb', 'boolean', true],
    ['player_esp.world_box_red', 'number', 0.2, 0, 1],
    ['player_esp.world_box_green', 'number', 0.3, 0, 1],
    ['player_esp.world_box_blue', 'number', 0.4, 0, 1],
    ['player_esp.world_box_width', 'number', 1.25, 0, 8],
    ['player_esp.screen_box', 'boolean', false],
    ['player_esp.screen_box_mode', 'integer', 0, 0, 1],
    ['player_esp.screen_box_fixed_rgb', 'boolean', false],
    ['player_esp.screen_box_red', 'number', 1, 0, 1],
    ['player_esp.screen_box_green', 'number', 1, 0, 1],
    ['player_esp.screen_box_blue', 'number', 1, 0, 1],
    ['player_esp.screen_box_width', 'number', 1, 0, 8],
    ['player_esp.skeleton_gpu_color', 'integer', 0, 0, 2],
    ['player_esp.skeleton_cpu_red', 'number', 1, 0, 1],
    ['player_esp.skeleton_cpu_green', 'number', 1, 0, 1],
    ['player_esp.skeleton_cpu_blue', 'number', 1, 0, 1],
    ['player_esp.skeleton_red', 'number', 1, 0, 1],
    ['player_esp.skeleton_green', 'number', 1, 0, 1],
    ['player_esp.skeleton_blue', 'number', 1, 0, 1],
  ];
  const fields = specs.map(([id, type, value, minimum, maximum]) => {
    const field = {id, type, value, supported: true};
    if (minimum !== undefined) field.minimum = minimum;
    if (maximum !== undefined) field.maximum = maximum;
    return field;
  });
  const fieldById = id => fields.find(field => field.id === id);
  const state = {fields, version: 0, pid: 17, session: '1', connected: true};
  const requests = [];
  const document = uiNode({'.module-card': [card]});
  document.querySelector = selector => {
    if (selector === 'label[for="player-esp-box-mode"]') return mode.label;
    if (selector === 'input[type=hidden][name="player-esp-box-mode"]') return mode.hiddenInput;
    return null;
  };
  document.querySelectorAll = selector => {
    if (selector === '.mdl-menu__item[for="player-esp-box-mode"]') return mode.options;
    return selector === '.module-card' ? [card] : [];
  };
  const context = {
    location: {hash: ''},
    document: {...document, getElementById: () => uiNode()},
    async fetch(url, {body}) {
      assert.equal(url, '/api/settings');
      const [header, ...changes] = body.split('\n');
      assert.equal(header, '17 ' + state.session + ' 0');
      requests.push(changes);
      for (const change of changes) {
        const [id, text] = change.split(' ');
        const field = fieldById(id);
        assert.ok(field, id);
        const number = Number(text);
        assert.ok(Number.isFinite(number), id);
        field.saved = true;
        field.desired = field.type === 'boolean' ? Boolean(number) : number;
        field.value = field.desired;
      }
      return {ok: true, text: async () => JSON.stringify(state)};
    },
  };
  const startup = source.lastIndexOf('\n  attach();');
  vm.runInNewContext(source.slice(0, startup) + `
    attachNavigation = attachPresets = attachChat = showCategory = updatePresets = updateChat = () => {};
    attach();
    globalThis.ui = {applyState, applyPreset, saved: () => saves};
  })();`, context);
  const {ui} = context;
  ui.applyState(state);
  assert.equal(boxToggle.control.disabled, false);
  assert.equal(boxToggle.control.checked, true);
  assert.equal(mode.label.getAttribute('data-val'), '3');
  assert.equal(mode.label.textContent, '3D outline');
  assert.equal(boxColor.dataset.colorIds, 'player_esp.world_box_red player_esp.world_box_green player_esp.world_box_blue');
  assert.equal(boxColor.dataset.colorEnable, 'player_esp.world_box_fixed_rgb');
  assert.equal(boxColor.control.checked, true);
  assert.equal(thickness.slider.dataset.field, 'player_esp.world_box_width');
  assert.equal(skeletonColor.dataset.colorIds, 'player_esp.skeleton_red player_esp.skeleton_green player_esp.skeleton_blue');
  assert.equal(skeletonColor.dataset.colorEnable, 'player_esp.skeleton_gpu_color');
  assert.equal(skeletonColor.control.checked, false);
  assert.equal(skeletonColor.swatch.getAttribute('aria-disabled'), 'true');

  async function chooseMode(choice) {
    mode.select.emit('click', {});
    for (const option of mode.options) assert.equal(option.hidden, false);
    mode.menu.emit('click', {target: mode.options[choice]});
    await ui.saved();
    return requests.shift();
  }
  assert.deepEqual(await chooseMode(0), [
    'player_esp.enabled 1', 'player_esp.world_boxes 0', 'player_esp.screen_box 1',
    'player_esp.screen_box_mode 0', 'player_esp.screen_box_width 1.25',
    'player_esp.screen_box_fixed_rgb 1', 'player_esp.screen_box_red 0.2',
    'player_esp.screen_box_green 0.3', 'player_esp.screen_box_blue 0.4',
  ]);
  assert.equal(boxToggle.control.checked, true);
  assert.equal(mode.label.textContent, '2D fill');
  assert.equal(boxColor.dataset.colorIds, 'player_esp.screen_box_red player_esp.screen_box_green player_esp.screen_box_blue');
  assert.equal(boxColor.dataset.colorEnable, 'player_esp.screen_box_fixed_rgb');
  assert.equal(boxColor.control.checked, true);
  assert.equal(thickness.slider.dataset.field, 'player_esp.screen_box_width');

  boxColor.control.checked = false;
  boxColor.control.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), ['player_esp.screen_box_fixed_rgb 0']);
  boxColor.control.checked = true;
  boxColor.control.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), ['player_esp.screen_box_fixed_rgb 1']);
  boxColor.swatch.emit('click', {});
  assert.equal(boxColor.swatch.getAttribute('aria-expanded'), 'true');
  boxColor.inner.emit('pointerdown', {type: 'pointerdown', pointerId: 1, button: 0, clientX: 100, clientY: 50});
  boxColor.inner.emit('pointerup', {type: 'pointerup', pointerId: 1, clientX: 100, clientY: 50});
  await ui.saved();
  assert.deepEqual(requests.shift(), [
    'player_esp.screen_box_red 0', 'player_esp.screen_box_green 0.25098039215686274',
    'player_esp.screen_box_blue 0.5019607843137255',
    'player_esp.skeleton_cpu_red 0', 'player_esp.skeleton_cpu_green 0.25098039215686274',
    'player_esp.skeleton_cpu_blue 0.5019607843137255',
  ]);
  thickness.slider.emit('keydown', {key: 'Home', preventDefault() {}});
  await ui.saved();
  assert.deepEqual(requests.shift(), ['player_esp.screen_box_width 0.2']);

  boxToggle.control.checked = false;
  boxToggle.control.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), [
    'player_esp.world_boxes 0', 'player_esp.screen_box 0', 'player_esp.screen_box_mode 0',
  ]);
  assert.equal(boxToggle.control.checked, false);
  assert.equal(mode.label.textContent, '2D fill');
  assert.equal(boxColor.dataset.colorEnable, 'player_esp.screen_box_fixed_rgb');
  assert.equal(thickness.slider.dataset.field, 'player_esp.screen_box_width');

  assert.deepEqual(await chooseMode(3), [
    'player_esp.world_boxes 0', 'player_esp.world_box_mode 3',
    'player_esp.world_box_fixed_rgb 1', 'player_esp.world_box_red 0',
    'player_esp.world_box_green 0.25098039215686274', 'player_esp.world_box_blue 0.5019607843137255',
    'player_esp.world_box_width 0.2', 'player_esp.screen_box 0',
  ]);
  assert.equal(boxToggle.control.checked, false);
  assert.equal(mode.label.textContent, '3D outline');
  assert.equal(boxColor.dataset.colorIds, 'player_esp.world_box_red player_esp.world_box_green player_esp.world_box_blue');
  assert.equal(boxColor.dataset.colorEnable, 'player_esp.world_box_fixed_rgb');
  assert.equal(boxColor.control.checked, true);
  assert.equal(thickness.slider.dataset.field, 'player_esp.world_box_width');
  assert.equal(thickness.slider.getAttribute('data-val'), '0.20');

  boxToggle.control.checked = true;
  boxToggle.control.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), [
    'player_esp.enabled 1', 'player_esp.world_boxes 1', 'player_esp.world_box_mode 3',
    'player_esp.screen_box 0',
  ]);
  assert.equal(boxToggle.control.checked, true);
  boxColor.swatch.emit('click', {});
  boxColor.inner.emit('pointerdown', {type: 'pointerdown', pointerId: 2, button: 0, clientX: 60, clientY: 20});
  boxColor.inner.emit('pointerup', {type: 'pointerup', pointerId: 2, clientX: 60, clientY: 20});
  await ui.saved();
  const worldColor = requests.shift();
  assert.equal(worldColor.length, 6);
  assert.deepEqual(worldColor.slice(3), worldColor.slice(0, 3).map(s => s.replace('world_box_', 'skeleton_cpu_')));
  const cpuRed = fieldById('player_esp.skeleton_cpu_red').value;
  assert.equal(fieldById('player_esp.skeleton_red').value, 1);
  const copiedColor = worldColor.slice(0, 3).map(s => s.replace('world_box_', 'screen_box_'));
  assert.deepEqual(await chooseMode(1), [
    'player_esp.enabled 1', 'player_esp.world_boxes 0', 'player_esp.screen_box 1',
    'player_esp.screen_box_mode 1', 'player_esp.screen_box_width 0.2',
    'player_esp.screen_box_fixed_rgb 1', ...copiedColor,
  ]);
  assert.equal(mode.label.textContent, '2D outline');
  assert.equal(boxToggle.control.checked, true);

  skeletonColor.control.checked = true;
  skeletonColor.control.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), ['player_esp.skeleton_gpu_color 1']);
  assert.equal(fieldById('player_esp.skeleton_gpu_color').value, 1);
  assert.equal(skeletonColor.control.checked, true);
  assert.equal(skeletonColor.swatch.getAttribute('aria-disabled'), 'false');
  skeletonColor.swatch.emit('click', {});
  assert.equal(skeletonColor.swatch.getAttribute('aria-expanded'), 'true');
  skeletonColor.inner.emit('pointerdown', {type: 'pointerdown', pointerId: 1, button: 0, clientX: 100, clientY: 50});
  skeletonColor.inner.emit('pointerup', {type: 'pointerup', pointerId: 1, clientX: 100, clientY: 50});
  await ui.saved();
  assert.deepEqual(requests.shift(), [
    'player_esp.skeleton_red 0.5019607843137255', 'player_esp.skeleton_green 0',
    'player_esp.skeleton_blue 0',
  ]);
  skeletonColor.control.checked = false;
  skeletonColor.control.emit('change');
  await ui.saved();
  assert.deepEqual(requests.shift(), ['player_esp.skeleton_gpu_color 0']);
  assert.equal(skeletonColor.swatch.getAttribute('aria-disabled'), 'true');
  assert.equal(fieldById('player_esp.skeleton_cpu_red').value, cpuRed);

  ui.applyPreset({values: [
    ['player_esp.world_box_blue', 0.25], ['player_esp.skeleton_cpu_blue', 0.5],
    ['player_esp.screen_box_blue', 0.75], ['player_esp.screen_box_width', 1],
  ]}, true);
  await ui.saved();
  assert.deepEqual(requests.shift(), [
    'player_esp.world_box_blue 0.25', 'player_esp.skeleton_cpu_blue 0.5', 'player_esp.screen_box_blue 0.75',
  ]);
  assert.equal(requests.length, 0);
}

(async () => {
  for (const version of [0, 1]) {
    await check(version);
    await checkGraphics(version);
  }
  await checkCompositeColorRow();
  await checkPlayerBoxAndSkeletonColor();
  console.log('Both versions passed Graphics, Bloom, visual controls, independent presets and live/offline state checks.');
})().catch(error => {
  console.error(error);
  process.exitCode = 1;
});
