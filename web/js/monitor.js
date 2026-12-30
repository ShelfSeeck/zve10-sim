import { $, $$, apiGet, getCamera, updatePressedGroup } from './api.js';

export function renderProfiles(state, el, profiles) {
  if (!el.profileGroup || !Array.isArray(profiles) || !profiles.length) return;
  const sig = profiles.map((p) => `${p.id}:${p.label}`).join('|');
  if (el.profileGroup.dataset.sig === sig) return;
  el.profileGroup.dataset.sig = sig;
  el.profileGroup.replaceChildren();
  for (const prof of profiles) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'flat-btn';
    btn.dataset.profile = prof.id;
    btn.textContent = prof.label || prof.id;
    btn.setAttribute('aria-pressed', state.profile === prof.id ? 'true' : 'false');
    el.profileGroup.appendChild(btn);
  }
}

export function renderModelRow(state, el, targets) {
  if (!el.modelRow || !Array.isArray(targets) || !targets.length) return;
  const sig = targets
    .map((t) => `${t.id}:${t.name}:${t.preflight_ok}:${t.faulted}:${t.active}:${state.currentModel}`)
    .join('|');
  if (el.modelRow.dataset.sig === sig) return;
  el.modelRow.dataset.sig = sig;
  el.modelRow.replaceChildren();

  for (const t of targets) {
    const btn = document.createElement('button');
    btn.type = 'button';
    btn.className = 'flat-btn';
    btn.dataset.model = t.id;
    const isActive = state.currentModel ? state.currentModel === t.id : Boolean(t.active);
    btn.setAttribute('aria-pressed', isActive ? 'true' : 'false');
    const meta = [t.soc, t.firmware || t.generation].filter(Boolean).join(' · ');
    if (meta) btn.title = meta;

    const dot = document.createElement('span');
    let dotClass = 'is-ready';
    if (t.faulted) dotClass = 'is-faulted';
    else if (t.preflight_ok === false) dotClass = 'is-missing';
    dot.className = `readiness-dot ${dotClass}`;
    dot.setAttribute('aria-hidden', 'true');

    btn.appendChild(dot);
    btn.appendChild(document.createTextNode(t.name || t.display_name || t.id));
    el.modelRow.appendChild(btn);
  }
}

export function renderDoctor(el, doctorData) {
  if (!el.doctorBox || !doctorData) return;
  const targets = Array.isArray(doctorData.targets)
    ? doctorData.targets
    : Object.entries(doctorData.models || {}).map(([id, info]) => ({ id, ...info }));

  const readyCount = targets.filter((t) => t.preflight_ok !== false).length;
  if (el.doctorSummary) {
    el.doctorSummary.textContent = `资源: ${readyCount}/${targets.length} 就绪`;
  }

  const lines = [];
  if (doctorData.external_dir) lines.push(`external_dir: ${doctorData.external_dir}`);
  if (doctorData.config_path) lines.push(`config_path:  ${doctorData.config_path}`);
  if (lines.length) lines.push('');

  for (const t of targets) {
    const ok = t.preflight_ok !== false;
    const meta = [t.soc, t.firmware || t.generation].filter(Boolean).join(' · ');
    lines.push(`[${ok ? 'READY' : 'MISSING'}] ${t.id}${meta ? ` (${meta})` : ''}`);

    const repoItems = Array.isArray(t.repo_resources) ? t.repo_resources : [];
    for (const r of repoItems) {
      const name = typeof r === 'string' ? r : (r.id || r.name || r.label || 'repo');
      const path = typeof r === 'object' ? (r.path || r.resolved || '-') : '-';
      const exists = typeof r === 'object' ? (r.exists ?? r.ok ?? true) : true;
      lines.push(`  [repo] ${name}: ${path} (${exists ? 'OK' : 'MISSING'})`);
    }

    const extItems = Array.isArray(t.external_resources)
      ? t.external_resources
      : (Array.isArray(t.resources) ? t.resources : []);
    for (const r of extItems) {
      const name = typeof r === 'string' ? r : (r.id || r.name || r.label || r.role || 'external');
      const path = typeof r === 'object' ? (r.path || r.resolved || 'unconfigured') : 'unconfigured';
      const found = typeof r === 'object' ? (r.ok ?? r.exists ?? r.found ?? true) : true;
      lines.push(`  [ext ] ${name}: ${path} (${found ? 'OK' : 'MISSING'})`);
    }

    const missing = Array.isArray(t.missing) ? t.missing : [];
    if (missing.length && !extItems.length && !repoItems.length) {
      for (const m of missing) lines.push(`  [miss] ${String(m)}`);
    }

    if (!ok) {
      const setupCmd = t.setup_command || doctorData.setup_command || `python3 sim.py resources --target ${t.id}`;
      lines.push(`  setup: ${setupCmd}`);
    }
  }

  el.doctorBox.textContent = lines.join('\n');
}

