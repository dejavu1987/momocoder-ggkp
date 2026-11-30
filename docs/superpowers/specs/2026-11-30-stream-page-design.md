# Stream page: design

Date: 2026-11-30

## Goal

A user page that controls Minimal Streamer (`~/dejavu/minimal-streamer`) from the keypad: start and stop the stream, mute and unmute its sound, hide and show its camera. The keypad sends the streamer's global shortcuts as Bluetooth keystrokes. It gets nothing back and shows no stream status.

The streamer's side, four new shortcuts beside its existing two, is designed in that repository: `docs/superpowers/specs/2026-11-30-stream-controls-design.md`.

## Decisions

- **Keystrokes only.** No Wi-Fi, no status, no new connection. The owner chose this over a status display; Start and Stop then never depend on a network.
- **No new action type for the streamer.** The page is made of `key` bindings with modifiers, which the firmware already sends. What it lacks is a few names in its lookup tables.
- **Separate keys for each direction.** The keypad cannot show whether the stream is muted, so Mute always mutes and Unmute always unmutes; the same for the camera.
- **A `none` action for blank keys.** Every page needs nine bindings, so the firmware gained a `none` action rather than inventing bindings for unused keys. The Stream page first used it for slot C; C is now Clip, and no built-in page uses `none`, but the action stays available.

## Changes

### 1. Letters A to Z in the key table

`keyTable` in `src/PagesConfig.cpp` gains `"A"` to `"Z"`. Each maps to its lowercase ASCII character, stored the way `"F"` already is (`static const uint8_t KEY_F_LOWER = 'f';`), so that with no `SHIFT` in `mods` the key sends no shift. `"F"` keeps its entry.

*Why all 26:* the page needs S, X, M, U, H and C. The whole alphabet costs a few hundred bytes of flash, and makes any future shortcut a `pages.json` edit rather than a firmware change.

### 2. Five icons in the icon table

`iconTable` gains, from glyphs the font already has (`src/Icons.h`):

| Name | Glyph |
|---|---|
| `media_record` | `ICON_MEDIA_RECORD` (212) |
| `media_stop` | `ICON_MEDIA_STOP` (217) |
| `volume_off` | `ICON_VOLUME_OFF` (279) |
| `camera_slr` | `ICON_CAMERA_SLR` (108) |
| `ban` | `ICON_BAN` (87) |

`volume_high` is already there.

Each also needs a matching inline SVG in the `ICONS` map at the top of `data/editor.html`, so the editor can draw it (see "Editing tips" in `CLAUDE.md`). The editor then has 27 icons, not 22.

### 3. A `none` action

- `actionTable` gains `{"none", ActionKind::None}`. `ActionKind::None` exists already; the system pages use it for blank slots, and `executeAction` does nothing for it.
- A `none` slot needs no icon and no label. The rule "every slot needs either icon or label" applies to every other action. A `none` slot with an icon or label is accepted and shows them, but does nothing.
- `pagesConfigSerialize` writes a `none` slot as `{"action": "none"}`, plus `icon` or `label` if it has them.
- `pagesConfigSymbolsJson` lists `none` with the other actions, so the editor's dropdown offers it.
- `data/editor.html`: choosing `none` shows no action fields and does not require an icon or label before saving.
- The schema version stays 3: the change only adds names. A `pages.json` that uses the new names is rejected by older firmware. That matters only when restoring a cloud backup onto a device that has not been updated.

### 4. The Stream page

Added after the Claude page, in both `data/pages.json` and the built-in `DEFAULT_PAGES_JSON` in `PagesConfig.cpp`. The two must stay byte-for-byte the same (`CLAUDE.md`, "Editing tips"; commit `b1149d5` added the Claude page the same way). That makes five user pages of the eight allowed.

