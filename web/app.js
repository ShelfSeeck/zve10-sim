import { $, apiPost, showToast, updatePressedGroup } from './js/api.js';
import { bindInput } from './js/input.js';
import { pollLogs, pollState, setupStreamRecovery } from './js/monitor.js';

const state = {
  powered: true,
  syncedInitial: false,
  ready: false,
  booting: true,
  profile: 'stock',
  lang: 'cn',
  scene: 'scenic',
  flipped: 0,
  rec: 0,
  expMode: 1,
  shootMode: 0,
  lastPluginLog: '',
  lastHarnessLog: '',
  logsOpen: false,
  streamErrors: 0,
};

const el = {
  hdrMetric: $('#hdr-metric'),
  lcdFrame: $('#lcd-frame'),
  lcdStream: $('#lcd-stream'),
  lcdOverlay: $('#lcd-overlay'),
  lcdOverlayText: $('#lcd-overlay-text'),
  touchSurface: $('#touch-surface'),
  touchHud: $('#touch-hud'),
  inputCustomSo: $('#input-custom-so'),
  profileGroup: $('#profile-group'),
  stripWrap: $('.strip-wrap'),
  btnPower: $('#btn-power'),
  btnFlip: $('#btn-flip'),
  btnRecSim: $('#btn-rec-sim'),
  btnToggleLogs: $('#btn-toggle-logs'),
  logsDrawer: $('#logs-drawer'),
  logStatusGrid: $('#log-status-grid'),
  pluginLogBox: $('#plugin-log-box'),
  harnessLogBox: $('#harness-log-box'),
  toastRegion: $('#toast-region'),
};

const TEMP_MAP = {
  normal: { box: 650, batt: 95 },
  warn: { box: 476, batt: 118 },
  danger: { box: 352, batt: 136 },
};

function bindStripControls() {
  // Event delegation avoids duplicate click bindings when renderProfiles() updates #profile-group
  el.stripWrap?.addEventListener('click', (e) => {
    const profBtn = e.target.closest('[data-profile]');
    if (profBtn) {
      state.profile = profBtn.dataset.profile;
      updatePressedGroup('[data-profile]', (b) => b.dataset.profile === state.profile);
      el.inputCustomSo.hidden = state.profile !== 'custom';
      return;
    }

    const langBtn = e.target.closest('[data-lang]');
    if (langBtn) {
      state.lang = langBtn.dataset.lang;
      updatePressedGroup('[data-lang]', (b) => b === langBtn);
      return;
    }

    const sceneBtn = e.target.closest('[data-scene]');
    if (sceneBtn) {
      updatePressedGroup('[data-scene]', (b) => b === sceneBtn);
      apiPost('/api/sim', { scene: sceneBtn.dataset.scene });
      return;
    }

    const expBtn = e.target.closest('[data-exp]');
    if (expBtn) {
      updatePressedGroup('[data-exp]', (b) => b === expBtn);
      apiPost('/api/sim', { exp_mode: Number(expBtn.dataset.exp) });
      return;
    }

    const tempBtn = e.target.closest('[data-temp-preset]');
    if (tempBtn) {
      const t = TEMP_MAP[tempBtn.dataset.tempPreset];
      if (!t) return;
      updatePressedGroup('[data-temp-preset]', (b) => b === tempBtn);
      apiPost('/api/sim', { temp_box_raw: t.box, temp_batt_f: t.batt });
    }
  });

  $('#btn-reload')?.addEventListener('click', async () => {
    el.lcdOverlay.hidden = false;
    el.lcdOverlayText.textContent = '重启中…';
    const payload = { profile: state.profile, lang: state.lang };
    const customPath = el.inputCustomSo.value.trim();
    if (state.profile === 'custom') {
      payload.plugins = customPath ? customPath.split(',').map((s) => s.trim()).filter(Boolean) : [];
    }
    const res = await apiPost('/api/reload', payload);
    if (!res.ok) {
      el.lcdOverlay.hidden = Boolean(state.ready);
      showToast(el.toastRegion, `重启失败: ${res.error || '路径无效'}`);
    }
  });

  $('#btn-factory-reset')?.addEventListener('click', async () => {
    el.lcdOverlay.hidden = false;
    el.lcdOverlayText.textContent = '出厂复位中…';
    state.profile = 'stock';
    el.inputCustomSo.value = '';
    el.inputCustomSo.hidden = true;
    updatePressedGroup('[data-profile]', (b) => b.dataset.profile === 'stock');
    const res = await apiPost('/api/device/factory_reset', { lang: state.lang });
    if (!res.ok) {
      el.lcdOverlay.hidden = Boolean(state.ready);
      showToast(el.toastRegion, `出厂复位失败: ${res.error || '未知错误'}`);
    }
  });

  el.btnFlip?.addEventListener('click', () => {
    state.flipped = state.flipped ? 0 : 1;
    el.lcdFrame.dataset.flipped = String(state.flipped);
    el.btnFlip.setAttribute('aria-pressed', state.flipped ? 'true' : 'false');
    apiPost('/api/sim', { flip: state.flipped });
  });

  el.btnRecSim?.addEventListener('click', () => {
    state.rec = state.rec ? 0 : 1;
    el.btnRecSim.setAttribute('aria-pressed', state.rec ? 'true' : 'false');
    apiPost('/api/sim', { rec: state.rec });
  });

  el.btnToggleLogs?.addEventListener('click', () => {
    state.logsOpen = !state.logsOpen;
    el.btnToggleLogs.setAttribute('aria-pressed', state.logsOpen ? 'true' : 'false');
    el.logsDrawer.hidden = !state.logsOpen;
    if (state.logsOpen) pollLogs(state, el, true);
  });
}

function init() {
  bindInput(state, el);
  bindStripControls();
  setupStreamRecovery(state, el);

  pollState(state, el);
  setInterval(() => pollState(state, el), 800);
  setInterval(() => pollLogs(state, el), 1500);
}

init();