export function kickStream(state, el, { force = false } = {}) {
  if (!el.lcdStream) return;
  const now = Date.now();
  if (!force && now - (state.lastStreamKickAt || 0) < 2000) return;
  state.lastStreamKickAt = now;
  el.lcdStream.src = `/api/stream?t=${now}`;
}

export function setupStreamRecovery(state, el, { retryMs = 2000 } = {}) {
  let fallbackTimer = null;
  let fallbackInFlight = false;
  let lastFallbackAt = 0;
  let scheduledAt = 0;

  el.lcdStream?.addEventListener('load', () => {
    if (String(el.lcdStream.src || '').includes('/api/stream')) {
      fallbackInFlight = false;
      clearTimeout(fallbackTimer);
      fallbackTimer = null;
    }
  });

  el.lcdStream?.addEventListener('error', () => {
    const now = Date.now();
    state.streamErrors = (state.streamErrors || 0) + 1;
    const currentSrc = String(el.lcdStream.src || '');
    const isSnapshot = currentSrc.includes('/api/frame.');
    const canTrySnapshot = !isSnapshot && !fallbackInFlight && !state.wasOffline && (now - lastFallbackAt >= retryMs);

    if (canTrySnapshot) {
      fallbackInFlight = true;
      lastFallbackAt = now;
      state.lastStreamKickAt = now;
      el.lcdStream.src = `/api/frame.jpg?t=${now}`;
    }

    if (fallbackTimer && (state.lastStreamKickAt || 0) > scheduledAt) {
      clearTimeout(fallbackTimer);
      fallbackTimer = null;
    }

    if (!fallbackTimer) {
      const thisScheduledAt = Math.max(now, state.lastStreamKickAt || 0);
      scheduledAt = thisScheduledAt;
      fallbackTimer = setTimeout(() => {
        fallbackTimer = null;
        fallbackInFlight = false;
        if (state.powered === false || state.wasOffline) return;
        if ((state.lastStreamKickAt || 0) > thisScheduledAt) return;
        state.lastStreamKickAt = Date.now();
        el.lcdStream.src = `/api/stream?t=${state.lastStreamKickAt}`;
      }, retryMs);
    }
  });
}

function setBodyControlsDisabled(el, disabled) {
  el.topStage?.classList.toggle('is-disabled', disabled);
  el.lcdFrame?.classList.toggle('is-disabled', disabled);
  if (el.touchSurface) el.touchSurface.tabIndex = disabled ? -1 : 0;
  if (disabled && el.touchHud) el.touchHud.hidden = true;
}

export function tempPresetFromRaw(tempBoxRaw) {
  if (tempBoxRaw <= 400) return 'danger';
  if (tempBoxRaw <= 550) return 'warn';
  return 'normal';
}

