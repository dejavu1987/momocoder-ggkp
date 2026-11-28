# BLE on the Momocoder GGKP

How the BLE HID combo is built, how pairing and reconnection work, and what
the firmware does (and doesn't do) at each step. Companion to `CLAUDE.md`;
this doc focuses only on the BLE layer.

## Stack

| Layer | Provider | Where it lives |
|---|---|---|
| Application HID | `BLECombo` (forked fork of ESP32-BLE-Combo) | `.pio/libdeps/esp32-s3/BLECombo/` |
| GATT / HID-over-GATT | NimBLE-Arduino | `lib_deps` |
| Controller / host | Arduino-ESP32 BLE stack on NimBLE | framework |

`BLECombo` is **two** HID devices in one GATT server: a keyboard HID
(`KEYBOARD_ID`, with output report for caps-lock LED state and a separate
media-keys input report) and a mouse HID (`MOUSE_ID`). Each gets its own
PnP record, vendor/product IDs, and HID info — they advertise as a single
peripheral but the host sees two HID instances. The keyboard side mimics
an Apple device (`vid=0x05ac`, `pid=0x820a`); the mouse side uses a
generic `vid=0xe502 / pid=0xa111`.

Single global: `BLECombo bleCombo("MomoCoderGGKP")` declared in `main.cpp`,
exposed via `extern BLECombo bleCombo;` in `globals.h`.

## Init sequence (`setup()` in `main.cpp`)

```
Serial.begin(115200)
pinMode/attachInterrupt for 9 buttons (FALLING, IRAM_ATTR ISR)
bleCombo.begin()
  NimBLEDevice::init("MomoCoderGGKP")
  create NimBLEServer, register `this` (BLECombo) as server callbacks
  build two NimBLEHIDDevice instances (mouse + keyboard)
  install HID report descriptors (hidReportDescriptorMouse/Keyboard)
  NimBLEDevice::setSecurityAuth(true, true, true)   ← library default
  startServices() on both HID instances
  advertising->setAppearance(GENERIC_HID)
  advertising->addServiceUUID(<mouse>); addServiceUUID(<keyboard>)
  advertising->setScanResponse(false)
  advertising->start()                              ← advertising live HERE
  hid->setBatteryLevel(_batteryLevel)
NimBLEDevice::setSecurityAuth(bond=true, mitm=false, sc=true)  ← our override
NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT)
Wire.begin(SDA, SCL); mpuWake(); wifiConfigsBegin(); pagesConfigBegin();
settingsBegin(); displaySetup(...)
```

The library starts advertising **before** we apply our security overrides.
In practice nothing connects in those microseconds, but it's incorrect —
see *Issues* below.

## Connection state machine

A single enum in `globals.h`:

```
ConnState : Booting | Connecting | Discoverable | Connected
```

`connState` is updated in two places:

- `updateConnState()` (called every `loop()`) polls `bleCombo.isConnected()`
  and steps the state machine.
- `transitionTo()` is the only setter; it also restarts advertising as a
  side-effect when entering `Connecting` or `Discoverable` (`adv->start()`
  is idempotent — guarded by `adv->isAdvertising()`).

Transitions:

```
Booting ──► Connecting    if NimBLEDevice::getNumBonds() > 0
        ──► Discoverable  otherwise

Connecting   ──► Connected    when bleCombo.isConnected() flips true
Discoverable ──► Connected    when bleCombo.isConnected() flips true
Connected    ──► Connecting   when bleCombo.isConnected() flips false
                              (transitionTo restarts advertising here)

User-driven (Settings page / disconnected catch-all):
  OK → enterPairingMode()  : disconnect peer, → Discoverable, restart adv
  A  → forgetAllBonds()    : disconnect peer + deleteAllBonds, → Discoverable
```

`Booting` is the initial enum value; on the very first `updateConnState()`
call after `setup()` returns, the device commits to `Connecting` (has
bonds) or `Discoverable` (no bonds). Splash from `displaySetup()` stays on
screen until that flip because `printPage()` no-ops while `connState ==
Booting`.

`isConnected()` is the single source of truth. `BLECombo`'s
`onConnect/onDisconnect` callbacks (in `BLEComboInternals.cpp`) just flip
a private `_connected` bool — they don't poke our state machine, drive
the LED, or kick re-advertising. We do all of that by polling.

## Pairing and bonding

| Parameter | Value | Reason |
|---|---|---|
| Bonding | `true` | persist keys in NVS so hosts auto-reconnect |
| MITM | `false` | keypad has no display / no keyboard input for passkey |
| SC (Secure Connections) | `true` | LE Secure Connections, ECDH-based |
| IO capability | `NO_INPUT_NO_OUTPUT` | forces "Just Works" pairing |

This is the standard "no-display HID" profile. macOS originally tried
to drive us through a passkey workflow because the library default left
IO cap at `DisplayOnly` — overriding to `NO_INPUT_NO_OUTPUT` after
`bleCombo.begin()` fixed it.

Bond storage is managed entirely by NimBLE-Arduino: writes hit NVS in a
NimBLE-owned namespace. Active bond count is `NimBLEDevice::getNumBonds()`;
nuke them all with `NimBLEDevice::deleteAllBonds()`. The firmware doesn't
track host identity beyond "is there at least one bond" — it's
single-host-at-a-time, whichever bond NimBLE last persisted is the active
peer.

## The two recovery escape hatches

Both live on `Page::Settings` and are mirrored on the disconnected-state
catch-all (`handleButtonPressDisconnected` in `Keypad.cpp`) so the user
can recover from any page when the link is down.

### `enterPairingMode()` — OK

```c++
disconnectActivePeer();          // up to DISCONNECT_TIMEOUT_MS (1 s) spin
transitionTo(Discoverable);      // restarts advertising
```

Does **not** delete bonds — that was the previous behaviour and it forced
macOS into a "Forget Device + re-pair every time" loop, because the host
kept its half of the bond while the ESP32 lost its half. Now this just
kicks the current peer off so a different host can complete pairing on
top of the existing bond set.

### `forgetAllBonds()` — A (BTN_A)

```c++
disconnectActivePeer();
NimBLEDevice::deleteAllBonds();  // wipe NVS records
transitionTo(Discoverable);
```

Destructive. Every previously-paired host has to "Forget Device" on its
side and pair again. Use only when the bond state is unrecoverable.

### Disconnect spin-wait

`disconnectActivePeer()` is the shared prologue:

```c++
auto *server = NimBLEDevice::getServer();
if (!server || server->getConnectedCount() == 0) return;
auto info = server->getPeerInfo(0);
server->disconnect(info.getConnHandle());
unsigned long deadline = millis() + DISCONNECT_TIMEOUT_MS;  // 1 s
while (server->getConnectedCount() > 0 && millis() < deadline) delay(20);
```

Anything that mutates bond state or restarts advertising goes through
this so the host doesn't try to keep a half-stale link. The 1 s timeout
is upper-bound — if disconnect never lands we proceed anyway.

## HID input pipeline

All emission goes through `bleCombo`. Every `mouseMove` / `sendReport`
path inside `BLECombo` is guarded by `isConnected()` — calling a HID
method while disconnected is a no-op, not a crash.

### Keys (`ActionKind::Key`)

`Pages.cpp::executeAction()`:

```c++
if (mm & 0x01) bleCombo.keyPress(KEY_LEFT_SHIFT);  // these stay pressed
if (mm & 0x02) bleCombo.keyPress(KEY_LEFT_CTRL);
if (mm & 0x04) bleCombo.keyPress(KEY_LEFT_ALT);
if (mm & 0x08) bleCombo.keyPress(KEY_LEFT_GUI);
if (mm == 0)   bleCombo.write(*a.p.key.keyPtr);    // tap (press+release)
else { bleCombo.keyPress(*a.p.key.keyPtr); bleCombo.keyReleaseAll(); }
```

`write()` does press-then-release in one call; `keyPress()` leaves the key
in the persistent 6-key HID report until `keyRelease()` or
`keyReleaseAll()` clears it. With modifiers we use `keyPress` for the key
itself so the modifier bits stay applied through the key event, then
`keyReleaseAll()` wipes the whole report. `pageDefs[Page::Settings]`
keypress for OK calls `enterPairingMode()` rather than emitting HID, so
the keyboard pressEnter case is for user pages only.

### Media keys (`ActionKind::MediaKey`)

Two-byte report on a separate input characteristic
(`_inputMediaKeys`). Same press/release semantics; `write()` taps.

### Mouse click (`ActionKind::MouseClick`)

`bleCombo.mouseClick(btn)` — internally a press / 7 ms delay / release,
each step is a `mouseMove(0,0,0,0)` notify with `_buttons` set. The 7 ms
internal delay is configurable via `setDelay(ms)` but we leave it default.

### Drag (`ActionKind::ToggleDrag`)

```c++
dragEnabled = !dragEnabled;
if (dragEnabled) bleCombo.mousePress(MOUSE_LEFT);
else             bleCombo.mouseRelease(MOUSE_LEFT);
```

`mousePress` updates `_buttons` and emits a `mouseMove(0,0,0,0)` notify;
the persistent press flag stays in `_buttons` for every subsequent
`mouseMove`, so air-mouse motion drags. `mouseRelease` clears the flag
and notifies again.

### Scroll (`ActionKind::ToggleScroll`)

Just flips `scrollEnabled`. The air-mouse loop in `loop()` reroutes
gyro deltas to the wheel/hWheel parameters of `mouseMove` instead of x/y.

### Air mouse

In `loop()`, only when `bleCombo.isConnected() && mouseEnabled`:

```c++
i2cRead(0x3B, i2cData, 14);
gyroX = i2cData[8..9] (scaled);  gyroZ = i2cData[12..13] (scaled);
if (scrollEnabled && (gyroX || gyroZ))
    bleCombo.mouseMove(0, 0, gyroX, gyroZ);   // wheel + hWheel
else if (gyroX || gyroZ)
    bleCombo.mouseMove(gyroZ, gyroX);          // x, y
delay(mouseMoveDelay);
```

`mouseEnabled` is derived each loop from `currentPage` (always true on
`Page::Settings` for live sensitivity tuning, otherwise comes from the
per-page JSON flag `mouse_enabled`). The MPU6050 is woken/slept on
transitions so I²C reads aren't wasted on non-mouse pages.

### TypeString (`ActionKind::TypeString`)

`TypeStringPicker.cpp::emitText()` iterates one char at a time:

```c++
if (c == '\n') bleCombo.write(KEY_RETURN);
else            bleCombo.write((uint8_t)c);
delay(5);
```

5 ms inter-key delay is empirical — fast enough to feel responsive,
slow enough that hosts don't drop reports.

## Ordering: who guards `isConnected()`?

Three layers; every emission has at least one guard:

1. `main.cpp::loop()` wraps the air-mouse read in
   `if (bleCombo.isConnected())`.
2. The button dispatcher in `loop()` routes presses to
   `handleButtonPress()` (connected) vs. `handleButtonPressDisconnected()`
   (anything else). Disconnected presses **never** call HID emission —
   the only valid actions are `EnterPairing` (OK) and `ForgetBonds` (A).
3. Inside `BLECombo`, `sendReport(keyreport_t*)`,
   `sendReport(MediaKeyReport*)`, and `mouseMove()` all early-return
   when `_connected` is false. `mouseClick()` chains through `mouseMove`,
   so it's covered transitively. `mousePress`/`mouseRelease` update
   `_buttons` *and* emit a notify via `mouseMove` — the `_buttons`
   update happens unconditionally (see *Issues* for the side effect).

## LED encoding (`updateLed(connState)`)

Only the red LED (GPIO 45) is wired. Encoded entirely in PWM duty + period:

| State | On / Off (ms) | Brightness |
|---|---|---|
| `Connecting` | 100 / 1900 | 30 (dim heartbeat) |
| `Discoverable` | 150 / 150 | 80 (bright fast blink) |
| `Connected` | off | 0 |
| `Booting` | off | 0 |

The OLED carries the textual status (`renderStatusScreen`):

- `Connecting…` + Bluetooth glyph + footer hints `OK = pair new`, `A = forget`
- `Pair me` + Bluetooth glyph + device-name footer `MomoCoderGGKP`

## Coexistence

### Wi-Fi (remote / captive portal / editor)

The ESP32-S3 radio is shared between BT and Wi-Fi via the coex driver.
When `WifiRemote::wifiRemoteFire()`, `WifiSetup`, or `EditorPage`
brings up Wi-Fi STA/AP, BLE notifications still flow but throughput
and latency degrade. We never call `bleCombo.end()` or
`NimBLEDevice::deinit()` for Wi-Fi work — BLE stays up. The CPU bumps
to 240 MHz around Wi-Fi work (`HwUtil::cpuBumpTo`) which also helps the
BLE host task service notifications faster.

`wifi_secrets.ini` only carries `DEVICE_TOKEN` (HTTPS auth header for
the companion app). Wi-Fi creds are per-saved-config in NVS, not tied
to BLE state.

### Deep sleep

`esp_deep_sleep_start()` is called from `loop()` after the
disconnected/connected idle timeout (`IDLE_SLEEP_DISCONNECTED_MS =
120 s`, `IDLE_SLEEP_CONNECTED_MS = 60 s`) when `!anyModeActive()`. We
do **not** call `bleCombo.end()` before sleeping — deep sleep powers
the BT controller off implicitly, and the host sees the link drop
abruptly. On wake (BTN_A via `ext0` on `GPIO_NUM_6`), `setup()` runs
fresh and re-initializes the whole stack; if a bond exists the host
will re-attach within a few seconds.

`anyModeActive()` returns true while WifiSetup is non-Idle or the editor
is `Starting/Running/Stopping`, suppressing both OLED-power-save and
deep-sleep. `Failed` is deliberately excluded.

## Threading model

- All BLE work happens on the NimBLE host task (FreeRTOS priority is set
  by the NimBLE-Arduino default — we don't tune it).
- Our `loop()` runs on the Arduino loop task (priority 1).
- The button ISR (`buttonInterrupt`) runs on the CPU's interrupt context;
  it's marked `IRAM_ATTR` so it survives flash reads. It writes the single
  global `volatile int pressedButton`.
- `BLECombo::onConnect` / `onDisconnect` run on the NimBLE host task and
  flip `_connected`. We poll that via `isConnected()` from `loop()`.

There is no explicit lock between the NimBLE callbacks and `loop()` —
`_connected` is a `bool`, not `volatile` or `std::atomic`. In practice
the 32-bit aligned write is atomic on Xtensa, and there's no
read-modify-write contention, so it works. See *Issues*.

## Quick reference — APIs we actually call

```c++
// Init / lifecycle
bleCombo.begin()
NimBLEDevice::setSecurityAuth(bond, mitm, sc)
NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT)

// State
bleCombo.isConnected()
NimBLEDevice::getNumBonds()
NimBLEDevice::deleteAllBonds()
NimBLEDevice::getServer()->getConnectedCount()
NimBLEDevice::getServer()->getPeerInfo(0)
NimBLEDevice::getServer()->disconnect(connHandle)
NimBLEDevice::getAdvertising()->isAdvertising() / ->start()

// Keyboard
bleCombo.keyPress(uint8_t)
bleCombo.keyReleaseAll()
bleCombo.write(uint8_t)              // press + release
bleCombo.write(const MediaKeyReport) // press + release media
bleCombo.write((uint8_t)char) ...    // for TypeString

// Mouse
bleCombo.mouseClick(MOUSE_LEFT/RIGHT/MIDDLE/BACK/FORWARD)
bleCombo.mouseMove(int8_t x, int8_t y, int8_t wheel=0, int8_t hWheel=0)
bleCombo.mousePress(uint8_t btn)
bleCombo.mouseRelease(uint8_t btn)
```

---

# Issues and improvements

Ordered roughly by severity. P0 = correctness bug, P1 = correctness race
with low probability, P2 = robustness / smell, P3 = nice-to-have.

## P0 — Security parameters set after `advertising->start()`

`bleCombo.begin()` runs `NimBLEDevice::init`, builds GATT, **and starts
advertising** before returning. Only after `begin()` returns do we call
`setSecurityAuth(bond=true, mitm=false, sc=true)` and
`setSecurityIOCap(NO_INPUT_NO_OUTPUT)`. Any peer that connects in the
window between `begin()` returning and our security calls executing
would pair under the library defaults (mitm=true, IO=DisplayOnly), which
is exactly the bug the comments say we fixed.

Window is microseconds — no host has scanned + connected yet in
practice — but it's wrong in principle. Two fixes, in increasing
intrusiveness:

1. **Stop advertising → reconfigure → restart**:
   ```c++
   bleCombo.begin();
   NimBLEDevice::stopAdvertising();
   NimBLEDevice::setSecurityAuth(true, false, true);
   NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
   NimBLEDevice::startAdvertising();
   ```
2. **Patch the fork**: move `setSecurityAuth` to *before* `advertising->start()`
   in `BLECombo::begin()`, and expose `setSecurityIOCap` as a hook so we
   don't need a global override.

`main.cpp:191-198`.

## P0 — `_connected` is a plain `bool` shared across tasks

`BLECombo::_connected` is written by NimBLE-host-task callbacks
(`onConnect/onDisconnect`) and read by the Arduino-loop-task via
`isConnected()`. No `volatile`, no `std::atomic`, no memory barrier.

Works in practice on ESP32-S3 because (a) the write is naturally aligned,
(b) the loop polls frequently enough that any stale read is corrected
next iteration, (c) there's no read-modify-write contention. But the
compiler is technically allowed to hoist the read out of the polling
loop. We've seen no symptoms, but it's a latent bug.

Fix: change to `std::atomic<bool> _connected{false};` in `BLECombo.h`, or
patch with `volatile bool _connected = false;`. Lives in the fork.

`.pio/libdeps/esp32-s3/BLECombo/BLECombo.h:48`.

## P1 — Drag toggle while disconnected leaves dangling `_buttons`

`ToggleDrag` calls `bleCombo.mousePress(MOUSE_LEFT)`, which calls
`setButtons(_buttons | MOUSE_LEFT)`, which updates `_buttons` *then*
calls `mouseMove(0,0,0,0)`. `mouseMove` early-returns when not connected
— but `_buttons` has already been mutated.

Effect: if you toggle drag while disconnected, on reconnect the *first*
gyro-driven `mouseMove` will quietly include the left-button bit, so
the host sees the cursor moving with the button held. The opposite
toggle (release while disconnected) likewise stays sticky.

The dispatcher in `loop()` routes presses through
`handleButtonPressDisconnected()` when not connected, so this only
happens if a user presses the drag-toggle slot while we transition from
connected to disconnected mid-action — narrow but real.

Fix: guard `executeAction(ToggleDrag)` on `bleCombo.isConnected()`, or
have `setButtons` skip the field update when disconnected.

`Pages.cpp:173-180`.

## P1 — `handleButtonPressDisconnected` ignores presses while `Discoverable`

```c++
void handleButtonPressDisconnected(int pressedButton) {
  if (connState == ConnState::Connecting) {
    switch (pressedButton) {
      case BTN_OK: enterPairingMode(); break;
      case BTN_A : forgetAllBonds();   break;
    }
  }
  // ConnState::Discoverable: every button is a no-op.
}
```

While `Discoverable`, OK and A do nothing. The OLED status screen still
says `OK = pair new`, `A = forget` — the user thinks those buttons work
but they don't. Either:

- Drop the `if (connState == Connecting)` guard (both OK and A are safe
  to retrigger in either state), or
- Repaint the status screen to omit the hints when `Discoverable`.

The first option is what the hints promise. `Keypad.cpp:27-39`.

## P1 — `forgetAllBonds()` deletes bonds without verifying disconnect

```c++
disconnectActivePeer();         // 1 s spin-wait, may time out
NimBLEDevice::deleteAllBonds(); // runs whether or not the peer dropped
transitionTo(Discoverable);
```

If the 1 s timeout elapses while the peer is still attached, we still
delete bonds. NimBLE *should* handle that gracefully (drops encryption
keys), but the host will then see an unencrypted link with no path back
to a bonded state — typically forcing the host to mark the connection as
failed within seconds. The user-visible effect is fine (the recovery
goal is met); the failure mode is just less predictable.

Low impact. Could log a warning when the deadline expires so we have
breadcrumbs if it ever matters.

## P2 — No advertising parameter tuning

`BLECombo::begin()` leaves both `setMinPreferred` and `setMaxPreferred`
commented out:

```c++
// advertising->setMinPreferred(0x06);  // functions that help with iPhone connections issue
// advertising->setMaxPreferred(0x12);
```

iOS in particular benefits from preferred connection-interval hints in
advertising data. Without them, the host picks defaults that may not be
optimal for HID latency. We don't appear to have iOS-side reports
currently, but worth tuning. Same file has `setScanResponse(false)`
because of a multi-device issue — fine to leave.

`.pio/libdeps/esp32-s3/BLECombo/BLECombo.cpp:61-69`.

## P2 — No TX power configuration

`NimBLEDevice::setPower()` is never called. Default ≈ +3 dBm. ESP32-S3
supports up to +9 dBm. Range is acceptable but could be improved for the
across-the-room HID use case.

`NimBLEDevice::setPower(ESP_PWR_LVL_P9, ESP_BLE_PWR_TYPE_ADV);`

## P2 — Deep sleep doesn't `bleCombo.end()` first

```c++
if (… idle …) {
  delay(DEEP_SLEEP_HOLD_MS);   // 2 s
  esp_deep_sleep_start();
}
```

Powering down the controller without first stopping advertising or
disconnecting means the host sees a hard link drop. Hosts recover, but
the OS may log it as an error and (on macOS) leave the device in a
"reconnecting…" state for a few seconds longer than necessary.

A clean shutdown:

```c++
NimBLEDevice::stopAdvertising();
auto *server = NimBLEDevice::getServer();
if (server && server->getConnectedCount() > 0)
  server->disconnect(server->getPeerInfo(0).getConnHandle());
delay(50);  // let the disconnect notify flush
esp_deep_sleep_start();
```

`main.cpp:544-551`.

## P2 — `onConnect` / `onDisconnect` don't drive our state machine

The library's overrides just flip `_connected`. We poll from `loop()`
to derive `connState`. Latency depends on how busy the loop is — under
load (air-mouse iteration with 14-byte i2cRead + `mouseMove` + 7 ms
internal delay + `mouseMoveDelay`) the loop period can hit ~30 ms, so
the LED and OLED can lag a real disconnect by that much.

Cleaner: subclass `NimBLEServerCallbacks`, register an additional
callbacks object (or replace the library's), and call `transitionTo()`
directly from the callback. Has to be done carefully because the
callback runs on the NimBLE host task and `transitionTo` does serial
prints + advertising restart — wrap any cross-task state mutation in a
queue / `volatile` flag the loop reads.

## P2 — `disconnectActivePeer()` polls with `delay(20)`

The 1 s spin-wait uses `delay(20)`, which yields to FreeRTOS but blocks
the Arduino loop. Button ISR still fires (it's interrupt-driven), but no
other loop work happens for up to a full second. The function is only
hit on Settings-page OK/A and the disconnected-state catch-all, so user
expectation is "wait a moment" anyway — acceptable but ugly.

Could be moved to a non-blocking state machine. Not worth the
complication unless this becomes user-visible.

## P3 — No battery monitoring

`_batteryLevel = 90` is hard-coded at construction and `setBatteryLevel`
is never called. Hosts see a permanent 90 % indicator. If the device
ever runs on battery, wire the ADC and call `bleCombo.setBatteryLevel(pct)`
periodically.

## P3 — No way to reject incoming pair requests

We accept any pairing request that arrives while bonds exist. Combined
with "Just Works" pairing, anyone in radio range can pair. This is
standard for cheap HID devices and matches what the user expects (the
device is the only attack surface — no microphone, no camera) but worth
noting.

If this ever matters: gate pairing on a physical OK-press on `Settings`
by toggling security IO capability between `NO_INPUT_NO_OUTPUT` (during
the pairing window) and something that effectively refuses pairing
(e.g. `DISPLAY_ONLY` with a passkey that's never shown) outside it.
Heavy-handed and not currently warranted.

## P3 — `BLECombo` fork is unmaintained

The repo at `earthicko/ESP32-BLE-Combo` hasn't seen upstream updates
relevant to our use, and several issues above live in fork code:

- `_connected` thread-safety (P0)
- Security config order in `begin()` (P0)
- iOS conn-interval hints commented out (P2)

Long-term: switch to `T-vK/ESP32-BLE-Combo` (more active), or vendor a
local copy in `lib/` and patch it ourselves. The library is small
(~600 lines), so vendoring is cheap.

## P3 — `mouseMove` internal `delayMillis(7)` is per-call

`BLECombo::mouseMove` ends with `this->delayMillis(_delay_ms)` (default
7 ms, `taskYIELD()` spin). The air-mouse loop calls `mouseMove` every
iteration plus our own `delay(mouseMoveDelay)` (default 5–10 ms), so
effective mouse update rate is ~12–17 ms = 60–80 Hz. Fine.

Call `bleCombo.setDelay(0)` once at boot if you want the library's
internal delay out of the loop. We rely on our own `mouseMoveDelay` for
pacing, so the library's delay is redundant.

## Summary table

| # | Severity | Issue | Where |
|---|---|---|---|
| 1 | P0 | Security set after advertising starts | `main.cpp:191-198` |
| 2 | P0 | `_connected` not atomic / volatile | library `BLECombo.h:48` |
| 3 | P1 | Drag toggle while disconnected leaves sticky `_buttons` | `Pages.cpp:173-180` |
| 4 | P1 | `Discoverable` ignores OK/A despite OLED hint | `Keypad.cpp:27-39` |
| 5 | P1 | `forgetAllBonds` deletes bonds even if disconnect timed out | `main.cpp:166-171` |
| 6 | P2 | No iOS conn-interval hints | library `BLECombo.cpp:61-69` |
| 7 | P2 | TX power not configured | (any setup) |
| 8 | P2 | Deep sleep doesn't tear down BLE cleanly | `main.cpp:544-551` |
| 9 | P2 | Server callbacks don't drive state machine | (architectural) |
| 10 | P2 | `disconnectActivePeer` blocks loop up to 1 s | `main.cpp:143-152` |
| 11 | P3 | Hard-coded battery level | (lifecycle) |
| 12 | P3 | Accept-all pairing | (security model) |
| 13 | P3 | Library fork unmaintained | `lib_deps` |
| 14 | P3 | Redundant per-`mouseMove` library delay | library + our pacing |
