import assert from 'node:assert/strict';
import {
  HardwareInputController,
  KeyTransport,
  ModeDial,
  MomentarySwitch,
  MultiPositionSwitch,
  RockerSwitch,
  RotaryDial,
  SlideToggle,
  TouchPanel,
} from '../web/js/hardware_controls.js';
import {
  CAMERA_SILHOUETTES,
  renderCameraSvgs,
} from '../web/js/camera_svg.js';
import {
  BodyRenderer,
  normalizeTargetSchema,
} from '../web/js/body_renderer.js';
import {
  formatCameraStatus,
  renderCameraDrawer,
  renderDoctor,
  renderModelRow,
} from '../web/js/monitor.js';
import {
  captureStill,
  getCamera,
  setCamera,
  setCameraLut,
  triggerFlash,
} from '../web/js/api.js';

// 1. KeyTransport: multi-source refcounting + 25ms min hold + strict press->release order
{
  const events = [];
  let now = 1000;
  let slept = 0;

  const kt = new KeyTransport({
    sendPress: async (code) => {
      await new Promise((r) => setTimeout(r, 10));
      events.push(`press:${code}`);
    },
    sendRelease: async (code) => {
      events.push(`release:${code}`);
    },
    nowFn: () => now,
    sleepFn: async (ms) => {
      slept += ms;
      now += ms;
    },
    minHoldMs: 25,
  });

  const fakeBtn = {
    classes: new Set(),
    classList: {
      add(c) { fakeBtn.classes.add(c); },
      remove(c) { fakeBtn.classes.delete(c); },
    },
  };

  assert.equal(kt.acquire('0x150100F0', 'ptr:1', fakeBtn), true);
  assert.equal(kt.acquire('0x150100F0', 'kbd:m', fakeBtn), false);
  assert.equal(fakeBtn.classes.has('is-active'), true);

  // Releasing pointer while keyboard still holds must NOT release key
  assert.equal(await kt.release('0x150100F0', 'ptr:1'), false);
  assert.equal(kt.isHeld('0x150100F0'), true);
  await new Promise((r) => setTimeout(r, 15));
  assert.deepEqual(events, ['press:0x150100F0']);

  // Releasing last source 5ms after press pads to 25ms and emits release after press
  now += 5;
  assert.equal(await kt.release('0x150100F0', 'kbd:m'), true);
  assert.equal(kt.isHeld('0x150100F0'), false);
  assert.equal(fakeBtn.classes.has('is-active'), false);
  assert.equal(slept, 20);
  assert.deepEqual(events, ['press:0x150100F0', 'release:0x150100F0']);
}

// 2. KeyTransport: <25ms rapid double-tap strict FIFO ordering
{
  const events = [];
  let now = 2000;
  const kt = new KeyTransport({
    sendPress: async (code) => events.push(`press:${code}`),
    sendRelease: async (code) => events.push(`release:${code}`),
    nowFn: () => now,
    sleepFn: async (ms) => {
      await new Promise((r) => setTimeout(r, 5));
      now += ms;
    },
    minHoldMs: 25,
  });

  kt.acquire('0x15010020', 'ptr:1');
  now += 5;
  const rel1 = kt.release('0x15010020', 'ptr:1');
  // Second tap before 25ms sleep finishes
  kt.acquire('0x15010020', 'ptr:2');
  now += 5;
  const rel2 = kt.release('0x15010020', 'ptr:2');
  await Promise.all([rel1, rel2]);

  assert.deepEqual(events, [
    'press:0x15010020',
    'release:0x15010020',
    'press:0x15010020',
    'release:0x15010020',
  ]);
}

// 3. MomentarySwitch: multi-finger guard + Shift dynamic shutter code isolation
{
  const events = [];
  const kt = new KeyTransport({
    sendPress: async (c) => events.push(`press:${c}`),
    sendRelease: async (c) => events.push(`release:${c}`),
    minHoldMs: 0,
  });
  const sw = new MomentarySwitch({
    el: null,
    getCode: (e) => (e.shiftKey ? 'S2' : 'S1'),
    transport: kt,
    id: 'shutter',
  });

  assert.equal(sw.pressPointer(1, { shiftKey: false }), true);
  assert.equal(sw.pressPointer(2, { shiftKey: true }), false, 'Second finger must be ignored');
  assert.equal(sw.releasePointer(2), false);
  assert.equal(sw.releasePointer(1), true);
  await new Promise((r) => setTimeout(r, 5));
  assert.deepEqual(events, ['press:S1', 'release:S1']);
}

