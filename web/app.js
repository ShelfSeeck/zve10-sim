import {
  $,
  apiGet,
  apiPost,
  captureStill,
  setCamera,
  setCameraLut,
  showToast,
  triggerFlash,
  updatePressedGroup,
} from './js/api.js';
import { BodyRenderer } from './js/body_renderer.js';
import { bindInput, createKeyTransport, handlePowerAction } from './js/input.js';
import {
  kickStream,
  pollCamera,
  pollDoctor,
  pollLogs,
  pollState,
  pollTargets,
  renderCameraDrawer,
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
  camOpen: false,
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
  btnToggleCam: $('#btn-toggle-cam'),
  camDrawer: $('#cam-drawer'),
  lcdFlashFx: $('#lcd-flash-fx'),
  btnCamCapture: $('#btn-cam-capture'),
  btnCamFlashTest: $('#btn-cam-flash-test'),
  camFlashMode: $('#cam-flash-mode'),
  camFlashComp: $('#cam-flash-comp'),
  camFlashCompVal: $('#cam-flash-comp-val'),
  camFlashBadge: $('#cam-flash-badge'),
  camLastShot: $('#cam-last-shot'),
  camExpMode: $('#cam-exp-mode'),
  camIso: $('#cam-iso'),
  camShutter: $('#cam-shutter'),
  camAperture: $('#cam-aperture'),
  camEv: $('#cam-ev'),
  camEvVal: $('#cam-ev-val'),
  camLens: $('#cam-lens'),
  camFocal: $('#cam-focal'),
  camFocalVal: $('#cam-focal-val'),
  camFocusMode: $('#cam-focus-mode'),
  camFocusDist: $('#cam-focus-dist'),
  camFocusDistVal: $('#cam-focus-dist-val'),
  camWbMode: $('#cam-wb-mode'),
  camWbKelvin: $('#cam-wb-kelvin'),
  camWbKelvinVal: $('#cam-wb-kelvin-val'),
  camWbAb: $('#cam-wb-ab'),
  camWbAbVal: $('#cam-wb-ab-val'),
  camWbGm: $('#cam-wb-gm'),
  camWbGmVal: $('#cam-wb-gm-val'),
  camStyle: $('#cam-style'),
  camPp: $('#cam-pp'),
  camContrast: $('#cam-contrast'),
  camSaturation: $('#cam-saturation'),
  camHighlights: $('#cam-highlights'),
  camShadows: $('#cam-shadows'),
  camFade: $('#cam-fade'),
  camGrain: $('#cam-grain'),
  camLutPath: $('#cam-lut-path'),
  btnCamLutLoad: $('#btn-cam-lut-load'),
  btnCamLutClear: $('#btn-cam-lut-clear'),
  btnCamReset: $('#btn-cam-reset'),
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

const DEFAULT_CAMERA_PATCH = {
  exp_mode: 'P',
  iso: 0,
  shutter_num: 1,
  shutter_den: 125,
  aperture_x10: 35,
  ev_comp: 0,
  lens_preset: 'sel1650',
  focal_mm: 24,
  focus_mode: 'af-s',
  focus_dist_m: 2.0,
  flash_mode: 'auto',
  flash_comp: 0,
  wb_mode: 'auto',
  wb_kelvin: 5500,
  wb_ab: 0,
  wb_gm: 0,
  creative_style: 'std',
  picture_profile: 'off',
  contrast: 0,
  saturation: 0,
  highlights: 0,
  shadows: 0,
  fade: 0,
  grain: 0,
};

function triggerLcdFlashFx(isFlash) {
  if (!el.lcdFlashFx) return;
  const cls = isFlash ? 'is-flashing' : 'is-shutter';
  el.lcdFlashFx.classList.remove('is-flashing', 'is-shutter');
  void el.lcdFlashFx.offsetWidth;
  el.lcdFlashFx.classList.add(cls);
  setTimeout(() => el.lcdFlashFx?.classList.remove(cls), isFlash ? 240 : 160);
}

async function applyCameraPatch(patch) {
  const res = await setCamera(patch);
  if (res?.ok && res.camera) {
    renderCameraDrawer(state, el, res.camera);
  }
}

function bindCameraControls() {
  el.btnToggleCam?.addEventListener('click', () => {
    state.camOpen = !state.camOpen;
    el.btnToggleCam.setAttribute('aria-pressed', state.camOpen ? 'true' : 'false');
    if (el.camDrawer) el.camDrawer.hidden = !state.camOpen;
    if (state.camOpen) pollCamera(state, el, true);
  });

  el.btnCamCapture?.addEventListener('click', async () => {
    const res = await captureStill();
    if (res?.unsupported) return;
    if (!res?.ok) {
      showToast(el.toastRegion, `拍摄失败: ${res?.error || '未知错误'}`);
      return;
    }
    triggerLcdFlashFx(Boolean(res.flash_fired));
    if (res.camera) renderCameraDrawer(state, el, res.camera);
    if (el.camLastShot && res.file) el.camLastShot.textContent = res.file;
    showToast(el.toastRegion, `已拍摄: ${res.file || 'DSC.JPG'}`);
  });

  el.btnCamFlashTest?.addEventListener('click', async () => {
    const res = await triggerFlash('test');
    if (res?.unsupported) return;
    if (res?.ok) {
      triggerLcdFlashFx(true);
      if (res.camera) renderCameraDrawer(state, el, res.camera);
    }
  });

  const bindSelect = (node, toPatch) => {
    node?.addEventListener('change', () => applyCameraPatch(toPatch(node.value)));
  };

  bindSelect(el.camFlashMode, (v) => ({ flash_mode: v }));
  bindSelect(el.camExpMode, (v) => ({ exp_mode: v }));
  bindSelect(el.camIso, (v) => ({ iso: Number(v) }));
  bindSelect(el.camShutter, (v) => {
    const [num, den] = v.split('/').map(Number);
    return { shutter_num: num || 1, shutter_den: den || 125 };
  });
  bindSelect(el.camAperture, (v) => ({ aperture_x10: Number(v) }));
  bindSelect(el.camLens, (v) => ({ lens_preset: v }));
  bindSelect(el.camFocusMode, (v) => ({ focus_mode: v }));
  bindSelect(el.camWbMode, (v) => ({ wb_mode: v }));
  bindSelect(el.camStyle, (v) => ({ creative_style: v }));
  bindSelect(el.camPp, (v) => ({ picture_profile: v }));

  const bindRange = (node, valNode, fmtFn, toPatch) => {
    node?.addEventListener('input', () => {
      if (valNode && fmtFn) valNode.textContent = fmtFn(Number(node.value));
    });
    node?.addEventListener('change', () => applyCameraPatch(toPatch(Number(node.value))));
  };

  bindRange(el.camFlashComp, el.camFlashCompVal, (v) => `${v > 0 ? '+' : ''}${v.toFixed(1)}`, (v) => ({ flash_comp: v }));
  bindRange(el.camEv, el.camEvVal, (v) => `${v > 0 ? '+' : ''}${v.toFixed(1)}`, (v) => ({ ev_comp: v }));
  bindRange(el.camFocal, el.camFocalVal, (v) => `${Math.round(v)}mm`, (v) => ({ focal_mm: v }));
  bindRange(el.camFocusDist, el.camFocusDistVal, (v) => `${v.toFixed(2)}m`, (v) => ({ focus_dist_m: v }));
  bindRange(el.camWbKelvin, el.camWbKelvinVal, (v) => `${Math.round(v)}K`, (v) => ({ wb_kelvin: v }));
  bindRange(el.camWbAb, el.camWbAbVal, (v) => `${v > 0 ? '+' : ''}${Math.round(v)}`, (v) => ({ wb_ab: v }));
  bindRange(el.camWbGm, el.camWbGmVal, (v) => `${v > 0 ? '+' : ''}${Math.round(v)}`, (v) => ({ wb_gm: v }));

  bindRange(el.camContrast, null, null, (v) => ({ contrast: v }));
  bindRange(el.camSaturation, null, null, (v) => ({ saturation: v }));
  bindRange(el.camHighlights, null, null, (v) => ({ highlights: v }));
  bindRange(el.camShadows, null, null, (v) => ({ shadows: v }));
  bindRange(el.camFade, null, null, (v) => ({ fade: v }));
  bindRange(el.camGrain, null, null, (v) => ({ grain: v }));

  el.btnCamLutLoad?.addEventListener('click', async () => {
    const path = el.camLutPath?.value.trim();
    if (!path) return;
    const res = await setCameraLut({ path });
    if (res?.unsupported) return;
    if (res?.ok && res.camera) {
      renderCameraDrawer(state, el, res.camera);
      showToast(el.toastRegion, `LUT 已加载: ${res.camera.lut_name || path}`);
    } else {
      showToast(el.toastRegion, `LUT 加载失败: ${res?.error || '路径无效'}`);
    }
  });

  el.btnCamLutClear?.addEventListener('click', async () => {
    if (el.camLutPath) el.camLutPath.value = '';
    const res = await setCameraLut({ clear: true });
    if (res?.ok && res.camera) renderCameraDrawer(state, el, res.camera);
  });

  el.btnCamReset?.addEventListener('click', async () => {
    if (el.camLutPath) el.camLutPath.value = '';
    await setCameraLut({ clear: true });
    await applyCameraPatch(DEFAULT_CAMERA_PATCH);
  });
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
  bindCameraControls();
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
  setInterval(() => {
    pollLogs(state, el);
    pollCamera(state, el);
  }, 1500);
  setInterval(() => pollTargets(state, el), 5000);
}

init();
