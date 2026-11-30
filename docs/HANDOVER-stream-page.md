# Handover: Stream page for Minimal Streamer

Written 2026-11-30. Start a new session here to build this.

## State

Designed, not started. Nothing is built, no branch exists, and no plan is written yet.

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
