# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project

PlatformIO/Arduino firmware for the **Momocoder GGKP** — an ESP32-S3 BLE HID combo (keyboard + mouse) with a 3x3 keypad, MPU6050 IMU "air mouse", a 64x48 SSD1306 OLED, a Wi-Fi-remote page that fires HTTPS GETs at the companion app (`~/dejavu/momoggkp`, deployed at `momoggkp.vercel.app`), and an on-device web editor for `pages.json` (Wi-Fi STA + mDNS at `ggkp.local`). Single environment: `[env:esp32-s3]` on `esp32-s3-devkitc-1`, CPU pinned to 80 MHz (briefly bumped to 240 MHz via `cpuBumpTo()` for the Wi-Fi remote's TLS handshake, the captive-portal scan/validation, and the editor's STA + server lifetime), partition table `huge_app.csv`.

## Common commands

PlatformIO is required (CLI or VS Code extension). All commands run from the project root.

```bash
pio run                              # build for esp32-s3
pio run -t upload                    # build + flash over USB CDC
pio run -t upload -t monitor         # flash then open serial monitor
pio device monitor -b 115200         # serial monitor only
pio run -t clean                     # clean build artifacts
pio pkg install                      # install/refresh lib_deps
pio run -t buildfs                   # build LittleFS image from data/
pio run -t uploadfs                  # flash LittleFS image (push edits to /pages.json)
python3 -I tools/sync_default_pages.py   # check DEFAULT_PAGES_JSON == data/pages.json (--write to regenerate)
npm --prefix tools/editor-test install && npm --prefix tools/editor-test test   # headless editor.html test vs a fake API (needs Google Chrome)
```

The board exposes USB CDC (`ARDUINO_USB_CDC_ON_BOOT=1`); `Serial` prints over USB, no extra UART adapter.

## Architecture

The firmware is split into proper `.h`/`.cpp` pairs. `src/globals.h` is the shared declarations file — every `.cpp` includes it to see `extern` state and forward declarations.

Layout:

- `src/main.cpp` — `setup()` / `loop()`, BLE init, MPU6050 wake/sleep on page transitions, red-LED `LedPulse` state machine, and `printPage()` / `renderPage()` which paint the OLED with a `DisplayState`-keyed cache so the I²C bus only streams on real change.
- `src/Keypad.{h,cpp}` — pin map for the 9 buttons, the `IRAM_ATTR buttonInterrupt()` ISR (FALLING on every button), and `handleButtonPress(Page, btn)` which delegates to `findBinding(page, btn)` + `executeAction(action)` from `Pages.cpp`. Disconnected-state presses (BLE not yet linked) fall through to `handleButtonPressDisconnected()` which pairs with the Settings page's pairing controls.
- `src/Pages.{h,cpp}` — per-page `Binding[]` tables and the `ActionKind` enum (`Key`, `MediaKey`, `MouseClick`, `ToggleScroll`, `ToggleDrag`, `NavPrev`, `NavNext`, `AdjustSens`, `AdjustDelay`, `EnterPairing`, `ForgetBonds`, `WifiRequest`, `CycleBrightness`, `EditorToggle`, `ListPickerSlot/Left/Right/Confirm`). `None` is also user-mappable as the JSON action `none`: a blank slot that does nothing, and the only action that needs neither icon nor label. Tables are indexed by slot 0..8 in row-major order (A/UP/B / LT/OK/RT / C/DN/D), so `findBinding()` is an O(1) lookup via `slotForButton()`. `executeAction()` is the single dispatch point — every action lives in one switch; the `ListPicker*` arms route to whichever page hosts a picker via `currentListPickerView()` (today: `Page::Wifi`). The `NavPrev`/`NavNext` arms call `editorPageOnLeave()` first when leaving `Page::Editor` so the running HTTP server tears down before the page change. The user-page tables (`User0..User<MAX_USER_PAGES-1>`) are populated at boot from JSON via `PagesConfig`; Editor/Wifi/Settings tables are compile-time `static const`. `pageDefs[NUM_PAGES]` has all `MAX_USER_PAGES` user-slot entries pre-pointed at `userPages[i].slots`; only the first `numUserPages` are reachable through nav.
- `src/PagesConfig.{h,cpp}` — LittleFS-backed loader for the user-customisable page bindings. Reads `/pages.json` at boot, resolves string symbols (action / icon / key / media / mouse-button) against fixed lookup tables, and populates the runtime `userPages[MAX_USER_PAGES]` array (only the first `numUserPages` entries are populated; trailing entries stay zero-initialised) that `Pages.cpp::pageDefs[]` points at. On first boot (or after a parse rejection) the compiled-in default JSON is rewritten to FS so the user always has a valid file to edit. The parser is split into `parseAllToTmp` (validate) + `commit` (memcpy into runtime arrays + set `numUserPages`) so the editor's `pagesConfigApply` can validate and persist atomically without ever leaving the runtime arrays in a half-written state. Schema v2 accepts `1..MAX_USER_PAGES` user_pages; v1 migration still produces 3. Public API for the editor server: `pagesConfigSerialize` (current arrays → canonical JSON), `pagesConfigApply` (validate + persist + hot-reload, structured `errMsg`/`errAt` on rejection), `pagesConfigResetToDefaults`, `pagesConfigSymbolsJson` (firmware-curated dropdown source), and `pagesConfigBindingsRevision` (monotonic counter feeding `DisplayState` repaints after a save). `WifiRequest` URLs use a fixed `char[16]` inline buffer rather than `strdup` so hot-reload doesn't need allocation tracking. ArduinoJson 7 does the parse; LittleFS uses the `spiffs`-typed partition from `huge_app.csv` (no partition change needed). Only user pages are JSON-driven — Editor/Wifi/Settings stay code, since their button bindings drive page-specific machinery (editor toggle, list-picker dispatch, settings adjustment) that doesn't make sense to remap.
- `src/EditorPage.{h,cpp}` — state machine + OLED render for `Page::Editor`. `EditorPhase` (`Idle/Starting/Running/Stopping/Failed`); OK toggles Idle⇄Running through Starting/Stopping. Brings up Wi-Fi STA via `wifiConfigsGetActive()` (8 s timeout → `Failed`), `MDNS.begin("ggkp")`, and starts/stops `EditorServer`. `editorPageStop()` is the deferred path used by long-press A; `editorPageOnLeave()` is the synchronous path used by `NavPrev/NavNext` so the server is fully down before the page change completes. CPU bumped to 240 MHz for the lifetime of `Running`. Long-press A polled inside `editorPageTick()` (mirrors `WifiSetup`).
- `src/EditorServer.{h,cpp}` — hand-rolled HTTP/1.1 server on `WiFiServer` (port 80). Endpoints: `GET /` (streams `data/editor.html` from LittleFS in 512-byte chunks), `GET /api/pages` (`pagesConfigSerialize`), `GET /api/symbols` (`pagesConfigSymbolsJson`), `PUT /api/pages` (`pagesConfigApply` → 200/400 with `error`+`at` JSON), `POST /api/reset` (`pagesConfigResetToDefaults`), 404 elsewhere. Bounded body read (`Content-Length` required, max 8192 → 413), 5 s read timeout, no chunked encoding, no keep-alive. Polled from `editorPageTick()` while in `Running` — single-threaded same as keypad dispatch, so hot-reload doesn't need a mutex.
- `src/AirMouse.{h,cpp}` — MPU6050 I²C helpers (`i2cWrite`, `i2cWrite2`, `i2cRead`), the `mpuWake()` / `mpuSleep()` controls used by `loop()` on page transitions, and the `gyroX/Z` + `i2cData[14]` globals.
- `src/Display.{h,cpp}` — direct U8g2 driver for the EastRising 64x48 OLED via `U8G2_SSD1306_64X48_ER_F_HW_I2C`. The `_ER_` variant applies the 32-column RAM offset this panel needs (Adafruit_SSD1306 didn't, which produced half-noise output). `displaySetup(sda, scl)` calls `Wire.setPins(sda, scl)` immediately after `u8g2.begin()` because U8g2 internally calls `Wire.begin()` with default ESP32 pins (21/22), which would unhook the MPU6050. Also exposes `displaySetPowerSave(bool)` (no longer called by the firmware) and `displaySetBrightness(uint8_t)` / `displayCycleBrightness()` (Settings B cycles low/mid/high SSD1306 contrast). `displayBusWatch()` (called every `loop()`) probes the SSD1306 with a write-only address probe every 250 ms; after any I²C fault (a failed probe, or a failed MPU6050 read reported through `displayNoteBusFault()`) it waits for ~1 s of clean probes, then re-initialises the panel and resends the RAM frame. The shared bus on this board drops out intermittently and the SSD1306 comes back blank; do not add SSD1306 status *reads* to detect that (tried 2026-12-13, bus errors got worse).
- `src/WifiRemote.{h,cpp}` — connect-on-press HTTPS to `momoggkp.vercel.app`. `wifiRemoteFire(name)` runs the full associate → TLS → GET → teardown cycle (~1.2–1.6 s warm). Reads SSID/password/channel/BSSID from `wifiConfigsGetActive()` (NVS) per press; `WiFiClientSecure::setInsecure()` keeps SNI-correct routing without a CA bundle. Bumps CPU to 240 MHz only for the duration of the request via `HwUtil::cpuBumpTo/cpuRestore`.
- `src/HwUtil.{h,cpp}` — shared platform helpers used by both Wi-Fi paths: `cpuBumpTo(targetMhz, tag)` / `cpuRestore(tag)` (paired stateful CPU clock bump — single-threaded, only one bump in flight at a time, tag prefixes serial logs) and `wifiPowerOff()` (`WiFi.disconnect(true) + WiFi.mode(WIFI_OFF)` — kept Arduino-managed because raw `esp_wifi_*` shortcuts wedge the next associate with `NO_SHIELD`).
- `src/WifiConfigs.{h,cpp}` — per-location Wi-Fi credentials. NVS-backed slot storage (namespace `"wifi"`, one binary blob per slot via `Preferences::putBytes`). Public API: `wifiConfigsBegin/Count/Get/GetActive/AddOrUpdate/DeleteActive/SetActive`. Hard cap `WIFI_MAX_CONFIGS = 16` (UI-cosmetic).
- `src/Settings.{h,cpp}` — persisted user settings (NVS namespace `"settings"`): `mouseSensitivity`, `mouseMoveDelay`, OLED brightness. Owns the in-RAM definitions of `mouseSensitivity` / `mouseMoveDelay` (declared `extern` in `globals.h`). `settingsBegin()` runs in `setup()` *before* `displaySetup()` so the OLED comes up at the saved contrast; `displaySetup()` reads `settingsGetBrightness()` to seed `currentBrightness`. `settingsSave()` is called from `executeAction(AdjustSens|AdjustDelay)` (only when the value actually changed) and from `displayCycleBrightness()`.
- `src/ListPicker.{h,cpp}` — generic 4-row list-picker primitive used by the Wifi page (and reusable for any future "pick one of N" UI). Two-step `highlight → OK` model; `LT/RT` paginate; full-row inversion + active-dot marker; rows 11 px tall + 4 px footer for the page indicator.
- `src/WifiPage.{h,cpp}` — glue between `WifiConfigs` and `ListPicker`. Owns the picker view and items array; injects synthetic `+ Add new...` and `Delete current` rows; maps `OK` to `setActive` / `wifiSetupBegin()` / `wifiConfigsDeleteActive()` based on the confirmed item's `kind`.
- `src/WifiSetup.{h,cpp}` — captive-portal state machine (`Scanning/PickingSsid/WaitingForClient/WaitingForSubmit/Saving/Done/Failed`). Hand-rolled HTTP/1.1 server on `WiFiServer` (no `WebServer` dep). Long-press-A cancel polled inside `wifiSetupTick()`. Wi-Fi only powered on for the duration of the flow.
- `src/globals.h` — `enum class Page` (`User0..User<MAX_USER_PAGES-1>` = 0..7, `Editor` = 8, `Wifi` = 9, `Settings` = 10; `NUM_PAGES = MAX_USER_PAGES + NUM_SYSTEM_PAGES = 11` is the compile-time `pageDefs[]` size) with `++`/`--` overloads that consult the runtime `numUserPages` to skip the inactive user-page tail. Also declares `isUserPage(Page)`, `enum class ConnState`, and `extern` declarations for `bleCombo`, `mouseEnabled` / `scrollEnabled` / `dragEnabled` flags, `mouseSensitivity`, `mouseMoveDelay`, plus `enterPairingMode()` / `forgetAllBonds()`. BLE bonding is single-device-at-a-time — the active bond is whatever NimBLE last persisted; multi-host switching is out of scope.

`main.cpp` also does `#include <keyvals.cpp>` — that file ships inside the `BLECombo` library, vendored in `lib/BLECombo` (copied from `https://github.com/earthicko/ESP32-BLE-Combo.git` 0.2.2 and patched, see BLE pairing notes below).

### Runtime model

- All input is interrupt-driven: every button shares one ISR (`IRAM_ATTR` so it survives flash reads) that scans `digitalRead` and stores the GPIO number in `volatile int pressedButton`. `loop()` polls that flag, dispatches via `handleButtonPress(currentPage, pressedButton)` → `findBinding` → `executeAction`, debounces with `delay(DEBOUNCE_MS)`, and clears it.
- `currentPage` cycles `User0 → … → User<numUserPages-1> → Editor → Wifi → Settings → User0` via the UP/DN buttons; `++` and `--` on the enum class skip the inactive user-page tail. The active rotation length is `numUserPages + 3`. Air mouse runs while `Settings` is active OR while a user page with `mouseEnabled = true` in its `/pages.json` entry is active; otherwise the MPU6050 is asleep. BLE pairing escape hatches live on Settings (OK = re-pair, A = forget all bonds), with the same OK/A behaviour mirrored on the disconnected-state catch-all in `Keypad.cpp` so the user can recover from any page when the link drops. The Wifi page is a list-picker of saved configs (see Wi-Fi Remote section). The Editor page hosts the on-device pages.json editor (see On-device editor section).
- The MPU6050 is read each loop via `i2cRead(0x3B, …, 14)` only when `mouseEnabled`; gyro bytes at offsets 8–13 are scaled by `mouseSensitivity` (with a fixed +2.5× offset on X to cancel idle drift) and pushed through `bleCombo.mouseMove(z, x)`. `scrollEnabled` reroutes the same values to scroll-wheel deltas. `mouseMoveDelay` throttles the loop.
- There is no idle power saving: the OLED stays on and the device never deep-sleeps (both removed at the owner's request on 2026-12-13; the OLED wake was unreliable and every deep sleep dropped the BLE link). BTN_A is an ordinary key, not a wake source. The MPU6050 still sleeps on non-mouse pages and the CPU still idles at 80 MHz.
- BLE pairing notes (found 2026-12-13 against macOS, do not undo without re-testing): (1) `setup()` sets both key-distribution masks to `ENC | ID` via `NimBLEDevice::setSecurityInitKey/RespKey`. With the NimBLE default (device distributes nothing) macOS sends its identity-key messages the moment the link encrypts; NimBLE 1.4.1 rejects them if they arrive before it has processed the encryption event, answers "pairing failed", and never stores the bond, while the Mac reports success. Every later reconnect then fails on the Mac with status 706 (key missing) and the Mac's HID setup stalls so only some inputs work. Distributing our own identity key forces the host to wait for it first. (2) `lib/BLECombo` exposes ONE HID service whose report map carries keyboard (ID 1), media keys (ID 2) and mouse (ID 3); upstream created two full `NimBLEHIDDevice` instances (duplicate HID, Device Information and Battery services). After changing the HID layout the host must Forget and re-pair. (3) The MPU6050 read in `loop()` must never retry unbounded: a failed read skips the sample and backs off `MPU_RETRY_BACKOFF_MS`.
- Only the **red** LED (GPIO 45) is wired on this PCB — `B_PIN`/`G_PIN` are NC. Status is encoded entirely in red brightness/blink patterns (see `LedPulse` in `main.cpp`): dim 100/1900 ms heartbeat while reconnecting, bright 150/150 ms blink while discoverable, off when connected. OLED carries any other status.
- `printPage()` runs every loop iteration but only repaints when its `DisplayState` snapshot (page + scroll + drag + sensitivity + moveDelay + connState + per-mode digests + `editorPhase` + `bindingsRevision` + `banner`) changes — full-buffer streaming over I²C is ~10 ms otherwise. `bindingsRevision` is bumped by `pagesConfigApply` / `pagesConfigResetToDefaults` so the OLED repaints after a Save in the editor without requiring a page change. `banner` is set by `pageBannerShow()` (called from page nav on user pages) and clears by time — the rising and falling edges both invalidate the cache so the banner appears for ~1.4 s and then yields back to the icon grid.

### Wi-Fi remote + multi-config

The Remote page (`Page::Remote`) binds 7 buttons (`A`/`B`/`left`/`ok`/`right`/`C`/`D`) to HTTPS GETs at `https://momoggkp.vercel.app/buttonPress/{name}`. UP/DN remain page nav.

Credentials are **per-saved-config**, not per-build. `WifiConfig` slots are stored in NVS namespace `"wifi"` (one blob per slot via `Preferences::putBytes`); `wifiConfigsGetActive()` returns the current `(ssid, password, bssid, channel)` tuple, and `wifiRemoteFire()` reads it on every press. If no active config exists (first boot, or active deleted), the press logs `[WIFI] no active Wi-Fi config — go to Wifi page to add one` and returns without associating.

Adding a new config happens entirely on-device:

- The Wifi page (between Remote and Settings) is a list-picker of saved configs plus synthetic `+ Add new...` and `Delete current` rows. `A/B/C/D` highlight a row, `OK` confirms; `LT/RT` paginate; `UP/DN` page-nav.
- Confirming `+ Add new...` enters the captive-portal flow (`WifiSetup` state machine: `Scanning → PickingSsid → WaitingForClient → WaitingForSubmit → Saving → Done`). The device runs an open AP `GGKP-Setup` at `192.168.4.1` and serves a one-page form. Submitting validates the password by attempting a real STA association (8 s timeout) before persisting; on failure the slot is not saved and the OLED shows `Failed: wrong password`.
- Long-press `A` (>= 1 s) cancels any non-Idle setup state.
- While the AP is up (`WaitingForClient` / `WaitingForSubmit`), `B` toggles a full-screen QR overlay encoding `http://192.168.4.1` so the user can scan instead of typing. The QR is a static 21×21 bitmap embedded in `WifiSetup.cpp` (drawn 2× scaled inside a 48×48 white card for the quiet zone). Auto-cleared on every state transition, so any progress past WaitingForSubmit returns to the text screen.

Both Wi-Fi paths bump CPU to 240 MHz via `HwUtil::cpuBumpTo` — `wifiRemoteFire()` for the TLS handshake (RAII-shaped: bump on entry, single `cpuRestore` on exit), and `WifiSetup` across the scan and Saving validation transitions (manual pairing because the boost spans tick() calls). Teardown via `wifiPowerOff()` still logs `E (NNNN) wifi:timeout when WiFi un-init, type=4` cosmetically — bypassing wedges arduino-esp32's state machine, so we accept the warning.

`wifi_secrets.ini` keeps only `DEVICE_TOKEN` (the bearer auth for the vercel app). All other Wi-Fi build_flags were removed when multi-config landed — first flash boots with zero saved configs and the user adds their first network through the captive portal.

### On-device editor

The Editor page (`Page::Editor`, immediately after the user pages and before Wifi) hosts a phone- or laptop-friendly web GUI for editing the JSON-driven pages without USB. It supports renaming and reordering tabs, toggling per-page `mouse_enabled`, and adding/removing user pages within the `1..MAX_USER_PAGES` range. Press OK to start; the device associates with the active `WifiConfig`, brings up `MDNS.begin("ggkp")`, and serves a single-file editor UI from `/editor.html` on LittleFS at `http://ggkp.local`. Long-press A or page-nav (UP/DN) tear the server down cleanly. While `Running`, the CPU stays at 240 MHz.

Endpoints (plain HTTP, port 80, no auth — LAN trust):

- `GET /` → `editor.html`
- `GET /api/pages` → current bindings serialised by `pagesConfigSerialize`
- `GET /api/symbols` → firmware-curated lookup tables (icons / actions / keys / media / mouse-buttons) for UI dropdowns
- `PUT /api/pages` → `pagesConfigApply`: validate, persist verbatim to `/pages.json`, hot-reload (200 `{"ok":true}` or 400 `{"ok":false,"error":"…","at":"pages.<page>[N].<field>"}`)
- `POST /api/reset` → restore compiled-in defaults
- `POST /api/cloud/push` → push the current bindings as a new snapshot
- `POST /api/cloud/restore` → restore the latest cloud snapshot (back-compat shortcut)
- `GET /api/cloud/list` → snapshot list `[{ts, idx}]` for the picker
- `POST /api/cloud/restore-at` → body `{"idx": N}`, restore a specific snapshot

The editor UI (`data/editor.html`) is one self-contained file (~14 KB) — no build pipeline, no external assets. 27 inline SVGs match the curated `iconTable`. A 3×3 grid mirrors the device layout; selecting a slot opens an action-params form whose fields swap based on the chosen action. Save / Reset / Export (download JSON) / Import (load + review before save) live below the grid.

Hot-reload safety relies on the same `loop()` running both keypad dispatch and `editorServerTick` — they cannot interleave, so `pagesConfigApply` can `memcpy` into the runtime arrays mid-tick without locking. The atomic ordering inside `apply` is parse → FS write → commit → bump revision, so any failure leaves the runtime arrays untouched.

### Pin map (do not change without checking the PCB)

```
Keypad (INPUT_PULLUP, FALLING interrupt)   I²C (Wire)
+----+----+----+                            SDA = GPIO 2 (I2C_SDA)
|  6 |  8 | 18 |   A   UP  B                SCL = GPIO 1 (I2C_SCL)
+----+----+----+                            MPU6050 @ 0x68
|  5 | 15 | 17 |   LT  OK  RT               SSD1306 @ 0x3C
+----+----+----+
|  4 |  7 | 16 |   C   DN  D
+----+----+----+

RGB LED: B=GPIO3, R=GPIO45, G=GPIO47
```

## Library dependencies (pinned in `platformio.ini`)

`U8g2`, `NimBLE-Arduino` (pinned to 1.4.1; `lib/BLECombo` uses the 1.x API), and `ArduinoJson` (used by `PagesConfig` to parse `/pages.json`); `BLECombo` is vendored in `lib/BLECombo`, not a `lib_deps` entry. U8g2 drives the OLED directly — the Adafruit GFX/BusIO/SSD1306 stack and the U8g2_for_Adafruit_GFX bridge were dropped once nothing referenced them. `WiFi`, `WiFiClientSecure`, and `LittleFS` come bundled with the Arduino-ESP32 framework — no `lib_deps` entry needed.

## Editing tips specific to this codebase

- New shared state belongs in `globals.h` as an `extern`, defined once in the appropriate `.cpp` (`main.cpp` for top-level state; `Keypad.cpp` for keypad state; etc.).
- Per-page button behavior is data, not code: for *user pages* (`User0..User7`), edit on-device through the Editor page at `http://ggkp.local`, or fall back to `data/pages.json` + `pio run -t uploadfs` for bulk changes. The editor's `+ Add page` / per-tab delete buttons let the user vary the count (1..`MAX_USER_PAGES = 8`) without touching firmware. For the *system pages* (Editor/Wifi/Settings) edit the corresponding compile-time `Binding[]` table in `src/Pages.cpp`. Each table is exactly 9 entries indexed by slot 0..8 (A/UP/B / LT/OK/RT / C/DN/D), so the row position in the array IS the button — there is no `BTN_*` column. Adding a new *system* page means bumping `NUM_SYSTEM_PAGES` in `globals.h`, adding the enum value in `Page` after `Settings`, adding the table + `pageDefs[]` entry in `Pages.cpp`, and updating the `++`/`--` operators if the new page lives outside the current Editor→Settings system block.
- New action types or new keys/icons exposed to JSON pages need an entry in the corresponding lookup table in `PagesConfig.cpp` (`actionTable`, `keyTable` (exposes letters `A`–`Z`, sent lowercase so only an explicit `SHIFT` mod shifts), `mediaTable`, `mouseBtnTable`, `iconTable`) AND a matching SVG in the `ICONS` map at the top of `data/editor.html` (for `iconTable` additions). The tables are intentionally curated — only symbols that should be user-pickable belong there. The compiled-in `DEFAULT_PAGES_JSON` literal must stay byte-for-byte in sync with `data/pages.json` so first-boot writes the same content the user would see after `pio run -t uploadfs`: edit `data/pages.json`, then run `python3 -I tools/sync_default_pages.py --write` (with no argument it only checks). After editing `editor.html`, run `pio run -t buildfs && pio run -t uploadfs` to push it to the device.
- New action types (e.g., a new side effect) go in `enum class ActionKind` plus a `case` in `executeAction()` in `Pages.cpp`. The dispatcher is one switch — keep it that way.
- `printPage()`'s cache compares all of `DisplayState`. If you add new on-screen state, extend the struct + `operator!=` so the OLED actually refreshes.
- `Wire.setPins()` is in ESP32 Arduino core 2.0+. Older cores need `Wire.end(); Wire.begin(sda, scl);` instead in `Display.cpp`.
- A new "pick one of N" page should reuse `ListPicker` rather than rolling its own UI. Add an `enum *ItemKind` for synthetic rows (Add/Delete/etc.), build `ListPickerItem[]` with kind-tagged userIds, and dispatch from a single `onConfirm()` switch — `WifiPage.cpp` is the reference implementation. Expose the picker via a `pageGetView() -> ListPickerView*` accessor and add a `case Page::*` arm to `Pages.cpp::currentListPickerView()` so the slot/left/right actions route automatically.
- Moving the device to a new network used to require editing `wifi_secrets.ini` + `WIFI_BSSID[6]`; now it's done on-device through the Wifi page's `+ Add new...` captive-portal flow. `arp -an` and macOS Wireless Diagnostics are no longer relevant for the GGKP — the on-device scan picks the BSSID + channel directly.
