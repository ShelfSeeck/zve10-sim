import { $, $$, apiPost, showToast } from './api.js';
import {
  HardwareInputController,
  KeyTransport,
  MomentarySwitch,
  RockerSwitch,
  RotaryDial,
  SlideToggle,
  TouchPanel,
} from './hardware_controls.js';

function flashActive(btnEl) {
  if (!btnEl) return;
  btnEl.classList.add('is-active');
  const clear = () => btnEl.classList.remove('is-active');
  btnEl.addEventListener('pointerup', clear, { once: true });
  btnEl.addEventListener('pointercancel', clear, { once: true });
  btnEl.addEventListener('pointerleave', clear, { once: true });
  setTimeout(clear, 160);
}

const KEYBOARD_HOLD_MAP = {
  ArrowUp: '0x15010050',
  ArrowDown: '0x15010060',
  ArrowLeft: '0x15010080',
  ArrowRight: '0x15010070',
  Enter: '0x15010040',
  m: '0x150100F0',
  M: '0x150100F0',
  f: '0x15010100',
  F: '0x15010100',
  c: '0x150102A0',
  C: '0x150102A0',
  p: '0x150100D0',
  P: '0x150100D0',
  r: '0x150104C0',
  R: '0x150104C0',
  w: '0x15010210',
  W: '0x15010210',
  t: '0x15010200',
  T: '0x15010200',
};

const KEYBOARD_DIAL_MAP = {
  q: { target: 'wheel', delta: -1 },
  Q: { target: 'wheel', delta: -1 },
  e: { target: 'wheel', delta: 1 },
  E: { target: 'wheel', delta: 1 },
  '[': { target: 'top', delta: -1 },
  ']': { target: 'top', delta: 1 },
};

