# Dynamic Pages — Design (Phase 1: rename + reorder)

Date: 2026-05-10
Status: draft

## Goal

Let the user rename and reorder the three JSON-driven pages (currently
fixed-name `Mouse` / `Media` / `Remote`). Per-page `mouse_enabled` flag
travels with the page so renaming "Mouse" to "Fusion" or moving the
mouse-enabled page to a different rotation slot works correctly.

## Scope

In: rename and reorder via the editor UI; `mouse_enabled` per page,
toggleable in the editor; schema bump to v2 with backward-compatible
read of v1 (auto-migrates on first boot after the upgrade).

Out (Phase 2 follow-up): add and remove user pages. Adding requires UI
flow for "new page" + capacity messaging + handling indices; removing
requires a confirm flow + deal with active-page-was-deleted edge case.
The current spec keeps the user-page count fixed at 3.

## Schema v2

`pages.json`:
```json
{
  "version": 2,
  "user_pages": [
    {"name": "Mouse",  "mouse_enabled": true,  "slots": [9 binding objects]},
    {"name": "Media",  "mouse_enabled": false, "slots": [...]},
    {"name": "Remote", "mouse_enabled": false, "slots": [...]}
  ]
}
```

`name` is a string (max 15 chars + NUL, stored as `char[16]`). `slots` is
the same 9-element array as today.

### Migration

`parseAllToTmp` detects `version` and branches:
- `version == 1`: read `pages.{mouse,media,remote}` arrays, synthesise
  user_pages with default names ("Mouse", "Media", "Remote") and
  `mouse_enabled = (idx == 0)`.
- `version == 2`: read `user_pages[3]` directly.

After successful parse and commit, `pagesConfigSerialize` emits v2 only.
On first save, the on-disk file becomes v2.

## Runtime state

Replace the three flat arrays with one struct:

```cpp
struct UserPage {
  char    name[16];
  bool    mouseEnabled;
  Binding slots[9];
};

extern UserPage userPages[3];
```

`pageDefs[]` first three entries point at `userPages[i].slots`. Order in
`userPages` = rotation order. The total page count stays 7 (3 user + 4
system). `NUM_PAGES` and the system enum values stay compile-time.

## main.cpp `mouseEnabled` toggle

Currently:
```cpp
mouseEnabled = (currentPage == Page::Mouse || currentPage == Page::Settings);
```

Becomes:
```cpp
mouseEnabled = (currentPage == Page::Settings) ||
               (isUserPage(currentPage) && userPages[(int)currentPage].mouseEnabled);
```

`isUserPage(Page p)` is `(int)p < 3`.

## Editor UI

`data/editor.html`:

- Tab strip becomes editable: each tab shows the page name, with a small
  pencil icon → inline rename input. Up/down arrow buttons reorder.
- A small toggle below the grid: "Air mouse on this page" (binds to
  `userPages[i].mouse_enabled`).
- Tab order in the JSON model = rotation order on the device.

Save button still sends the entire model. The PUT handler validates and
applies via `pagesConfigApply`, same as today.

## Failure modes

| Failure | Response |
|---|---|
| Name too long (>= 16 chars) | `pagesConfigApply` rejects with `"name too long"` at `user_pages[N].name` |
| Empty name | Rejects with `"empty name"` |
| Wrong number of user_pages (not exactly 3) | Rejects with `"user_pages must have 3 entries"` |
| `mouse_enabled` not boolean | Rejects with `"mouse_enabled must be boolean"` |

## OLED rendering

Unchanged — `renderPage` still draws the icon grid keyed by
`currentPage`. The page name is editor-side metadata only. (A future
phase could add a small header line, but it would require sacrificing
icon real estate; out of scope here.)

## Backward compat with the editor (v1 client)

If a user opens the editor against an older firmware that still emits
v1 over `/api/pages`, the new editor UI handles it: detect missing
`user_pages` field and fall back to v1 rendering. (Not strictly needed
since editor and firmware ship together, but simple guard.)

## Out of scope

- Add/remove user pages (Phase 2).
- Per-page brightness, sensitivity, or other settings.
- OLED page-name header.
- Schema versioning beyond v2.
