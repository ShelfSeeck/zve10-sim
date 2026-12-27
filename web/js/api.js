export const $ = (sel, root = document) => root.querySelector(sel);
export const $$ = (sel, root = document) => [...root.querySelectorAll(sel)];

export function updatePressedGroup(selector, predicate) {
  for (const btn of $$(selector)) {
    btn.setAttribute('aria-pressed', predicate(btn) ? 'true' : 'false');
  }
}

export function showToast(toastRegion, msg) {
  if (!toastRegion) return;
  const node = document.createElement('div');
  node.className = 'toast';
  node.textContent = msg;
  toastRegion.appendChild(node);
  setTimeout(() => node.remove(), 2200);
}

async function extractHttpError(res) {
  let detail = '';
  try {
    const body = await res.json();
    if (body && typeof body.error === 'string' && body.error) {
      detail = body.error;
    }
  } catch {
    // Ignore non-JSON error responses
  }
  return new Error(detail || `HTTP ${res.status}`);
}

export async function apiPost(url, payload = {}) {
  try {
    const res = await fetch(url, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(payload),
    });
    if (!res.ok) throw await extractHttpError(res);
    return await res.json();
  } catch (err) {
    console.warn(`POST ${url} failed:`, err);
    return { ok: false, error: err?.message || String(err) };
  }
}

export async function apiGet(url) {
  const res = await fetch(url, { cache: 'no-store' });
  if (!res.ok) throw await extractHttpError(res);
  return res.json();
}