export function renderLcdOverlayState(el, { visible, mode = 'boot', text = '', detail = '', showDoctor = false, showReboot = false, showLogs = false }) {
  if (!el.lcdOverlay) return;
  el.lcdOverlay.hidden = !visible;
  el.lcdOverlay.classList.toggle('is-preflight', mode === 'preflight');
  el.lcdOverlay.classList.toggle('is-fault', mode === 'fault');
  if (el.lcdOverlaySpinner) el.lcdOverlaySpinner.hidden = mode !== 'boot';
  if (el.lcdOverlayText) el.lcdOverlayText.textContent = text;
  if (el.lcdOverlayDetail) {
    el.lcdOverlayDetail.hidden = !detail;
    el.lcdOverlayDetail.textContent = detail;
  }
  const hasActions = showDoctor || showReboot || showLogs;
  if (el.lcdOverlayActions) el.lcdOverlayActions.hidden = !hasActions;
  if (el.btnOverlayDoctor) el.btnOverlayDoctor.hidden = !showDoctor;
  if (el.btnOverlayReboot) el.btnOverlayReboot.hidden = !showReboot;
  if (el.btnOverlayLogs) el.btnOverlayLogs.hidden = !showLogs;
}

export function showBootOverlay(el, text = '启动中…') {
  renderLcdOverlayState(el, { visible: true, mode: 'boot', text });
}

export async function pollTargets(state, el) {
  const seq = (state.targetsReqSeq = (state.targetsReqSeq || 0) + 1);
  state.targetsInFlight = true;
  try {
    const data = await apiGet('/api/targets');
    if (seq !== state.targetsReqSeq) return null;
    const targets = Array.isArray(data) ? data : (Array.isArray(data.targets) ? data.targets : []);
    if (targets.length) {
      const renderState = state.currentModel ? state : { ...state, currentModel: data.active || '' };
      renderModelRow(renderState, el, targets);
    }
    if (!state.modelSwitchPending && data.active && state.currentModel && data.active !== state.currentModel) {
      state.onModelDetected?.(data.active);
    }
    return data;
  } catch {
    if (seq !== state.targetsReqSeq) return null;
    return null;
  } finally {
    if (seq === state.targetsReqSeq) state.targetsInFlight = false;
  }
}

export async function pollDoctor(el) {
  try {
    const data = await apiGet('/api/doctor');
    renderDoctor(el, data);
    return data;
  } catch (err) {
    const detail = err?.message || '无法连接到后端服务';
    if (el.doctorSummary) el.doctorSummary.textContent = '资源状态加载失败';
    if (el.doctorBox) el.doctorBox.textContent = `加载失败: ${detail}`;
    return null;
  }
}

const WARN_LOG_FLAGS = new Set(['caut', 'ufb']);

