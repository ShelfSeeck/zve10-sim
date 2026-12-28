/**
 * Pure hardware control primitives for Sony ZV-E10 Web Console.
 * Zero top-level DOM references so state machines can be unit-tested in Node.
 */

export class KeyTransport {
  constructor({
    sendPress,
    sendRelease,
    nowFn = () => performance.now(),
    sleepFn = (ms) => new Promise((r) => setTimeout(r, ms)),
    minHoldMs = 25,
  }) {
    this._sendPress = sendPress;
    this._sendRelease = sendRelease;
    this._now = nowFn;
    this._sleep = sleepFn;
    this._minHoldMs = minHoldMs;
    this._held = new Map(); // code -> { sources: Set<string>, visualEl, pressedAt, pressDone }
    this._chains = new Map(); // code -> Promise (strict FIFO per keycode)
  }

  acquire(code, sourceId, visualEl = null) {
    if (!code || !sourceId) return false;
    let entry = this._held.get(code);
    if (!entry) {
      let resolvePress;
      const pressDone = new Promise((r) => { resolvePress = r; });
      entry = {
        sources: new Set([sourceId]),
        visualEl,
        pressedAt: 0,
        pressDone,
      };
      this._held.set(code, entry);

      if (visualEl) visualEl.classList?.add('is-active');
      const prev = this._chains.get(code) || Promise.resolve();
      const next = prev.then(async () => {
        if (entry.visualEl) entry.visualEl.classList?.add('is-active');
        entry.pressedAt = this._now();
        try {
          await this._sendPress(code);
        } catch {
          // Keep chain alive on transient transport error
        }
        resolvePress();
      });
      this._chains.set(code, next);
      return true;
    }

    if (!entry.visualEl && visualEl) {
      entry.visualEl = visualEl;
      entry.visualEl.classList?.add('is-active');
    }
    if (entry.sources.has(sourceId)) return false;
    entry.sources.add(sourceId);
    return false;
  }

  async release(code, sourceId) {
    const entry = this._held.get(code);
    if (!entry || !entry.sources.has(sourceId)) return false;
    entry.sources.delete(sourceId);
    if (entry.sources.size > 0) return false;

    this._held.delete(code);
    const prev = this._chains.get(code) || Promise.resolve();
    const next = prev.then(async () => {
      await entry.pressDone;
      const elapsed = this._now() - entry.pressedAt;
      if (elapsed < this._minHoldMs) {
        await this._sleep(this._minHoldMs - elapsed);
      }
      if (entry.visualEl) entry.visualEl.classList?.remove('is-active');
      try {
        await this._sendRelease(code);
      } catch {
        // Keep chain alive on transient transport error
      }
    });
    this._chains.set(code, next);
    await next;
    return true;
  }

  isHeld(code) {
    const entry = this._held.get(code);
    return Boolean(entry && entry.sources.size > 0);
  }

  async releaseAll() {
    const tasks = [];
    for (const [code, entry] of [...this._held.entries()]) {
      for (const sourceId of [...entry.sources]) {
        tasks.push(this.release(code, sourceId));
      }
    }
    await Promise.all(tasks);
  }
}

export class MomentarySwitch {
  constructor({ el, getCode, transport, id }) {
    this._el = el;
    this._getCode = getCode;
    this._transport = transport;
    this._id = id;
    this._ptrId = null;
    this._ptrCode = null;
    this._kbdCode = null;
    if (el) this._bind();
  }

  pressPointer(ptrId, eventLike = {}) {
    if (this._ptrId !== null) return false;
    this._ptrId = ptrId;
    this._ptrCode = this._getCode(eventLike);
    this._transport.acquire(this._ptrCode, `${this._id}:ptr`, this._el);
    return true;
  }

  releasePointer(ptrId) {
    if (ptrId !== this._ptrId) return false;
    this._releasePtr();
    return true;
  }

  _bind() {
    this._el.addEventListener('pointerdown', (e) => {
      if (e.button !== 0 && e.pointerType === 'mouse') return;
      if (this._ptrId !== null) return;
      e.preventDefault();
      try { this._el.setPointerCapture(e.pointerId); } catch {}
      this.pressPointer(e.pointerId, e);
    });

    const onPtrEnd = (e) => this.releasePointer(e.pointerId);
    this._el.addEventListener('pointerup', onPtrEnd);
    this._el.addEventListener('pointercancel', onPtrEnd);

    this._el.addEventListener('keydown', (e) => {
      if ((e.key === 'Enter' || e.key === ' ') && !e.repeat) {
        if (this._kbdCode) return;
        e.preventDefault();
        this._kbdCode = this._getCode(e);
        this._transport.acquire(this._kbdCode, `${this._id}:kbd`, this._el);
      }
    });

    this._el.addEventListener('keyup', (e) => {
      if (e.key === 'Enter' || e.key === ' ') {
        this._releaseKbd();
      }
    });
  }