// 4. RockerSwitch: rapid W -> T -> W cross-slide serialized via public API
{
  const events = [];
  const kt = new KeyTransport({
    sendPress: async (c) => events.push(`press:${c}`),
    sendRelease: async (c) => events.push(`release:${c}`),
    minHoldMs: 0,
  });
  const rocker = new RockerSwitch({
    leftEl: null,
    rightEl: null,
    leftCode: 'W',
    rightCode: 'T',
    transport: kt,
    id: 'zoom',
  });

  assert.equal(rocker.pressPointer('left', 1), true);
  await rocker.movePointerTo('right');
  await rocker.movePointerTo('left');
  await rocker.reset();

  assert.deepEqual(events, ['press:W', 'release:W', 'press:T', 'release:T', 'press:W', 'release:W']);
}

// 5. RotaryDial: linear (drag vs tap) & radial (wrap across +/- PI + center deadzone)
{
  const steps = [];
  const lin = new RotaryDial({
    mode: 'linear',
    stepPx: 18,
    dragThresholdPx: 5,
    onStep: (d) => steps.push(d),
  });
  lin.begin(100, -1);
  lin.move(102);
  lin.end(true);
  assert.deepEqual(steps, [-1]);

  lin.begin(100, -1);
  lin.move(120);
  lin.move(138);
  assert.equal(lin.end(true), true, 'Dragged dial must suppress tap');
  assert.deepEqual(steps, [-1, 1, 1]);

  const radSteps = [];
  const rad = new RotaryDial({
    mode: 'radial',
    stepDeg: 22,
    deadzonePx: 8,
    onStep: (d) => radSteps.push(d),
  });
  const deg = (d) => (d * Math.PI) / 180;
  rad.begin(deg(170));
  rad.moveRadialOffset(2, 2); // < 8px deadzone -> ignored
  assert.deepEqual(radSteps, []);
  rad.move(deg(-165)); // +25 deg across +/- PI
  rad.move(deg(165));  // -30 deg across +/- PI
  rad.end(false);
  assert.deepEqual(radSteps, [1, -1]);
}

// 6. SlideToggle: left=off, right=on, tap=toggle & pointer/keyboard mutual exclusion
{
  const actions = [];
  const toggle = new SlideToggle({ thresholdPx: 14, onAction: (a) => actions.push(a) });
  assert.equal(toggle.resolveAction(-20), 'off');
  assert.equal(toggle.resolveAction(20), 'on');
  assert.equal(toggle.resolveAction(5), 'toggle');

  assert.equal(toggle.tryPointerDown(1, 100), true);
  assert.equal(toggle.tryKeyDown(), false, 'Keyboard blocked while pointer holds power');
  assert.equal(toggle.tryPointerUp(1, 120, true), true);
  assert.equal(toggle.tryKeyDown(), true);
  assert.equal(toggle.tryPointerDown(2, 100), false, 'Pointer blocked while keyboard holds power');
  assert.equal(toggle.tryKeyUp(), true);
  assert.deepEqual(actions, ['on', 'toggle']);
}

// 7. TouchPanel + HardwareInputController.resetAll(): coalescing & last valid coord
{
  const log = [];
  const kt = new KeyTransport({
    sendPress: async (c) => log.push(`press:${c}`),
    sendRelease: async (c) => log.push(`release:${c}`),
    minHoldMs: 0,
  });
  const ctrl = new HardwareInputController(kt);
  const touch = ctrl.register(
    new TouchPanel({
      sendTouch: async (action, pt) => {
        if (action === 'down') await new Promise((r) => setTimeout(r, 8));
        log.push(`${action}:${pt.x},${pt.y}`);
      },
    }),
  );

  kt.acquire('0x15010040', 'kbd:enter');
  assert.equal(touch.down({ x: 80, y: 120 }), true);
  assert.equal(touch.down({ x: 10, y: 10 }), false, 'Second touch down ignored while active');
  touch.move({ x: 95, y: 140 });
  touch.move({ x: 160, y: 240 });
  await ctrl.resetAll();

  assert.equal(kt.isHeld('0x15010040'), false);
  assert.equal(touch.isActive(), false);
  assert.ok(log.includes('down:80,120'));
  assert.ok(log.includes('up:160,240'));
  assert.ok(log.includes('release:0x15010040'));
}

