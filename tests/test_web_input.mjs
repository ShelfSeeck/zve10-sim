import assert from 'node:assert/strict';
import {
  HardwareInputController,
  KeyTransport,
  ModeDial,
  MomentarySwitch,
  MultiPositionSwitch,
  RockerSwitch,
  RotaryDial,
  ShutterSwitch,
  SlideToggle,
  TouchPanel,
  WheelAccumulator,
} from '../web/js/hardware_controls.js';
import {
  CAMERA_SILHOUETTES,
  renderCameraSvgs,
} from '../web/js/camera_svg.js';
import {
  BodyRenderer,
  normalizeTargetSchema,
  updateCapabilityStrip,
} from '../web/js/body_renderer.js';
import {
  formatCameraStatus,
  pollDoctor,
  pollLogs,
  pollState,
  pollTargets,
  renderCameraDrawer,
  renderDoctor,
  renderModelRow,
  setupStreamRecovery,
} from '../web/js/monitor.js';
import { handlePowerAction } from '../web/js/input.js';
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

// 14. ShutterSwitch: 2-stage S1->S2->S2 up->S1 up, Alt/off-button S1-only, Shift still shoots, Space/Alt+Space
{
  const makeShutter = () => {
    const events = [];
    const kt = new KeyTransport({
      sendPress: async (c) => {
        await new Promise((r) => setTimeout(r, 4));
        events.push(`press:${c}`);
      },
      sendRelease: async (c) => {
        events.push(`release:${c}`);
      },
      minHoldMs: 0,
    });
    const sw = new ShutterSwitch({ s1Code: 'S1', s2Code: 'S2', transport: kt, id: 'shutter' });
    return { events, sw, kt };
  };

  // Normal click shoots S1 -> S2 -> release S2 -> release S1
  const sNormal = makeShutter();
  assert.equal(sNormal.sw.pressPointer(1, {}), true);
  assert.equal(sNormal.sw.pressPointer(2, {}), false, 'Second pointer ignored');
  await sNormal.sw.releasePointer(1, { inside: true });
  assert.deepEqual(sNormal.events, ['press:S1', 'press:S2', 'release:S2', 'release:S1']);

  // Alt+Click does S1-only AF lock
  const sAlt = makeShutter();
  sAlt.sw.pressPointer(1, { altKey: true });
  await sAlt.sw.releasePointer(1, { inside: true });
  assert.deepEqual(sAlt.events, ['press:S1', 'release:S1']);

  // Dragging pointer off button before release cancels S2 (S1-only)
  const sOff = makeShutter();
  sOff.sw.pressPointer(1, {});
  await sOff.sw.releasePointer(1, { inside: false });
  assert.deepEqual(sOff.events, ['press:S1', 'release:S1']);

  // Shift+Click still shoots full 2-stage S1 -> S2
  const sShift = makeShutter();
  sShift.sw.pressPointer(1, { shiftKey: true });
  await sShift.sw.releasePointer(1, { inside: true });
  assert.deepEqual(sShift.events, ['press:S1', 'press:S2', 'release:S2', 'release:S1']);

  // Keyboard Space shoots S1 -> S2; Alt+Space does S1-only; reset cancels S2
  const sKbd = makeShutter();
  sKbd.sw.pressKey('space', {});
  await sKbd.sw.releaseKey({});
  sKbd.sw.pressKey('space', { altKey: true });
  await sKbd.sw.releaseKey({});
  sKbd.sw.pressKey('space', {});
  await sKbd.sw.reset();
  assert.deepEqual(sKbd.events, [
    'press:S1', 'press:S2', 'release:S2', 'release:S1',
    'press:S1', 'release:S1',
    'press:S1', 'release:S1',
  ]);
}

// 15. WheelAccumulator: dominant axis, ignore 0, discrete immediate, touchpad 24px + 200ms idle reset
{
  let now = 1000;
  const wa = new WheelAccumulator({ thresholdPx: 24, discreteThresholdPx: 40, idleResetMs: 200, nowFn: () => now });
  assert.equal(wa.consume({ deltaY: 0, deltaX: 0 }), 0);
  assert.equal(wa.consume({ deltaY: 0, deltaX: 12 }), 0); // dominant axis deltaX, accumulates 12
  assert.equal(wa.consume({ deltaY: 0, deltaX: 14 }), 1); // total 26 -> 1 step, remainder 2
  assert.equal(wa.consume({ deltaY: -10, deltaX: 0 }), 0); // direction flip resets remainder
  now += 250; // idle reset
  assert.equal(wa.consume({ deltaY: -20, deltaX: 0 }), 0);
  assert.equal(wa.consume({ deltaY: -4, deltaX: 0 }), -1); // total -24 -> -1 step
  assert.equal(wa.consume({ deltaY: 120, deltaX: 0, deltaMode: 0 }), 1); // discrete notch
  assert.equal(wa.consume({ deltaY: -3, deltaX: 0, deltaMode: 1 }), -1); // line-mode discrete notch
}

