import { $, apiPost, showToast } from './api.js';
import {
  HardwareInputController,
  KeyTransport,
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

export function bindInput(state, el, transport = createKeyTransport()) {
  const controller = new HardwareInputController(transport);
  controller.attachWindowGuards(window, document);

  // Persistent 640x480 Touchscreen Panel (keeps blur/visibility reset guards alive across model switches)
  const touchPanel = new TouchPanel({
    el: el.touchSurface,
    hudEl: el.touchHud,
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