  _releasePtr() {
    if (!this._ptrCode) return;
    const code = this._ptrCode;
    this._ptrId = null;
    this._ptrCode = null;
    this._transport.release(code, `${this._id}:ptr`);
  }

  _releaseKbd() {
    if (!this._kbdCode) return;
    const code = this._kbdCode;
    this._kbdCode = null;
    this._transport.release(code, `${this._id}:kbd`);
  }

  reset() {
    this._releasePtr();
    this._releaseKbd();
  }
}

export class RockerSwitch {
  constructor({ leftEl, rightEl, leftCode, rightCode, transport, id = 'rocker' }) {
    this._leftEl = leftEl;
    this._rightEl = rightEl;
    this._leftCode = leftCode;
    this._rightCode = rightCode;
    this._transport = transport;
    this._id = id;
    this._ptrId = null;
    this._activeSide = null;
    this._desiredSide = null;
    this._switching = false;
    this._kbdCode = null;
    if (leftEl && rightEl) this._bind();
  }

  _sideSpec(side) {
    if (side === 'left') return { code: this._leftCode, el: this._leftEl };
    if (side === 'right') return { code: this._rightCode, el: this._rightEl };
    return null;
  }

  _hitSide(clientX, clientY) {
    const hit = (el) => {
      const r = el.getBoundingClientRect();
      return clientX >= r.left && clientX <= r.right && clientY >= r.top && clientY <= r.bottom;
    };
    if (hit(this._leftEl)) return 'left';
    if (hit(this._rightEl)) return 'right';
    return null;
  }

  pressPointer(side, ptrId = 1) {
    if (this._ptrId !== null) return false;
    const spec = this._sideSpec(side);
    if (!spec) return false;
    this._ptrId = ptrId;
    this._activeSide = side;
    this._desiredSide = side;
    this._transport.acquire(spec.code, `${this._id}:ptr`, spec.el);
    return true;
  }

  async movePointerTo(side) {
    if (this._ptrId === null || !side) return;
    this._desiredSide = side;
    if (this._switching) return;
    this._switching = true;
    try {
      while (this._ptrId !== null && this._desiredSide && this._desiredSide !== this._activeSide) {
        const nextSide = this._desiredSide;
        const prevSpec = this._sideSpec(this._activeSide);
        const nextSpec = this._sideSpec(nextSide);
        if (!nextSpec) break;
        this._activeSide = nextSide;
        if (prevSpec) {
          await this._transport.release(prevSpec.code, `${this._id}:ptr`);
        }
        if (this._ptrId !== null && this._desiredSide === nextSide) {
          this._transport.acquire(nextSpec.code, `${this._id}:ptr`, nextSpec.el);
        }
      }
    } finally {
      this._switching = false;
    }
  }

  _bind() {
    const attach = (el, side, code) => {
      el.addEventListener('pointerdown', (e) => {
        if (e.button !== 0 && e.pointerType === 'mouse') return;
        if (this._ptrId !== null) return;
        e.preventDefault();
        try { el.setPointerCapture(e.pointerId); } catch {}
        this.pressPointer(side, e.pointerId);
      });

      el.addEventListener('pointermove', (e) => {
        if (e.pointerId !== this._ptrId || this._ptrId === null) return;
        const targetSide = this._hitSide(e.clientX, e.clientY);
        if (targetSide) this.movePointerTo(targetSide);
      });

      const onEnd = (e) => {
        if (e.pointerId !== this._ptrId) return;
        this._releasePtr();
      };
      el.addEventListener('pointerup', onEnd);
      el.addEventListener('pointercancel', onEnd);

      el.addEventListener('keydown', (e) => {
        if ((e.key === 'Enter' || e.key === ' ') && !e.repeat) {
          if (this._kbdCode) return;
          e.preventDefault();
          this._kbdCode = code;
          this._transport.acquire(code, `${this._id}:kbd`, el);
        }
      });
      el.addEventListener('keyup', (e) => {
        if (e.key === 'Enter' || e.key === ' ') {
          this._releaseKbd();
        }
      });
    };

    attach(this._leftEl, 'left', this._leftCode);
    attach(this._rightEl, 'right', this._rightCode);
  }