// 16. RotaryDial: linear 5-17px deadzone fix, radial _didDrag & deadzone exit re-anchor, .dial-half keyboard
{
  const linSteps = [];
  const lin = new RotaryDial({
    mode: 'linear',
    stepPx: 18,
    dragThresholdPx: 5,
    onStep: (d) => linSteps.push(d),
  });
  lin.begin(100, -1);
  lin.move(110); // 10px drag (>= 5, < 18) previously emitted nothing and suppressed tap!
  assert.equal(lin.end(true), true);
  assert.deepEqual(linSteps, [1]);

  // Negative short drag emits -1
  lin.begin(100, 1);
  lin.move(90);
  lin.end(true);
  assert.deepEqual(linSteps, [1, -1]);

  // Full drag >= stepPx does NOT emit extra trailing step on end
  lin.begin(100, -1);
  lin.move(118);
  lin.move(124); // +6 remainder after already emitting 1 step
  lin.end(true);
  assert.deepEqual(linSteps, [1, -1, 1]);

  // Radial deadzone re-anchor prevents ~180 deg jump when crossing center
  const radSteps = [];
  const rad = new RotaryDial({
    mode: 'radial',
    stepDeg: 22,
    deadzonePx: 8,
    onStep: (d) => radSteps.push(d),
  });
  rad.begin(0);
  assert.equal(rad.moveRadialOffset(20, 0), 0); // angle 0
  assert.equal(rad.moveRadialOffset(1, 1), 0);  // inside deadzone
  assert.equal(rad.moveRadialOffset(-20, 0), 0); // exits deadzone opposite side -> re-anchors, NO jump!
  assert.equal(rad.moveRadialOffset(-20, -10), 1); // ~+26 deg clockwise from PI -> +1 step
  assert.equal(rad.end(false), true, 'Radial motion must mark _didDrag = true');
  assert.deepEqual(radSteps, [1]);

  // Keyboard Enter/Space on .dial-half triggers step & stops propagation
  const kbdSteps = [];
  const dialEl = new EventTarget();
  dialEl.classList = { add() {}, remove() {} };
  new RotaryDial({ el: dialEl, mode: 'linear', onStep: (d) => kbdSteps.push(d) });
  let stopped = false;
  let prevented = false;
  const kd = new Event('keydown');
  kd.key = 'Enter';
  Object.defineProperty(kd, 'target', { value: { closest: (sel) => (sel === '.dial-half' ? { dataset: { delta: '-1' } } : null) } });
  kd.preventDefault = () => { prevented = true; };
  kd.stopPropagation = () => { stopped = true; };
  dialEl.dispatchEvent(kd);
  assert.equal(prevented, true);
  assert.equal(stopped, true);
  assert.deepEqual(kbdSteps, [-1]);
}

// 17. TouchPanel: fast swipe injects midpoint + final move, flip inversion, dynamic bounds, HUD hide
{
  const log = [];
  let flipped = true;
  const hud = { hidden: false, textContent: '' };
  const el = new EventTarget();
  el.getBoundingClientRect = () => ({ left: 0, top: 0, width: 400, height: 300 });
  el.setPointerCapture = () => {};

  const touch = new TouchPanel({
    el,
    hudEl: hud,
    isFlipped: () => flipped,
    getBounds: () => ({ width: 800, height: 600 }),
    sendTouch: async (action, pt) => {
      if (action === 'down') await new Promise((r) => setTimeout(r, 10));
      log.push(`${action}:${pt.x},${pt.y}`);
    },
  });

  // Dynamic bounds + 180-deg flip inversion: (0, 0) maps to (799, 599)
  assert.deepEqual(touch._mapPoint({ clientX: 0, clientY: 0 }), { x: 799, y: 599 });
  assert.deepEqual(touch._mapPoint({ clientX: 400, clientY: 300 }), { x: 0, y: 0 });
  flipped = false;
  assert.deepEqual(touch._mapPoint({ clientX: 200, clientY: 150 }), { x: 400, y: 300 });

  // Fast swipe while down HTTP POST is still in-flight injects midpoint + final move
  touch.down({ x: 10, y: 200 });
  touch.move({ x: 110, y: 200 });
  await touch.up({ x: 110, y: 200 });
  assert.deepEqual(log, ['down:10,200', 'move:60,200', 'move:110,200', 'up:110,200']);

  // pointercancel hides HUD and does NOT inject synthetic swipe
  const cancelLog = [];
  const cancelTouch = new TouchPanel({
    el,
    hudEl: hud,
    sendTouch: async (action, pt) => {
      if (action === 'down') await new Promise((r) => setTimeout(r, 5));
      cancelLog.push(`${action}:${pt.x},${pt.y}`);
    },
  });
  hud.hidden = false;
  cancelTouch._ptrId = 7;
  cancelTouch.down({ x: 0, y: 0 });
  const pc = new Event('pointercancel');
  pc.pointerId = 7;
  pc.pointerType = 'touch';
  pc.clientX = 400;
  pc.clientY = 300;
  el.dispatchEvent(pc);
  await new Promise((r) => setTimeout(r, 20));
  assert.equal(hud.hidden, true);
  assert.deepEqual(cancelLog, ['down:0,0', 'up:639,479']);
}

// 18. MultiPositionSwitch: clicking active segment cycles + handleKeyDown stops propagation
{
  const changes = [];
  const swEl = new EventTarget();
  swEl.dataset = {};
  swEl.setAttribute = () => {};
  swEl.querySelectorAll = () => [];
  swEl.querySelector = () => null;
  const sw = new MultiPositionSwitch({
    el: swEl,
    positions: [
      { id: 'still', label: '照片', value: 1 },
      { id: 'movie', label: '视频', value: 2 },
      { id: 'sq', label: 'S&Q', value: 3 },
    ],
    value: 'still',
    onChange: (pos) => changes.push(pos.id),
  });

  // Clicking the active segment (index 0) cycles to movie (index 1)
  const clickEv = new Event('click');
  Object.defineProperty(clickEv, 'target', {
    value: { closest: (sel) => (sel === '[data-switch-index]' ? { dataset: { switchIndex: '0' } } : null) },
  });
  swEl.dispatchEvent(clickEv);
  assert.equal(sw.currentPosition().id, 'movie');

  let stopped = false;
  sw.handleKeyDown({ key: 'ArrowRight', preventDefault() {}, stopPropagation() { stopped = true; } });
  assert.equal(stopped, true);
  assert.deepEqual(changes, ['movie', 'sq']);
}

