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
  renderLcdOverlayState,
  setupStreamRecovery,
  showBootOverlay,
  tempPresetFromRaw,
} from './js/monitor.js';

const state = {
  currentModel: 'zve10',
  powered: true,
  powerPending: false,
  reloadPending: false,
  factoryResetPending: false,
  modelSwitchPending: false,
  modelDetecting: null,
  pendingReload: false,
  wasOffline: false,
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
  lastPluginLog: '',
  lastHarnessLog: '',
  lastShotCount: null,
  camCapturePending: 0,
  camReqSeq: 0,
  stateReqSeq: 0,
  logsReqSeq: 0,
  targetsReqSeq: 0,
  stateInFlight: false,
  logsInFlight: false,
  targetsInFlight: false,
  camInFlight: false,
  lastTargetsPollAt: 0,
  logsOpen: false,
  doctorOpen: false,
  camOpen: false,
  streamErrors: 0,
  onModelDetected: null,
  onSyncBodyState: null,
  onShutterCapture: null,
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
  logsError: $('#logs-error'),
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
  camAeReadout: $('#cam-ae-readout'),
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
  camContrastVal: $('#cam-contrast-val'),
  camSaturation: $('#cam-saturation'),
  camSaturationVal: $('#cam-saturation-val'),
  camHighlights: $('#cam-highlights'),
  camHighlightsVal: $('#cam-highlights-val'),
  camShadows: $('#cam-shadows'),
  camShadowsVal: $('#cam-shadows-val'),
  camFade: $('#cam-fade'),
  camFadeVal: $('#cam-fade-val'),
  camGrain: $('#cam-grain'),
  camGrainVal: $('#cam-grain-val'),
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

function setButtonsDisabled(selector, disabled) {
  for (const btn of document.querySelectorAll(selector)) {
    btn.disabled = disabled;
  }
}

async function triggerReload() {
  if (state.reloadPending) return;
  state.reloadPending = true;
  const btnReload = $('#btn-reload');
  if (btnReload) btnReload.disabled = true;
  if (el.btnOverlayReboot) el.btnOverlayReboot.disabled = true;
  showBootOverlay(el, '重启中…');
  try {
    const requestedProfile = state.profile;
    const payload = { profile: state.profile, lang: state.lang };
    const customPath = el.inputCustomSo.value.trim();
    if (state.profile === 'custom') {
      payload.plugins = customPath ? customPath.split(',').map((s) => s.trim()).filter(Boolean) : [];
    }
    const res = await apiPost('/api/reload', payload);
    if (!res.ok) {
      showToast(el.toastRegion, `重启失败: ${res.error || '路径无效'}`);
      const polled = await pollState(state, el);
      if (!polled) {
        renderLcdOverlayState(el, { visible: true, mode: 'fault', text: '离线，请检查后端服务', showReboot: true });
      }
      return;
    }
    state.pendingReload = false;
    if (res.profile) {
      state.profile = res.profile;
      updatePressedGroup('[data-profile]', (b) => b.dataset.profile === state.profile);
      el.inputCustomSo.hidden = state.profile !== 'custom';
      if (requestedProfile === 'custom' && res.profile === 'stock') {
        showToast(el.toastRegion, '未填写外置 .so 路径，已回退为原厂模式');
      }
    }
  } finally {
    state.reloadPending = false;
    if (btnReload) btnReload.disabled = false;
    if (el.btnOverlayReboot) el.btnOverlayReboot.disabled = false;
  }
}

async function applySimAction(patch, { label, requiresPower = true, rollback, onSync }) {
  const res = await apiPost('/api/sim', patch);
  if (res?.ok === false) {
    rollback?.();
    showToast(el.toastRegion, `${label}失败: ${res.error || '未知错误'}`);
    return null;
  }
  onSync?.(res);
  if (requiresPower && (res?.powered === false || res?.faulted === true)) {
    showToast(el.toastRegion, `${label}未生效（当前已关机或固件异常）`);
    return null;
  }
  return res;
}

function getPressedValue(selector, key) {
  const btn = document.querySelector(`${selector}[aria-pressed="true"]`);
  return btn?.dataset?.[key] ?? null;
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
      const nextProfile = profBtn.dataset.profile;
      if (nextProfile !== state.profile) state.pendingReload = true;
      state.profile = nextProfile;
      updatePressedGroup('[data-profile]', (b) => b.dataset.profile === state.profile);
      el.inputCustomSo.hidden = state.profile !== 'custom';
      return;
    }

    const langBtn = e.target.closest('[data-lang]');
    if (langBtn) {
      if (langBtn.disabled || langBtn.hidden) return;
      const nextLang = langBtn.dataset.lang;
      const changed = nextLang !== state.lang;
      state.lang = nextLang;
      if (changed) state.pendingReload = true;
      updatePressedGroup('[data-lang]', (b) => b === langBtn);
      if (changed) showToast(el.toastRegion, '已切换语言，点击「重启」后生效');
      return;
    }

    const sceneBtn = e.target.closest('[data-scene]');
    if (sceneBtn) {
      const prevScene = state.scene;
      const nextScene = sceneBtn.dataset.scene;
      updatePressedGroup('[data-scene]', (b) => b === sceneBtn);
      state.scene = nextScene;
      applySimAction(
        { scene: nextScene },
        {
          label: '切换场景',
          requiresPower: false,
          rollback: () => {
            state.scene = prevScene;
            updatePressedGroup('[data-scene]', (b) => b.dataset.scene === prevScene);
          },
          onSync: (res) => {
            if (res?.scene) {
              state.scene = res.scene;
              updatePressedGroup('[data-scene]', (b) => b.dataset.scene === res.scene);
            }
          },
        },
      );
      return;
    }

    const expBtn = e.target.closest('[data-exp]');
    if (expBtn) {
      const prevExp = getPressedValue('[data-exp]', 'exp');
      updatePressedGroup('[data-exp]', (b) => b === expBtn);
      applySimAction(
        { exp_mode: Number(expBtn.dataset.exp) },
        {
          label: '模式切换',
          rollback: () => {
            if (prevExp !== null) updatePressedGroup('[data-exp]', (b) => b.dataset.exp === prevExp);
          },
          onSync: (res) => {
            if (typeof res?.exp_mode === 'number') {
              updatePressedGroup('[data-exp]', (b) => Number(b.dataset.exp) === res.exp_mode);
            }
          },
        },
      ).then((res) => {
        if (res && state.camOpen) pollCamera(state, el, true);
      });
      return;
    }

    const tempBtn = e.target.closest('[data-temp-preset]');
    if (tempBtn) {
      const t = TEMP_MAP[tempBtn.dataset.tempPreset];
      if (!t) return;
      const prevTemp = getPressedValue('[data-temp-preset]', 'tempPreset');
      updatePressedGroup('[data-temp-preset]', (b) => b === tempBtn);
      applySimAction(
        { temp_box_raw: t.box, temp_batt_f: t.batt },
        {
          label: '温度预设',
          rollback: () => {
            if (prevTemp !== null) {
              updatePressedGroup('[data-temp-preset]', (b) => b.dataset.tempPreset === prevTemp);
            }
          },
          onSync: (res) => {
            if (typeof res?.temp_box_raw === 'number') {
              const preset = tempPresetFromRaw(res.temp_box_raw);
              updatePressedGroup('[data-temp-preset]', (b) => b.dataset.tempPreset === preset);
            }
          },
        },
      );
    }
  });

  $('#btn-reload')?.addEventListener('click', triggerReload);
  el.btnOverlayReboot?.addEventListener('click', triggerReload);

  const btnFactoryReset = $('#btn-factory-reset');
  btnFactoryReset?.addEventListener('click', async () => {
    if (state.factoryResetPending) return;
    if (typeof window.confirm === 'function' && !window.confirm('确认执行出厂复位？这将清除持久化数据并重新启动。')) {
      return;
    }
    state.factoryResetPending = true;
    btnFactoryReset.disabled = true;
    showBootOverlay(el, '出厂复位中…');
    try {
      const res = await apiPost('/api/device/factory_reset', { lang: state.lang });
      if (!res.ok) {
        showToast(el.toastRegion, `出厂复位失败: ${res.error || '未知错误'}`);
        const polled = await pollState(state, el);
        if (!polled) {
          renderLcdOverlayState(el, { visible: true, mode: 'fault', text: '离线，请检查后端服务', showReboot: true });
        }
        return;
      }
      state.pendingReload = false;
      state.profile = 'stock';
      el.inputCustomSo.value = '';
      el.inputCustomSo.hidden = true;
      updatePressedGroup('[data-profile]', (b) => b.dataset.profile === 'stock');
    } finally {
      state.factoryResetPending = false;
      btnFactoryReset.disabled = false;
    }
  });

  el.btnFlip?.addEventListener('click', () => {
    const prev = state.flipped;
    const next = prev ? 0 : 1;
    state.flipped = next;
    el.lcdFrame.dataset.flipped = String(next);
    el.btnFlip.setAttribute('aria-pressed', next ? 'true' : 'false');
    applySimAction(
      { flip: next },
      {
        label: '翻转屏幕',
        rollback: () => {
          state.flipped = prev;
          el.lcdFrame.dataset.flipped = String(prev);
          el.btnFlip.setAttribute('aria-pressed', prev ? 'true' : 'false');
        },
        onSync: (res) => {
          if (typeof res?.flipped === 'number') {
            state.flipped = res.flipped;
            el.lcdFrame.dataset.flipped = String(res.flipped);
            el.btnFlip.setAttribute('aria-pressed', res.flipped ? 'true' : 'false');
          }
        },
      },
    );
  });

  el.btnRecSim?.addEventListener('click', () => {
    const prev = state.rec;
    const next = prev ? 0 : 1;
    state.rec = next;
    el.btnRecSim.setAttribute('aria-pressed', next ? 'true' : 'false');
    applySimAction(
      { rec: next },
      {
        label: '切换录制',
        rollback: () => {
          state.rec = prev;
          el.btnRecSim.setAttribute('aria-pressed', prev ? 'true' : 'false');
        },
        onSync: (res) => {
          if (typeof res?.rec === 'number') {
            state.rec = res.rec;
            el.btnRecSim.setAttribute('aria-pressed', res.rec ? 'true' : 'false');
          }
        },
      },
    );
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

function triggerLcdFlashFx(isFlash) {
  if (!el.lcdFlashFx) return;
  const cls = isFlash ? 'is-flashing' : 'is-shutter';
  el.lcdFlashFx.classList.remove('is-flashing', 'is-shutter');
  void el.lcdFlashFx.offsetWidth;
  el.lcdFlashFx.classList.add(cls);
  setTimeout(() => el.lcdFlashFx?.classList.remove(cls), isFlash ? 240 : 160);
}

async function applyCameraPatch(patch) {
  const seq = (state.camReqSeq = (state.camReqSeq || 0) + 1);
  const res = await setCamera(patch);
  if (res?.unsupported || seq !== state.camReqSeq) return;
  if (!res?.ok) {
    showToast(el.toastRegion, `参数更新失败: ${res?.error || '未知错误'}`);
    await pollCamera(state, el, true);
    return;
  }
  if (res.camera) {
    renderCameraDrawer(state, el, res.camera, { force: true });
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
    if (state.camCapturePending) return;
    state.camCapturePending += 1;
    el.btnCamCapture.disabled = true;
    const seq = (state.camReqSeq = (state.camReqSeq || 0) + 1);
    try {
      const res = await captureStill();
      if (res?.unsupported) return;
      if (!res?.ok) {
        showToast(el.toastRegion, `拍摄失败: ${res?.error || '未知错误'}`);
        return;
      }
      if (typeof res.camera?.shot_count === 'number') {
        state.lastShotCount = res.camera.shot_count;
      }
      triggerLcdFlashFx(Boolean(res.flash_fired));
      if (seq === state.camReqSeq) {
        if (res.camera) renderCameraDrawer(state, el, res.camera, { force: true });
        if (el.camLastShot && res.file) el.camLastShot.textContent = res.file;
      }
      showToast(el.toastRegion, `已拍摄: ${res.file || 'DSC.JPG'}`);
    } finally {
      state.camCapturePending = Math.max(0, state.camCapturePending - 1);
      el.btnCamCapture.disabled = state.camCapturePending > 0;
    }
  });

  el.btnCamFlashTest?.addEventListener('click', async () => {
    const seq = (state.camReqSeq = (state.camReqSeq || 0) + 1);
    const res = await triggerFlash('test');
    if (res?.unsupported) return;
    if (!res?.ok) {
      showToast(el.toastRegion, `闪光测试失败: ${res?.error || '未知错误'}`);
      return;
    }
    if (res.flash_fired === true) {
      triggerLcdFlashFx(true);
    } else {
      showToast(el.toastRegion, '闪光未触发');
    }
    if (seq === state.camReqSeq && res.camera) renderCameraDrawer(state, el, res.camera, { force: true });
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
    if (!node) return;
    const clearEditing = () => {
      if (node.dataset) delete node.dataset.editing;
    };
    node.addEventListener('pointerdown', () => {
      if (node.dataset) node.dataset.editing = '1';
    });
    node.addEventListener('input', () => {
      if (node.dataset) node.dataset.editing = '1';
      if (valNode && fmtFn) valNode.textContent = fmtFn(Number(node.value));
    });
    node.addEventListener('change', () => {
      clearEditing();
      applyCameraPatch(toPatch(Number(node.value)));
    });
    node.addEventListener('pointerup', clearEditing);
    node.addEventListener('pointercancel', clearEditing);
    node.addEventListener('blur', clearEditing);
  };

  const fmtSigned = (v) => `${Math.round(v) > 0 ? '+' : ''}${Math.round(v)}`;
  bindRange(el.camFlashComp, el.camFlashCompVal, (v) => `${v > 0 ? '+' : ''}${v.toFixed(1)}`, (v) => ({ flash_comp: v }));
  bindRange(el.camEv, el.camEvVal, (v) => `${v > 0 ? '+' : ''}${v.toFixed(1)}`, (v) => ({ ev_comp: v }));
  bindRange(el.camFocal, el.camFocalVal, (v) => `${Math.round(v)}mm`, (v) => ({ focal_mm: v }));
  bindRange(el.camFocusDist, el.camFocusDistVal, (v) => `${v.toFixed(2)}m`, (v) => ({ focus_dist_m: v }));
  bindRange(el.camWbKelvin, el.camWbKelvinVal, (v) => `${Math.round(v)}K`, (v) => ({ wb_kelvin: v }));
  bindRange(el.camWbAb, el.camWbAbVal, fmtSigned, (v) => ({ wb_ab: v }));
  bindRange(el.camWbGm, el.camWbGmVal, fmtSigned, (v) => ({ wb_gm: v }));

  bindRange(el.camContrast, el.camContrastVal, fmtSigned, (v) => ({ contrast: v }));
  bindRange(el.camSaturation, el.camSaturationVal, fmtSigned, (v) => ({ saturation: v }));
  bindRange(el.camHighlights, el.camHighlightsVal, fmtSigned, (v) => ({ highlights: v }));
  bindRange(el.camShadows, el.camShadowsVal, fmtSigned, (v) => ({ shadows: v }));
  bindRange(el.camFade, el.camFadeVal, (v) => String(Math.round(v)), (v) => ({ fade: v }));
  bindRange(el.camGrain, el.camGrainVal, (v) => String(Math.round(v)), (v) => ({ grain: v }));

  el.btnCamLutLoad?.addEventListener('click', async () => {
    const path = el.camLutPath?.value.trim();
    if (!path) {
      showToast(el.toastRegion, '请输入 .cube LUT 路径');
      return;
    }
    const seq = (state.camReqSeq = (state.camReqSeq || 0) + 1);
    const res = await setCameraLut({ path });
    if (res?.unsupported || seq !== state.camReqSeq) return;
    if (res?.ok && res.camera) {
      renderCameraDrawer(state, el, res.camera, { force: true });
      showToast(el.toastRegion, `LUT 已加载: ${res.camera.lut_name || path}`);
    } else {
      showToast(el.toastRegion, `LUT 加载失败: ${res?.error || '路径无效'}`);
    }
  });

  el.btnCamLutClear?.addEventListener('click', async () => {
    if (el.camLutPath) el.camLutPath.value = '';
    const seq = (state.camReqSeq = (state.camReqSeq || 0) + 1);
    const res = await setCameraLut({ clear: true });
    if (res?.unsupported || seq !== state.camReqSeq) return;
    if (!res?.ok) {
      showToast(el.toastRegion, `LUT 清除失败: ${res?.error || '未知错误'}`);
      return;
    }
    if (res.camera) renderCameraDrawer(state, el, res.camera, { force: true });
  });

  el.btnCamReset?.addEventListener('click', async () => {
    if (el.camLutPath) el.camLutPath.value = '';
    state.camReqSeq = (state.camReqSeq || 0) + 1;
    const lutRes = await setCameraLut({ clear: true });
    if (lutRes && !lutRes.ok && !lutRes.unsupported) {
      showToast(el.toastRegion, `LUT 清除失败: ${lutRes.error || '未知错误'}`);
    }
    await applyCameraPatch({ reset: true });
  });
}

async function applyTargetSchema(renderer) {
  try {
    const schema = await apiGet('/api/target/schema');
    if (schema && (schema.body || schema.id)) {
      const normalized = renderer.render(schema);
      el.btnPower = $('#btn-power');
      state.currentModel = normalized.id;
      document.title = normalized.name || `Sony ${normalized.id.toUpperCase()}`;
      const langs = normalized.capabilities?.langs;
      if (Array.isArray(langs) && langs.length && !langs.includes(state.lang)) {
        state.lang = langs[0];
        updatePressedGroup('[data-lang]', (b) => b.dataset.lang === state.lang);
      }
      updatePressedGroup('[data-model]', (b) => b.dataset.model === state.currentModel);
      return true;
    }
  } catch {
    showToast(el.toastRegion, '加载机身布局失败');
  }
  return false;
}

function bindModelRow(renderer) {
  el.modelRow?.addEventListener('click', async (e) => {
    const btn = e.target.closest('[data-model]');
    if (!btn || state.modelSwitchPending) return;
    const model = btn.dataset.model;
    if (!model || model === state.currentModel) return;

    state.modelSwitchPending = true;
    setButtonsDisabled('[data-model]', true);
    updatePressedGroup('[data-model]', (b) => b.dataset.model === model);
    showBootOverlay(el, '切换机型中…');
    try {
      const res = await apiPost('/api/target/switch', { model });
      if (!res.ok) {
        showToast(el.toastRegion, `切换机型失败: ${res.error || '未知错误'}`);
        updatePressedGroup('[data-model]', (b) => b.dataset.model === state.currentModel);
        await pollState(state, el);
        return;
      }

      if (state.pendingReload) {
        state.pendingReload = false;
        showToast(el.toastRegion, '切换机型已同步后端当前语言/插件配置');
      }
      state.syncedInitial = false;
      state.lastShotCount = null;
      await applyTargetSchema(renderer);
      await Promise.all([pollTargets(state, el), pollState(state, el)]);
      state.lastTargetsPollAt = Date.now();
      if (state.camOpen) pollCamera(state, el, true);
      if (state.powered !== false) kickStream(state, el, { force: true });
      if (state.doctorOpen) pollDoctor(el);
    } finally {
      state.modelSwitchPending = false;
      setButtonsDisabled('[data-model]', false);
    }
  });
}

async function init() {
  const transport = createKeyTransport();
  let renderer = null;
  const { controller: inputController } = bindInput(state, el, transport, {
    getBounds: () => {
      const disp = renderer?.getSchema?.()?.display;
      return {
        width: Number(disp?.touch_width) || 640,
        height: Number(disp?.touch_height) || 480,
      };
    },
  });
  bindStripControls();
  bindCameraControls();
  setupStreamRecovery(state, el);

  renderer = new BodyRenderer({
    topStage: el.topStage,
    rearStage: el.lcdFrame,
    lcdViewport: el.lcdViewport,
    transport,
    attachWindowGuards: false,
    actions: {
      onDial: (target, delta) => apiPost('/api/dial', { target, delta }),
      onModeDial: async (pos) => {
        const res = await apiPost('/api/mode', { mode: pos.id, value: pos.value });
        if (!res.ok) {
          showToast(el.toastRegion, `模式拨盘切换失败: ${res.error || '未知错误'}`);
          pollState(state, el);
          return;
        }
        showToast(el.toastRegion, `模式拨盘: ${pos.label}`);
        if (state.camOpen) pollCamera(state, el, true);
      },
      onMultiSwitch: async (pos) => {
        const res = await apiPost('/api/mode', { shoot_mode: pos.id, value: pos.value });
        if (!res.ok) {
          showToast(el.toastRegion, `切换失败: ${res.error || '未知错误'}`);
          pollState(state, el);
          return;
        }
        showToast(el.toastRegion, `切换: ${pos.label}`);
      },
      onPower: (action) => handlePowerAction(state, el, action),
    },
  });
  inputController.register({ reset: () => renderer.resetControls() });

  state.onSyncBodyState = (bodyState) => renderer.syncState(bodyState);
  state.onShutterCapture = (summary) => {
    triggerLcdFlashFx(Boolean(summary?.last_flash_fired || summary?.flash_ready === false));
    if (state.camOpen) pollCamera(state, el, true);
  };

  state.onModelDetected = async (detectedModel) => {
    if (!detectedModel || state.modelSwitchPending || state.modelDetecting === detectedModel) return;
    state.modelDetecting = detectedModel;
    try {
      const ok = await applyTargetSchema(renderer);
      if (ok) {
        await pollTargets(state, el);
        state.lastTargetsPollAt = Date.now();
      }
    } finally {
      if (state.modelDetecting === detectedModel) state.modelDetecting = null;
    }
  };

  bindModelRow(renderer);

  await Promise.all([
    pollTargets(state, el),
    applyTargetSchema(renderer),
  ]);
  state.lastTargetsPollAt = Date.now();
  await pollState(state, el);

  const TARGETS_POLL_MS = 30000;
  setInterval(() => {
    if (document.hidden || state.stateInFlight) return;
    pollState(state, el);
  }, 800);
  setInterval(() => {
    if (document.hidden) return;
    if (!state.logsInFlight) pollLogs(state, el);
    if (!state.camInFlight) pollCamera(state, el);
  }, 1500);
  setInterval(() => {
    if (document.hidden || state.targetsInFlight) return;
    state.lastTargetsPollAt = Date.now();
    pollTargets(state, el);
  }, TARGETS_POLL_MS);

  document.addEventListener('visibilitychange', () => {
    if (document.hidden) return;
    pollState(state, el);
    if (state.logsOpen) pollLogs(state, el, true);
    if (state.camOpen) pollCamera(state, el, true);
    if (Date.now() - state.lastTargetsPollAt >= TARGETS_POLL_MS) {
      state.lastTargetsPollAt = Date.now();
      pollTargets(state, el);
    }
  });
}

init();