  _releasePtr() {
    if (this._ptrId === null) return Promise.resolve(false);
    const spec = this._sideSpec(this._activeSide);
    this._ptrId = null;
    this._activeSide = null;
    this._desiredSide = null;
    if (!spec) return Promise.resolve(false);
    return this._transport.release(spec.code, `${this._id}:ptr`);
  }

  _releaseKbd() {
    if (!this._kbdCode) return Promise.resolve(false);
    const code = this._kbdCode;
    this._kbdCode = null;
    return this._transport.release(code, `${this._id}:kbd`);
  }

  reset() {
    return Promise.all([this._releasePtr(), this._releaseKbd()]);
  }
}

export class RotaryDial {
  constructor({
    el = null,
    mode = 'linear',
    stepPx = 18,
    dragThresholdPx = 5,
    stepDeg = 22,
    deadzonePx = 8,
    onStep,
  }) {
    this._el = el;
    this._mode = mode;
    this._stepPx = stepPx;
    this._dragThresholdPx = dragThresholdPx;
    this._stepDeg = stepDeg;
    this._deadzonePx = deadzonePx;
    this._onStep = onStep;
    this._ptrId = null;
    this._active = false;
    this._startX = 0;
    this._lastVal = 0;
    this._accum = 0;
    this._didDrag = false;
    this._tapDelta = 1;
    if (el) this._bind();
  }

  begin(val, tapDelta = 1) {
    this._active = true;
    this._startX = val;
    this._lastVal = val;
    this._accum = 0;
    this._didDrag = false;
    this._tapDelta = tapDelta;
  }

  moveRadialOffset(dx, dy) {
    if (!this._active) return 0;
    if (Math.hypot(dx, dy) < this._deadzonePx) return 0;
    return this.move(Math.atan2(dy, dx));
  }

  move(val) {
    if (!this._active) return 0;
    let delta = val - this._lastVal;
    this._lastVal = val;

    if (this._mode === 'radial') {
      while (delta > Math.PI) delta -= 2 * Math.PI;
      while (delta < -Math.PI) delta += 2 * Math.PI;
      this._accum += (delta * 180) / Math.PI;
      return this._emitSteps(this._stepDeg);
    }

    if (Math.abs(val - this._startX) >= this._dragThresholdPx) {
      this._didDrag = true;
    }
    this._accum += delta;
    return this._emitSteps(this._stepPx);
  }

  _emitSteps(threshold) {
    let count = 0;
    while (this._accum >= threshold) {
      this._accum -= threshold;
      count += 1;
      this._onStep(1);
    }
    while (this._accum <= -threshold) {
      this._accum += threshold;
      count -= 1;
      this._onStep(-1);
    }
    return count;
  }

  end(emitTap = false) {
    const dragged = this._didDrag;
    const tapDelta = this._tapDelta;
    this._active = false;
    this._accum = 0;
    this._didDrag = false;
    if (emitTap && !dragged && this._mode === 'linear') {
      this._onStep(tapDelta);
    }
    return dragged;
  }

  _radialOffset(e) {
    const r = this._el.getBoundingClientRect();
    const cx = r.left + r.width / 2;
    const cy = r.top + r.height / 2;
    return { dx: e.clientX - cx, dy: e.clientY - cy };
  }

