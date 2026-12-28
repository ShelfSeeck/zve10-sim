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

export function createKeyTransport() {
  return new KeyTransport({
    sendPress: (code) => apiPost('/api/key', { code, action: 'press' }),
    sendRelease: (code) => apiPost('/api/key', { code, action: 'release' }),
  });
}

export async function handlePowerAction(state, el, action) {
  const res = await apiPost('/api/power', { action });
  if (!res.ok) return;
  const powered = Boolean(res.powered);
  state.powered = powered;
  el.btnPower = $('#btn-power') || el.btnPower;
  el.btnPower?.setAttribute('aria-pressed', powered ? 'true' : 'false');
  if (el.lcdFrame) el.lcdFrame.dataset.powered = powered ? '1' : '0';
  if (!powered) {
    el.lcdOverlay.hidden = true;
    el.hdrMetric.textContent = '已关机';
  } else {
    el.lcdOverlay.hidden = false;
    el.lcdOverlayText.textContent = '启动中…';
  }
}

export function bindFallbackBodyInput(state, el, transport) {
  state.fallbackAbort?.abort();
  const ac = new AbortController();
  state.fallbackAbort = ac;
  const { signal } = ac;

  const controller = new HardwareInputController(transport);
  controller.attachWindowGuards(window, document, signal);

  const zoomW = $('#btn-zoom-w');
  const zoomT = $('#btn-zoom-t');
  const shutterBtn = $('#btn-top-shutter');

  for (const btn of $$('[data-hold-key]')) {
    if (btn === zoomW || btn === zoomT) continue;
    const code = btn.dataset.holdKey;
    controller.register(
      new MomentarySwitch({ el: btn, getCode: () => code, transport, id: `hw:${code}` }),
    );
  }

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

  if (el.btnPower) {
    controller.register(
      new SlideToggle({
        el: el.btnPower,
        onAction: (action) => handlePowerAction(state, el, action),
      }),
    );
  }

  $('#btn-top-mode')?.addEventListener('click', async () => {
    flashActive($('#btn-top-mode'));
    state.shootMode = (state.shootMode + 1) % 3;
    const names = ['照片', '视频', 'S&Q'];
    const modes = ['still', 'movie', 'sq'];
    showToast(el.toastRegion, `模式: ${names[state.shootMode]}`);
    await apiPost('/api/sim', { shoot_mode: modes[state.shootMode] });
  }, { signal });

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
  }, { signal });

  window.addEventListener('keyup', (e) => {
    if (e.key === ' ') {
      for (const code of activeSpace) transport.release(code, 'kbd:space');
      activeSpace.clear();
      return;
    }
    const code = KEYBOARD_HOLD_MAP[e.key];
    if (code) transport.release(code, `kbd:${e.key.toLowerCase()}`);
  }, { signal });

  return controller;
}

export function bindInput(state, el, transport = createKeyTransport()) {
  const fallbackController = bindFallbackBodyInput(state, el, transport);

  // Persistent 640x480 Touchscreen Panel
  const touchPanel = new TouchPanel({
    el: el.touchSurface,
    hudEl: el.touchHud,
    sendTouch: (action, pt) => apiPost('/api/touch', { action, x: pt.x, y: pt.y }),
  });
  fallbackController.register(touchPanel);

  // Bottom quick-action strip buttons (delegated for dynamic extra dials too)
  el.stripWrap?.addEventListener('pointerdown', (e) => {
    if (e.button !== 0 && e.pointerType === 'mouse') return;
    const btn = e.target.closest('.flat-btn');
    if (btn) flashActive(btn);
  });

  el.stripWrap?.addEventListener('click', (e) => {
    const keyBtn = e.target.closest('[data-key]');
    if (keyBtn) {
      apiPost('/api/key', { code: keyBtn.dataset.key, action: 'click' });
      return;
    }

    const longBtn = e.target.closest('[data-long-key]');
    if (longBtn) {
      apiPost('/api/key', {
        code: longBtn.dataset.longKey,
        action: 'long',
        hold_ms: Number(longBtn.dataset.holdMs || 600),
      });
      return;
    }

    const dialBtn = e.target.closest('.flat-btn[data-dial]');
    if (dialBtn) {
      apiPost('/api/dial', { target: dialBtn.dataset.dial, delta: Number(dialBtn.dataset.delta) });
    }
  });

  $('#btn-swipe-drawer')?.addEventListener('click', () => {
    apiPost('/api/touch', { action: 'swipe', x: 12, y: 240, x2: 110, y2: 240, steps: 10 });
  });

  $('#btn-shot')?.addEventListener('click', async () => {
    const res = await apiPost('/api/screenshot');
    showToast(el.toastRegion, res.ok ? `已保存 ${res.composed || 'output/'}` : '截图失败');
  });

  $('#btn-sd-insert')?.addEventListener('click', async () => {
    const res = await apiPost('/api/sd', { action: 'insert' });
    showToast(el.toastRegion, res.ok ? 'SD 卡已插入' : `SD 操作失败: ${res.error || '未知错误'}`);
  });

  $('#btn-sd-eject')?.addEventListener('click', async () => {
    const res = await apiPost('/api/sd', { action: 'eject' });
    showToast(el.toastRegion, res.ok ? 'SD 卡已弹出' : `SD 操作失败: ${res.error || '未知错误'}`);
  });

  $('#btn-cmos-apply')?.addEventListener('click', async () => {
    const path = $('#input-cmos-image')?.value?.trim() || '';
    const res = await apiPost('/api/cmos', { path });
    showToast(el.toastRegion, res.ok ? 'CMOS 图像已更新' : `CMOS 设置失败: ${res.error || '路径无效'}`);
  });

  return { transport, touchPanel };
}
