# Cloud Backup/Sync — Design

Date: 2026-05-10
Status: draft

## Goal

Let the user push the device's current `pages.json` to the companion app's
storage, and restore it back from the cloud. Useful for backup before edits,
sharing configs across devices, and re-provisioning a fresh build.

## Scope

In: push and restore via two new buttons in the editor UI; one Redis blob
on the companion app; bearer-auth using the existing `DEVICE_TOKEN`. Last-
writer-wins, no timestamps, no merge, no per-device namespacing.

Out: multi-user, multi-device, history/versioning, conflict UI, OAuth.

## Architecture

```
[Editor UI]  --PUT/POST-->  [ESP32 EditorServer /api/cloud/{push,restore}]
                                     |
                                     v  HTTPS+Bearer (existing wifiRemoteFire pattern)
                            [momoggkp /api/pages-backup]
                                     |
                                     v
                                [Upstash Redis "pages-backup" key]
```

The device is already associated to Wi-Fi (editor mode is `Running`), so
push/restore is just an outbound HTTPS call — no extra associate cycle. CPU
is already at 240 MHz; no extra bump needed.

## Companion app endpoints

`app/api/pages-backup/route.ts`:

- `GET` — bearer auth via existing `checkBearer`. Returns the stored blob as
  `application/json` (passthrough — we don't reparse). 404 if not yet pushed.
- `PUT` — bearer auth. Reads body up to 16 KB. Stores raw string in Redis
  key `pages-backup`. Returns `{"ok":true}`.

No validation on the companion side — the device's `pagesConfigApply` is
the authority on shape.

## Device

New module `src/CloudSync.{h,cpp}`:

```cpp
struct CloudResult {
  bool ok;
  int  httpStatus;     // populated on transport success
  String body;         // response body (passthrough); on push, empty on success
};

CloudResult cloudPush(const String& pagesJson);     // PUT to /api/pages-backup
CloudResult cloudRestore();                         // GET from /api/pages-backup
```

Reuses `WiFiClientSecure::setInsecure()` + bearer header pattern from
`WifiRemote.cpp`. Read-only `DEVICE_TOKEN` via the existing build-flag.

Editor server adds two endpoints:

| Method | Path | Body | Response |
|---|---|---|---|
| POST | `/api/cloud/push` | — | `200 {"ok":true}` or `502 {"ok":false,"error":"…"}` |
| POST | `/api/cloud/restore` | — | `200 {"ok":true}` (after `pagesConfigApply` succeeds), `400` on validation, `404` if no backup, `502` on transport |

`/api/cloud/push` reads the current binding state via `pagesConfigSerialize`
(same canonical JSON the editor's GET returns). `/api/cloud/restore` calls
`cloudRestore`, then `pagesConfigApply` on the response body — so a corrupt
backup can't half-write the runtime arrays.

## UI

`data/editor.html` gains two buttons in the actions row, between Reset and
Export:

- **Push to cloud** — `POST /api/cloud/push`. On success, toast "Pushed
  to cloud". On failure, banner with the error.
- **Restore from cloud** — confirm modal ("Replace current bindings with
  cloud backup?"); `POST /api/cloud/restore`. On success, refetch
  `/api/pages` and re-render. On 404, banner "No cloud backup yet". On
  failure, banner with the error.

## Failure modes

| Failure | Response |
|---|---|
| `DEVICE_TOKEN` not configured server-side | 401 from companion app; device returns 502 with the error string |
| Cloud GET 404 | Device returns 404 to UI; UI shows "No cloud backup yet" |
| TLS / network error | Device returns 502; UI shows the error |
| Restore body fails `pagesConfigApply` | Device returns 400 with `error`/`at`; UI shows it inline |

## Out of scope

- Per-device namespacing (a single shared key is fine for a personal
  device with one user).
- Versioning / undo (export-to-disk is the local backup path).
- Background sync — push/restore is explicit, button-driven only.