// 19. BodyRenderer: delegated wheel over D-pad, case-insensitive dial shortcut, aspectRatio, circle multi_switch, kbd double-fire guard, Alt+Space
{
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
    target.getBoundingClientRect = () => ({ left: 100, top: 100, right: 200, bottom: 200, width: 100, height: 100 });
    target.contains = (node) => node === target || target.children.includes(node);
    target.appendChild = (ch) => { target.children.push(ch); return ch; };
    target.insertBefore = (ch) => { target.children.unshift(ch); return ch; };
    target.remove = () => {};
    return target;
  }

  const topStage = makeMockNode('SECTION');
  const rearStage = makeMockNode('SECTION');
  const lcdViewport = makeMockNode('DIV');
  const win = new EventTarget();
  const doc = new EventTarget();
  doc.createElement = (tag) => makeMockNode(tag.toUpperCase());
  doc.querySelectorAll = () => [];
  doc.querySelector = () => null;

  const events = [];
  const dials = [];
  const kt = new KeyTransport({
    sendPress: async (c) => events.push(`press:${c}`),
    sendRelease: async (c) => events.push(`release:${c}`),
    minHoldMs: 0,
  });

  const renderer = new BodyRenderer({
    topStage,
    rearStage,
    lcdViewport,
    doc,
    win,
    transport: kt,
    actions: {
      onDial: (target, delta) => dials.push(`${target}:${delta}`),
    },
  });

  renderer.render({
    id: 'zve10-test',
    display: { touch_width: 800, touch_height: 600 },
    body: {
      top_size: [1000, 500],
      rear_size: [1000, 600],
      top_controls: [
        { id: 'top-mode', type: 'multi_switch', shape: 'circle', positions: ['still', 'movie', 'sq'], value: 'still', rect: { left: 60, top: 70, width: 6, height: 10 } },
        { id: 'top-shutter', type: 'shutter', shape: 'circle', s1_code: 'S1', s2_code: 'S2', rect: { left: 76, top: 36, width: 7, height: 12 } },
      ],
      rear_controls: [
        { id: 'wheel', type: 'dial', mode: 'radial', target: 'wheel', shortcuts: { dec: 'q', inc: 'e' }, rect: { left: 73, top: 50, width: 14, height: 27 } },
        { id: 'up', type: 'momentary', shape: 'dpad', code: 'UP', shortcut: 'ArrowUp', rect: { left: 77, top: 50, width: 5, height: 7 } },
      ],
    },
  });

  // Dynamic aspectRatio & touch bounds
  assert.equal(topStage.style.aspectRatio, '1000 / 500');
  assert.equal(rearStage.style.aspectRatio, '1000 / 600');
  assert.equal(renderer.getSchema().display.touch_width, 800);

  // Circle multi_switch renders as single <button> (no .multi-switch-seg slivers)
  const topModeBtn = topStage.children.find((ch) => ch.id === 'ctrl-top-mode');
  assert.equal(topModeBtn.tagName, 'BUTTON');
  assert.equal(topModeBtn.children.length, 0);

  // Delegated wheel event on D-pad button inside wheel bounding box delegates to wheel dial
  const dpadBtn = rearStage.children.find((ch) => ch.id === 'ctrl-up');
  const wheelEv = new Event('wheel');
  wheelEv.clientX = 150;
  wheelEv.clientY = 150;
  wheelEv.deltaY = 100;
  wheelEv.preventDefault = () => {};
  Object.defineProperty(wheelEv, 'target', { value: dpadBtn });
  rearStage.dispatchEvent(wheelEv);
  assert.deepEqual(dials, ['wheel:1']);

  // Case-insensitive dial shortcut ('Q' with CapsLock)
  const kdQ = new Event('keydown');
  kdQ.key = 'Q';
  kdQ.preventDefault = () => {};
  win.dispatchEvent(kdQ);
  assert.deepEqual(dials, ['wheel:1', 'wheel:-1']);

  // defaultPrevented keydown must be ignored (no double-fire)
  const kdUpCancelable = new Event('keydown', { cancelable: true });
  kdUpCancelable.key = 'ArrowUp';
  kdUpCancelable.preventDefault();
  win.dispatchEvent(kdUpCancelable);

  // Alt+Space triggers S1-only AF lock; normal Space shoots S1->S2
  const spAltDown = new Event('keydown');
  spAltDown.key = ' ';
  spAltDown.altKey = true;
  win.dispatchEvent(spAltDown);
  const spAltUp = new Event('keyup');
  spAltUp.key = ' ';
  win.dispatchEvent(spAltUp);

  await new Promise((r) => setTimeout(r, 15));
  assert.deepEqual(events, ['press:S1', 'release:S1']);

  // syncState updates mounted multi_switch without throwing
  renderer.syncState({ still_movie_sq: 'sq' });
  assert.equal(renderer.getControl('top-mode').currentPosition().id, 'sq');
  renderer.dispose();
}

