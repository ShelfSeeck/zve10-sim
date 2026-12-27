import { $$, apiGet, updatePressedGroup } from './api.js';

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

function kickStream(state, el) {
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

export async function pollState(state, el) {
  try {
    const data = await apiGet('/api/state');
    const wasBooting = Boolean(state.booting);
    const wasPowered = state.powered !== false;
    const powered = data.powered !== false;
    state.powered = powered;
    state.ready = Boolean(data.ready);
    state.booting = Boolean(data.booting);

    el.btnPower?.setAttribute('aria-pressed', powered ? 'true' : 'false');
    el.lcdFrame.dataset.powered = powered ? '1' : '0';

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

    if (!powered) {
      el.lcdOverlay.hidden = true;
      el.hdrMetric.textContent = '已关机';
    } else {
      if (data.booting) {
        el.lcdOverlay.hidden = false;
        el.lcdOverlayText.textContent = '启动中…';
      } else if (data.ready) {
        el.lcdOverlay.hidden = true;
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