// 8. ModeDial: discrete multi-position dial (wheel/step, drag vs click, ArrowLeft/ArrowRight)
{
  const changes = [];
  const dial = new ModeDial({
    positions: [
      { id: 'AUTO', label: 'AUTO', value: 1 },
      { id: 'P', label: 'P', value: 3 },
      { id: 'A', label: 'A', value: 5 },
      { id: 'S', label: 'S', value: 4 },
      { id: 'M', label: 'M', value: 6 },
    ],
    value: 'P',
    stepPx: 20,
    dragThresholdPx: 5,
    onChange: (pos, idx) => changes.push(`${pos.id}:${idx}`),
  });

  assert.equal(dial.currentPosition().id, 'P');
  assert.equal(dial.currentIndex(), 1);

  // Keyboard ArrowLeft / ArrowRight + wrap
  dial.handleKeyDown({ key: 'ArrowLeft' });
  dial.handleKeyDown({ key: 'ArrowLeft' }); // wraps to M (index 4)
  dial.handleKeyDown({ key: 'ArrowRight' }); // wraps back to AUTO (index 0)

  // Click without drag
  dial.begin(100, 1);
  dial.move(102);
  assert.equal(dial.end(true), false);

  // Drag across 2 steps
  dial.begin(100, -1);
  dial.move(122);
  dial.move(144);
  assert.equal(dial.end(true), true);

  assert.deepEqual(changes, ['AUTO:0', 'M:4', 'AUTO:0', 'P:1', 'A:2', 'S:3']);
}

// 9. MultiPositionSwitch: 2/3-way toggle (cycle, selectPosition, ArrowLeft/ArrowRight)
{
  const changes = [];
  const sw = new MultiPositionSwitch({
    positions: [
      { id: 'still', label: '照片', value: 1 },
      { id: 'movie', label: '视频', value: 2 },
      { id: 'sq', label: 'S&Q', value: 3 },
    ],
    value: 'still',
    onChange: (pos, idx) => changes.push(`${pos.id}:${idx}`),
  });

  assert.equal(sw.currentPosition().id, 'still');
  sw.cycle(1);
  sw.cycle(1);
  sw.cycle(1); // wraps back to still
  sw.selectPosition('sq');
  sw.handleKeyDown({ key: 'ArrowLeft' }); // movie
  sw.handleKeyDown({ key: 'ArrowLeft' }); // still
  sw.handleKeyDown({ key: 'ArrowLeft' }); // clamped at 0 -> no change

  assert.deepEqual(changes, ['movie:1', 'sq:2', 'still:0', 'sq:2', 'movie:1', 'still:0']);
}

// 10. camera_svg.js: all 4 silhouettes render valid 1024x584 / 1024x543 SVGs with aligned controls
{
  assert.deepEqual(CAMERA_SILHOUETTES, [
    'zv-compact',
    'a7c-rangefinder',
    'a7-evf-body',
    'fx-cinema-cage',
  ]);

  for (const silhouette of CAMERA_SILHOUETTES) {
    const { topSvg, rearSvg } = renderCameraSvgs({
      silhouette,
      badge: `SONY-${silhouette}`,
      lcd: { left: 18, top: 20, width: 48, height: 68 },
      top_controls: [
        { id: 'mode', type: 'mode_dial', label: 'S&Q', rect: { left: 25, top: 35, width: 12, height: 20 } },
        { id: 'shutter', type: 'shutter', label: 'SHUTTER', rect: { left: 76, top: 36, width: 7, height: 12 } },
      ],
      rear_controls: [
        { id: 'menu', type: 'momentary', label: 'MENU', rect: { left: 72, top: 18, width: 6, height: 11 } },
      ],
    });

    assert.ok(topSvg.includes('viewBox="0 0 1024 584"'), `${silhouette} top viewBox`);
    assert.ok(rearSvg.includes('viewBox="0 0 1024 543"'), `${silhouette} rear viewBox`);
    assert.ok(topSvg.includes(`data-silhouette="${silhouette}"`));
    assert.ok(rearSvg.includes(`data-silhouette="${silhouette}"`));
    assert.ok(topSvg.includes('S&amp;Q'), 'XML-escaped label in top SVG');
    assert.ok(rearSvg.includes('MENU'), 'Control label in rear SVG');
    assert.ok(topSvg.includes('#1b1e23'), 'Dark-anodized palette');
  }
}