// 20. monitor.js: pollState temp/shot_count sync, pollLogs near-bottom scroll, renderCameraDrawer guards & lens bounds
{
  const prevFetch = globalThis.fetch;
  const prevDoc = globalThis.document;
  try {
    const tempBtns = ['normal', 'warn', 'danger'].map((preset) => {
      const attrs = new Map();
      return {
        dataset: { tempPreset: preset },
        setAttribute(k, v) { attrs.set(k, String(v)); },
        getAttribute(k) { return attrs.get(k); },
      };
    });
    globalThis.document = {
      activeElement: null,
      querySelectorAll: (sel) => (sel === '[data-temp-preset]' ? tempBtns : []),
      querySelector: () => null,
    };

    let pollCount = 0;
    globalThis.fetch = async () => {
      pollCount += 1;
      return {
        ok: true,
        status: 200,
        json: async () => ({
          powered: true,
          ready: true,
          booting: false,
          temp_box_raw: pollCount === 1 ? 350 : 500,
          camera_summary: { shot_count: pollCount === 1 ? 2 : 3, last_flash_fired: false },
          still_movie_sq: 'movie',
        }),
      };
    };

    const captures = [];
    const bodySyncs = [];
    const st = {
      currentModel: 'zve10',
      lastShotCount: null,
      onShutterCapture: (s) => captures.push(s.shot_count),
      onSyncBodyState: (b) => bodySyncs.push(b.still_movie_sq),
    };
    const mockEl = {
      hdrMetric: { textContent: '' },
      lcdFrame: { dataset: {}, classList: { toggle() {} } },
      btnFlip: { setAttribute() {} },
      btnRecSim: { setAttribute() {} },
      lcdOverlay: { hidden: true, classList: { toggle() {} } },
    };

    await pollState(st, mockEl);
    assert.equal(tempBtns[2].getAttribute('aria-pressed'), 'true', '350 -> danger');
    assert.deepEqual(captures, [], 'Initial sync must not trigger shutter flash FX');
    assert.deepEqual(bodySyncs, ['movie']);

    await pollState(st, mockEl);
    assert.equal(tempBtns[1].getAttribute('aria-pressed'), 'true', '500 -> warn');
    assert.deepEqual(captures, [3], 'Incremented shot_count triggers shutter flash FX');

    // pollLogs near-bottom guard
    globalThis.fetch = async () => ({
      ok: true,
      status: 200,
      json: async () => ({ plugin_log: ['a', 'b', 'c'], harness_log: ['x', 'y'] }),
    });
    const scrolledUpBox = { textContent: '', scrollHeight: 500, scrollTop: 100, clientHeight: 150 };
    const atBottomBox = { textContent: '', scrollHeight: 200, scrollTop: 50, clientHeight: 150 };
    await pollLogs({ logsOpen: true, lastPluginLog: '', lastHarnessLog: '' }, { pluginLogBox: scrolledUpBox, harnessLogBox: atBottomBox }, false);
    assert.equal(scrolledUpBox.scrollTop, 100, 'Must preserve scroll position when scrolled up');
    assert.equal(atBottomBox.scrollTop, 200, 'Must auto-scroll when near bottom');

    // renderCameraDrawer guards focused/editing controls, syncs prime lens & aperture min, clears lastShot, formats AE + grading
    const focusedSlider = { value: '0.7', dataset: { editing: '1' } };
    const focalSlider = { value: '16', min: '16', max: '50', disabled: false, dataset: {} };
    const apSelect = {
      value: '35',
      dataset: {},
      options: [{ value: '14', disabled: false }, { value: '18', disabled: false }, { value: '28', disabled: false }],
    };
    const camEl = {
      camEv: focusedSlider,
      camEvVal: { textContent: '+0.7' },
      camFocal: focalSlider,
      camFocalVal: { textContent: '' },
      camAperture: apSelect,
      camLastShot: { textContent: 'OLD.JPG' },
      camAeReadout: { textContent: '' },
      camContrast: { value: '0', dataset: {} },
      camContrastVal: { textContent: '' },
      camGrain: { value: '0', dataset: {} },
      camGrainVal: { textContent: '' },
    };
    renderCameraDrawer({}, camEl, {
      ev_comp: -1.0,
      min_focal_mm: 35,
      max_focal_mm: 35,
      focal_mm: 35,
      open_aperture_x10: 18,
      aperture_x10: 28,
      effective_iso: 400,
      effective_shutter_str: '1/250',
      f_number: 2.8,
      contrast: 3,
      grain: 2,
      last_shot_file: '',
    });
    assert.equal(focusedSlider.value, '0.7', 'Active drag slider must not be overwritten');
    assert.equal(camEl.camEvVal.textContent, '+0.7', 'Active drag label must not be overwritten');
    assert.equal(focalSlider.min, '35');
    assert.equal(focalSlider.max, '35');
    assert.equal(focalSlider.disabled, true, 'Prime lens must disable focal slider');
    assert.equal(apSelect.options[0].disabled, true, 'F1.4 disabled when open_aperture_x10=18');
    assert.equal(apSelect.options[1].disabled, false);
    assert.equal(camEl.camLastShot.textContent, '', 'Empty last_shot_file must clear label');
    assert.equal(camEl.camAeReadout.textContent, 'AE: ISO400 · 1/250 · F2.8');
    assert.equal(camEl.camContrastVal.textContent, '+3');
    assert.equal(camEl.camGrainVal.textContent, '2');

    // force: true must NOT hijack an active drag (dataset.editing === '1')
    renderCameraDrawer({}, camEl, { ev_comp: -1.0 }, { force: true });
    assert.equal(focusedSlider.value, '0.7', 'force must not overwrite actively dragged slider');
    assert.equal(camEl.camEvVal.textContent, '+0.7', 'force must not overwrite actively dragged label');

    // force: true DOES override :focus (activeElement) once drag ends
    delete focusedSlider.dataset.editing;
    globalThis.document.activeElement = focusedSlider;
    renderCameraDrawer({}, camEl, { ev_comp: -1.0 }, { force: false });
    assert.equal(focusedSlider.value, '0.7', 'Focused control skipped on background poll');
    renderCameraDrawer({}, camEl, { ev_comp: -1.0 }, { force: true });
    assert.equal(focusedSlider.value, '-1', 'force overrides focus on committed patch response');
    assert.equal(camEl.camEvVal.textContent, '-1.0');
    globalThis.document.activeElement = null;
  } finally {
    globalThis.fetch = prevFetch;
    globalThis.document = prevDoc;
  }
}

