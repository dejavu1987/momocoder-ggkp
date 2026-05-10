# Cloud-backup history — design

Date: 2026-05-10
Status: draft

## Goal

Replace the single-slot, last-writer-wins cloud backup with a rolling
list of timestamped snapshots. The editor UI's Restore dialog becomes a
picker so the user can roll back to any snapshot in the window, not
just the most recent push.

## Storage shape (Upstash, key `pages-backup`)

Migrates from a raw JSON string to a structured envelope:

```json
{
  "snapshots": [
    {"ts": 1715367890123, "body": "<pages.json string>"},
    {"ts": 1715367800000, "body": "..."},
    ...
  ]
}
```

- Newest at index 0.
- Capped at `MAX_SNAPSHOTS = 10` server-side (oldest evicted on push).
- Bodies are passed through verbatim — validation is the device's job.

### Migration

`lib/kv.ts` reads the key and detects shape:
- Object with `snapshots` array → use directly.
- String that parses as the envelope → use the parsed shape.
- Any other string → treat as a legacy single snapshot with `ts: 0`.
- Anything else → empty list.

The envelope is written on the next successful push, replacing any
legacy single-string snapshot. Existing user data on Vercel surfaces as
"legacy snapshot" in the picker until then.

## Companion app routes (`~/dejavu/momoggkp`)

All bearer-auth via `DEVICE_TOKEN`. Middleware bypasses basic-auth for
anything starting with `/api/pages-backup` (already configured).

- `GET /api/pages-backup` — body of snapshots[0]; 404 if list is empty.
  Back-compat shortcut for older firmware.
- `PUT /api/pages-backup` — prepend a new snapshot; cap at MAX.
- `GET /api/pages-backup/list` — `{snapshots: [{ts, idx}]}` (no bodies).
- `GET /api/pages-backup/at/:idx` — body of snapshot at idx.

## Firmware changes

`CloudSync.{h,cpp}`:
- New `cloudListBackups()` and `cloudRestoreAt(int idx)`.
- The shared transport `doRequest` takes a `path` argument so each public
  call points it at the right endpoint.

`EditorServer.cpp`:
- `GET /api/cloud/list` proxies the snapshot list verbatim.
- `POST /api/cloud/restore-at` reads `{"idx": <int>}`, fetches the snapshot
  body, and applies via `pagesConfigApply` with structured `error/at`.
- The existing `POST /api/cloud/restore` (latest) keeps working for any
  client that hasn't migrated to the picker.

## Editor UI

The Restore-cloud dialog is now a snapshot list:
- Click "Restore cloud..." → fetch `/api/cloud/list`, render rows.
- Each row: formatted timestamp ("2026-05-10 14:30") + Restore button;
  index 0 is tagged "(latest)".
- Click Restore → confirm via `confirm(...)` (single-step OK), then POST
  `/api/cloud/restore-at`.
- Empty list shows "No cloud backups yet — Push first."
- Cloud unreachable surfaces a transient error.

## Failure modes

| Failure | Surface |
|---|---|
| Snapshot evicted between list and click | 404 → "Snapshot not found (it may have been evicted)" |
| Cloud unreachable | 502 → "Cloud unreachable — try again later." |
| Snapshot body fails `pagesConfigApply` | 400 → "Restore failed at <path>: <reason>" |
| List call hits stale legacy single snapshot | rendered as "legacy snapshot" until next push |

## Costs

- Upstash: storage scales with snapshot count × pages.json size. 10 ×
  ~2 KB ≈ 20 KB. Negligible.
- Firmware: +3.8 KB flash, no extra RAM. Editor UI grows by ~1.2 KB.

## Out of scope

- User-driven snapshot deletion / pinning (today: rolling FIFO only).
- Manual "named" snapshots ("before reorganising").
- Diff view between snapshots (would require body parsing client-side).
- Per-device snapshot scoping — single shared key, fine for solo
  ownership.