export function bindInput(state, el) {
  const transport = new KeyTransport({
    sendPress: (code) => apiPost('/api/key', { code, action: 'press' }),
    sendRelease: (code) => apiPost('/api/key', { code, action: 'release' }),
  });

  const controller = new HardwareInputController(transport);
  controller.attachWindowGuards(window, document);

  const zoomW = $('#btn-zoom-w');
  const zoomT = $('#btn-zoom-t');
  const shutterBtn = $('#btn-top-shutter');

  // 1. All physical camera body momentary buttons (excl. W/T rocker)
  for (const btn of $$('[data-hold-key]')) {
    if (btn === zoomW || btn === zoomT) continue;
    const code = btn.dataset.holdKey;
    controller.register(
      new MomentarySwitch({ el: btn, getCode: () => code, transport, id: `hw:${code}` }),
    );
  }

  // 2. Shutter button (S1 default, Shift for S2)
  if (shutterBtn) {
    controller.register(
      new MomentarySwitch({
        el: shutterBtn,
        getCode: (e) => (e.shiftKey ? '0x15010030' : '0x15010020'),
        transport,
        id: 'hw:shutter',
      }),
    );
  }

  // 3. W/T Zoom Rocker Switch (hold + cross-slide)
  if (zoomW && zoomT) {
    controller.register(
      new RockerSwitch({
        leftEl: zoomW,
        rightEl: zoomT,
        leftCode: '0x15010210',
        rightCode: '0x15010200',
        transport,
        id: 'hw:zoom',
      }),
    );
  }

  // 4. Top Control Dial (linear slide + tap + wheel) & Rear Wheel (radial slide + wheel)
  const topDial = $('#top-dial-widget');
  if (topDial) {
    controller.register(
      new RotaryDial({
        el: topDial,
        mode: 'linear',
        onStep: (delta) => apiPost('/api/dial', { target: 'top', delta }),
      }),
    );
  }

  const rearWheel = $('#wheel-assembly');
  if (rearWheel) {
    controller.register(
      new RotaryDial({
        el: rearWheel,
        mode: 'radial',
        onStep: (delta) => apiPost('/api/dial', { target: 'wheel', delta }),
      }),
    );
  }

  // 5. Power Slide Toggle (left=off, right=on, tap/kbd=toggle)
  if (el.btnPower) {
    controller.register(
      new SlideToggle({
        el: el.btnPower,
        onAction: async (action) => {
          const res = await apiPost('/api/power', { action });
          if (!res.ok) return;
          const powered = Boolean(res.powered);
          state.powered = powered;
          el.btnPower.setAttribute('aria-pressed', powered ? 'true' : 'false');
          el.lcdFrame.dataset.powered = powered ? '1' : '0';
          if (!powered) {
            el.lcdOverlay.hidden = true;
            el.hdrMetric.textContent = '已关机';
          } else {
            el.lcdOverlay.hidden = false;
            el.lcdOverlayText.textContent = '启动中…';
          }
        },
      }),
    );
  }

  // 6. 640x480 Touchscreen Panel
  controller.register(
    new TouchPanel({
      el: el.touchSurface,
      hudEl: el.touchHud,
      sendTouch: (action, pt) => apiPost('/api/touch', { action, x: pt.x, y: pt.y }),
    }),
  );

  // 7. Bottom quick-action strip buttons (convenience single clicks & long-press macros)
  el.stripWrap?.addEventListener('pointerdown', (e) => {
    if (e.button !== 0 && e.pointerType === 'mouse') return;
    const btn = e.target.closest('.flat-btn');
    if (btn) flashActive(btn);
  });

  for (const btn of $$('[data-key]')) {
    btn.addEventListener('click', () => apiPost('/api/key', { code: btn.dataset.key, action: 'click' }));
  }

  for (const btn of $$('[data-long-key]')) {
    btn.addEventListener('click', () => {
      apiPost('/api/key', {
        code: btn.dataset.longKey,
        action: 'long',
        hold_ms: Number(btn.dataset.holdMs || 600),
      });
    });
  }

  for (const btn of $$('.flat-btn[data-dial]')) {
    btn.addEventListener('click', () => {
      apiPost('/api/dial', { target: btn.dataset.dial, delta: Number(btn.dataset.delta) });
    });
  }

  $('#btn-top-mode')?.addEventListener('click', async () => {
    flashActive($('#btn-top-mode'));
    state.shootMode = (state.shootMode + 1) % 3;
    const names = ['照片', '视频', 'S&Q'];
    const modes = ['still', 'movie', 'sq'];
    showToast(el.toastRegion, `模式: ${names[state.shootMode]}`);
    await apiPost('/api/sim', { shoot_mode: modes[state.shootMode] });
  });

  $('#btn-swipe-drawer')?.addEventListener('click', () => {
    apiPost('/api/touch', { action: 'swipe', x: 12, y: 240, x2: 110, y2: 240, steps: 10 });
  });

  $('#btn-shot')?.addEventListener('click', async () => {
    const res = await apiPost('/api/screenshot');
    showToast(el.toastRegion, res.ok ? `已保存 ${res.composed || 'output/'}` : '截图失败');
  });

  // 8. Unified Keyboard Shortcuts (via KeyTransport reference counting)
  const activeSpace = new Set();
  controller.register({ reset: () => activeSpace.clear() });

  window.addEventListener('keydown', (e) => {
    const tag = e.target?.tagName;
    if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;
    if (e.metaKey || e.ctrlKey || e.altKey) return;

    if (e.key === ' ') {
      if (tag === 'BUTTON') return;
      e.preventDefault();
      if (!e.repeat) {
        const code = e.shiftKey ? '0x15010030' : '0x15010020';
        activeSpace.add(code);
        transport.acquire(code, 'kbd:space', shutterBtn);
      }
      return;
    }

    const dial = KEYBOARD_DIAL_MAP[e.key];
    if (dial) {
      e.preventDefault();
      apiPost('/api/dial', dial);
      return;
    }

    const code = KEYBOARD_HOLD_MAP[e.key];
    if (code) {
      if (tag === 'BUTTON' && e.key === 'Enter') return;
      e.preventDefault();
      if (!e.repeat) {
        transport.acquire(code, `kbd:${e.key.toLowerCase()}`, $(`[data-hold-key="${code}"]`));
      }
    }
  });

  window.addEventListener('keyup', (e) => {
    if (e.key === ' ') {
      for (const code of activeSpace) transport.release(code, 'kbd:space');
      activeSpace.clear();
      return;
    }
    const code = KEYBOARD_HOLD_MAP[e.key];
    if (code) transport.release(code, `kbd:${e.key.toLowerCase()}`);
  });
}
