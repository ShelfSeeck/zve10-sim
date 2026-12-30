import { $, apiPost, showToast } from './api.js';
import {
  HardwareInputController,
  KeyTransport,
  TouchPanel,
} from './hardware_controls.js';
import { renderLcdOverlayState, showBootOverlay } from './monitor.js';

function flashActive(btnEl) {
  if (!btnEl) return;
  btnEl.classList.add('is-active');
  const clear = () => btnEl.classList.remove('is-active');
  btnEl.addEventListener('pointerup', clear, { once: true });
  btnEl.addEventListener('pointercancel', clear, { once: true });
  btnEl.addEventListener('pointerleave', clear, { once: true });
  setTimeout(clear, 160);
}

export function createKeyTransport() {
  return new KeyTransport({
    sendPress: (code) => apiPost('/api/key', { code, action: 'press' }),
    sendRelease: (code) => apiPost('/api/key', { code, action: 'release' }),
  });
}

export async function handlePowerAction(state, el, action) {
  if (state.powerPending) return;
  state.powerPending = true;
  el.btnPower = $('#btn-power') || el.btnPower;
  if (el.btnPower) el.btnPower.disabled = true;
  const turningOff = state.powered !== false && (action === 'off' || action === 'toggle');
  if (turningOff) showBootOverlay(el, '关机中…');
  try {
    const res = await apiPost('/api/power', { action });
    if (!res.ok) {
      if (!state.faulted && state.preflightOk !== false) {
        renderLcdOverlayState(el, { visible: false });
      }
      showToast(el.toastRegion, `电源操作失败: ${res.error || '未知错误'}`);
      return;
    }
    const powered = Boolean(res.powered);
    state.powered = powered;
    state.booting = Boolean(res.booting);
    state.ready = Boolean(res.ready);
    el.btnPower?.setAttribute('aria-pressed', powered ? 'true' : 'false');
    if (el.lcdFrame) el.lcdFrame.dataset.powered = powered ? '1' : '0';
    if (!powered) {
      renderLcdOverlayState(el, { visible: false });
      if (el.hdrMetric) el.hdrMetric.textContent = '已关机';
    } else if (res.booting && !res.ready) {
      showBootOverlay(el, '启动中…');
    } else if (res.ready && !state.faulted && state.preflightOk !== false) {
      renderLcdOverlayState(el, { visible: false });
    }
  } finally {
    state.powerPending = false;
    if (el.btnPower) el.btnPower.disabled = false;
  }
}

export function bindInput(state, el, transport = createKeyTransport(), touchOptions = {}) {
  const controller = new HardwareInputController(transport);
  controller.attachWindowGuards(window, document);

  // Persistent Touchscreen Panel (keeps blur/visibility reset guards alive across model switches)
  const touchPanel = new TouchPanel({
    el: el.touchSurface,
    hudEl: el.touchHud,
    isFlipped: () => Boolean(state.flipped),
    getBounds: touchOptions.getBounds || (() => ({ width: 640, height: 480 })),
    sendTouch: (action, pt) => apiPost('/api/touch', { action, x: pt.x, y: pt.y }),
  });
  controller.register(touchPanel);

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

  let shotPending = false;
  let sdPending = false;
  let cmosPending = false;

  const btnShot = $('#btn-shot');
  btnShot?.addEventListener('click', async () => {
    if (shotPending) return;
    shotPending = true;
    btnShot.disabled = true;
    try {
      const res = await apiPost('/api/screenshot');
      showToast(
        el.toastRegion,
        res.ok ? `已保存 ${res.composed || 'output/'}` : `截图失败: ${res.error || '未知错误'}`,
      );
    } finally {
      shotPending = false;
      btnShot.disabled = false;
    }
  });

  const btnSdInsert = $('#btn-sd-insert');
  const btnSdEject = $('#btn-sd-eject');
  const runSdAction = async (action, okMsg) => {
    if (sdPending) return;
    sdPending = true;
    if (btnSdInsert) btnSdInsert.disabled = true;
    if (btnSdEject) btnSdEject.disabled = true;
    try {
      const res = await apiPost('/api/sd', { action });
      showToast(el.toastRegion, res.ok ? okMsg : `SD 操作失败: ${res.error || '未知错误'}`);
    } finally {
      sdPending = false;
      if (btnSdInsert) btnSdInsert.disabled = false;
      if (btnSdEject) btnSdEject.disabled = false;
    }
  };
  btnSdInsert?.addEventListener('click', () => runSdAction('insert', 'SD 卡已插入'));
  btnSdEject?.addEventListener('click', () => runSdAction('eject', 'SD 卡已弹出'));

  const btnCmosApply = $('#btn-cmos-apply');
  btnCmosApply?.addEventListener('click', async () => {
    if (cmosPending) return;
    cmosPending = true;
    btnCmosApply.disabled = true;
    try {
      const path = $('#input-cmos-image')?.value?.trim() || '';
      const res = await apiPost('/api/cmos', { path });
      const okMsg = res.active === false ? 'CMOS 图像已清除' : 'CMOS 图像已更新';
      showToast(el.toastRegion, res.ok ? okMsg : `CMOS 设置失败: ${res.error || '路径无效'}`);
    } finally {
      cmosPending = false;
      btnCmosApply.disabled = false;
    }
  });

  return { transport, touchPanel, controller };
}
