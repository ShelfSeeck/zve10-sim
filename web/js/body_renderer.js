import { renderRearSvg, renderTopSvg } from './camera_svg.js';
import {
  HardwareInputController,
  ModeDial,
  MomentarySwitch,
  MultiPositionSwitch,
  RockerSwitch,
  RotaryDial,
  SlideToggle,
} from './hardware_controls.js';

function toPctString(val, fallback = '0%') {
  if (typeof val === 'string') {
    const trimmed = val.trim();
    if (trimmed.endsWith('%')) return trimmed;
    const n = parseFloat(trimmed);
    return Number.isFinite(n) ? `${n}%` : fallback;
  }
  if (typeof val === 'number' && Number.isFinite(val)) {
    return `${val}%`;
  }
  return fallback;
}

function normalizeRect(raw) {
  const r = raw?.rect || raw || {};
  return {
    left: toPctString(r.left ?? r.x, '0%'),
    top: toPctString(r.top ?? r.y, '0%'),
    width: toPctString(r.width ?? r.w, '6%'),
    height: toPctString(r.height ?? r.h, '10%'),
  };
}

function normalizeControl(ctrl, stageFallback = 'rear', idx = 0) {
  const type = String(ctrl?.type || ctrl?.kind || 'momentary').toLowerCase();
  const stage = String(ctrl?.stage || stageFallback).toLowerCase() === 'top' ? 'top' : 'rear';
  const shape = String(ctrl?.shape || (type === 'rocker' || type === 'power_slide' ? 'pill' : 'circle')).toLowerCase();
  const id = String(ctrl?.id || `${stage}-${type}-${idx}`);
  return {
    ...ctrl,
    id,
    stage,
    type,
    shape,
    label: String(ctrl?.label ?? ctrl?.name ?? id),
    title: String(ctrl?.title ?? ctrl?.label ?? id),
    rect: normalizeRect(ctrl),
  };
}

export function normalizeTargetSchema(raw = {}) {
  const body = raw?.body && typeof raw.body === 'object' ? raw.body : {};
  const capabilities = raw?.capabilities && typeof raw.capabilities === 'object' ? raw.capabilities : {};

  let topControls = [];
  let rearControls = [];

  if (Array.isArray(body.top_controls)) {
    topControls = body.top_controls.map((c, i) => normalizeControl(c, 'top', i));
  }
  if (Array.isArray(body.rear_controls)) {
    rearControls = body.rear_controls.map((c, i) => normalizeControl(c, 'rear', i));
  }
  const combined = Array.isArray(body.controls)
    ? body.controls
    : (Array.isArray(body.hotspots) ? body.hotspots : []);
  if (combined.length && !topControls.length && !rearControls.length) {
    for (let i = 0; i < combined.length; i += 1) {
      const nc = normalizeControl(combined[i], 'rear', i);
      if (nc.stage === 'top') topControls.push(nc);
      else rearControls.push(nc);
    }
  }

  const lcdRaw = body.lcd || {};
  const lcd = {
    left: toPctString(lcdRaw.left ?? lcdRaw.x, '17.97%'),
    top: toPctString(lcdRaw.top ?? lcdRaw.y, '19.89%'),
    width: toPctString(lcdRaw.width ?? lcdRaw.w, '48.73%'),
    height: toPctString(lcdRaw.height ?? lcdRaw.h, '69.24%'),
    resolution: Array.isArray(lcdRaw.resolution) && lcdRaw.resolution.length === 2
      ? lcdRaw.resolution
      : [640, 480],
  };

  return {
    id: String(raw?.id || raw?.model || 'zve10'),
    name: String(raw?.name || raw?.display_name || raw?.id || 'Sony Camera'),
    soc: String(raw?.soc || ''),
    generation: String(raw?.generation || ''),
    firmware: String(raw?.firmware || raw?.fw_version || ''),
    capabilities: {
      mode_dial: Boolean(capabilities.mode_dial),
      sd_hotplug: Boolean(capabilities.sd_hotplug),
      custom_cmos: Boolean(capabilities.custom_cmos),
      flip: capabilities.flip !== false,
      temp: capabilities.temp !== false,
      rec: capabilities.rec !== false,
      touch: capabilities.touch !== false,
      extra_dials: Array.isArray(capabilities.extra_dials)
        ? capabilities.extra_dials
        : (Number(capabilities.extra_dials) > 0 ? Number(capabilities.extra_dials) : 0),
      ...capabilities,
    },
    body: {
      silhouette: String(body.silhouette || 'zv-compact'),
      top_photo: body.top_photo || null,
      rear_photo: body.rear_photo || null,
      top_size: Array.isArray(body.top_size) ? body.top_size : [1024, 584],
      rear_size: Array.isArray(body.rear_size) ? body.rear_size : [1024, 543],
      badge: body.badge || raw?.name || raw?.id || '',
      lcd,
      top_controls: topControls,
      rear_controls: rearControls,
    },
  };
}