export async function pollState(state, el) {
  const seq = (state.stateReqSeq = (state.stateReqSeq || 0) + 1);
  state.stateInFlight = true;
  let data;
  try {
    data = await apiGet('/api/state');
  } catch {
    if (seq !== state.stateReqSeq) return null;
    state.stateInFlight = false;
    state.wasOffline = true;
    if (el.hdrMetric) el.hdrMetric.textContent = '离线';
    return null;
  }
  if (seq !== state.stateReqSeq) return null;
  try {
    const wasOffline = Boolean(state.wasOffline);
    const wasBooting = Boolean(state.booting);
    const wasPowered = state.powered !== false;
    state.wasOffline = false;
    const powered = data.powered !== false;
    state.powered = powered;
    state.ready = Boolean(data.ready);
    state.booting = Boolean(data.booting);
    state.preflightOk = data.preflight_ok !== false;
    state.faulted = Boolean(data.faulted);

    if (data.model && data.model !== state.currentModel && !state.modelSwitchPending) {
      state.onModelDetected?.(data.model);
    }

    el.btnPower = $('#btn-power') || el.btnPower;
    el.btnPower?.setAttribute('aria-pressed', powered ? 'true' : 'false');
    if (el.lcdFrame) el.lcdFrame.dataset.powered = powered ? '1' : '0';

    if (Array.isArray(data.profiles)) {
      renderProfiles(state, el, data.profiles);
    }

    if (!state.syncedInitial && data.profile && data.lang) {
      state.syncedInitial = true;
      state.profile = data.profile;
      state.lang = data.lang;
      updatePressedGroup('[data-profile]', (b) => b.dataset.profile === data.profile);
      updatePressedGroup('[data-lang]', (b) => b.dataset.lang === data.lang);
      if (el.inputCustomSo) {
        if (data.profile === 'custom' && Array.isArray(data.plugins) && data.plugins.length) {
          el.inputCustomSo.value = data.plugins.join(', ');
        }
        el.inputCustomSo.hidden = state.profile !== 'custom';
      }
    }

    if (state.powerPending) {
      // Keep the in-flight power transition overlay intact until /api/power settles.
    } else if (data.faulted === true) {
      setBodyControlsDisabled(el, true);
      const reason = data.fault_reason || data.fault_message || '固件异常，实体按键已禁用';
      renderLcdOverlayState(el, {
        visible: true,
        mode: 'fault',
        text: 'Firmware Fault',
        detail: reason,
        showReboot: true,
        showLogs: true,
      });
      if (el.hdrMetric) el.hdrMetric.textContent = '固件异常';
    } else if (!powered) {
      setBodyControlsDisabled(el, true);
      renderLcdOverlayState(el, { visible: false });
      if (el.hdrMetric) el.hdrMetric.textContent = '已关机';
    } else if (data.preflight_ok === false) {
      setBodyControlsDisabled(el, false);
      const missing = data.missing_resources || data.preflight?.missing || [];
      const detail = Array.isArray(missing) && missing.length
        ? `缺少外部资源:\n${missing.join('\n')}`
        : '缺少外部资源，请打开资源体检查看详情';
      renderLcdOverlayState(el, {
        visible: true,
        mode: 'preflight',
        text: '资源未就绪 (Preflight Failed)',
        detail,
        showDoctor: true,
      });
      if (el.hdrMetric) el.hdrMetric.textContent = '资源缺失';
    } else {
      setBodyControlsDisabled(el, false);
      if (data.booting) {
        showBootOverlay(el, '启动中…');
      } else if (data.ready) {
        renderLcdOverlayState(el, { visible: false });
        if (wasOffline || wasBooting || !wasPowered || (el.lcdStream && el.lcdStream.naturalWidth === 0)) {
          kickStream(state, el, { force: wasOffline });
        }
      }

      const status = data.booting ? '启动中' : (data.ready ? '就绪' : '未就绪');
      const fps = Number(data.fps || 0).toFixed(0);
      const ms = typeof data.capture_ms === 'number' ? `${data.capture_ms.toFixed(1)} ms` : '-- ms';
      if (el.hdrMetric) el.hdrMetric.textContent = `${status} · ${fps} fps · ${ms}`;
    }

    if (data.scene) {
      state.scene = data.scene;
      updatePressedGroup('[data-scene]', (b) => b.dataset.scene === data.scene);
    }
    if (typeof data.temp_box_raw === 'number') {
      const tempPreset = tempPresetFromRaw(data.temp_box_raw);
      updatePressedGroup('[data-temp-preset]', (b) => b.dataset.tempPreset === tempPreset);
    }
    if (typeof data.flipped === 'number') {
      state.flipped = data.flipped;
      el.lcdFrame.dataset.flipped = String(data.flipped);
      el.btnFlip.setAttribute('aria-pressed', data.flipped ? 'true' : 'false');
    }
    if (typeof data.rec === 'number') {
      state.rec = data.rec;
      el.btnRecSim.setAttribute('aria-pressed', data.rec ? 'true' : 'false');
    }
    if (typeof data.exp_mode === 'number') {
      updatePressedGroup('[data-exp]', (b) => Number(b.dataset.exp) === data.exp_mode);
    }
    if (data.still_movie_sq !== undefined || data.mode_dial !== undefined) {
      state.onSyncBodyState?.({
        still_movie_sq: data.still_movie_sq,
        mode_dial: data.mode_dial,
      });
    }
    const nextShotCount = data.camera_summary?.shot_count;
    if (typeof nextShotCount === 'number' && !state.camCapturePending) {
      if (state.lastShotCount !== null && state.lastShotCount !== undefined && nextShotCount > state.lastShotCount) {
        state.onShutterCapture?.(data.camera_summary);
      }
      state.lastShotCount = nextShotCount;
    }
    if (data.log_status) {
      for (const pill of $$('.flag-pill', el.logStatusGrid)) {
        const flag = pill.dataset.flag;
        const val = Number(data.log_status[flag] || 0);
        pill.textContent = `${flag}:${val}`;
        const isWarn = WARN_LOG_FLAGS.has(flag);
        pill.classList.toggle('is-warn', isWarn && val > 0);
        pill.classList.toggle('is-on', !isWarn && val > 0);
      }
    }
    return data;
  } finally {
    if (seq === state.stateReqSeq) state.stateInFlight = false;
  }
}

