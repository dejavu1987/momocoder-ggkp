# Claude Control Page — Design

Date: 2026-05-10
Status: draft

## Goal

Add a user page dedicated to controlling Claude Code in auto mode. The
device fires BLE HID input at the host (macOS) running Claude Code, so
the page is just a curated set of bindings — but auto-mode control
needs three primitives the firmware doesn't have today:

1. **Modifier keys** — Shift+Tab to cycle Plan / Auto modes, etc.
2. **Multi-character typing** — one-press macros for slash commands
   like `/clear`, `/compact`.
3. **Alphanumeric labels on slots** — render "1"/"2"/"3" on a tile
   instead of a bitmap icon, so permission-prompt digits are obvious.

The work is staged: the three primitives land first, then a default
"Claude" user page is added to `DEFAULT_PAGES_JSON` / `data/pages.json`
that exercises them.

## Scope

In:
- `key` action gains an optional `mods` array (Shift / Ctrl / Alt /
  GUI). Existing single-key bindings keep working unchanged.
- New `type_string` action with a per-slot `entries: [{label,text}]`
  list. Pressing the slot opens a `ListPicker` over the icon grid; `OK`
  types the chosen text via the BLECombo Print API and returns to the
  grid.
- New optional slot-level `label` field (1..3 chars) that renders text
  in place of the icon glyph, using a fitting U8g2 text font.
- `keyTable` extended with the keys auto-mode control needs: `ENTER`,
  `TAB`, `UP_ARROW`, `DOWN_ARROW`, `BACKSPACE`, `DELETE`, `SPACE`, and
  digits `0`..`9`.
- New default user page named `Claude` (`mouse_enabled: false`) added
  to the compiled defaults, exercising the three primitives.
- Editor (`data/editor.html`) gains form widgets for `mods`,
  `type_string.entries`, and icon-or-label toggle.
- Schema version bumped to **3**. v2 docs continue to load via the
  existing migration arm.

Out:
- Inter-key macros with arbitrary scancodes / modifiers (a `type_string`
  emits raw printable bytes plus `\n` only — no `<Shift+F2>` mid-string).
- Variable inter-key timing per entry. A single fixed 5 ms delay is
  used; revisited only if smoke tests show drops.
- Status awareness (the device cannot detect what mode Claude is in;
  Shift+Tab is unconditional).
- Mouse-related primitives. Claude page does not enable the air mouse.
- New system page. Claude is a user page — see Approach C rejection
  below.

## Why Approach A (data-driven extensions)

The three primitives are useful well beyond the Claude page —
modifier-tagged keys and macro snippets unlock richer custom user pages
for any workflow. Folding them into the existing user-page model keeps
the system page set focused on device machinery (Editor / Wifi / BLE /
Settings) rather than user-facing curated content. The Claude page is
just the first consumer.

A code-driven `Page::Claude` was considered (Approach C) and rejected:
it would duplicate JSON-driven wiring the user-page model already has,
can't be edited from `http://ggkp.local`, and reuses none of the
primitives across other pages.

## Schema v3

Bump `version` to 3 in `DEFAULT_PAGES_JSON` and accept it in
`parseAllToTmp`. The v3 parse arm is structurally identical to v2 plus
three optional fields (`mods`, `label`, `entries`). v1 and v2 arms stay
as-is for migration.

Why bump rather than overlay the new fields on v2: ArduinoJson silently
ignores unknown JSON keys. A v3 file flashed to an old firmware would
"work" — modifiers would be dropped, type_string slots would parse as
unknown-action errors mid-array, and partial pages would land. Bumping
the version forces old firmware to reject the document cleanly and
fall back to compiled defaults.

`pagesConfigSerialize` always emits v3 going forward.

## `key` action — modifiers

JSON shape:

```json
{"icon":"loop","action":"key","key":"TAB","mods":["SHIFT"]}
```

- `mods` is optional. Absent or `[]` → existing behavior, no
  modifiers.