function applyRectStyle(node, rect) {
  if (!node?.style || !rect) return;
  node.style.left = rect.left;
  node.style.top = rect.top;
  node.style.width = rect.width;
  node.style.height = rect.height;
}

function setStageBackdrop(stageEl, photoUrl, svgMarkup, altText, size, doc) {
  if (!stageEl) return;
  const oldMedia = [...(stageEl.children || [])].filter(
    (ch) => ch.classList?.contains('camera-photo') || ch.classList?.contains('camera-svg'),
  );
  for (const m of oldMedia) m.remove();

  if (photoUrl) {
    const img = doc.createElement('img');
    img.src = photoUrl;
    img.width = size[0];
    img.height = size[1];
    img.alt = altText;
    img.className = 'camera-photo';
    img.draggable = false;
    stageEl.insertBefore(img, stageEl.firstChild || null);
  } else if (stageEl.insertAdjacentHTML) {
    stageEl.insertAdjacentHTML('afterbegin', svgMarkup);
  } else {
    const wrapper = doc.createElement('div');
    wrapper.className = 'camera-svg';
    wrapper.innerHTML = svgMarkup;
    stageEl.insertBefore(wrapper, stageEl.firstChild || null);
  }
}

export function updateCapabilityStrip(schema, doc = globalThis.document) {
  if (!doc?.querySelectorAll) return;
  const caps = schema?.capabilities || {};

  const toggleNodes = (selector, visible) => {
    for (const node of doc.querySelectorAll(selector)) {
      node.hidden = !visible;
    }
  };

  toggleNodes('#btn-flip', caps.flip !== false);
  toggleNodes('[data-temp-preset]', caps.temp !== false);
  toggleNodes('#btn-rec-sim', caps.rec !== false);
  toggleNodes('[data-cap="sd_hotplug"]', Boolean(caps.sd_hotplug));
  toggleNodes('[data-cap="custom_cmos"]', Boolean(caps.custom_cmos));
  toggleNodes('[data-cap="mode_dial"]', Boolean(caps.mode_dial));

  const extraDialsEl = doc.querySelector('#extra-dials-group');
  if (extraDialsEl) {
    extraDialsEl.replaceChildren?.();
    const dials = Array.isArray(caps.extra_dials) ? caps.extra_dials : [];
    extraDialsEl.hidden = dials.length === 0;
    for (const d of dials) {
      const target = typeof d === 'string' ? d : (d.target || d.id || 'front');
      const label = typeof d === 'string' ? d : (d.label || target);
      for (const delta of [-1, 1]) {
        const btn = doc.createElement('button');
        btn.type = 'button';
        btn.className = 'flat-btn';
        btn.dataset.dial = target;
        btn.dataset.delta = String(delta);
        btn.textContent = `${label}${delta < 0 ? '-' : '+'}`;
        extraDialsEl.appendChild(btn);
      }
    }
  }
}

export class BodyRenderer {
  constructor({
    topStage = null,
    rearStage = null,
    lcdViewport = null,
    doc = globalThis.document,
    win = globalThis.window,
    transport,
    actions = {},
  }) {
    this._topStage = topStage;
    this._rearStage = rearStage;
    this._lcdViewport = lcdViewport;
    this._doc = doc;
    this._win = win;
    this._transport = transport;
    this._actions = actions;
    this._abortController = null;
    this._controller = null;
    this._schema = null;
    this._mountedNodes = [];
    this._controlsById = new Map();
  }

  getSchema() {
    return this._schema;
  }

