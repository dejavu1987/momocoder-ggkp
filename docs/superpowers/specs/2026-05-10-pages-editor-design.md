# Pages Editor — Design

Date: 2026-05-10
Status: draft

## Goal

Let the user edit `/pages.json` through a phone- or laptop-friendly web GUI on
the same Wi-Fi as the device, without USB or `pio run -t uploadfs`. The editor
runs on the ESP32 itself and applies changes live.

## Scope

In: per-button edits (icon, action, action params) for the Mouse, Media, and
Remote pages; reset to compiled-in defaults; export and import the full
`pages.json` document. One device, one editor at a time, on the user's LAN.

Out (each its own future spec): dynamic page list (rename / reorder / add /
remove pages), companion-app discovery landing page, companion-app cloud
backup / sync, editing the firmware-curated symbol tables, WebSocket multi-tab
live updates, AP fallback when no STA is configured, HTTPS on the device.

## Architecture

### Editor as a page

Add `Page::Editor` between `Remote` and `Wifi`; bump `NUM_PAGES` to 7. Page
binding table:

| Slot | Button | Action            | Notes |
|------|--------|-------------------|-------|
| 1    | UP     | `NavPrev`         | If `Running`, also exits editor mode before navigating |
| 4    | OK     | `EditorToggle`    | New `ActionKind` — starts editor if Idle/Failed, stops if Running |
| 7    | DN     | `NavNext`         | If `Running`, also exits editor mode before navigating |
| 0,2,3,5,6,8 | A/B/LT/RT/C/D | no-op | Long-press A handled separately by `editorPageTick` (mirrors `WifiSetup`'s long-press cancel) |

Page-nav (UP/DN) and long-press A always exit cleanly: tear down the server,
stop mDNS, `wifiPowerOff()`, `cpuRestore`, then perform the nav. The
"exit-before-nav" wiring lives in the `Pages.cpp` page-leave hook, not in
the binding table.

### Editor mode state machine

```
Idle → Starting → Running → Stopping → Idle
                       ↑
            Failed ←───┘ (Wi-Fi assoc failed
                          or no active config)
```

Driven from `editorPageTick()` called every loop iteration. Phases:

- **Idle** — no Wi-Fi, no server. OLED shows "OK to start".
- **Starting** — `cpuBumpTo(240, "EDITOR")`, `WiFi.begin` with active
  `WifiConfig`, 8 s timeout. On success → Running; on timeout → Failed.
- **Running** — `MDNS.begin("ggkp")`, `WiFiServer` on port 80, accept loop
  polled from `editorPageTick`. OLED shows `ggkp.local` + IP.
- **Stopping** — `MDNS.end()`, server stop, `wifiPowerOff()`, `cpuRestore`,
  → Idle.
- **Failed** — terminal until next OK press; shows reason on OLED.

While `Running`: `OLED_IDLE_MS` and `IDLE_SLEEP_*_MS` timers in `main.cpp`
are suspended (extend the existing `WifiSetup`-active predicate to also gate
on editor-active).

### Module split

- `src/EditorPage.{h,cpp}` — page binding table, OLED rendering, mode state
  machine, exit handling. Owns the `EditorPhase` enum.
- `src/EditorServer.{h,cpp}` — `WiFiServer` lifecycle, request parsing, route
  dispatch, JSON response building. No knowledge of page state.
- `src/PagesConfig.{h,cpp}` — extended with two new public functions:
  - `void pagesConfigSerialize(String& out)` — current binding state →
    canonical JSON (round-trips with what `parseAll` accepts).
  - `bool pagesConfigApply(const char* json, size_t len, String& errMsg, String& errAt)` —
    parse, validate, hot-reload runtime arrays. Atomic.
- Existing `pagesConfigBegin()` is unchanged in behaviour.

## Data flow

### HTTP API

Plain HTTP on port 80. JSON UTF-8 bodies. No auth (LAN trust).

| Method | Path             | Body                | Response |
|--------|------------------|---------------------|----------|
| GET    | `/`              | —                   | `text/html` — `data/editor.html` |
| GET    | `/api/pages`     | —                   | `application/json` — current binding state |
| GET    | `/api/symbols`   | —                   | `application/json` — lookup tables (see below) |
| PUT    | `/api/pages`     | full pages.json     | `200 {"ok":true}` or `400 {"ok":false,"error":"…","at":"…"}` |
| POST   | `/api/reset`     | —                   | `200 {"ok":true}` (writes defaults, hot-reloads) |
| any    | other            | —                   | `404` |

`/api/symbols` shape:
```json
{
  "actions":       ["key", "media_key", "mouse_click", "toggle_scroll",
                    "toggle_drag", "nav_prev", "nav_next", "wifi_request"],
  "keys":          ["ESC", "LEFT_ARROW", "RIGHT_ARROW", "F"],
  "media":         ["PLAY_PAUSE", "VOLUME_UP", "VOLUME_DOWN"],
  "mouse_buttons": ["left", "right", "back", "forward"],
  "icons":         [{"name": "circle_x", "glyph": 65533}, ...]
}
```

The `icons.glyph` field is the U8g2 codepoint (informational; the UI ships
its own SVG copies of the 22 used icons).

`/api/symbols.actions` only lists JSON-pickable kinds. `EditorToggle`
(and the other compile-time-only kinds: `EnterPairing`, `ForgetBonds`,
`AdjustSens`, `AdjustDelay`, `CycleBrightness`, `ListPicker*`) are not
exposed — those drive page-specific machinery and aren't user-mappable.

### Request framing

- `Content-Length` required on `PUT`. Reject `> 8192` with `413`.
- Body read is bounded: read exactly `Content-Length` bytes into a `String`.
- 5 s per-request timeout — abandon connection on read stall.
- No chunked encoding. No keep-alive (each request closes).

### Validation contract

`pagesConfigApply` parses into local `tmp*` arrays first (existing
`parseAll` pattern). On any failure, runtime arrays are untouched and the
error is returned with `errMsg` (e.g., `unknown icon "foo"`) and `errAt`
(e.g., `pages.remote[3].icon`). On success, `tmp*` is `memcpy`'d into the
runtime arrays. The current `Serial.printf` logging in `resolveBinding` is
refactored to write into the out-params and tee to Serial.

The set of accepted symbols is the union of the lookup tables in
`PagesConfig.cpp`. The editor cannot extend it — only firmware can.

### Hot-reload safety

The HTTP server is polled from `loop()`. Keypad dispatch also runs in
`loop()`. They cannot interleave: when the server handler is executing,
the loop is inside it; `executeAction()` runs only when control has
returned to the loop top. **No mutex needed**.

The current `Action::Params::urlPart` is a `const char*` initialised by
`strdup` and leaked once at boot. To support hot-reload without tracking
allocations, change `urlPart` to `char[16]` (inline storage). Remote-page
URLs in `data/pages.json` are 1–5 chars today; 16 is comfortable. The
JSON `url` field is bounded at 15 chars in validation; longer values are
rejected via the standard validation error contract (`error: "url too
long"`, `at: pages.<page>[N].url`).

`DisplayState` (in `main.cpp`) gains a `bindingsRevision` counter, bumped
on each successful `pagesConfigApply`. `printPage()` repaints when it
changes, so the OLED reflects new icons after a save without requiring a
page change.

### File persistence

`POST /api/reset` and successful `PUT /api/pages` both rewrite
`/pages.json` via `LittleFS.open(path, "w")` (truncate-on-open). Atomic
within LittleFS — but a power loss mid-write can leave a truncated file.
On next boot, `loadFromFs` will reject the truncated file (`parseAll`
fails), `writeDefaultsToFs` runs, the device boots with defaults.
Acceptable.

## Editor UI

`data/editor.html` — single self-contained file (HTML + inline `<style>` +
inline `<script>`). No external assets, no build step. Target ~10–25 KB.
Phone-friendly responsive layout.

### Initial load

On `DOMContentLoaded`, fetch `/api/symbols` and `/api/pages` in parallel.
Render once both arrive. On either failing, show a top banner with the
error and a Retry button.

### Layout

```
┌──────────────────────────────────────┐
│  GGKP Pages Editor   [Reset to defaults]
├──────────────────────────────────────┤
│  Tabs:  [Mouse] [Media] [Remote]     │
├──────────────────────────────────────┤
│  3×3 grid mirroring physical layout  │
│   (click a slot to select)           │
│                                      │
│   ┌───┐ ┌───┐ ┌───┐                  │
│   │ A │ │UP │ │ B │                  │
│   └───┘ └───┘ └───┘                  │
│   ┌───┐ ┌───┐ ┌───┐                  │
│   │LT │ │OK │ │RT │                  │
│   └───┘ └───┘ └───┘                  │
│   ┌───┐ ┌───┐ ┌───┐                  │
│   │ C │ │DN │ │ D │                  │
│   └───┘ └───┘ └───┘                  │
│                                      │
│  Selected: LT                        │
│  ┌────────────────────────────────┐  │
│  │ Icon:   [▼ target]   (preview) │  │
│  │ Action: [▼ mouse_click]        │  │
│  │ Button: [▼ left]               │  │
│  │  ↑ params shown for the chosen │  │
│  │    action only                 │  │
│  └────────────────────────────────┘  │
├──────────────────────────────────────┤
│  [ Save ]   [ Export ]  [ Import ]   │
└──────────────────────────────────────┘
```

Each slot tile renders its current icon as inline SVG. The 22 SVGs are
duplicated into the HTML once, indexed by icon name. Active slot has a
visible highlight.

### Action → params field map

Driven by `/api/symbols`, but the param shape per action is hard-coded in
the UI:

| Action          | Field shown        | Source             |
|-----------------|--------------------|--------------------|
| `key`           | dropdown `key`     | `symbols.keys`     |
| `media_key`     | dropdown `media`   | `symbols.media`    |
| `mouse_click`   | dropdown `button`  | `symbols.mouse_buttons` |
| `wifi_request`  | text input `url` (max 15) | — |
| `toggle_scroll` | none               | — |
| `toggle_drag`   | none               | — |
| `nav_prev`      | none               | — |
| `nav_next`      | none               | — |

### Save / Export / Import / Reset

- **Save** — serialise the in-memory model to JSON, `PUT /api/pages`. On
  `200`: 2 s toast "Saved". On `400`: red banner with `error` + `at`,
  highlight the offending tile if `at` resolves to a slot.
- **Export** — `<a download="pages.json">` of the current model. Does
  not contact the device.
- **Import** — `<input type=file>` reads a local file; client-side
  parses; replaces the model in-memory; user still has to click Save to
  persist. Lets the user review before commit.
- **Reset** — confirm modal, `POST /api/reset`, refetch `/api/pages`.

### Validation

Client-side dropdowns prevent invalid actions / keys / etc. The server's
`pagesConfigApply` is still authoritative; on `400` the UI surfaces the
error inline. Client never blocks Save based purely on its own validation
— always lets the server have the final word.

## OLED display in editor mode

Four states, all rendered by `editorPageRender()` keyed off
`EditorPhase`. The renderer is called from the existing `printPage()`
dispatch and obeys the `DisplayState` cache.

```
Idle:                Starting:           Running:            Failed:
┌──────────────┐    ┌──────────────┐    ┌──────────────┐    ┌──────────────┐
│   EDITOR     │    │   EDITOR     │    │   EDITOR     │    │   EDITOR     │
│              │    │              │    │ ggkp.local   │    │              │
│ OK to start  │    │ Connecting…  │    │              │    │ No Wi-Fi cfg │
│              │    │              │    │ 192.168.1.42 │    │ (or: failed) │
│ A: long-press│    │              │    │ Long A: stop │    │              │
│    to exit   │    │              │    │              │    │              │
└──────────────┘    └──────────────┘    └──────────────┘    └──────────────┘
```

`DisplayState` extensions:
- `editorPhase` (Idle / Starting / Running / Failed)
- `editorIp` (IPAddress, only meaningful in Running)
- `bindingsRevision` (uint16_t, bumped on every `pagesConfigApply`)

Both feed `operator!=`. IP is captured at the Starting → Running edge so
the renderer is not polling.

LED behaviour is unchanged (existing `LedPulse` BLE-state heartbeat
stays).

## Failure modes

| Failure | Response |
|---------|----------|
| `LittleFS.begin()` fails at boot | Editor refuses to start; OLED shows `FS error` |
| No active Wi-Fi config | `Failed`, OLED shows `No Wi-Fi cfg` |
| Wi-Fi assoc timeout (8 s) | `Failed`, OLED shows `Wi-Fi failed`. OK retries. |
| `MDNS.begin` returns false | Server still runs; OLED shows IP only, no `ggkp.local`. Logged. |
| Malformed HTTP request | 5 s timeout drops connection. |
| `PUT /api/pages` body > 8192 | `413 Payload Too Large` |
| `PUT /api/pages` invalid JSON | `400` with `error` + `at`. Bindings untouched. |
| User exits mid-save | `Stopping` tears down with the connection. Save either completed before teardown (file written, hot-reloaded) or didn't (file untouched). No half-state because of `parseAll`'s atomic commit. |
| Power loss mid-write | Truncated file; next boot rewrites defaults via existing `loadFromFs` rejection path. |
| Concurrent client | Single-threaded loop serialises requests; not a real concern. |

## Testing

No unit-test framework on this device. Hardware smoke tests, in order of
risk:

1. Boot with the new firmware. Verify Mouse / Media / Remote dispatch
   still works (regression check on the `urlPart` → `char[16]` refactor).
2. Enter editor mode. Verify state transitions on OLED, IP shown, mDNS
   resolves from a Mac (`ping ggkp.local`).
3. Open `http://ggkp.local` from Safari and from a phone. Verify UI
   loads and `/api/symbols` + `/api/pages` populate.
4. Edit a binding (Mouse slot 0: `key:ESC` → `mouse_click:right`), save.
   Nav to Mouse, press A, verify right-click on macOS.
5. Hot-reload mid-session: edit, save, nav to Mouse, observe new icon,
   nav back to Editor, repeat.
6. Reset to defaults via the UI's confirm modal. Verify `/pages.json`
   matches `DEFAULT_PAGES_JSON` and OLED icons revert.
7. Validation rejection: `curl -X PUT --data '…"icon":"nonexistent"…'`,
   verify `400` with `error` + `at`, bindings unchanged.
8. Editor without BLE host connected — verify nothing weird (advertising
   continues, editor independent of HID state).
9. Long-press A exit and page-nav exit — both leave Wi-Fi off, CPU
   restored, no pending sockets.
10. Power-loss: `curl --limit-rate 100 -X PUT …`, pull power mid-write,
    reboot, verify boot succeeds with defaults.

Serial logs prefixed `[EDITOR]` / `[EDITOR-SRV]` for every state
transition and HTTP request, matching existing `[PAGECFG]` / `[WIFI]`
conventions.

## Library and partition impact

- New build deps: `ESPmDNS.h` (bundled with arduino-esp32, no
  `lib_deps` change). No new external libraries.
- Flash: `editor.html` adds ~10–25 KB to the LittleFS image. Inside the
  current `huge_app.csv` `spiffs` partition with room.
- Code: three new files (`EditorPage`, `EditorServer`, plus
  `PagesConfig` extensions). Estimated ~600–800 LOC total.

## Open follow-ups (each its own spec)

1. Dynamic pages — rename / reorder / add / remove user pages.
2. Companion-app `momoggkp.vercel.app/editor` discovery landing.
3. Companion-app cloud backup / sync (via Upstash, device-token auth).

## Appendix — pin / state interactions

- `cpuBumpTo` / `cpuRestore` paired across the lifetime of `Running`.
  Single bump in flight at a time (consistent with `HwUtil` invariants).
- `wifiPowerOff()` on Stopping (same as `WifiSetup` and `wifiRemoteFire`
  teardown).
- BLE / NimBLE is left untouched — radio coexistence is the same as
  during `wifiRemoteFire` and `WifiSetup`. HID continues to work over
  BLE while editor is running.