function updateLogBox(box, text, forceScroll = false) {
  if (!box) return;
  const nearBottom = (box.scrollHeight - box.scrollTop - box.clientHeight) <= 24;
  box.textContent = text;
  if (forceScroll || nearBottom) {
    box.scrollTop = box.scrollHeight;
  }
}

export async function pollLogs(state, el, force = false) {
  if (!force && !state.logsOpen) return null;
  const seq = (state.logsReqSeq = (state.logsReqSeq || 0) + 1);
  state.logsInFlight = true;
  try {
    const data = await apiGet('/api/logs');
    if (seq !== state.logsReqSeq) return null;
    if (el.logsError) {
      el.logsError.hidden = true;
      el.logsError.textContent = '';
    }
    if (Array.isArray(data.plugin_log)) {
      const nextPlugin = data.plugin_log.join('\n') || '';
      if (nextPlugin !== state.lastPluginLog) {
        state.lastPluginLog = nextPlugin;
        updateLogBox(el.pluginLogBox, nextPlugin, force);
      }
    }
    if (Array.isArray(data.harness_log)) {
      const nextHarness = data.harness_log.join('\n') || '';
      if (nextHarness !== state.lastHarnessLog) {
        state.lastHarnessLog = nextHarness;
        updateLogBox(el.harnessLogBox, nextHarness, force);
      }
    }
    return data;
  } catch (err) {
    if (seq !== state.logsReqSeq) return null;
    const msg = `日志加载失败: ${err?.message || '无法连接'}`;
    if (el.logsError) {
      el.logsError.hidden = false;
      el.logsError.textContent = msg;
    } else if (el.harnessLogBox && !state.lastHarnessLog) {
      el.harnessLogBox.textContent = msg;
    }
    return null;
  } finally {
    if (seq === state.logsReqSeq) state.logsInFlight = false;
  }
}

function formatSignedInt(val) {
  const n = Math.round(Number(val ?? 0));
  return `${n > 0 ? '+' : ''}${n}`;
}

