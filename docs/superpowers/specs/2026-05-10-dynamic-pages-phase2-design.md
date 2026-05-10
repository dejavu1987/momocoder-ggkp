# Dynamic Pages — Design (Phase 2: add + remove user pages)

Date: 2026-05-10
Status: draft

## Goal

Let the editor add and remove user pages, going from a fixed count of 3
to a variable count `1..MAX_USER_PAGES`. Phase 1 already shipped rename,
reorder, and per-page `mouse_enabled`; this phase only changes the count.

## Scope

In:
- Editor UI gains `+ Add page` (disabled at capacity) and per-tab delete
  (with confirm; minimum count of 1 enforced).
- Backend: `pages.json` user_pages array length is variable
  (1..MAX_USER_PAGES). Schema stays at v2 (no version bump — Phase 1
  already specified the v2 array shape).
- `Page` enum is reshaped so user pages are `User0..User<MAX-1>` and
  system pages are pinned at fixed indices above the user-page block.
- Page navigation skips inactive user-page slots.

Out:
- OLED page-name header (separate item).
- Cloud-backup history (separate item).
- Per-page sensitivity / brightness / other settings.

## Constants

```cpp
constexpr int MAX_USER_PAGES   = 8;
constexpr int NUM_SYSTEM_PAGES = 4;          // Editor, Wifi, BLE, Settings
constexpr int NUM_PAGES        = 12;         // MAX + system; size of pageDefs[]
```

8 leaves comfortable headroom in the 8 KB pages.json budget (3 pages =
~1.7 KB today; 8 pages ≈ 4.5 KB) and in the LittleFS partition. The tab
strip remains usable with horizontal scroll if it overflows.

## Page enum

```cpp
enum class Page : int {
  User0 = 0, User1, User2, User3, User4, User5, User6, User7,
  Editor   = MAX_USER_PAGES,     // 8
  Wifi     = 9,
  BLE      = 10,
  Settings = 11,
};
```

Old `Mouse` / `Media` / `Remote` aliases are dropped — they were
synonyms for User0..User2 with implicit semantics that no longer
hold once names are user-controlled.

`isUserPage(p)` is `(int)p < numUserPages`. System-page identity stays
compile-time.

## Runtime state

```cpp
extern UserPage userPages[MAX_USER_PAGES];   // zero-initialised; trailing
                                             // entries unused if count < MAX
extern uint8_t  numUserPages;                // 1..MAX_USER_PAGES
```

`pageDefs[NUM_PAGES]` has all `MAX_USER_PAGES` user slots pre-pointed at
`userPages[i].slots`. Slots beyond `numUserPages` are unreachable through
nav and never queried by `findBinding`, so their (zeroed) contents don't
matter.

## Navigation

Page `++` / `--` operators consult `numUserPages` to skip the inactive
user-page tail:

```cpp
inline Page &operator++(Page &p) {
  int v = (int)p;
  if (v < numUserPages - 1)              v += 1;            // user → next user
  else if (v < MAX_USER_PAGES)           v = (int)Page::Editor;  // last user → Editor
  else if (v < (int)Page::Settings)      v += 1;            // system → next system
  else                                   v = 0;             // wrap to User0
  p = (Page)v;
  return p;
}
```

`--` mirrors the structure. Nav math is the only place that consults
`numUserPages`; everything else uses fixed enum identities.

## Schema (no version change)

`pages.json` v2 is already an array; Phase 1 fixed it at length 3 by
parser policy. Phase 2 relaxes the parser to accept any length in
`[1, MAX_USER_PAGES]`.

```json
{
  "version": 2,
  "user_pages": [
    {"name": "Mouse", "mouse_enabled": true,  "slots": [9 binding objects]}
    // 1..MAX entries
  ]
}
```

### Migration

Unchanged: v1 → v2 still produces exactly 3 user_pages. Existing v2
files with 3 entries continue to load identically.

### Failure modes

| Failure | Response |
|---|---|
| `user_pages` missing | reject `"missing 'user_pages' array"` |
| `user_pages` empty | reject `"user_pages must have at least 1 entry"` |
| `user_pages` length > MAX | reject `"user_pages exceeds 8 entries"` |
| Per-page errors (name / slots / mouse_enabled) | unchanged from Phase 1 |

## currentPage clamp on apply

If a successful `pagesConfigApply` shrinks `numUserPages` such that the
device's `currentPage` is now in the inactive user-page tail
(`isUserPage()` false but `(int)currentPage < MAX_USER_PAGES`), clamp it
to the last valid user page. In practice the user is always on
`Page::Editor` while applying — the editor's own UI runs there — so the
clamp is defensive belt-and-braces.

## OLED rendering

Unchanged. `renderPage` looks up `pageDefs[(int)currentPage]` which is
populated for every reachable page. The bottom-row "S/D" overlay still
checks `userPages[(int)currentPage].mouseEnabled` after `isUserPage()`.

## Default pages.json

Unchanged: 3 user pages (Mouse / Media / Remote) ship as before.
Migrating from any earlier firmware just works — the parser accepts
length 3 the same as it always did.

## Editor UI changes (`data/editor.html`)

- New `+ Add page` button at the right of the tab strip (or wrapping
  below if the strip overflows). Adds a page with name `Page N` and a
  blank 9-slot grid (default action `nav_prev`/`nav_next` for slots 1
  and 7 to keep navigation usable; rest empty / circle_x). Disabled +
  tooltip when `model.user_pages.length === MAX`.
- New trash icon in `tab-controls` for the active tab. Disabled when
  `length === 1`. On click, opens a confirm dialog ("Delete page
  '<name>'? This removes 9 bindings."); confirm splices the array,
  clamps `currentPage`, re-renders.
- `MAX_USER_PAGES` is mirrored in JS (`const PAGE_MAX = 8`) since the UI
  is single-file. The server is the source of truth — even if JS lets a
  9th page through, `pagesConfigApply` rejects.

Save still PUTs the entire model. The server validates length and
applies atomically as today.

## CLAUDE.md

Update:
- `enum class Page` description: rename `Mouse/Media/Remote` to
  `User0..User7`, system page indices.
- `NUM_PAGES = 12` (max), with a sentence noting the active rotation is
  `numUserPages + 4`.
- "Adding a new page" tip: now done through the editor's `+ Add page`
  UI; the underlying bump-NUM_PAGES recipe applies only when adding a
  new *system* page.

## Out of scope

- OLED page-name header (next priority candidate).
- Cloud history / multi-snapshot restore.
- Anything beyond user-page count flexibility.