// 11. body_renderer.js: schema normalization + AbortController cleanup on model switch
{
  const norm = normalizeTargetSchema({
    id: 'a7m4',
    name: 'Sony A7 IV',
    soc: 'CXD90057',
    capabilities: { mode_dial: true, sd_hotplug: true, extra_dials: ['front', 'rear'] },
    body: {
      silhouette: 'a7-evf-body',
      lcd: { x: 18, y: 22, w: 48, h: 66 },
      controls: [
        { id: 'menu', stage: 'rear', type: 'momentary', code: '0x10', shortcut: 'm', x: 70, y: 20, w: 6, h: 10 },
        { id: 'mode', stage: 'top', type: 'mode_dial', positions: ['AUTO', 'P', 'M'], x: 30, y: 40, w: 12, h: 20 },
      ],
    },
  });

  assert.equal(norm.id, 'a7m4');
  assert.equal(norm.body.silhouette, 'a7-evf-body');
  assert.equal(norm.body.lcd.left, '18%');
  assert.equal(norm.body.top_controls.length, 1);
  assert.equal(norm.body.rear_controls.length, 1);
  assert.equal(norm.capabilities.mode_dial, true);
  assert.equal(norm.capabilities.sd_hotplug, true);

  // Mock DOM EventTargets to verify AbortController tears down listeners on switch
  function makeMockNode(tagName = 'DIV') {
    const target = new EventTarget();
    target.tagName = tagName;
    target.style = {};
    target.dataset = {};
    target.children = [];
    target.classList = {
      _set: new Set(),
      add(c) { this._set.add(c); },
      remove(c) { this._set.delete(c); },
      contains(c) { return this._set.has(c); },
      toggle(c, f) { if (f) this._set.add(c); else this._set.delete(c); },
    };
    target.setAttribute = () => {};
    target.querySelectorAll = () => [];
    target.querySelector = () => null;
    target.appendChild = (ch) => { target.children.push(ch); return ch; };
    target.insertBefore = (ch) => { target.children.unshift(ch); return ch; };
    target.remove = () => {};
    return target;
  }

  const win = new EventTarget();
  const doc = new EventTarget();
  doc.createElement = (tag) => makeMockNode(tag.toUpperCase());
  doc.querySelectorAll = () => [];
  doc.querySelector = () => null;

  const events = [];
  const kt = new KeyTransport({
    sendPress: async (c) => events.push(`press:${c}`),
    sendRelease: async (c) => events.push(`release:${c}`),
    minHoldMs: 0,
  });

  const renderer = new BodyRenderer({
    topStage: makeMockNode('SECTION'),
    rearStage: makeMockNode('SECTION'),
    lcdViewport: makeMockNode('DIV'),
    doc,
    win,
    transport: kt,
  });

  // Mount model 1 with shortcut 'm' -> code '0xA1'
  renderer.render({
    id: 'm1',
    body: {
      top_controls: [],
      rear_controls: [{ id: 'menu', type: 'momentary', code: '0xA1', shortcut: 'm', rect: { left: 70, top: 20, width: 6, height: 10 } }],
    },
  });

  // Switch to model 2 with shortcut 'm' -> code '0xB2'
  renderer.render({
    id: 'm2',
    body: {
      top_controls: [],
      rear_controls: [{ id: 'menu', type: 'momentary', code: '0xB2', shortcut: 'm', rect: { left: 70, top: 20, width: 6, height: 10 } }],
    },
  });

  // Dispatching 'm' on win must ONLY trigger model 2's code (0xB2), never leaked 0xA1!
  const kd = new Event('keydown');
  kd.key = 'm';
  win.dispatchEvent(kd);
  const ku = new Event('keyup');
  ku.key = 'm';
  win.dispatchEvent(ku);

  await new Promise((r) => setTimeout(r, 10));
  assert.deepEqual(events, ['press:0xB2', 'release:0xB2']);
  renderer.dispose();
}