export function formatCameraStatus(cam) {
  if (!cam || typeof cam !== 'object') {
    return {
      flashText: '闪光就绪',
      flashReady: true,
      lastShot: '',
      evText: '0.0',
      flashCompText: '0.0',
      focalText: '16mm',
      focusDistText: '2.00m',
      kelvinText: '5500K',
      abText: '0',
      gmText: '0',
      aeText: '',
      contrastText: '0',
      saturationText: '0',
      highlightsText: '0',
      shadowsText: '0',
      fadeText: '0',
      grainText: '0',
    };
  }
  const flashReady = cam.flash_ready !== false;
  const ev = Number(cam.ev_comp ?? 0);
  const fcomp = Number(cam.flash_comp ?? 0);
  const focal = Number(cam.focal_mm ?? 16);
  const fdist = Number(cam.focus_dist_m ?? 2.0);
  const kelvin = Number(cam.wb_kelvin ?? 5500);
  const aeParts = [];
  if (cam.effective_iso !== undefined && cam.effective_iso !== null) {
    aeParts.push(`ISO${cam.effective_iso}`);
  }
  if (cam.effective_shutter_str) {
    aeParts.push(String(cam.effective_shutter_str));
  }
  if (cam.f_number !== undefined && cam.f_number !== null) {
    const f = Number(cam.f_number);
    if (Number.isFinite(f)) aeParts.push(`F${f >= 10 ? Math.round(f) : f.toFixed(1)}`);
  }
  return {
    flashText: flashReady ? '闪光就绪' : '回电中',
    flashReady,
    lastShot: cam.last_shot_file || '',
    evText: `${ev > 0 ? '+' : ''}${ev.toFixed(1)}`,
    flashCompText: `${fcomp > 0 ? '+' : ''}${fcomp.toFixed(1)}`,
    focalText: `${Math.round(focal)}mm`,
    focusDistText: `${fdist.toFixed(2)}m`,
    kelvinText: `${Math.round(kelvin)}K`,
    abText: formatSignedInt(cam.wb_ab),
    gmText: formatSignedInt(cam.wb_gm),
    aeText: aeParts.length ? `AE: ${aeParts.join(' · ')}` : '',
    contrastText: formatSignedInt(cam.contrast),
    saturationText: formatSignedInt(cam.saturation),
    highlightsText: formatSignedInt(cam.highlights),
    shadowsText: formatSignedInt(cam.shadows),
    fadeText: String(Math.round(Number(cam.fade ?? 0))),
    grainText: String(Math.round(Number(cam.grain ?? 0))),
  };
}

function isControlEditing(node) {
  if (!node) return false;
  if (node.dataset?.editing === '1') return true;
  if (typeof globalThis.document !== 'undefined' && globalThis.document?.activeElement === node) return true;
  if (node.matches?.(':focus')) return true;
  return false;
}