```
┌────────────────┬────────────┬────────────────┐
│ A  volume_off  │ UP  prev   │ B  volume_high │
│    Mute        │            │    Unmute      │
├────────────────┼────────────┼────────────────┤
│ LT ban         │ OK media_  │ RT camera_slr  │
│    Hide camera │    record  │    Show camera │
│                │    Start   │                │
├────────────────┼────────────┼────────────────┤
│ C  bookmark    │ DN  next   │ D  media_stop  │
│    Clip        │            │    Stop        │
└────────────────┴────────────┴────────────────┘
```

| Slot | Action | Key | Mods |
|---|---|---|---|
| A | `key` | `M` | `GUI`, `ALT`, `SHIFT` |
| UP | `nav_prev` | | |
| B | `key` | `U` | `GUI`, `ALT`, `SHIFT` |
| LT | `key` | `H` | `GUI`, `ALT`, `SHIFT` |
| OK | `key` | `S` | `GUI`, `ALT`, `SHIFT` |
| RT | `key` | `C` | `GUI`, `ALT`, `SHIFT` |
| C | `key` | `K` | `GUI`, `ALT`, `SHIFT` |
| DN | `nav_next` | | |
| D | `key` | `X` | `GUI`, `ALT`, `SHIFT` |

`mouse_enabled` is `false`.

*Why this layout:* Start is the big centre key. Stop is alone in a corner, with Clip on its left and Next above it, so moving between pages cannot end a stream. C (Clip, added 2026-11-30) is the corner opposite Stop, so a stray press saves a clip rather than ending the stream. Each pair of opposites is mirrored across the middle column. Navigation is on UP and DN, as on every page.

*Mac only:* `GUI` is Command. The streamer has only run on macOS; on Windows its shortcuts use Ctrl, so the page would need `CTRL` in place of `GUI`.

These shortcuts are a contract with the streamer's spec. Changing one means changing both. The table is now also shared with the clip-that spec (`~/dejavu/minimal-streamer/docs/superpowers/specs/2026-11-30-clip-that-design.md`), which adds Clip, `CommandOrControl+Alt+Shift+K`.

## Getting the page onto a device

Flashing new firmware does not touch the device's own `/pages.json`. The default only applies to a device that has none or has one that fails to parse. On the owner's device, add the page in the on-device editor (Editor page, `http://ggkp.local`). `pio run -t uploadfs` also works, but overwrites every edit made on the device.

## Testing

The project has no unit tests (`test/` holds only a README). By hand:

1. `pio run` builds with no new warnings. Note the flash use before and after. `data/pages.json` and `DEFAULT_PAGES_JSON` are identical (compare them with a script, not by eye). The changed `editor.html` reaches the device with `pio run -t buildfs && pio run -t uploadfs`, which also replaces the device's `/pages.json` (see "Getting the page onto a device"): export it from the editor first and import it afterwards.
2. On a device with the new firmware, the editor's dropdowns list `A` to `Z`, the five icons and `none`.
3. A page with a `none` slot and no icon or label saves. Every other action still asks for an icon or label.
4. The Stream page shows the right icons, including the bookmark on C.
5. With a text editor in front, each key (including C, Cmd+Option+Shift+K) types nothing but the right shortcut (check with macOS's keyboard viewer or a key-event tester). This can be done before the streamer has its new shortcuts.
6. With the new Minimal Streamer running and its window hidden: OK starts a stream, A and B mute and unmute, LT and RT hide and show the camera, D stops it, and C saves a clip once the streamer has the clip shortcut (see the clip-that spec).
7. A device with no `/pages.json` boots with five user pages, the Stream page last.
8. The existing pages behave as before.

## Documentation

`CLAUDE.md`: `ActionKind`'s list gains `None` as a JSON action, the editor's icon count (22) becomes 27, and the key table is noted as having A to Z.

## Not included

- Any stream status on the OLED or the LED.
- Wi-Fi or `momoggkp` changes. `momoggkp` stores `pages.json` backups as opaque text and needs nothing.
- A Windows variant of the page.
- Other letters' icons, digits with modifiers, function keys.