  _bind() {
    this._el.addEventListener('pointerdown', (e) => {
      if (e.button !== 0 && e.pointerType === 'mouse') return;
      if (this._ptrId !== null) return;
      e.preventDefault();
      try { this._el.setPointerCapture(e.pointerId); } catch {}
      this._ptrId = e.pointerId;
      this._el.classList.add('is-active');

      if (this._mode === 'radial') {
        const { dx, dy } = this._radialOffset(e);
        this.begin(Math.atan2(dy, dx));
      } else {
        const half = e.target.closest?.('.dial-half');
        let tapDelta = 1;
        if (half) {
          tapDelta = Number(half.dataset.delta || 1);
        } else {
          const r = this._el.getBoundingClientRect();
          tapDelta = e.clientX < r.left + r.width / 2 ? -1 : 1;
        }
        this.begin(e.clientX, tapDelta);
      }
    });

    this._el.addEventListener('pointermove', (e) => {
      if (e.pointerId !== this._ptrId || !this._active) return;
      if (this._mode === 'radial') {
        const { dx, dy } = this._radialOffset(e);
        this.moveRadialOffset(dx, dy);
      } else {
        this.move(e.clientX);
      }
    });

    const onEnd = (e) => {
      if (e.pointerId !== this._ptrId) return;
      this._ptrId = null;
      this._el.classList.remove('is-active');
      this.end(e.type === 'pointerup');
    };
    this._el.addEventListener('pointerup', onEnd);
    this._el.addEventListener('pointercancel', onEnd);

    this._el.addEventListener('wheel', (e) => {
      e.preventDefault();
      this._onStep(e.deltaY > 0 ? 1 : -1);
    }, { passive: false });
  }

  reset() {
    this._ptrId = null;
    this._el?.classList?.remove('is-active');
    this.end(false);
  }
}

export class SlideToggle {
  constructor({ el = null, thresholdPx = 14, onAction }) {
    this._el = el;
    this._thresholdPx = thresholdPx;
    this._onAction = onAction;
    this._ptrId = null;
    this._kbdActive = false;
    this._startX = 0;
    if (el) this._bind();
  }

  resolveAction(dx) {
    if (Math.abs(dx) >= this._thresholdPx) {
      return dx < 0 ? 'off' : 'on';
    }
    return 'toggle';
  }

  tryPointerDown(ptrId, clientX) {
    if (this._ptrId !== null || this._kbdActive) return false;
    this._ptrId = ptrId;
    this._startX = clientX;
    this._el?.classList?.add('is-active');
    return true;
  }

  tryPointerUp(ptrId, clientX, emit = true) {
    if (ptrId !== this._ptrId) return false;
    this._ptrId = null;
    this._el?.classList?.remove('is-active');
    if (emit) this._onAction(this.resolveAction(clientX - this._startX));
    return true;
  }

  tryKeyDown() {
    if (this._ptrId !== null || this._kbdActive) return false;
    this._kbdActive = true;
    this._el?.classList?.add('is-active');
    this._onAction('toggle');
    return true;
  }

  tryKeyUp() {
    if (!this._kbdActive) return false;
    this._kbdActive = false;
    this._el?.classList?.remove('is-active');
    return true;
  }

  _bind() {
    this._el.addEventListener('pointerdown', (e) => {
      if (e.button !== 0 && e.pointerType === 'mouse') return;
      if (this._ptrId !== null || this._kbdActive) return;
      e.preventDefault();
      try { this._el.setPointerCapture(e.pointerId); } catch {}
      this.tryPointerDown(e.pointerId, e.clientX);
    });

    const onEnd = (e) => this.tryPointerUp(e.pointerId, e.clientX, e.type === 'pointerup');
    this._el.addEventListener('pointerup', onEnd);
    this._el.addEventListener('pointercancel', onEnd);

    this._el.addEventListener('keydown', (e) => {
      if ((e.key === 'Enter' || e.key === ' ') && !e.repeat) {
        if (!this.tryKeyDown()) return;
        e.preventDefault();
      }
    });
    this._el.addEventListener('keyup', (e) => {
      if (e.key === 'Enter' || e.key === ' ') {
        this.tryKeyUp();
      }
    });
  }

  reset() {
    this._ptrId = null;
    this._kbdActive = false;
    this._el?.classList?.remove('is-active');
  }
}

export class TouchPanel {
  constructor({ el = null, hudEl = null, sendTouch }) {
    this._el = el;
    this._hudEl = hudEl;
    this._sendTouch = sendTouch;
    this._ptrId = null;
    this._active = false;
    this._lastPt = { x: 0, y: 0 };
    this._latestMove = null;
    this._downPromise = null;
    this._moveInFlight = false;
    this._movePromise = null;
    if (el) this._bind();
  }

  isActive() {
    return this._active;
  }

  lastPoint() {
    return { ...this._lastPt };
  }

  async _pumpMove() {
    if (this._moveInFlight || !this._latestMove || !this._active) return;
    this._moveInFlight = true;
    this._movePromise = (async () => {
      try {
        if (this._downPromise) await this._downPromise;
        while (this._active && this._latestMove) {
          const pt = this._latestMove;
          this._latestMove = null;
          await this._sendTouch('move', pt);
        }
      } finally {
        this._moveInFlight = false;
        this._movePromise = null;
      }
    })();
    await this._movePromise;
  }