  getController() {
    return this._controller;
  }

  getControl(id) {
    return this._controlsById.get(id) || null;
  }

  dispose() {
    if (this._abortController) {
      this._abortController.abort();
      this._abortController = null;
    }
    if (this._controller) {
      this._controller.resetAll?.();
      this._controller = null;
    }
    for (const node of this._mountedNodes) {
      node.remove?.();
    }
    this._mountedNodes = [];
    this._controlsById.clear();
  }

  render(rawSchema) {
    this.dispose();

    const schema = normalizeTargetSchema(rawSchema);
    this._schema = schema;
    this._abortController = new AbortController();
    const { signal } = this._abortController;
    this._controller = new HardwareInputController(this._transport);
    if (this._win && this._doc) {
      this._controller.attachWindowGuards(this._win, this._doc, signal);
    }

    // Remove any static fallback hotspots on first dynamic render
    for (const stage of [this._topStage, this._rearStage]) {
      if (!stage?.querySelectorAll) continue;
      for (const old of stage.querySelectorAll('.hotspot, .hotspot-dial, .hotspot-wheel-ring, .hotspot-mode-dial, .hotspot-multi-switch')) {
        old.remove();
      }
    }

    // Render top & rear backdrops (real photo or pure JS SVG)
    setStageBackdrop(
      this._topStage,
      schema.body.top_photo,
      schema.body.top_photo ? '' : renderTopSvg(schema.body),
      `${schema.name} 机顶`,
      schema.body.top_size,
      this._doc,
    );
    setStageBackdrop(
      this._rearStage,
      schema.body.rear_photo,
      schema.body.rear_photo ? '' : renderRearSvg(schema.body),
      `${schema.name} 背面`,
      schema.body.rear_size,
      this._doc,
    );

    // Position #lcd-viewport from body.lcd
    if (this._lcdViewport) {
      applyRectStyle(this._lcdViewport, schema.body.lcd);
    }

    // Mount hotspots
    const shortcutHoldMap = new Map();
    const shortcutDialMap = new Map();
    let shutterCtrlSpec = null;
    let shutterBtnEl = null;

    const mountList = [
      { stage: this._topStage, list: schema.body.top_controls },
      { stage: this._rearStage, list: schema.body.rear_controls },
    ];

    for (const { stage, list } of mountList) {
      if (!stage) continue;
      for (const ctrl of list) {
        const mounted = this._mountControl(stage, ctrl, signal);
        if (mounted?.el) {
          this._mountedNodes.push(mounted.el);
          stage.appendChild(mounted.el);
        }
        if (mounted?.instance) {
          this._controller.register(mounted.instance);
          this._controlsById.set(ctrl.id, mounted.instance);
        }
        if (ctrl.type === 'shutter') {
          shutterCtrlSpec = ctrl;
          shutterBtnEl = mounted?.el || null;
        }
        if (ctrl.shortcut && ctrl.code) {
          const keys = Array.isArray(ctrl.shortcut) ? ctrl.shortcut : [ctrl.shortcut];
          for (const k of keys) {
            shortcutHoldMap.set(k, { code: ctrl.code, el: mounted?.el || null });
            if (/^[a-z]$/i.test(k)) {
              shortcutHoldMap.set(k.toLowerCase(), { code: ctrl.code, el: mounted?.el || null });
              shortcutHoldMap.set(k.toUpperCase(), { code: ctrl.code, el: mounted?.el || null });
            }
          }
        }
        if (ctrl.type === 'dial' && ctrl.shortcuts) {
          if (ctrl.shortcuts.dec) shortcutDialMap.set(ctrl.shortcuts.dec, { target: ctrl.target || 'wheel', delta: -1 });
          if (ctrl.shortcuts.inc) shortcutDialMap.set(ctrl.shortcuts.inc, { target: ctrl.target || 'wheel', delta: 1 });
        }
      }
    }

    this._bindKeyboardShortcuts({ shortcutHoldMap, shortcutDialMap, shutterCtrlSpec, shutterBtnEl, signal });
    updateCapabilityStrip(schema, this._doc);
    return schema;
  }