export function renderCameraDrawer(state, el, cam, { force = false } = {}) {
  if (!cam || typeof cam !== 'object') return;
  const fmt = formatCameraStatus(cam);

  if (el.camFlashBadge) {
    el.camFlashBadge.textContent = fmt.flashText;
    el.camFlashBadge.classList.toggle('is-on', fmt.flashReady);
  }
  if (el.camLastShot) {
    el.camLastShot.textContent = fmt.lastShot;
  }
  if (el.camAeReadout) {
    el.camAeReadout.textContent = fmt.aeText;
  }

  const canEdit = (node) => Boolean(node && node.dataset?.editing !== '1' && (force || !isControlEditing(node)));

  const setVal = (node, val, valNode = null, valText = null) => {
    if (node && !canEdit(node)) return;
    if (node && val !== undefined && val !== null) node.value = String(val);
    if (valNode && valText !== null) valNode.textContent = valText;
  };

  const setSelectVal = (node, val, formatLabel = null) => {
    if (!node || val === undefined || val === null) return;
    const strVal = String(val);
    if (node.options && typeof node.appendChild === 'function' && typeof document?.createElement === 'function') {
      const exists = Array.from(node.options).some((opt) => opt.value === strVal);
      if (!exists) {
        const opt = document.createElement('option');
        opt.value = strVal;
        opt.textContent = formatLabel ? formatLabel(val) : strVal;
        node.appendChild(opt);
      }
    }
    if (!canEdit(node)) return;
    node.value = strVal;
  };

  if (el.camFocal) {
    const minF = Number(cam.min_focal_mm);
    const maxF = Number(cam.max_focal_mm);
    if (Number.isFinite(minF) && minF > 0) el.camFocal.min = String(minF);
    if (Number.isFinite(maxF) && maxF > 0) el.camFocal.max = String(maxF);
    if (Number.isFinite(minF) && Number.isFinite(maxF) && minF > 0 && maxF > 0) {
      el.camFocal.disabled = minF >= maxF;
    }
  }
  if (el.camAperture?.options && Number.isFinite(Number(cam.open_aperture_x10))) {
    const openAp = Number(cam.open_aperture_x10);
    for (const opt of Array.from(el.camAperture.options)) {
      const v = Number(opt.value);
      if (Number.isFinite(v)) opt.disabled = v < openAp;
    }
  }

  setSelectVal(el.camFlashMode, cam.flash_mode);
  setVal(el.camFlashComp, cam.flash_comp, el.camFlashCompVal, fmt.flashCompText);

  setSelectVal(el.camExpMode, cam.exp_mode);
  setSelectVal(el.camIso, cam.iso, (v) => (Number(v) === 0 ? 'AUTO' : String(v)));
  if (el.camShutter && cam.shutter_num && cam.shutter_den) {
    setSelectVal(
      el.camShutter,
      `${cam.shutter_num}/${cam.shutter_den}`,
      (v) => cam.shutter_str || (v === '1/1' ? '1s' : v),
    );
  }
  setSelectVal(el.camAperture, cam.aperture_x10, (v) => {
    const f = Number(v) / 10;
    return `F${f >= 10 ? Math.round(f) : f.toFixed(1)}`;
  });
  setVal(el.camEv, cam.ev_comp, el.camEvVal, fmt.evText);

  setVal(el.camLens, cam.lens_preset);
  setVal(el.camFocal, cam.focal_mm, el.camFocalVal, fmt.focalText);
  setVal(el.camFocusMode, cam.focus_mode);
  setVal(el.camFocusDist, cam.focus_dist_m, el.camFocusDistVal, fmt.focusDistText);

  setVal(el.camWbMode, cam.wb_mode);
  setVal(el.camWbKelvin, cam.wb_kelvin, el.camWbKelvinVal, fmt.kelvinText);
  setVal(el.camWbAb, cam.wb_ab, el.camWbAbVal, fmt.abText);
  setVal(el.camWbGm, cam.wb_gm, el.camWbGmVal, fmt.gmText);
  setVal(el.camStyle, cam.creative_style);
  setVal(el.camPp, cam.picture_profile);

  setVal(el.camContrast, cam.contrast, el.camContrastVal, fmt.contrastText);
  setVal(el.camSaturation, cam.saturation, el.camSaturationVal, fmt.saturationText);
  setVal(el.camHighlights, cam.highlights, el.camHighlightsVal, fmt.highlightsText);
  setVal(el.camShadows, cam.shadows, el.camShadowsVal, fmt.shadowsText);
  setVal(el.camFade, cam.fade, el.camFadeVal, fmt.fadeText);
  setVal(el.camGrain, cam.grain, el.camGrainVal, fmt.grainText);
  const lutDisplay = typeof cam.lut_path === 'string' && cam.lut_path
    ? cam.lut_path
    : (typeof cam.lut_name === 'string' ? cam.lut_name : '');
  if (el.camLutPath && (typeof cam.lut_path === 'string' || typeof cam.lut_name === 'string') && canEdit(el.camLutPath)) {
    el.camLutPath.value = lutDisplay;
  }
}

export async function pollCamera(state, el, force = false) {
  if (!force && !state.camOpen) return null;
  const seq = (state.camReqSeq = (state.camReqSeq || 0) + 1);
  state.camInFlight = true;
  try {
    const res = await getCamera();
    if (seq !== state.camReqSeq) return null;
    if (res?.ok && res.camera) {
      renderCameraDrawer(state, el, res.camera);
      return res.camera;
    }
    return null;
  } finally {
    if (seq === state.camReqSeq) state.camInFlight = false;
  }
}
