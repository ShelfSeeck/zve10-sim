import assert from 'node:assert/strict';
import {
  HardwareInputController,
  KeyTransport,
  MomentarySwitch,
  RockerSwitch,
  RotaryDial,
  SlideToggle,
  TouchPanel,
} from '../web/js/hardware_controls.js';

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

console.log('TEST_WEB_INPUT_PASS');