- Accepted values: `SHIFT`, `CTRL`, `ALT`, `GUI` (macOS Cmd; HID
  terminology). Unknown names are rejected with the structured
  `errMsg`/`errAt` already used elsewhere.
- A new `modTable` in `PagesConfig.cpp` maps names to BLECombo
  modifier constants.
- `ActionParams` Key variant gains `uint8_t modMask`. The existing
  `keyPtr` field is unchanged.
- `executeAction(Key)` presses each modifier, presses the key, releases
  all. Exact BLECombo call sequence is confirmed at implementation time
  (current candidate: `bleCombo.press(MOD); bleCombo.press(KEY);
  bleCombo.releaseAll()`).
- Serializer emits `mods` only when `modMask != 0`, to keep v2-style
  bindings byte-identical when round-tripped.

## `type_string` action + list-picker

JSON shape:

```json
{
  "icon":"tag",
  "action":"type_string",
  "entries":[
    {"label":"clear",   "text":"/clear\n"},
    {"label":"compact", "text":"/compact\n"},
    {"label":"model",   "text":"/model\n"}
  ]
}
```

Constraints:
- `entries` length: 1..8.
- `label` per entry: 1..15 chars. Used only in the picker rows.
- `text` per entry: 1..63 chars. Only `\n` is recognized as an escape —
  emitted as `KEY_RETURN`. All other bytes are typed as-is via the
  BLECombo Print API (`bleCombo.print(...)` or per-byte
  `bleCombo.write(...)` if Print is missing the modifier handling we
  need).

Runtime storage: a new `TypeStringEntry` struct (`char label[16]; char
text[64]`, 80 B), held inline in `ActionParams::TypeString { uint8_t
count; TypeStringEntry entries[8]; }`. Because `ActionParams` is a
union, every `Binding` grows to the size of the largest variant —
~640 B regardless of which action it holds. With 9 slots per page × 8
user pages × 640 B that's ~46 KB of binding storage worst-case, still
modest against the ESP32-S3's ~320 KB usable app RAM. If budget
pressure shows up later we can swap to a side table — for now inline
keeps `executeAction` allocation-free and avoids ownership tracking
across `pagesConfigApply` hot-reload.

Picker integration:
- New singleton module `TypeStringPicker` (`src/TypeStringPicker.{h,cpp}`)
  holding: pointer to active entries, count, current selection, and an
  `active` flag. Owns a `ListPickerView` populated from the entries on
  open.
- Pressing a `type_string`-bound slot calls
  `typeStringPickerOpen(entries, count)`; the next render call sees
  `active = true` and the OLED switches to picker layout via the
  existing `currentListPickerView()` arm in `Pages.cpp`.
- `currentListPickerView()` gains a precedence check: if
  `typeStringPickerActive()`, return its view; else fall through to the
  current per-page switch (Wifi / BLE).
- `Keypad.cpp` dispatch gains a pre-check: if
  `typeStringPickerActive()`, route slot/LT/RT/OK actions into the
  picker via the existing `ListPickerSlot/Left/Right/Confirm` dispatch
  instead of looking up the binding table. UP/DN still call `NavPrev` /
  `NavNext`, which trigger a `typeStringPickerClose()` hook so the
  picker tears down on page change.
- Long-press A cancels the picker without firing — mirrors the
  long-press-A cancel path in `WifiSetup`. Polled inside the existing
  main-loop tick.
- `OK` on a row: types the entry's `text` then closes the picker and
  returns to the icon grid. Single-fire (Approach A; B was rejected
  for being a different mental model — see brainstorm transcript).
- Inter-key delay: 5 ms `delay()` between characters. If hardware
  smoke testing shows dropped characters, raise to 8–10 ms.

DisplayState integration: a new `pickerActive` bool plus a small digest
(selection index + a hash of the entry label list) added to
`DisplayState` so the OLED repaints on open/close and on selection
change. The existing `bindingsRevision` field handles edits to the
underlying entries.

## Slot `label` — text instead of icon

JSON shape:

```json
{"label":"1","action":"key","key":"1"}
```

- `label` is optional, 1..3 chars. When present, `icon` is optional.
- Stored as fixed `char label[4]` in `Binding`, null-terminated.
- `Display.cpp` slot render: if `label[0] != 0`, draw the label
  centered in the slot rect using `u8g2_font_helvB14_tn` (or whichever
  bold proportional font fits the 18×16 cell — confirmed during
  implementation). Otherwise the existing icon glyph path runs.
- Picker rows are unaffected — they always use the row text font.
- Serializer emits `label` only when non-empty, to keep round-trip
  diffs minimal.

The font switch only affects slots with `label` set; the icon path
keeps using `open_iconic_all_2x`.

## Default Claude page

Added as the 4th entry in both `data/pages.json` and the compiled-in
`DEFAULT_PAGES_JSON`. `name: "Claude"`, `mouse_enabled: false`. Slot
layout (row-major A/UP/B / LT/OK/RT / C/DN/D):

| Slot | Button | Action                                   | Purpose                                |
|------|--------|------------------------------------------|----------------------------------------|
| 0    | A      | `key` ESC                                | Interrupt Claude                       |
| 1    | UP     | `nav_prev`                               | Page nav                               |
| 2    | B      | `key` ENTER                              | Submit message                         |
| 3    | LT     | `key` TAB, mods `["SHIFT"]`              | Cycle Plan / Auto modes                |
| 4    | OK     | `type_string` (slash commands)           | `/clear`, `/compact`, `/model`, `/resume`, `/undo`, `/agents` |
| 5    | RT     | `key` UP_ARROW                           | History                                |
| 6    | C      | `type_string` (quick replies)            | `yes`, `no`, `continue`, `proceed`, `try a different approach` |
| 7    | DN     | `nav_next`                               | Page nav                               |
| 8    | D      | `type_string` (permission digits)        | `1`, `2`, `3` — slot itself rendered with `label: "123"`; entries are `{label:"1",text:"1"}` etc. |

Icons reuse existing entries from `iconTable` where they fit
(`circle_x` for ESC, `circle_check` for ENTER, `arrow_top` / `loop` /
`tag` etc.). One or two new icons may be added if no existing glyph
fits a slot — confirmed during implementation (additions go in
`iconTable` + the editor's `ICONS` map together, per existing
conventions).

The permission-digit slot (slot 8) is a `type_string` with three short
entries; each entry's `text` is the single digit (e.g. `"1"`). No
trailing newline — Claude's permission UI accepts the digit alone. This
deliberately uses `type_string` rather than three separate `key`
bindings: the user wanted to be able to swap which option fires without
re-binding the slot.

## Editor changes (`data/editor.html`)

Three additions, each scoped to the action-params form panel:

1. **`mods` checkbox row** for the `key` action. Four checkboxes
   (Shift / Ctrl / Alt / GUI) below the existing key dropdown. The
   symbols endpoint (`/api/symbols`) returns the modifier names so the
   labels stay in sync with the firmware.
2. **`type_string.entries` editor**: dynamic add/remove list of rows,
   each row holding a label input (≤15) and a text input (≤63). Min 1
   row, max 8. Validation matches the firmware parser. A small "type a
   `\n` to send Enter" hint sits next to the text input.
3. **Icon-or-Label toggle**: a segmented control on every slot panel
   that switches the right-hand control between the existing icon
   dropdown and a 3-char text input. The JSON emits whichever side is
   active; selecting Label clears `icon`, selecting Icon clears
   `label`. (Internal: editor state holds both, but the serialized
   payload includes only the active field.)

`/api/symbols` gains a `mods` array (the new `modTable`) alongside
existing actions/keys/media/mouse_buttons/icons.

No new endpoint shapes — `PUT /api/pages`, `GET /api/pages`, and
`POST /api/reset` remain identical in URL and response contract.

## Migration & rollback