  down(pt) {
    if (this._active) return false;
    this._active = true;
    this._lastPt = { x: pt.x, y: pt.y };
    this._latestMove = null;
    this._downPromise = Promise.resolve(this._sendTouch('down', this._lastPt)).catch(() => {});
    return true;
  }

  move(pt) {
    if (!this._active) return;
    this._lastPt = { x: pt.x, y: pt.y };
    this._latestMove = this._lastPt;
    this._pumpMove();
  }

  async up(pt = null) {
    if (!this._active) return false;
    this._active = false;
    this._ptrId = null;
    if (pt) this._lastPt = { x: pt.x, y: pt.y };
    const finalPt = { x: this._lastPt.x, y: this._lastPt.y };
    this._latestMove = null;
    if (this._downPromise) await this._downPromise;
    if (this._movePromise) await this._movePromise;
    await Promise.resolve(this._sendTouch('up', finalPt)).catch(() => {});
    return true;
  }

  reset() {
    return this.up(null);
  }

  _mapPoint(e) {
    const r = this._el.getBoundingClientRect();
    if (!r.width || !r.height) return { x: 0, y: 0 };
    const rx = (e.clientX - r.left) / r.width;
    const ry = (e.clientY - r.top) / r.height;
    return {
      x: Math.max(0, Math.min(639, Math.round(rx * 639))),
      y: Math.max(0, Math.min(479, Math.round(ry * 479))),
    };
  }

  _bind() {
    this._el.addEventListener('pointerdown', (e) => {
      if (e.button !== 0 && e.pointerType === 'mouse') return;
      if (this._active) return;
      e.preventDefault();
      try { this._el.setPointerCapture(e.pointerId); } catch {}
      this._ptrId = e.pointerId;
      const pt = this._mapPoint(e);
      if (this._hudEl) {
        this._hudEl.hidden = false;
        this._hudEl.textContent = `${pt.x}, ${pt.y}`;
      }
      this.down(pt);
    });

    this._el.addEventListener('pointermove', (e) => {
      const pt = this._mapPoint(e);
      if (this._hudEl) {
        this._hudEl.hidden = false;
        this._hudEl.textContent = `${pt.x}, ${pt.y}`;
      }
      if (!this._active || e.pointerId !== this._ptrId) return;
      this.move(pt);
    });

    const onEnd = (e) => {
      if (!this._active || e.pointerId !== this._ptrId) return;
      this.up(this._mapPoint(e));
    };
    this._el.addEventListener('pointerup', onEnd);
    this._el.addEventListener('pointercancel', onEnd);
    this._el.addEventListener('pointerleave', () => {
      if (!this._active && this._hudEl) this._hudEl.hidden = true;
    });
  }
}

export class HardwareInputController {
  constructor(transport) {
    this._transport = transport;
    this._controls = [];
  }

  register(control) {
    this._controls.push(control);
    return control;
  }

  async resetAll() {
    const resets = this._controls.map((c) => c.reset());
    await Promise.all([...resets, this._transport.releaseAll()]);
  }

  attachWindowGuards(win, doc, signal = null) {
    const opts = signal ? { signal } : undefined;
    win.addEventListener('blur', () => this.resetAll(), opts);
    doc.addEventListener('visibilitychange', () => {
      if (doc.hidden) this.resetAll();
    }, opts);
  }
}

function normalizePositions(positions) {
  return (Array.isArray(positions) ? positions : []).map((pos, idx) => {
    if (typeof pos === 'string' || typeof pos === 'number') {
      return { id: String(pos), label: String(pos), value: pos, index: idx };
    }
    const id = pos?.id ?? pos?.value ?? pos?.label ?? String(idx);
    return {
      ...pos,
      id: String(id),
      label: String(pos?.label ?? id),
      value: pos?.value !== undefined ? pos.value : id,
      index: idx,
    };
  });
}

