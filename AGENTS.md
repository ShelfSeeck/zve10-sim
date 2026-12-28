# Repository Guidelines (`AGENTS.md`)

Authoritative engineering rules for contributors and coding agents working in this repository.

## 1. Framework Genericity & Zero Plugin Coupling

- Simulate only **generic Sony camera hardware and official firmware interfaces** across `simcore/`, `c-harness/`, `targets/`, and `web/`.
- **Never** merge third-party plugin private SHM protocols, magic numbers, plugin-specific UI badges/switches, or hardcoded plugin memory-patch signatures.
- External plugins are runtime black-box test subjects only (`--plugin`, `--sd-overlay`, `--fs-overlay`). When testing exposes a failure, supplement only missing generic Sony hardware/firmware interfaces — never add plugin-specific workarounds.

## 2. Architecture & Resource Isolation

- Keep a strict boundary between repository code and external loadable resources (`external/`, `work/models/<id>/`, `third_party/`).
- Reuse generation adapters (`Gen1` / `Gen2` / `Gen3`) and shared C, Python, and JS primitives; keep target packs (`targets/<id>/`) detachable and isolated.
- Fix deployment friction in code and `Makefile`s rather than documenting workarounds; keep developer test commands (`make test`, `make test-e2e`) out of end-user setup instructions.

## 3. Frontend Stability & Minimal UI Rules

- Preserve the minimal, flat, borderless, pure-black (`#000`) console aesthetic and zero-build native ES modules (`web/`).
- Read existing `web/` code and reuse `.flat-row`, `.flat-btn`, `.logs-drawer`, `web/js/hardware_controls.js`, and `web/js/body_renderer.js` primitives before editing.
- Do **not** redesign the page layout or add headers/cards above the camera body; keep optional controls inside collapsible drawers (hidden by default).

## 4. Commit & Git Hygiene Rules

- Use concise English Conventional Commits (`feat(scope):`, `fix(scope):`, `docs:`, `refactor:`, `chore:`).
- Keep commit history atomic, linear, and clean — squash or rewrite intermediate throwaway/fixup commits before landing.
- Never push to a remote unless explicitly requested; never commit firmware binaries, secrets, local machine paths, or private references.

## 5. Verification Standards

- Keep `make test` fast (<5s), deterministic, and immune to ambient `HTTP_PROXY` settings on loopback addresses.
- Verify UI, visual, and camera-stack changes with real browser before/after screenshots and zero JS or console errors.
