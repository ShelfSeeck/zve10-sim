/**
 * Zero-dependency pure JS SVG generator for dark-anodized Sony camera bodies.
 * Produces top (1024x584) and rear (1024x543) SVGs for 4 silhouettes,
 * aligning control rings, bezels, and silkscreen labels to body.json coords.
 */

export const CAMERA_SILHOUETTES = [
  'zv-compact',
  'a7c-rangefinder',
  'a7-evf-body',
  'fx-cinema-cage',
];

const TOP_W = 1024;
const TOP_H = 584;
const REAR_W = 1024;
const REAR_H = 543;

function escXml(val) {
  return String(val ?? '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;')
    .replace(/'/g, '&apos;');
}

function parsePct(val, fallback = 0) {
  if (typeof val === 'number' && Number.isFinite(val)) return val;
  if (typeof val === 'string') {
    const n = parseFloat(val.replace('%', '').trim());
    if (Number.isFinite(n)) return n;
  }
  return fallback;
}

function rectToPx(rect, canvasW, canvasH) {
  const left = parsePct(rect?.left ?? rect?.x, 0);
  const top = parsePct(rect?.top ?? rect?.y, 0);
  const width = parsePct(rect?.width ?? rect?.w, 5);
  const height = parsePct(rect?.height ?? rect?.h, 5);
  const x = (left / 100) * canvasW;
  const y = (top / 100) * canvasH;
  const w = (width / 100) * canvasW;
  const h = (height / 100) * canvasH;
  return { x, y, w, h, cx: x + w / 2, cy: y + h / 2 };
}

function normalizeSilhouette(s) {
  if (CAMERA_SILHOUETTES.includes(s)) return s;
  return 'zv-compact';
}

function sharedDefs(prefix) {
  return `<defs>
    <linearGradient id="${prefix}-body" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0%" stop-color="#292d34"/>
      <stop offset="45%" stop-color="#1b1e23"/>
      <stop offset="100%" stop-color="#121418"/>
    </linearGradient>
    <linearGradient id="${prefix}-grip" x1="0" y1="0" x2="1" y2="1">
      <stop offset="0%" stop-color="#1e2025"/>
      <stop offset="100%" stop-color="#0d0e11"/>
    </linearGradient>
    <linearGradient id="${prefix}-metal" x1="0" y1="0" x2="0" y2="1">
      <stop offset="0%" stop-color="#3c414b"/>
      <stop offset="100%" stop-color="#1d2026"/>
    </linearGradient>
    <radialGradient id="${prefix}-dial" cx="50%" cy="42%" r="58%">
      <stop offset="0%" stop-color="#343841"/>
      <stop offset="72%" stop-color="#1a1d22"/>
      <stop offset="100%" stop-color="#0e1013"/>
    </radialGradient>
    <linearGradient id="${prefix}-orange" x1="0" y1="0" x2="1" y2="0">
      <stop offset="0%" stop-color="#e87124"/>
      <stop offset="100%" stop-color="#b84c0c"/>
    </linearGradient>
  </defs>`;
}

function renderHotshoe(x, y, w, h, prefix) {
  return `<g class="svg-hotshoe">
    <rect x="${x}" y="${y}" width="${w}" height="${h}" rx="4" fill="#14161a" stroke="#3a3f4a" stroke-width="2"/>
    <rect x="${x + 8}" y="${y + 8}" width="${w - 16}" height="${h - 16}" rx="2" fill="#232730" stroke="#4b515e" stroke-width="1.5"/>
    <rect x="${x + w * 0.28}" y="${y + h - 10}" width="${w * 0.44}" height="4" rx="1" fill="#b7954a" opacity="0.8"/>
  </g>`;
}

function renderControlSvg(ctrl, canvasW, canvasH, prefix) {
  const { x, y, w, h, cx, cy } = rectToPx(ctrl.rect || ctrl, canvasW, canvasH);
  const type = ctrl.type || ctrl.kind || 'momentary';
  const r = Math.min(w, h) / 2;
  const label = escXml(ctrl.short_label || ctrl.label || ctrl.id || '');
  const isRec = /rec|movie/i.test(`${ctrl.id || ''} ${ctrl.label || ''}`);

  if (type === 'dial' || type === 'mode_dial') {
    const ticks = [];
    const tickCount = type === 'mode_dial' ? 12 : 24;
    for (let i = 0; i < tickCount; i += 1) {
      const ang = (i / tickCount) * Math.PI * 2;
      const r1 = r * 0.84;
      const r2 = r * 0.98;
      const x1 = (cx + Math.cos(ang) * r1).toFixed(1);
      const y1 = (cy + Math.sin(ang) * r1).toFixed(1);
      const x2 = (cx + Math.cos(ang) * r2).toFixed(1);
      const y2 = (cy + Math.sin(ang) * r2).toFixed(1);
      ticks.push(`<line x1="${x1}" y1="${y1}" x2="${x2}" y2="${y2}" stroke="#575e6b" stroke-width="${type === 'mode_dial' ? 2 : 1.3}"/>`);
    }
    const modeMark = type === 'mode_dial'
      ? `<circle cx="${cx.toFixed(1)}" cy="${(cy - r * 0.56).toFixed(1)}" r="3" fill="#d9651c"/>`
      : '';
    const labelSvg = label
      ? (type === 'mode_dial'
        ? `<text x="${cx.toFixed(1)}" y="${(y - 6).toFixed(1)}" text-anchor="middle" fill="#9ca4b3" font-size="10" font-family="system-ui, sans-serif" font-weight="600">${label}</text>`
        : `<text x="${cx.toFixed(1)}" y="${(cy + 4).toFixed(1)}" text-anchor="middle" fill="#c7cdd8" font-size="11" font-family="system-ui, sans-serif" font-weight="600">${label}</text>`)
      : '';
    return `<g class="svg-ctrl svg-ctrl-${escXml(type)}" data-ctrl-id="${escXml(ctrl.id || '')}">
      <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="${r.toFixed(1)}" fill="url(#${prefix}-dial)" stroke="#474d59" stroke-width="2"/>
      ${ticks.join('')}
      <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="${(r * 0.68).toFixed(1)}" fill="#181a1f" stroke="#2f343d" stroke-width="1.2"/>
      ${modeMark}
      ${labelSvg}
    </g>`;
  }

  if (type === 'shutter') {
    return `<g class="svg-ctrl svg-ctrl-shutter" data-ctrl-id="${escXml(ctrl.id || '')}">
      <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="${(r * 1.05).toFixed(1)}" fill="#121418" stroke="#4c5260" stroke-width="2"/>
      <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="${(r * 0.72).toFixed(1)}" fill="url(#${prefix}-metal)" stroke="#687080" stroke-width="1.5"/>
    </g>`;
  }

  if (type === 'power_slide' || type === 'multi_switch') {
    const rx = Math.min(12, h / 2);
    return `<g class="svg-ctrl svg-ctrl-${escXml(type)}" data-ctrl-id="${escXml(ctrl.id || '')}">
      <rect x="${x.toFixed(1)}" y="${y.toFixed(1)}" width="${w.toFixed(1)}" height="${h.toFixed(1)}" rx="${rx.toFixed(1)}" fill="#111317" stroke="#3e4450" stroke-width="1.6"/>
      <rect x="${(x + 4).toFixed(1)}" y="${(y + 4).toFixed(1)}" width="${Math.max(8, w * 0.42).toFixed(1)}" height="${Math.max(6, h - 8).toFixed(1)}" rx="${Math.max(3, rx - 3).toFixed(1)}" fill="url(#${prefix}-metal)" stroke="#5b6372" stroke-width="1"/>
      ${label ? `<text x="${cx.toFixed(1)}" y="${(y - 6).toFixed(1)}" text-anchor="middle" fill="#9ca4b3" font-size="10" font-family="system-ui, sans-serif" font-weight="600">${label}</text>` : ''}
    </g>`;
  }

  if (ctrl.shape === 'pill' || ctrl.shape === 'dpad' || ctrl.shape === 'rect') {
    const rx = ctrl.shape === 'pill' ? Math.min(w, h) / 2 : 6;
    return `<g class="svg-ctrl svg-ctrl-momentary" data-ctrl-id="${escXml(ctrl.id || '')}">
      <rect x="${x.toFixed(1)}" y="${y.toFixed(1)}" width="${w.toFixed(1)}" height="${h.toFixed(1)}" rx="${rx.toFixed(1)}" fill="url(#${prefix}-metal)" stroke="#444a56" stroke-width="1.5"/>
      ${label ? `<text x="${cx.toFixed(1)}" y="${(cy + 3.5).toFixed(1)}" text-anchor="middle" fill="#cfd5e0" font-size="10.5" font-family="system-ui, sans-serif" font-weight="600">${label}</text>` : ''}
    </g>`;
  }

  return `<g class="svg-ctrl svg-ctrl-momentary" data-ctrl-id="${escXml(ctrl.id || '')}">
    <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="${r.toFixed(1)}" fill="#101216" stroke="#3e4450" stroke-width="1.5"/>
    <circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="${(r * 0.78).toFixed(1)}" fill="url(#${prefix}-metal)" stroke="${isRec ? '#c62828' : '#525966'}" stroke-width="${isRec ? 2 : 1.2}"/>
    ${isRec ? `<circle cx="${cx.toFixed(1)}" cy="${cy.toFixed(1)}" r="${(r * 0.24).toFixed(1)}" fill="#c62828"/>` : ''}
    ${!isRec && label ? `<text x="${cx.toFixed(1)}" y="${(cy + 3.5).toFixed(1)}" text-anchor="middle" fill="#cfd5e0" font-size="10" font-family="system-ui, sans-serif" font-weight="600">${label}</text>` : ''}
  </g>`;
}

function topBodyGeometry(silhouette, prefix) {
  switch (silhouette) {
    case 'a7c-rangefinder':
      return `
        <!-- Lens mount flange -->
        <rect x="330" y="72" width="330" height="110" rx="12" fill="#17191d" stroke="#343944" stroke-width="2"/>
        <rect x="352" y="64" width="286" height="14" rx="4" fill="url(#${prefix}-orange)"/>
        <!-- Rangefinder flat top body -->
        <path d="M 120 190 Q 120 162 152 162 L 820 162 Q 892 162 908 228 L 916 420 Q 916 472 864 472 L 152 472 Q 116 472 116 436 Z" fill="url(#${prefix}-body)" stroke="#393f4b" stroke-width="2.5"/>
        <!-- Right grip contour -->
        <path d="M 730 168 Q 840 164 895 230 L 908 422 Q 904 468 850 468 L 760 468 Q 736 390 730 168 Z" fill="url(#${prefix}-grip)" stroke="#2c313b" stroke-width="1.5"/>
        <!-- Corner EVF housing -->
        <rect x="136" y="346" width="118" height="116" rx="14" fill="#14161a" stroke="#353a45" stroke-width="1.8"/>
        ${renderHotshoe(430, 240, 128, 124, prefix)}
      `;
    case 'a7-evf-body':
      return `
        <!-- Lens mount flange -->
        <rect x="334" y="68" width="340" height="118" rx="12" fill="#17191d" stroke="#343944" stroke-width="2"/>
        <rect x="358" y="60" width="292" height="14" rx="4" fill="url(#${prefix}-orange)"/>
        <!-- Main body -->
        <path d="M 110 202 Q 110 172 146 172 L 826 172 Q 898 172 914 236 L 920 436 Q 920 486 868 486 L 144 486 Q 108 486 108 446 Z" fill="url(#${prefix}-body)" stroke="#393f4b" stroke-width="2.5"/>
        <!-- Deep Alpha grip -->
        <path d="M 732 174 Q 852 170 904 236 L 916 436 Q 910 484 854 484 L 762 484 Q 736 400 732 174 Z" fill="url(#${prefix}-grip)" stroke="#2c313b" stroke-width="1.5"/>
        <!-- Center EVF prism hump -->
        <path d="M 388 154 Q 402 126 436 126 L 572 126 Q 606 126 620 154 L 632 486 L 376 486 Z" fill="#1a1d22" stroke="#3e4450" stroke-width="2"/>
        ${renderHotshoe(440, 210, 128, 126, prefix)}
      `;
    case 'fx-cinema-cage':
      return `
        <!-- Cinema E-mount flange -->
        <rect x="336" y="64" width="334" height="114" rx="10" fill="#17191d" stroke="#343944" stroke-width="2"/>
        <rect x="360" y="56" width="286" height="14" rx="4" fill="url(#${prefix}-orange)"/>
        <!-- Boxy cinema cage body -->
        <rect x="128" y="156" width="768" height="332" rx="22" fill="url(#${prefix}-body)" stroke="#3f4552" stroke-width="2.5"/>
        <!-- Grip & cooling louver lines -->
        <path d="M 744 160 L 870 160 Q 896 160 896 190 L 896 458 Q 896 486 866 486 L 758 486 Z" fill="url(#${prefix}-grip)" stroke="#2e333d" stroke-width="1.5"/>
        <!-- 1/4-20 cage mounting threads -->
        <circle cx="204" cy="212" r="10" fill="#0d0f12" stroke="#4f5664" stroke-width="2"/>
        <circle cx="204" cy="432" r="10" fill="#0d0f12" stroke="#4f5664" stroke-width="2"/>
        <circle cx="660" cy="212" r="10" fill="#0d0f12" stroke="#4f5664" stroke-width="2"/>
        <!-- Top cooling vents -->
        <g stroke="#0c0e11" stroke-width="4" stroke-linecap="round">
          <line x1="258" y1="204" x2="338" y2="204"/>
          <line x1="258" y1="218" x2="338" y2="218"/>
          <line x1="258" y1="232" x2="338" y2="232"/>
        </g>
        <!-- Tally lamp -->
        <rect x="488" y="164" width="32" height="8" rx="4" fill="#c62828" opacity="0.85"/>
        ${renderHotshoe(438, 250, 128, 122, prefix)}
      `;
    case 'zv-compact':
    default:
      return `
        <!-- Lens mount flange -->
        <rect x="336" y="78" width="324" height="106" rx="12" fill="#17191d" stroke="#343944" stroke-width="2"/>
        <rect x="358" y="70" width="280" height="12" rx="4" fill="url(#${prefix}-orange)"/>
        <!-- Compact ZV top body -->
        <path d="M 140 202 Q 140 174 172 174 L 818 174 Q 886 174 898 232 L 904 420 Q 904 468 854 468 L 168 468 Q 136 468 136 436 Z" fill="url(#${prefix}-body)" stroke="#393f4b" stroke-width="2.5"/>
        <!-- Directional 3-capsule mic grille -->
        <rect x="394" y="218" width="200" height="86" rx="16" fill="#111317" stroke="#3a404c" stroke-width="1.5"/>
        ${renderHotshoe(430, 326, 128, 118, prefix)}
      `;
  }
}

function rearBodyGeometry(silhouette, prefix) {
  switch (silhouette) {
    case 'a7c-rangefinder':
      return `
        <rect x="78" y="54" width="868" height="442" rx="28" fill="url(#${prefix}-body)" stroke="#393f4b" stroke-width="2.5"/>
        <!-- Corner EVF eyecup -->
        <rect x="96" y="42" width="126" height="86" rx="18" fill="#14161a" stroke="#424854" stroke-width="2"/>
        <circle cx="159" cy="85" r="24" fill="#090a0d" stroke="#2c313a" stroke-width="2"/>
        <!-- Right thumb rest -->
        <path d="M 760 80 L 920 80 Q 946 80 946 112 L 946 460 Q 946 496 908 496 L 760 496 Z" fill="url(#${prefix}-grip)" stroke="#2b303a" stroke-width="1.5"/>
      `;
    case 'a7-evf-body':
      return `
        <!-- Main body -->
        <rect x="72" y="72" width="880" height="432" rx="28" fill="url(#${prefix}-body)" stroke="#393f4b" stroke-width="2.5"/>
        <!-- Center EVF prism hump + eyecup -->
        <path d="M 382 76 Q 396 18 440 18 L 584 18 Q 628 18 642 76 Z" fill="#1a1d22" stroke="#424854" stroke-width="2.5"/>
        <rect x="444" y="28" width="136" height="74" rx="18" fill="#111317" stroke="#4c5361" stroke-width="2"/>
        <rect x="468" y="44" width="88" height="44" rx="8" fill="#07080a" stroke="#2f343e" stroke-width="1.5"/>
        <!-- Right grip -->
        <path d="M 756 90 L 922 90 Q 952 90 952 126 L 952 468 Q 952 504 912 504 L 756 504 Z" fill="url(#${prefix}-grip)" stroke="#2b303a" stroke-width="1.5"/>
      `;
    case 'fx-cinema-cage':
      return `
        <rect x="76" y="48" width="872" height="454" rx="18" fill="url(#${prefix}-body)" stroke="#3f4552" stroke-width="2.5"/>
        <!-- Rear tally & vent strip -->
        <rect x="488" y="54" width="48" height="8" rx="4" fill="#c62828" opacity="0.85"/>
        <g stroke="#0b0d10" stroke-width="4" stroke-linecap="round">
          <line x1="120" y1="78" x2="210" y2="78"/>
          <line x1="120" y1="90" x2="210" y2="90"/>
        </g>
        <path d="M 760 66 L 924 66 Q 948 66 948 96 L 948 476 Q 948 502 918 502 L 760 502 Z" fill="url(#${prefix}-grip)" stroke="#2b303a" stroke-width="1.5"/>
      `;
    case 'zv-compact':
    default:
      return `
        <rect x="88" y="58" width="848" height="436" rx="28" fill="url(#${prefix}-body)" stroke="#393f4b" stroke-width="2.5"/>
        <path d="M 744 82 L 908 82 Q 936 82 936 112 L 936 462 Q 936 494 902 494 L 744 494 Z" fill="url(#${prefix}-grip)" stroke="#2b303a" stroke-width="1.5"/>
      `;
  }
}

export function renderTopSvg(bodySpec = {}) {
  const silhouette = normalizeSilhouette(bodySpec.silhouette);
  const prefix = `top-${silhouette}`;
  const controls = Array.isArray(bodySpec.top_controls)
    ? bodySpec.top_controls
    : (Array.isArray(bodySpec.controls) ? bodySpec.controls.filter((c) => c.stage === 'top') : []);
  const modelLabel = escXml(bodySpec.badge || bodySpec.name || silhouette.toUpperCase());

  const controlsSvg = controls.map((c) => renderControlSvg(c, TOP_W, TOP_H, prefix)).join('\n');

  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${TOP_W} ${TOP_H}" width="${TOP_W}" height="${TOP_H}" class="camera-svg camera-svg-top" data-silhouette="${escXml(silhouette)}" aria-hidden="true">
  ${sharedDefs(prefix)}
  <rect width="${TOP_W}" height="${TOP_H}" fill="#000000"/>
  ${topBodyGeometry(silhouette, prefix)}
  <text x="196" y="424" fill="#8b93a3" font-size="14" font-family="system-ui, sans-serif" font-weight="700" letter-spacing="1.2">${modelLabel}</text>
  ${controlsSvg}
</svg>`;
}

export function renderRearSvg(bodySpec = {}) {
  const silhouette = normalizeSilhouette(bodySpec.silhouette);
  const prefix = `rear-${silhouette}`;
  const controls = Array.isArray(bodySpec.rear_controls)
    ? bodySpec.rear_controls
    : (Array.isArray(bodySpec.controls) ? bodySpec.controls.filter((c) => c.stage === 'rear') : []);

  const lcd = bodySpec.lcd || { left: 17.97, top: 19.89, width: 48.73, height: 69.24 };
  const lcdPx = rectToPx(lcd, REAR_W, REAR_H);
  const controlsSvg = controls.map((c) => renderControlSvg(c, REAR_W, REAR_H, prefix)).join('\n');

  return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${REAR_W} ${REAR_H}" width="${REAR_W}" height="${REAR_H}" class="camera-svg camera-svg-rear" data-silhouette="${escXml(silhouette)}" aria-hidden="true">
  ${sharedDefs(prefix)}
  <rect width="${REAR_W}" height="${REAR_H}" fill="#000000"/>
  ${rearBodyGeometry(silhouette, prefix)}
  <!-- LCD Bezel -->
  <rect x="${(lcdPx.x - 10).toFixed(1)}" y="${(lcdPx.y - 10).toFixed(1)}" width="${(lcdPx.w + 20).toFixed(1)}" height="${(lcdPx.h + 20).toFixed(1)}" rx="10" fill="#0d0e11" stroke="#353a45" stroke-width="2"/>
  ${controlsSvg}
</svg>`;
}

export function renderCameraSvgs(bodySpec = {}) {
  return {
    topSvg: renderTopSvg(bodySpec),
    rearSvg: renderRearSvg(bodySpec),
  };
}