// 12. monitor.js: flat-btn model row & plain-text doctor log rendering
{
  const prevDoc = globalThis.document;
  function makeDomNode(tagName) {
    const attrs = new Map();
    const node = {
      tagName,
      className: '',
      dataset: {},
      children: [],
      textContent: '',
      setAttribute(k, v) { attrs.set(k, String(v)); },
      getAttribute(k) { return attrs.get(k); },
      appendChild(ch) { this.children.push(ch); return ch; },
      replaceChildren() { this.children = []; },
    };
    return node;
  }
  globalThis.document = {
    createElement: (tag) => makeDomNode(tag.toUpperCase()),
    createTextNode: (text) => ({ nodeType: 3, textContent: String(text) }),
  };

  try {
    const modelRow = makeDomNode('DIV');
    renderModelRow(
      { currentModel: 'a7m4' },
      { modelRow },
      [
        { id: 'zve10', name: 'ZV-E10', soc: 'CXD90045', preflight_ok: true },
        { id: 'a7m4', name: 'A7 IV', soc: 'CXD90057', preflight_ok: false },
      ],
    );
    assert.equal(modelRow.children.length, 2);
    assert.equal(modelRow.children[0].className, 'flat-btn');
    assert.equal(modelRow.children[0].getAttribute('aria-pressed'), 'false');
    assert.equal(modelRow.children[1].className, 'flat-btn');
    assert.equal(modelRow.children[1].getAttribute('aria-pressed'), 'true');
    assert.equal(modelRow.children[1].children[0].className, 'readiness-dot is-missing');
  } finally {
    globalThis.document = prevDoc;
  }

  const doctorSummary = { textContent: '' };
  const doctorBox = { textContent: '' };
  renderDoctor(
    { doctorSummary, doctorBox },
    {
      external_dir: '/ext/sony',
      config_path: '/cfg/resources.json',
      targets: [
        {
          id: 'zve10',
          soc: 'CXD90045',
          preflight_ok: true,
          repo_resources: [{ id: 'kernel', path: 'targets/zve10/zImage', exists: true }],
          external_resources: [{ id: 'nand', path: '/ext/sony/zve10.bin', exists: true }],
        },
        {
          id: 'a7m4',
          soc: 'CXD90057',
          preflight_ok: false,
          repo_resources: [],
          external_resources: [{ id: 'fw', path: 'unconfigured', exists: false }],
        },
      ],
    },
  );
  assert.equal(doctorSummary.textContent, '资源: 1/2 就绪');
  assert.ok(doctorBox.textContent.includes('external_dir: /ext/sony'));
  assert.ok(doctorBox.textContent.includes('[READY] zve10 (CXD90045)'));
  assert.ok(doctorBox.textContent.includes('[repo] kernel: targets/zve10/zImage (OK)'));
  assert.ok(doctorBox.textContent.includes('[MISSING] a7m4 (CXD90057)'));
  assert.ok(doctorBox.textContent.includes('setup: python3 sim.py resources --target a7m4'));
}

