# Notice: where this code comes from

This folder is a vendored, patched copy of a third-party library. It was
not written for this project.

## Source

- Library: ESP32 BLE Combo, version 0.2.2 (see `library.properties`)
- Copied from: https://github.com/earthicko/ESP32-BLE-Combo
- That repository is a fork of: https://github.com/T-vK/ESP32-BLE-Keyboard
- Authors as named upstream: T-vK (author), earthicko (maintainer). The
  upstream `README.md` in this folder credits chegewara, the authors of the
  Arduino USB Keyboard library, duke2421 and sivar2311.

## Licence

Upstream publishes no licence. Neither repository above had a licence file
or licence headers in the source when this was checked on 2026-12-13. A
request to add one is open upstream:
https://github.com/T-vK/ESP32-BLE-Keyboard/issues/60

The files in this folder therefore remain the work of their upstream
authors. No licence that applies to the rest of this repository covers
this folder, and nothing here grants rights to the upstream code.

## Changes made in this copy

- 2026-12-13: `BLECombo::begin()` builds one HID service whose report map
  carries keyboard (report ID 1), media keys (ID 2) and mouse (ID 3).
  Upstream created two full HID devices. The reason is in the comment in
  `BLECombo.cpp` and in `docs/BLE.md`.

Later changes are in this repository's git history for `lib/BLECombo`.
