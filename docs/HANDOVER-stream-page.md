# Handover: Stream page for Minimal Streamer

Written 2026-11-30. Start a new session here to build this.

## State

**Built and merged to `main` (2026-11-30, fast-forward, no PR), not yet tried on the device.** Plan: `docs/superpowers/plans/2026-11-30-stream-page.md` (Tasks 0–7 done; Task 8 needs the device, Task 9 is close-out).

- `pio run` builds with the same 16 warnings as `main`; flash 1,238,045 → 1,241,677 B, RAM unchanged.
- The built-in default had drifted from `data/pages.json` (commit `f1b6a20`); it was resynced from the file, and `tools/sync_default_pages.py` now keeps them equal. Side effect: the built-in Claude page's `123` key sends `1`–`4` plus Enter, as `data/pages.json` already did.
- `/pages.json` load cap raised from 8 KB to 16 KB (the pretty-printed default is ~7 KB).
- `tools/editor-test` (headless Chrome against a fake API) passes 17/17: spec checks 2 and 3 and the editor half of 4.
- Still to do on the device: checks 1 (flash `uploadfs` after exporting the owner's pages), 4 (OLED), 5–6 (keystrokes, needs BLE), 7, 8. Wokwi was considered and dropped: no BLE, and without a BLE link the keypad ignores everything except the pairing buttons.

## Update 2026-11-30: CLIP key on slot C (branch `stream-clip-key`, not merged)

Slot C, blank (`none`) until now, is `{ "icon": "bookmark", "action": "key", "key": "K", "mods": ["GUI", "ALT", "SHIFT"] }`: Cmd+Option+Shift+K, the "save clip" shortcut Minimal Streamer is getting (spec: `~/dejavu/minimal-streamer/docs/superpowers/specs/2026-11-30-clip-that-design.md`, Part 2; the shortcut string is a contract with that repo). Changed: `data/pages.json`, `DEFAULT_PAGES_JSON` (via `tools/sync_default_pages.py --write`, now in sync), the stream-page design spec, and `tools/editor-test`.

- `pio run`: same 16 warnings as before; flash 1,241,677 → 1,241,805 B (default JSON grew), RAM unchanged.
- `tools/editor-test` passes 18/18. The Stream page no longer has a `none` slot, so the `none` checks (blank slot, save, serialise) moved to a fixture: a sixth "Blank" page added in `test.js`. A new check pins slot C to key K, GUI+ALT+SHIFT, bookmark.
- Still to do on the device: slot C shows the bookmark icon on the OLED, and pressing it sends Cmd+Opt+Shift+K (check in a key-event tester; the streamer's clip shortcut is needed for the real effect).
- Getting it onto the owner's device: flashing firmware does not change the device's `/pages.json`. Edit slot C in the on-device editor (`http://ggkp.local`), or run `pio run -t uploadfs`, which overwrites all of the owner's pages (export them first). Nothing was uploaded to any device in this change.

Original state before the build: designed, not started.

The design is `docs/superpowers/specs/2026-11-30-stream-page-design.md`. Its owner approved it in conversation on 2026-11-30.

## Why it exists

It is the second half of "GGKP as a stream deck for Minimal Streamer", idea 1 in `~/dejavu/CLAUDE.md`. These decisions were made while designing it:

- **Keystrokes over Bluetooth only.** The owner turned down showing stream status on the OLED, so no Wi-Fi, polling or status protocol.
- **No monorepo or shared package with the streamer.** It is Rust; this is C++. They share only six shortcut strings.
- **Separate keys for each direction** (Mute and Unmute, Hide and Show camera), because the keypad cannot show the state.
- **A `none` action for blank keys**, rather than filling them with invented bindings.
- **All 26 letters** in the key table, not just the six this page needs.

## Read first

1. `CLAUDE.md`: the architecture. The parts that change are `PagesConfig.cpp` (the lookup tables, the slot parser's icon-or-label rule, the serializer, the symbols list, the built-in default JSON), `data/pages.json` and `data/editor.html`.
2. The design above.
3. `docs/superpowers/specs/2026-05-10-claude-control-page-design.md` and commit `b1149d5`: the last time a page was added to the defaults, and how.

## Next steps

1. Write the implementation plan to `docs/superpowers/plans/2026-11-30-stream-page.md` (the superpowers `writing-plans` skill), from the design.
2. Branch `stream-page` off `main`.
3. Build it. `pio run` must build. There are no unit tests in this project.
4. The checks in the design's "Testing" need the device. Steps 1 to 5, 7 and 8 do not need the streamer. Step 6 needs Minimal Streamer with its new shortcuts.
5. Add the page to the owner's device through the on-device editor. The new `editor.html` itself only reaches the device through `uploadfs`, which also replaces `/pages.json`: export the pages from the editor first, ask the owner before running it, then import them and add the Stream page.

## Traps

- Every new icon needs an SVG in `editor.html`'s `ICONS` map as well as an `iconTable` entry, or the editor shows a blank.
- `DEFAULT_PAGES_JSON` and `data/pages.json` must be byte-for-byte the same.
- `/pages.json` on the device is not replaced by flashing firmware. It is replaced by `uploadfs`.

## The other half

Minimal Streamer's four new shortcuts (Mute, Unmute, Hide camera, Show camera) are designed in `~/dejavu/minimal-streamer/docs/superpowers/specs/2026-11-30-stream-controls-design.md`, with a handover at `docs/HANDOVER-stream-controls.md` there. Start and Stop already exist in the streamer and work today. The shortcut table in this design and in that one is the contract. Change both or neither.