// 21. handlePowerAction: in-flight guard, no bogus boot overlay when already ready, clears fault overlay
{
  const prevFetch = globalThis.fetch;
  const prevDoc = globalThis.document;
  let calls = 0;
  try {
    const makeOverlay = () => {
      const classes = new Set(['is-fault', 'is-preflight']);
      return {
        hidden: true,
        classList: {
          toggle(c, on) { if (on) classes.add(c); else classes.delete(c); },
          contains(c) { return classes.has(c); },
        },
        _classes: classes,
      };
    };
    const btnPower = { disabled: false, attrs: {}, setAttribute(k, v) { this.attrs[k] = v; } };
    globalThis.document = { querySelector: (sel) => (sel === '#btn-power' ? btnPower : null) };
    const overlay = makeOverlay();
    const el = {
      btnPower,
      lcdFrame: { dataset: {} },
      lcdOverlay: overlay,
      lcdOverlaySpinner: { hidden: true },
      lcdOverlayText: { textContent: '' },
      lcdOverlayDetail: { hidden: false, textContent: 'old fault' },
      lcdOverlayActions: { hidden: false },
      hdrMetric: { textContent: '' },
    };
    const st = { powered: true, powerPending: false, ready: true, booting: false, faulted: false, preflightOk: true };

    // Action 'on' when already ready must NOT flash boot overlay
    globalThis.fetch = async () => {
      calls += 1;
      await new Promise((r) => setTimeout(r, 10));
      return { ok: true, status: 200, json: async () => ({ ok: true, powered: true, booting: false, ready: true }) };
    };
    const p1 = handlePowerAction(st, el, 'on');
    const p2 = handlePowerAction(st, el, 'off'); // blocked by in-flight guard
    await Promise.all([p1, p2]);
    assert.equal(calls, 1, 'In-flight guard must drop concurrent power request');
    assert.equal(overlay.hidden, true, 'Ready camera must not show boot overlay on ON');

    // Action 'off' clears fault/preflight classes & shows shutdown text while in-flight
    let releaseOff;
    globalThis.fetch = async () => {
      await new Promise((r) => { releaseOff = r; });
      return { ok: true, status: 200, json: async () => ({ ok: true, powered: false, booting: false, ready: false }) };
    };
    const offPromise = handlePowerAction(st, el, 'off');
    assert.equal(overlay.hidden, false);
    assert.equal(el.lcdOverlayText.textContent, '关机中…');
    assert.equal(overlay._classes.has('is-fault'), false);
    assert.equal(overlay._classes.has('is-preflight'), false);
    assert.equal(el.lcdOverlayDetail.hidden, true);
    assert.equal(el.lcdOverlayActions.hidden, true);
    assert.equal(btnPower.disabled, true);
    releaseOff();
    await offPromise;
    assert.equal(overlay.hidden, true);
    assert.equal(el.hdrMetric.textContent, '已关机');
    assert.equal(btnPower.disabled, false);

    // Action 'off' when already powered off must NOT flash shutdown overlay
    let releaseOffAgain;
    globalThis.fetch = async () => {
      await new Promise((r) => { releaseOffAgain = r; });
      return { ok: true, status: 200, json: async () => ({ ok: true, powered: false, booting: false, ready: false }) };
    };
    const offAgainPromise = handlePowerAction(st, el, 'off');
    assert.equal(overlay.hidden, true, 'Already-off camera must not show shutdown overlay on OFF');
    releaseOffAgain();
    await offAgainPromise;
    assert.equal(overlay.hidden, true);
  } finally {
    globalThis.fetch = prevFetch;
    globalThis.document = prevDoc;
  }
}

// 22. TouchPanel: cross-tap FIFO serialization (tap #2 down must wait for tap #1 up)
{
  const log = [];
  const touch = new TouchPanel({
    sendTouch: async (action, pt) => {
      if (action === 'down') await new Promise((r) => setTimeout(r, 12));
      else await new Promise((r) => setTimeout(r, 4));
      log.push(`${action}:${pt.x},${pt.y}`);
    },
  });

  assert.equal(touch.down({ x: 10, y: 20 }), true);
  const up1 = touch.up({ x: 10, y: 20 });
  assert.equal(touch.down({ x: 50, y: 60 }), true);
  const up2 = touch.up({ x: 50, y: 60 });
  await Promise.all([up1, up2]);

  assert.deepEqual(log, ['down:10,20', 'up:10,20', 'down:50,60', 'up:50,60']);
}