export class ModeDial {
  constructor({
    el = null,
    positions = [],
    value = null,
    stepPx = 22,
    dragThresholdPx = 5,
    wrap = true,
    onChange = () => {},
    signal = null,
  }) {
    this._el = el;
    this._positions = normalizePositions(positions);
    this._stepPx = stepPx;
    this._dragThresholdPx = dragThresholdPx;
    this._wrap = wrap;
    this._onChange = onChange;
    this._signal = signal;

    this._index = 0;
    if (value !== null && value !== undefined && this._positions.length) {
      const found = this._findIndex(value);
      if (found >= 0) this._index = found;
    }

    this._ptrId = null;
    this._active = false;
    this._startX = 0;
    this._lastX = 0;
    this._accum = 0;
    this._didDrag = false;
    this._tapDelta = 1;

    if (el) {
      this._syncElement();
      this._bind();
    }
  }

  _findIndex(val) {
    if (typeof val === 'number' && Number.isInteger(val) && val >= 0 && val < this._positions.length) {
      const byVal = this._positions.findIndex((p) => p.value === val || p.id === String(val));
      return byVal >= 0 ? byVal : val;
    }
    const s = String(val);
    return this._positions.findIndex((p) => p.id === s || String(p.value) === s);
  }

  currentIndex() {
    return this._index;
  }

  currentPosition() {
    return this._positions[this._index] || null;
  }

  setIndex(idx, emit = false) {
    const len = this._positions.length;
    if (!len) return false;
    const next = this._wrap
      ? ((idx % len) + len) % len
      : Math.max(0, Math.min(len - 1, idx));
    if (next === this._index) return false;
    this._index = next;
    this._syncElement();
    if (emit) this._onChange(this._positions[this._index], this._index);
    return true;
  }

  setValue(val, emit = false) {
    const idx = this._findIndex(val);
    if (idx < 0) return false;
    return this.setIndex(idx, emit);
  }

  step(delta) {
    if (!delta || !this._positions.length) return false;
    const dir = delta > 0 ? 1 : -1;
    return this.setIndex(this._index + dir, true);
  }

  begin(x, tapDelta = 1) {
    this._active = true;
    this._startX = x;
    this._lastX = x;
    this._accum = 0;
    this._didDrag = false;
    this._tapDelta = tapDelta;
  }

  move(x) {
    if (!this._active) return 0;
    const dx = x - this._lastX;
    this._lastX = x;
    if (Math.abs(x - this._startX) >= this._dragThresholdPx) {
      this._didDrag = true;
    }
    this._accum += dx;
    let steps = 0;
    while (this._accum >= this._stepPx) {
      this._accum -= this._stepPx;
      if (this.step(1)) steps += 1;
    }
    while (this._accum <= -this._stepPx) {
      this._accum += this._stepPx;
      if (this.step(-1)) steps -= 1;
    }
    return steps;
  }

  end(emitClick = false) {
    const dragged = this._didDrag;
    const tapDelta = this._tapDelta;
    this._active = false;
    this._accum = 0;
    this._didDrag = false;
    if (emitClick && !dragged) {
      this.step(tapDelta);
    }
    return dragged;
  }

  handleKeyDown(e) {
    if (e.key === 'ArrowLeft') {
      e.preventDefault?.();
      return this.step(-1);
    }
    if (e.key === 'ArrowRight') {
      e.preventDefault?.();
      return this.step(1);
    }
    return false;
  }

  _syncElement() {
    if (!this._el) return;
    const pos = this.currentPosition();
    if (!pos) return;
    if (this._el.dataset) {
      this._el.dataset.value = pos.id;
      this._el.dataset.index = String(this._index);
    }
    this._el.setAttribute?.('aria-valuetext', pos.label);
    const labelEl = this._el.querySelector?.('.mode-dial-value');
    if (labelEl) labelEl.textContent = pos.label;
  }

  _bind() {
    const opts = this._signal ? { signal: this._signal } : undefined;
    const wheelOpts = this._signal ? { passive: false, signal: this._signal } : { passive: false };

    this._el.addEventListener('pointerdown', (e) => {
      if (e.button !== 0 && e.pointerType === 'mouse') return;
      if (this._ptrId !== null) return;
      e.preventDefault();
      try { this._el.setPointerCapture(e.pointerId); } catch {}
      this._ptrId = e.pointerId;
      this._el.classList?.add('is-active');
      const r = this._el.getBoundingClientRect?.();
      const tapDelta = r && r.width ? (e.clientX < r.left + r.width / 2 ? -1 : 1) : 1;
      this.begin(e.clientX, tapDelta);
    }, opts);

    this._el.addEventListener('pointermove', (e) => {
      if (e.pointerId !== this._ptrId || !this._active) return;
      this.move(e.clientX);
    }, opts);

    const onEnd = (e) => {
      if (e.pointerId !== this._ptrId) return;
      this._ptrId = null;
      this._el.classList?.remove('is-active');
      this.end(e.type === 'pointerup');
    };
    this._el.addEventListener('pointerup', onEnd, opts);
    this._el.addEventListener('pointercancel', onEnd, opts);

    this._el.addEventListener('wheel', (e) => {
      e.preventDefault();
      this.step(e.deltaY > 0 ? 1 : -1);
    }, wheelOpts);

    this._el.addEventListener('keydown', (e) => this.handleKeyDown(e), opts);
  }