- `parseAllToTmp` gets a `version == 3` arm next to the existing v2
  arm. Most of the v2 logic is reused — the v3 arm differs only in
  accepting `mods`, `label`, and `type_string` entries. Refactor: pull
  the shared per-page parse into a helper used by both arms.
- v2 docs continue to load with all new fields at defaults
  (`modMask=0`, no `label`, no `entries`).
- First boot with new firmware: existing FS holds a v2 doc (or no doc).
  The v2 doc loads; the user sees their existing pages plus
  no Claude page. To get the Claude default, the user runs `POST
  /api/reset` from the editor, which rewrites the compiled v3 default.
  An alternative — auto-rewriting defaults on a version bump — is
  rejected because it would wipe user edits.
- Cloud-backup snapshots from before this change are v2 and continue
  to restore via the v2 arm; new snapshots are v3.
- `pagesConfigSerialize` always emits v3, including for slots that
  happen to use only v2-era fields.

## Files touched

Firmware:
- `src/globals.h` — `Binding` adds `char label[4]`. `ActionParams::Key`
  adds `uint8_t modMask`. New `ActionKind::TypeString`. New
  `TypeStringEntry` + `ActionParams::TypeString { count; entries[8] }`
  variant. New `DisplayState` fields: `pickerActive`, picker selection,
  picker entry-list digest.
- `src/PagesConfig.{h,cpp}` — v3 parse arm; `modTable`; expanded
  `keyTable`; `type_string` parse/serialize; `label` parse/serialize;
  `pagesConfigSymbolsJson` returns `mods`.
- `src/Pages.{h,cpp}` — `executeAction(Key)` honors `modMask`;
  `executeAction(TypeString)` opens the picker; `executeAction` arms
  for `ListPickerSlot/Left/Right/Confirm` route via the precedence-aware
  `currentListPickerView()`; `editorPageOnLeave()`-equivalent cleanup
  on page nav.
- `src/TypeStringPicker.{h,cpp}` (new) — singleton picker module:
  `typeStringPickerOpen`, `typeStringPickerClose`,
  `typeStringPickerActive`, `typeStringPickerOnConfirm`, internal
  `ListPickerView` instance, items array.
- `src/Keypad.cpp` — pre-dispatch check for
  `typeStringPickerActive()`; route into picker before binding lookup.
- `src/Display.cpp` — label-vs-icon branch in slot render; font
  selection for digit/text labels.
- `src/main.cpp` — long-press-A cancel hook for the picker;
  `anyModeActive()` extended to suppress OLED idle / deep sleep while
  the picker is up (debatable — leaning toward "don't suppress, picker
  is short-lived"; called out for confirmation in implementation).

Data + editor:
- `data/pages.json` — `version: 3`, Claude page added as 4th entry.
- `src/PagesConfig.cpp::DEFAULT_PAGES_JSON` — kept byte-identical to
  `data/pages.json`.
- `data/editor.html` — `mods` checkbox row, `type_string` entries
  editor, icon-or-label toggle, validation rules updated to match
  firmware constraints.

## Open implementation questions

These are deferred to writing-plans / first commit:

1. Exact BLECombo modifier-emit sequence — depends on the fork's API
   surface. Confirmed during implementation by reading
   `~/.platformio/lib/BLECombo*/src/`.
2. Whether `bleCombo.print(...)` correctly handles non-ASCII and
   shifted characters (e.g. `/` requires no shift; `?` does). For the
   in-scope macro set (`/clear`, `/compact`, etc., plus lowercase
   replies and digits), shifted characters don't appear — but the
   editor should validate against any byte the firmware can't emit
   reliably.
3. Whether to suppress OLED idle / deep-sleep while the picker is
   open. Current intent: don't suppress (picker is short-lived; the
   existing per-press input event resets the idle timer anyway).
4. Final icon choices for the slash-command / quick-reply slots.
5. Font choice for slot `label`: `u8g2_font_helvB14_tn` is the leading
   candidate; might fall back to a smaller font if the 18×16 cell is
   tight for 3-char labels like "NO" / "YES".
