import { $, apiGet, apiPost, showToast, updatePressedGroup } from './js/api.js';
import { BodyRenderer } from './js/body_renderer.js';
import { bindInput, createKeyTransport, handlePowerAction } from './js/input.js';
import {
  kickStream,
  pollDoctor,
  pollLogs,
  pollState,
  pollTargets,
  setupStreamRecovery,
} from './js/monitor.js';

const state = {
  currentModel: 'zve10',
  powered: true,
  syncedInitial: false,
  ready: false,
  booting: true,
  preflightOk: true,
  faulted: false,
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
  doctorOpen: false,
  streamErrors: 0,
  fallbackAbort: null,
  onModelDetected: null,
};

const el = {
  hdrMetric: $('#hdr-metric'),
  modelRow: $('#model-row'),
  btnToggleDoctor: $('#btn-toggle-doctor'),
  doctorDrawer: $('#doctor-drawer'),
  doctorSummary: $('#doctor-summary'),
  doctorBox: $('#doctor-box'),
  btnRefreshDoctor: $('#btn-refresh-doctor'),
  topStage: $('#top-stage'),
  lcdFrame: $('#lcd-frame'),
  lcdViewport: $('#lcd-viewport'),
  lcdStream: $('#lcd-stream'),
  lcdOverlay: $('#lcd-overlay'),
  lcdOverlaySpinner: $('#lcd-overlay-spinner'),
  lcdOverlayText: $('#lcd-overlay-text'),
  lcdOverlayDetail: $('#lcd-overlay-detail'),
  lcdOverlayActions: $('#lcd-overlay-actions'),
  btnOverlayDoctor: $('#btn-overlay-doctor'),
  btnOverlayReboot: $('#btn-overlay-reboot'),
  btnOverlayLogs: $('#btn-overlay-logs'),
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

async function triggerReload() {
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
}

function openDoctorDrawer() {
  state.doctorOpen = true;
  el.btnToggleDoctor?.setAttribute('aria-pressed', 'true');
  if (el.doctorDrawer) el.doctorDrawer.hidden = false;
  pollDoctor(el);
}

function openLogsDrawer() {
  state.logsOpen = true;
  el.btnToggleLogs?.setAttribute('aria-pressed', 'true');
  if (el.logsDrawer) el.logsDrawer.hidden = false;
  pollLogs(state, el, true);
}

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

  $('#btn-reload')?.addEventListener('click', triggerReload);
  el.btnOverlayReboot?.addEventListener('click', triggerReload);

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

  el.btnOverlayLogs?.addEventListener('click', openLogsDrawer);
  el.btnOverlayDoctor?.addEventListener('click', openDoctorDrawer);

  el.btnToggleDoctor?.addEventListener('click', () => {
    state.doctorOpen = !state.doctorOpen;
    el.btnToggleDoctor.setAttribute('aria-pressed', state.doctorOpen ? 'true' : 'false');
    el.doctorDrawer.hidden = !state.doctorOpen;
    if (state.doctorOpen) pollDoctor(el);
  });

  el.btnRefreshDoctor?.addEventListener('click', () => pollDoctor(el));
}

async function applyTargetSchema(renderer) {
  try {
    const schema = await apiGet('/api/target/schema');
    if (schema && (schema.body || schema.id)) {
      state.fallbackAbort?.abort();
      state.fallbackAbort = null;
      const normalized = renderer.render(schema);
      state.currentModel = normalized.id;
      document.title = normalized.name || `Sony ${normalized.id.toUpperCase()}`;
    }
  } catch {
    // Graceful fallback: keep initial ZV-E10 static HTML if /api/target/schema is unavailable
  }
}

function bindModelRow(renderer) {
  el.modelRow?.addEventListener('click', async (e) => {
    const btn = e.target.closest('[data-model]');
    if (!btn) return;
    const model = btn.dataset.model;
    if (!model || model === state.currentModel) return;

    updatePressedGroup('[data-model]', (b) => b.dataset.model === model);
    const res = await apiPost('/api/target/switch', { model });
    if (!res.ok) {
      showToast(el.toastRegion, `切换机型失败: ${res.error || '未知错误'}`);
      updatePressedGroup('[data-model]', (b) => b.dataset.model === state.currentModel);
      return;
    }

    state.currentModel = model;
    state.syncedInitial = false;
    await applyTargetSchema(renderer);
    await Promise.all([pollTargets(state, el), pollState(state, el)]);
    kickStream(state, el);
    if (state.doctorOpen) pollDoctor(el);
  });
}

async function init() {
  const transport = createKeyTransport();
  bindInput(state, el, transport);
  bindStripControls();
  setupStreamRecovery(state, el);

  const renderer = new BodyRenderer({
    topStage: el.topStage,
    rearStage: el.lcdFrame,
    lcdViewport: el.lcdViewport,
    transport,
    actions: {
      onDial: (target, delta) => apiPost('/api/dial', { target, delta }),
      onModeDial: (pos) => {
        showToast(el.toastRegion, `模式拨盘: ${pos.label}`);
        apiPost('/api/mode', { mode: pos.id, value: pos.value });
      },
      onMultiSwitch: (pos) => {
        showToast(el.toastRegion, `切换: ${pos.label}`);
        apiPost('/api/mode', { shoot_mode: pos.id, value: pos.value });
      },
      onPower: (action) => handlePowerAction(state, el, action),
    },
  });

  state.onModelDetected = () => {
    applyTargetSchema(renderer);
    pollTargets(state, el);
  };

  bindModelRow(renderer);

  await Promise.all([
    pollTargets(state, el),
    applyTargetSchema(renderer),
  ]);
  await pollState(state, el);

  setInterval(() => pollState(state, el), 800);
  setInterval(() => pollLogs(state, el), 1500);
  setInterval(() => pollTargets(state, el), 5000);
}

init();