// 13. api.js camera helpers (200 OK & 404 graceful fallback) + monitor.js camera drawer rendering
{
  const prevFetch = globalThis.fetch;
  const calls = [];
  try {
    globalThis.fetch = async (url, opts = {}) => {
      calls.push({ url, method: opts.method || 'GET', body: opts.body || null });
      if (url === '/api/camera' && (!opts.method || opts.method === 'GET')) {
        return {
          ok: true,
          status: 200,
          json: async () => ({ ok: true, camera: { exp_mode: 'A', iso: 400 } }),
        };
      }
      return {
        ok: true,
        status: 200,
        json: async () => ({ ok: true, file: 'DSC00001.JPG', flash_fired: true }),
      };
    };

    const g = await getCamera();
    assert.equal(g.ok, true);
    assert.equal(g.camera.exp_mode, 'A');

    const s = await setCamera({ wb_kelvin: 6500 });
    assert.equal(s.ok, true);

    const c = await captureStill();
    assert.equal(c.file, 'DSC00001.JPG');
    assert.equal(c.flash_fired, true);

    const f = await triggerFlash('test');
    assert.equal(f.ok, true);

    const l = await setCameraLut({ clear: true });
    assert.equal(l.ok, true);
    assert.equal(calls.length, 5);

    // 404 fallback must be silent & return { ok: false, unsupported: true }
    globalThis.fetch = async () => ({ ok: false, status: 404, json: async () => ({}) });
    const g404 = await getCamera();
    assert.deepEqual(g404, { ok: false, unsupported: true });
    const s404 = await setCamera({ iso: 800 });
    assert.deepEqual(s404, { ok: false, unsupported: true });
  } finally {
    globalThis.fetch = prevFetch;
  }

  const fmt = formatCameraStatus({
    flash_ready: false,
    last_shot_file: 'DSC00007.JPG',
    ev_comp: 1.3,
    flash_comp: -0.5,
    focal_mm: 35,
    focus_dist_m: 1.25,
    wb_kelvin: 4200,
    wb_ab: 2,
    wb_gm: -1,
  });
  assert.equal(fmt.flashText, '回电中');
  assert.equal(fmt.flashReady, false);
  assert.equal(fmt.lastShot, 'DSC00007.JPG');
  assert.equal(fmt.evText, '+1.3');
  assert.equal(fmt.flashCompText, '-0.5');
  assert.equal(fmt.focalText, '35mm');
  assert.equal(fmt.focusDistText, '1.25m');
  assert.equal(fmt.kelvinText, '4200K');
  assert.equal(fmt.abText, '+2');
  assert.equal(fmt.gmText, '-1');

  const makeBadge = () => ({
    textContent: '',
    hidden: false,
    classes: new Set(),
    classList: {
      toggle(c, on) {
        if (on) this._owner.classes.add(c);
        else this._owner.classes.delete(c);
      },
    },
  });
  const camFlashBadge = makeBadge();
  camFlashBadge.classList._owner = camFlashBadge;

  const mockEl = {
    camFlashBadge,
    camLastShot: { textContent: '' },
    camFlashCompVal: { textContent: '' },
    camEvVal: { textContent: '' },
    camFocalVal: { textContent: '' },
    camFocusDistVal: { textContent: '' },
    camWbKelvinVal: { textContent: '' },
    camWbAbVal: { textContent: '' },
    camWbGmVal: { textContent: '' },
    camExpMode: { value: '' },
    camShutter: { value: '' },
    camStyle: { value: '' },
  };
  renderCameraDrawer({}, mockEl, {
    flash_ready: true,
    last_shot_file: 'DSC00008.JPG',
    exp_mode: 'M',
    shutter_num: 1,
    shutter_den: 500,
    creative_style: 'fl',
    ev_comp: -1.0,
    focal_mm: 50,
    focus_dist_m: 3.5,
    wb_kelvin: 6500,
  });
  assert.equal(mockEl.camFlashBadge.textContent, '闪光就绪');
  assert.equal(mockEl.camFlashBadge.classes.has('is-on'), true);
  assert.equal(mockEl.camLastShot.textContent, 'DSC00008.JPG');
  assert.equal(mockEl.camExpMode.value, 'M');
  assert.equal(mockEl.camShutter.value, '1/500');
  assert.equal(mockEl.camStyle.value, 'fl');
  assert.equal(mockEl.camEvVal.textContent, '-1.0');

  // Dynamic <option> fallback for non-standard aperture_x10 / shutter / iso
  const prevDoc2 = globalThis.document;
  globalThis.document = {
    createElement: () => ({ value: '', textContent: '' }),
  };
  try {
    const makeSelect = (initialOpts) => ({
      options: initialOpts.map((v) => ({ value: v, textContent: v })),
      value: initialOpts[0] || '',
      appendChild(opt) { this.options.push(opt); },
    });
    const dynEl = {
      camAperture: makeSelect(['14', '35', '56']),
      camShutter: makeSelect(['1/125', '1/60']),
      camIso: makeSelect(['0', '100', '400']),
    };
    renderCameraDrawer({}, dynEl, {
      aperture_x10: 50,
      shutter_num: 1,
      shutter_den: 100,
      iso: 640,
    });
    assert.equal(dynEl.camAperture.value, '50');
    assert.equal(dynEl.camAperture.options.at(-1).textContent, 'F5.0');
    assert.equal(dynEl.camShutter.value, '1/100');
    assert.equal(dynEl.camIso.value, '640');
  } finally {
    globalThis.document = prevDoc2;
  }
}

console.log('TEST_WEB_INPUT_PASS');
