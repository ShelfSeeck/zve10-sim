import { $, $$, apiGet, updatePressedGroup } from './api.js';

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

export function kickStream(state, el) {
  if (!el.lcdStream) return;
  const now = Date.now();
  if (now - (state.lastStreamKickAt || 0) < 2000) return;
  state.lastStreamKickAt = now;
  el.lcdStream.src = `/api/stream?t=${now}`;
}

export function setupStreamRecovery(state, el) {
  let fallbackTimer = null;
  el.lcdStream?.addEventListener('error', () => {
    const now = Date.now();
    state.lastStreamKickAt = now;
    state.streamErrors += 1;
    el.lcdStream.src = `/api/frame.png?t=${now}`;
    clearTimeout(fallbackTimer);
    fallbackTimer = setTimeout(() => {
      state.lastStreamKickAt = Date.now();
      el.lcdStream.src = `/api/stream?t=${state.lastStreamKickAt}`;
    }, 2000);
  });
}

function setBodyControlsDisabled(el, disabled) {
  el.topStage?.classList.toggle('is-disabled', disabled);
  el.lcdFrame?.classList.toggle('is-disabled', disabled);
}

function renderLcdOverlayState(el, { visible, mode = 'boot', text = '', detail = '', showDoctor = false, showReboot = false, showLogs = false }) {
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

export async function pollTargets(state, el) {
  try {
    const data = await apiGet('/api/targets');
    const targets = Array.isArray(data) ? data : (Array.isArray(data.targets) ? data.targets : []);
    if (data.active) state.currentModel = data.active;
    if (targets.length) renderModelRow(state, el, targets);
    return data;
  } catch {
    return null;
  }
}

export async function pollDoctor(el) {
  try {
    const data = await apiGet('/api/doctor');
    renderDoctor(el, data);
    return data;
  } catch {
    return null;
  }
}

export async function pollState(state, el) {
  try {
    const data = await apiGet('/api/state');
    const wasBooting = Boolean(state.booting);
    const wasPowered = state.powered !== false;
    const powered = data.powered !== false;
    state.powered = powered;
    state.ready = Boolean(data.ready);
    state.booting = Boolean(data.booting);
    state.preflightOk = data.preflight_ok !== false;
    state.faulted = Boolean(data.faulted);

    if (data.model && data.model !== state.currentModel) {
      state.currentModel = data.model;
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
      if (data.profile === 'custom' && Array.isArray(data.plugins) && data.plugins.length) {
        el.inputCustomSo.value = data.plugins.join(', ');
      }
      el.inputCustomSo.hidden = state.profile !== 'custom';
    }

    if (data.faulted === true) {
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
      el.hdrMetric.textContent = '固件异常';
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
      el.hdrMetric.textContent = '资源缺失';
    } else if (!powered) {
      setBodyControlsDisabled(el, false);
      renderLcdOverlayState(el, { visible: false });
      el.hdrMetric.textContent = '已关机';
    } else {
      setBodyControlsDisabled(el, false);
      if (data.booting) {
        renderLcdOverlayState(el, { visible: true, mode: 'boot', text: '启动中…' });
      } else if (data.ready) {
        renderLcdOverlayState(el, { visible: false });
        if (wasBooting || !wasPowered || (el.lcdStream && el.lcdStream.naturalWidth === 0)) {
          kickStream(state, el);
        }
      }

      const status = data.booting ? '启动中' : (data.ready ? '就绪' : '未就绪');
      const fps = Number(data.fps || 0).toFixed(0);
      const ms = typeof data.capture_ms === 'number' ? `${data.capture_ms.toFixed(1)} ms` : '-- ms';
      el.hdrMetric.textContent = `${status} · ${fps} fps · ${ms}`;
    }

    if (data.scene) {
      updatePressedGroup('[data-scene]', (b) => b.dataset.scene === data.scene);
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
    if (data.log_status) {
      for (const pill of $$('.flag-pill', el.logStatusGrid)) {
        const flag = pill.dataset.flag;
        const val = Number(data.log_status[flag] || 0);
        pill.textContent = `${flag}:${val}`;
        pill.classList.toggle('is-on', val > 0);
      }
    }
  } catch {
    el.hdrMetric.textContent = '离线';
  }
}

export async function pollLogs(state, el, force = false) {
  if (!force && !state.logsOpen) return;
  try {
    const data = await apiGet('/api/logs');
    if (Array.isArray(data.plugin_log)) {
      const nextPlugin = data.plugin_log.join('\n') || '';
      if (nextPlugin !== state.lastPluginLog) {
        state.lastPluginLog = nextPlugin;
        el.pluginLogBox.textContent = nextPlugin;
        el.pluginLogBox.scrollTop = el.pluginLogBox.scrollHeight;
      }
    }
    if (Array.isArray(data.harness_log)) {
      const nextHarness = data.harness_log.join('\n') || '';
      if (nextHarness !== state.lastHarnessLog) {
        state.lastHarnessLog = nextHarness;
        el.harnessLogBox.textContent = nextHarness;
        el.harnessLogBox.scrollTop = el.harnessLogBox.scrollHeight;
      }
    }
  } catch {
    // Ignore transient poll errors
  }
}