  _mountControl(stage, ctrl, signal) {
    const doc = this._doc;
    if (!doc?.createElement) return null;

    if (ctrl.type === 'momentary') {
      const btn = doc.createElement('button');
      btn.type = 'button';
      btn.id = `ctrl-${ctrl.id}`;
      btn.className = `hotspot hotspot-${ctrl.shape}`;
      if (ctrl.code) btn.dataset.holdKey = ctrl.code;
      btn.setAttribute('aria-label', ctrl.label);
      btn.title = ctrl.title;
      applyRectStyle(btn, ctrl.rect);
      const instance = new MomentarySwitch({
        el: btn,
        getCode: () => ctrl.code,
        transport: this._transport,
        id: `hw:${ctrl.id}`,
      });
      return { el: btn, instance };
    }

    if (ctrl.type === 'shutter') {
      const btn = doc.createElement('button');
      btn.type = 'button';
      btn.id = 'btn-top-shutter';
      btn.className = 'hotspot hotspot-circle';
      btn.setAttribute('aria-label', ctrl.label || '快门 S1 / Shift S2');
      btn.title = ctrl.title || '快门 S1 / Shift S2';
      applyRectStyle(btn, ctrl.rect);
      const s1 = ctrl.s1_code || ctrl.code || '0x15010020';
      const s2 = ctrl.s2_code || '0x15010030';
      const instance = new MomentarySwitch({
        el: btn,
        getCode: (e) => (e?.shiftKey ? s2 : s1),
        transport: this._transport,
        id: 'hw:shutter',
      });
      return { el: btn, instance };
    }

    if (ctrl.type === 'rocker') {
      const wrap = doc.createElement('div');
      wrap.id = `ctrl-${ctrl.id}`;
      wrap.className = 'hotspot-rocker';
      applyRectStyle(wrap, ctrl.rect);

      const leftBtn = doc.createElement('button');
      leftBtn.type = 'button';
      leftBtn.className = 'rocker-half';
      leftBtn.setAttribute('aria-label', ctrl.left_label || `${ctrl.label} -`);

      const rightBtn = doc.createElement('button');
      rightBtn.type = 'button';
      rightBtn.className = 'rocker-half';
      rightBtn.setAttribute('aria-label', ctrl.right_label || `${ctrl.label} +`);

      wrap.appendChild(leftBtn);
      wrap.appendChild(rightBtn);

      const instance = new RockerSwitch({
        leftEl: leftBtn,
        rightEl: rightBtn,
        leftCode: ctrl.left_code,
        rightCode: ctrl.right_code,
        transport: this._transport,
        id: `hw:${ctrl.id}`,
      });
      return { el: wrap, instance };
    }

    if (ctrl.type === 'dial') {
      const isRadial = ctrl.mode === 'radial';
      const div = doc.createElement('div');
      div.id = `ctrl-${ctrl.id}`;
      div.className = isRadial ? 'hotspot-wheel-ring' : 'hotspot-dial';
      div.title = ctrl.title;
      applyRectStyle(div, ctrl.rect);
      if (!isRadial) {
        const leftHalf = doc.createElement('button');
        leftHalf.type = 'button';
        leftHalf.className = 'dial-half';
        leftHalf.dataset.dial = ctrl.target || 'top';
        leftHalf.dataset.delta = '-1';
        leftHalf.setAttribute('aria-label', `${ctrl.label} 逆时针`);

        const rightHalf = doc.createElement('button');
        rightHalf.type = 'button';
        rightHalf.className = 'dial-half';
        rightHalf.dataset.dial = ctrl.target || 'top';
        rightHalf.dataset.delta = '1';
        rightHalf.setAttribute('aria-label', `${ctrl.label} 顺时针`);

        div.appendChild(leftHalf);
        div.appendChild(rightHalf);
      }
      const instance = new RotaryDial({
        el: div,
        mode: isRadial ? 'radial' : 'linear',
        onStep: (delta) => this._actions.onDial?.(ctrl.target || 'wheel', delta),
      });
      return { el: div, instance };
    }

    if (ctrl.type === 'mode_dial') {
      const div = doc.createElement('div');
      div.id = `ctrl-${ctrl.id}`;
      div.className = 'hotspot-mode-dial';
      div.tabIndex = 0;
      div.setAttribute('role', 'slider');
      div.setAttribute('aria-label', ctrl.label || '模式拨盘');
      div.title = ctrl.title || '模式拨盘 (滚轮 / 拖动 / 左右键)';
      applyRectStyle(div, ctrl.rect);
      const badge = doc.createElement('span');
      badge.className = 'mode-dial-value';
      div.appendChild(badge);
      const instance = new ModeDial({
        el: div,
        positions: ctrl.positions || ['AUTO', 'P', 'A', 'S', 'M'],
        value: ctrl.value ?? null,
        onChange: (pos, idx) => this._actions.onModeDial?.(pos, idx, ctrl),
        signal,
      });
      return { el: div, instance };
    }

    if (ctrl.type === 'multi_switch') {
      const div = doc.createElement('div');
      div.id = `ctrl-${ctrl.id}`;
      div.className = 'hotspot-multi-switch';
      div.tabIndex = 0;
      div.setAttribute('role', 'group');
      div.setAttribute('aria-label', ctrl.label || '模式切换');
      div.title = ctrl.title;
      applyRectStyle(div, ctrl.rect);
      const positions = ctrl.positions || ['still', 'movie', 'sq'];
      positions.forEach((p, idx) => {
        const seg = doc.createElement('button');
        seg.type = 'button';
        seg.className = 'multi-switch-seg';
        seg.dataset.switchIndex = String(idx);
        seg.setAttribute('aria-label', typeof p === 'string' ? p : (p.label || p.id));
        div.appendChild(seg);
      });
      const instance = new MultiPositionSwitch({
        el: div,
        positions,
        value: ctrl.value ?? null,
        onChange: (pos, idx) => this._actions.onMultiSwitch?.(pos, idx, ctrl),
        signal,
      });
      return { el: div, instance };
    }

    if (ctrl.type === 'power_slide') {
      const btn = doc.createElement('button');
      btn.type = 'button';
      btn.id = 'btn-power';
      btn.className = 'hotspot hotspot-pill';
      btn.setAttribute('aria-pressed', 'true');
      btn.setAttribute('aria-label', ctrl.label || '电源 ON/OFF');
      btn.title = ctrl.title || '开机 / 关机';
      applyRectStyle(btn, ctrl.rect);
      const instance = new SlideToggle({
        el: btn,
        onAction: (action) => this._actions.onPower?.(action),
      });
      return { el: btn, instance };
    }

    return null;
  }