// 23. lostpointercapture cleanup across pointer controls + blur on mouse clicks for ModeDial/MultiPositionSwitch
{
  const makePtrEl = () => {
    const target = new EventTarget();
    target.dataset = {};
    target.classes = new Set();
    target.blurred = 0;
    target.classList = {
      add(c) { target.classes.add(c); },
      remove(c) { target.classes.delete(c); },
      contains(c) { return target.classes.has(c); },
      toggle(c, f) { if (f) target.classes.add(c); else target.classes.delete(c); },
    };
    target.setPointerCapture = () => {};
    target.getBoundingClientRect = () => ({ left: 0, top: 0, right: 100, bottom: 100, width: 100, height: 100 });
    target.setAttribute = () => {};
    target.querySelectorAll = () => [];
    target.querySelector = () => null;
    target.blur = () => { target.blurred += 1; };
    return target;
  };
  const firePtr = (target, type, extra = {}) => {
    const ev = new Event(type);
    ev.pointerId = 1;
    ev.button = 0;
    ev.pointerType = 'mouse';
    ev.clientX = 20;
    ev.clientY = 20;
    ev.preventDefault = () => {};
    Object.assign(ev, extra);
    target.dispatchEvent(ev);
  };

  const events = [];
  const kt = new KeyTransport({
    sendPress: async (c) => events.push(`press:${c}`),
    sendRelease: async (c) => events.push(`release:${c}`),
    minHoldMs: 0,
  });

  // MomentarySwitch
  const mEl = makePtrEl();
  new MomentarySwitch({ el: mEl, getCode: () => 'MENU', transport: kt, id: 'm' });
  firePtr(mEl, 'pointerdown');
  firePtr(mEl, 'lostpointercapture');
  await new Promise((r) => setTimeout(r, 10));
  assert.deepEqual(events, ['press:MENU', 'release:MENU']);

  // RockerSwitch
  events.length = 0;
  const rL = makePtrEl();
  const rR = makePtrEl();
  new RockerSwitch({ leftEl: rL, rightEl: rR, leftCode: 'W', rightCode: 'T', transport: kt, id: 'rk' });
  firePtr(rL, 'pointerdown');
  firePtr(rL, 'lostpointercapture');
  await new Promise((r) => setTimeout(r, 10));
  assert.deepEqual(events, ['press:W', 'release:W']);

  // ShutterSwitch cancels S2 on lostpointercapture
  events.length = 0;
  const shEl = makePtrEl();
  new ShutterSwitch({ el: shEl, s1Code: 'S1', s2Code: 'S2', transport: kt, id: 'sh' });
  firePtr(shEl, 'pointerdown');
  firePtr(shEl, 'lostpointercapture');
  await new Promise((r) => setTimeout(r, 10));
  assert.deepEqual(events, ['press:S1', 'release:S1']);

  // RotaryDial must not emit tap on lostpointercapture
  const rdSteps = [];
  const rdEl = makePtrEl();
  new RotaryDial({ el: rdEl, mode: 'linear', onStep: (d) => rdSteps.push(d) });
  firePtr(rdEl, 'pointerdown');
  firePtr(rdEl, 'lostpointercapture');
  assert.deepEqual(rdSteps, []);
  assert.equal(rdEl.classes.has('is-active'), false);

  // SlideToggle must not emit action on lostpointercapture
  const stActions = [];
  const stEl = makePtrEl();
  new SlideToggle({ el: stEl, onAction: (a) => stActions.push(a) });
  firePtr(stEl, 'pointerdown');
  firePtr(stEl, 'lostpointercapture');
  assert.deepEqual(stActions, []);
  assert.equal(stEl.classes.has('is-active'), false);

  // TouchPanel hides HUD and suppresses synthetic swipe on lostpointercapture
  const tpLog = [];
  const tpHud = { hidden: false, textContent: '' };
  const tpEl = makePtrEl();
  new TouchPanel({
    el: tpEl,
    hudEl: tpHud,
    sendTouch: async (action, pt) => tpLog.push(`${action}:${pt.x},${pt.y}`),
  });
  firePtr(tpEl, 'pointerdown', { clientX: 0, clientY: 0 });
  firePtr(tpEl, 'lostpointercapture', { clientX: 100, clientY: 100 });
  await new Promise((r) => setTimeout(r, 10));
  assert.equal(tpHud.hidden, true);
  assert.deepEqual(tpLog, ['down:0,0', 'up:639,479']);

  // ModeDial cleans up on lostpointercapture and blurs on pointerdown
  const mdChanges = [];
  const mdEl = makePtrEl();
  new ModeDial({ el: mdEl, positions: ['P', 'A', 'S', 'M'], value: 'P', onChange: (p) => mdChanges.push(p.id) });
  firePtr(mdEl, 'pointerdown');
  firePtr(mdEl, 'lostpointercapture');
  assert.equal(mdEl.blurred, 1);
  assert.deepEqual(mdChanges, []);
  assert.equal(mdEl.classes.has('is-active'), false);

  // MultiPositionSwitch blurs on mouse click (e.detail > 0)
  const mpEl = makePtrEl();
  new MultiPositionSwitch({ el: mpEl, positions: ['still', 'movie'], value: 'still', onChange: () => {} });
  const clk = new Event('click');
  clk.detail = 1;
  Object.defineProperty(clk, 'target', { value: { closest: () => null } });
  mpEl.dispatchEvent(clk);
  assert.equal(mpEl.blurred, 1);
}