  reset() {
    this._ptrId = null;
    this._el?.classList?.remove('is-active');
    this.end(false);
  }
}

export class MultiPositionSwitch {
  constructor({
    el = null,
    positions = [],
    value = null,
    onChange = () => {},
    signal = null,
  }) {
    this._el = el;
    this._positions = normalizePositions(positions);
    this._onChange = onChange;
    this._signal = signal;
    this._index = 0;

    if (value !== null && value !== undefined && this._positions.length) {
      const idx = this._findIndex(value);
      if (idx >= 0) this._index = idx;
    }

    if (el) {
      this._syncElement();
      this._bind();
    }
  }

  _findIndex(val) {
    if (typeof val === 'number' && Number.isInteger(val) && val >= 0 && val < this._positions.length) {
      const byVal = this._positions.findIndex((p) => p.value === val || p.id === String(val));
      return byVal >= 0 ? byVal : val;
    }
    const s = String(val);
    return this._positions.findIndex((p) => p.id === s || String(p.value) === s);
  }

  currentIndex() {
    return this._index;
  }

  currentPosition() {
    return this._positions[this._index] || null;
  }

  setIndex(idx, emit = false) {
    const len = this._positions.length;
    if (!len) return false;
    const next = Math.max(0, Math.min(len - 1, idx));
    if (next === this._index) return false;
    this._index = next;
    this._syncElement();
    if (emit) this._onChange(this._positions[this._index], this._index);
    return true;
  }

  setValue(val, emit = false) {
    const idx = this._findIndex(val);
    if (idx < 0) return false;
    return this.setIndex(idx, emit);
  }

  selectPosition(idxOrId) {
    if (typeof idxOrId === 'number') {
      return this.setIndex(idxOrId, true);
    }
    const idx = this._findIndex(idxOrId);
    if (idx < 0) return false;
    return this.setIndex(idx, true);
  }

  cycle(delta = 1) {
    const len = this._positions.length;
    if (len <= 1) return false;
    const next = ((this._index + delta) % len + len) % len;
    return this.setIndex(next, true);
  }

  handleKeyDown(e) {
    if (e.key === 'ArrowLeft') {
      e.preventDefault?.();
      return this.setIndex(this._index - 1, true);
    }
    if (e.key === 'ArrowRight') {
      e.preventDefault?.();
      return this.setIndex(this._index + 1, true);
    }
    if (e.key === 'Enter' || e.key === ' ') {
      e.preventDefault?.();
      return this.cycle(1);
    }
    return false;
  }

  _syncElement() {
    if (!this._el) return;
    const pos = this.currentPosition();
    if (!pos) return;
    if (this._el.dataset) {
      this._el.dataset.value = pos.id;
      this._el.dataset.index = String(this._index);
    }
    this._el.setAttribute?.('aria-valuetext', pos.label);
    const items = this._el.querySelectorAll?.('[data-switch-index]');
    if (items && items.length) {
      for (const item of items) {
        const isSel = Number(item.dataset.switchIndex) === this._index;
        item.setAttribute('aria-pressed', isSel ? 'true' : 'false');
        item.classList?.toggle('is-active', isSel);
      }
    }
    const labelEl = this._el.querySelector?.('.multi-switch-value');
    if (labelEl) labelEl.textContent = pos.label;
  }

  _bind() {
    const opts = this._signal ? { signal: this._signal } : undefined;
    this._el.addEventListener('click', (e) => {
      const seg = e.target?.closest?.('[data-switch-index]');
      if (seg) {
        this.selectPosition(Number(seg.dataset.switchIndex));
      } else {
        this.cycle(1);
      }
    }, opts);
    this._el.addEventListener('keydown', (e) => this.handleKeyDown(e), opts);
  }

  reset() {
    this._el?.classList?.remove('is-active');
  }
}