  _bindKeyboardShortcuts({ shortcutHoldMap, shortcutDialMap, shutterCtrlSpec, shutterBtnEl, signal }) {
    if (!this._win?.addEventListener) return;
    const activeSpace = new Set();
    this._controller.register({ reset: () => activeSpace.clear() });

    const s1 = shutterCtrlSpec?.s1_code || shutterCtrlSpec?.code || '0x15010020';
    const s2 = shutterCtrlSpec?.s2_code || '0x15010030';

    this._win.addEventListener('keydown', (e) => {
      const tag = e.target?.tagName;
      if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT') return;
      if (e.metaKey || e.ctrlKey || e.altKey) return;

      if (e.key === ' ') {
        if (tag === 'BUTTON') return;
        e.preventDefault?.();
        if (!e.repeat) {
          const code = e.shiftKey ? s2 : s1;
          activeSpace.add(code);
          this._transport.acquire(code, 'kbd:space', shutterBtnEl);
        }
        return;
      }

      const dial = shortcutDialMap.get(e.key);
      if (dial) {
        e.preventDefault?.();
        this._actions.onDial?.(dial.target, dial.delta);
        return;
      }

      const hold = shortcutHoldMap.get(e.key);
      if (hold) {
        if (tag === 'BUTTON' && e.key === 'Enter') return;
        e.preventDefault?.();
        if (!e.repeat) {
          this._transport.acquire(hold.code, `kbd:${e.key.toLowerCase()}`, hold.el);
        }
      }
    }, { signal });

    this._win.addEventListener('keyup', (e) => {
      if (e.key === ' ') {
        for (const code of activeSpace) this._transport.release(code, 'kbd:space');
        activeSpace.clear();
        return;
      }
      const hold = shortcutHoldMap.get(e.key);
      if (hold) {
        this._transport.release(hold.code, `kbd:${e.key.toLowerCase()}`);
      }
    }, { signal });
  }
}