// 24. Stream recovery debounce (.jpg, no retry storm), pollState wasOffline/seq/precedence/flags/camCapturePending, pollLogs/pollTargets seq, pollDoctor error, LUT path
{
  const prevFetch = globalThis.fetch;
  const prevDoc = globalThis.document;
  try {
    // setupStreamRecovery switches once to /api/frame.jpg and ignores cascading snapshot errors
    const imgEl = new EventTarget();
    imgEl.src = '/api/stream';
    const srState = { streamErrors: 0, lastStreamKickAt: 0, wasOffline: false, powered: true };
    setupStreamRecovery(srState, { lcdStream: imgEl }, { retryMs: 25 });
    imgEl.dispatchEvent(new Event('error'));
    assert.ok(imgEl.src.startsWith('/api/frame.jpg?t='), 'Must fall back to JPEG snapshot');
    const firstSnapSrc = imgEl.src;
    imgEl.dispatchEvent(new Event('error'));
    assert.equal(imgEl.src, firstSnapSrc, 'Cascading snapshot error must not tight-loop');
    assert.equal(srState.streamErrors, 2);
    imgEl.src = '/api/stream?t=999';
    imgEl.dispatchEvent(new Event('load'));

    // Regression (#232): a failed forced kickStream while a prior timer is pending must reschedule recovery (never stall)
    const retryImg = new EventTarget();
    retryImg.src = '/api/stream';
    const retryState = { streamErrors: 0, lastStreamKickAt: 0, wasOffline: false, powered: true };
    setupStreamRecovery(retryState, { lcdStream: retryImg }, { retryMs: 25 });
    retryImg.dispatchEvent(new Event('error'));
    await new Promise((r) => setTimeout(r, 5));
    retryState.lastStreamKickAt = Date.now() + 1;
    retryImg.src = `/api/stream?t=${retryState.lastStreamKickAt}`;
    retryImg.dispatchEvent(new Event('error'));
    const kickedBeforeTimer = retryImg.src;
    await new Promise((r) => setTimeout(r, 50));
    assert.ok(retryImg.src.startsWith('/api/stream?t='), 'Must retry stream after failed kickStream');
    assert.notEqual(retryImg.src, kickedBeforeTimer, 'Failed kickStream must reschedule timer instead of stalling');
    retryImg.dispatchEvent(new Event('load'));

    // pollState offline -> online recovery kicks stream even when naturalWidth > 0
    globalThis.document = {
      activeElement: null,
      querySelectorAll: () => [],
      querySelector: () => null,
    };
    const makeFlag = (flag) => {
      const classes = new Set();
      return {
        dataset: { flag },
        textContent: '',
        classList: {
          toggle(c, on) { if (on) classes.add(c); else classes.delete(c); },
          contains(c) { return classes.has(c); },
        },
        _classes: classes,
      };
    };
    const flags = [makeFlag('initdone'), makeFlag('caut'), makeFlag('ufb')];
    const origQSA = globalThis.document.querySelectorAll;
    globalThis.document.querySelectorAll = (sel) => (sel === '.flag-pill' ? flags : origQSA(sel));

    const stageClasses = () => {
      const s = new Set();
      return {
        dataset: {},
        classList: {
          toggle(c, on) { if (on) s.add(c); else s.delete(c); },
          contains(c) { return s.has(c); },
        },
        _set: s,
      };
    };
    const topStage = stageClasses();
    const lcdFrame = stageClasses();
    const touchSurface = { tabIndex: 0 };
    const touchHud = { hidden: false };
    const stream = { src: '/api/stream', naturalWidth: 640 };
    const mockEl = {
      hdrMetric: { textContent: '' },
      topStage,
      lcdFrame,
      touchSurface,
      touchHud,
      lcdStream: stream,
      btnFlip: { setAttribute() {} },
      btnRecSim: { setAttribute() {} },
      lcdOverlay: { hidden: true, classList: { toggle() {} } },
      logStatusGrid: { querySelectorAll: (sel) => (sel === '.flag-pill' ? flags : []) },
    };

    const st = {
      currentModel: 'zve10',
      powered: true,
      ready: true,
      booting: false,
      wasOffline: false,
      lastShotCount: 1,
      camCapturePending: 0,
      onShutterCapture: () => { st._captures = (st._captures || 0) + 1; },
    };

    // Offline catch sets wasOffline
    globalThis.fetch = async () => { throw new Error('ECONNREFUSED'); };
    await pollState(st, mockEl);
    assert.equal(st.wasOffline, true);
    assert.equal(mockEl.hdrMetric.textContent, '离线');

    // Coming back online kicks stream despite cached naturalWidth > 0 & styles warn pills
    globalThis.fetch = async () => ({
      ok: true,
      status: 200,
      json: async () => ({
        powered: true,
        ready: true,
        booting: false,
        preflight_ok: true,
        camera_summary: { shot_count: 1 },
        log_status: { initdone: 1, caut: 1, ufb: 1 },
      }),
    });
    await pollState(st, mockEl);
    assert.equal(st.wasOffline, false);
    assert.ok(stream.src.startsWith('/api/stream?t='), 'Must kick stream on offline->online recovery');
    assert.equal(flags[0]._classes.has('is-on'), true);
    assert.equal(flags[1]._classes.has('is-warn'), true);
    assert.equal(flags[1]._classes.has('is-on'), false);
    assert.equal(flags[2]._classes.has('is-warn'), true);
    assert.equal(flags[2]._classes.has('is-on'), false);

    // Powered-off takes precedence over preflight_ok === false, disables controls, hides #touch-hud
    globalThis.fetch = async () => ({
      ok: true,
      status: 200,
      json: async () => ({ powered: false, preflight_ok: false, ready: false, booting: false }),
    });
    await pollState(st, mockEl);
    assert.equal(mockEl.hdrMetric.textContent, '已关机');
    assert.equal(topStage._set.has('is-disabled'), true);
    assert.equal(lcdFrame._set.has('is-disabled'), true);
    assert.equal(touchSurface.tabIndex, -1);
    assert.equal(touchHud.hidden, true);

    // camCapturePending suppresses duplicate onShutterCapture
    st.camCapturePending = 1;
    globalThis.fetch = async () => ({
      ok: true,
      status: 200,
      json: async () => ({ powered: true, ready: true, booting: false, camera_summary: { shot_count: 5 } }),
    });
    await pollState(st, mockEl);
    assert.equal(st._captures || 0, 0, 'camCapturePending must suppress pollState capture FX');
    assert.equal(st.lastShotCount, 1);

    // Sequence guard prevents stale pollState response from overwriting newer state
    let resolveOld;
    let callIdx = 0;
    globalThis.fetch = () => {
      callIdx += 1;
      if (callIdx === 1) {
        return new Promise((r) => {
          resolveOld = () => r({ ok: true, status: 200, json: async () => ({ powered: false, ready: false, booting: false }) });
        });
      }
      return Promise.resolve({ ok: true, status: 200, json: async () => ({ powered: true, ready: true, booting: false, fps: 30 }) });
    };
    const pOld = pollState(st, mockEl);
    const pNew = pollState(st, mockEl);
    await pNew;
    assert.equal(mockEl.hdrMetric.textContent, '就绪 · 30 fps · -- ms');
    resolveOld();
    await pOld;
    assert.equal(mockEl.hdrMetric.textContent, '就绪 · 30 fps · -- ms', 'Stale pollState must be dropped');

    // pollDoctor & pollLogs surface errors instead of swallowing silently
    globalThis.fetch = async () => { throw new Error('network down'); };
    const docSummary = { textContent: '加载资源状态…' };
    const docBox = { textContent: '' };
    await pollDoctor({ doctorSummary: docSummary, doctorBox: docBox });
    assert.equal(docSummary.textContent, '资源状态加载失败');
    assert.ok(docBox.textContent.includes('network down'));

    const logsError = { hidden: true, textContent: '' };
    await pollLogs({ logsOpen: true, lastPluginLog: '', lastHarnessLog: '' }, { logsError }, false);
    assert.equal(logsError.hidden, false);
    assert.ok(logsError.textContent.includes('network down'));

    // pollTargets sequence guard drops stale response & does not prematurely mutate currentModel
    let resolveOldTargets;
    let tIdx = 0;
    globalThis.fetch = () => {
      tIdx += 1;
      if (tIdx === 1) {
        return new Promise((r) => {
          resolveOldTargets = () => r({ ok: true, status: 200, json: async () => ({ active: 'old', targets: [] }) });
        });
      }
      return Promise.resolve({ ok: true, status: 200, json: async () => ({ active: 'new', targets: [] }) });
    };
    const ts = { currentModel: 'zve10' };
    const tp1 = pollTargets(ts, {});
    const tp2 = pollTargets(ts, {});
    const tr2 = await tp2;
    resolveOldTargets();
    const tr1 = await tp1;
    assert.equal(tr1, null);
    assert.equal(tr2.active, 'new');
    assert.equal(ts.currentModel, 'zve10');

    // renderCameraDrawer prefers cam.lut_path over cam.lut_name
    const lutInput = { value: '', dataset: {} };
    renderCameraDrawer({}, { camLutPath: lutInput }, { lut_path: '/tmp/look.cube', lut_name: 'look.cube' });
    assert.equal(lutInput.value, '/tmp/look.cube');
    renderCameraDrawer({}, { camLutPath: lutInput }, { lut_path: '', lut_name: 'fallback.cube' });
    assert.equal(lutInput.value, 'fallback.cube');

    // safeCameraFetch distinguishes network exception from HTTP 404
    globalThis.fetch = async () => { throw new Error('offline'); };
    const camErr = await getCamera();
    assert.equal(camErr.ok, false);
    assert.equal(camErr.unsupported, undefined);
    assert.equal(camErr.error, 'offline');
  } finally {
    globalThis.fetch = prevFetch;
    globalThis.document = prevDoc;
  }
}

// 25. BodyRenderer: attachWindowGuards: false prevents duplicate listeners, resetControls keeps transport, caps.langs honored
{
  const makeLangBtn = (lang) => ({ dataset: { lang }, hidden: false, disabled: false });
  const langBtns = [makeLangBtn('cn'), makeLangBtn('jp')];
  const mockDoc = {
    querySelectorAll: (sel) => (sel === '[data-lang]' ? langBtns : []),
    querySelector: () => null,
  };
  updateCapabilityStrip({ capabilities: { langs: ['jp'] } }, mockDoc);
  assert.equal(langBtns[0].hidden, true);
  assert.equal(langBtns[0].disabled, true);
  assert.equal(langBtns[1].hidden, false);
  assert.equal(langBtns[1].disabled, false);

  let winBlurAdds = 0;
  const win = new EventTarget();
  const origWinAdd = win.addEventListener.bind(win);
  win.addEventListener = (type, fn, opts) => {
    if (type === 'blur') winBlurAdds += 1;
    return origWinAdd(type, fn, opts);
  };
  const doc = new EventTarget();
  doc.createElement = () => {
    const n = new EventTarget();
    n.style = {};
    n.dataset = {};
    n.children = [];
    n.classList = { add() {}, remove() {}, contains() { return false; }, toggle() {} };
    n.setAttribute = () => {};
    n.querySelectorAll = () => [];
    n.querySelector = () => null;
    n.appendChild = (ch) => { n.children.push(ch); return ch; };
    n.insertBefore = (ch) => { n.children.unshift(ch); return ch; };
    n.remove = () => {};
    return n;
  };
  doc.querySelectorAll = () => [];
  doc.querySelector = () => null;

  let releaseAllCalls = 0;
  const kt = {
    acquire() {},
    release() {},
    whenPressed: () => Promise.resolve(),
    releaseAll: async () => { releaseAllCalls += 1; },
  };
  const renderer = new BodyRenderer({
    topStage: doc.createElement('section'),
    rearStage: doc.createElement('section'),
    lcdViewport: doc.createElement('div'),
    doc,
    win,
    transport: kt,
    attachWindowGuards: false,
  });
  renderer.render({ id: 'zve10', body: { top_controls: [], rear_controls: [] } });
  assert.equal(winBlurAdds, 0, 'attachWindowGuards: false must not attach duplicate blur guard');
  await renderer.resetControls();
  assert.equal(releaseAllCalls, 0, 'resetControls must not redundantly call transport.releaseAll');
  renderer.dispose();
}

console.log('TEST_WEB_INPUT_PASS');
