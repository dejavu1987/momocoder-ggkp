# Page-name banner — design

Date: 2026-05-10
Status: draft

## Goal

Surface the user-renamed page name on the 64×48 OLED so the user can
tell which user page they're on after they renamed it in the editor.

## Scope

In: a transient full-screen banner shown for ~1.4 s on the events that
make the question "which page am I on?" relevant.

Out: permanent header strip (would require shrinking icons or
re-laying-out the 3×3 grid math); per-page icons / colours / themes.

## Triggers

`pageBannerShow()` is called from:
1. `executeAction(NavPrev)` and `executeAction(NavNext)` after the page
   change, only when the new page is a user page.
2. The OLED-wake path in `loop()` when the user's first button after
   power-save resumes the screen.

Triggers are no-ops on system pages (Editor / Wifi / BLE / Settings) —
those have stable identities and don't benefit from a name banner.

## State

```cpp
constexpr unsigned long PAGE_BANNER_MS = 1400;
static unsigned long pageBannerUntilMs = 0;  // millis() deadline; 0 = inactive
```

`pageBannerActive()` returns `now < pageBannerUntilMs` (with 0 meaning
inactive). Sampled into `DisplayState.banner` once per `printPage()`,
so the cache invalidates on the rising edge (icons → banner) and the
falling edge (banner → icons).

The trailing `0xFF` sentinel in the initial `DisplayState last`
guarantees a first-frame repaint regardless of the runtime value.

## Render

`renderPageBanner(name)`:
- Tries fonts in descending size: `7x13_tr → 6x10_tr → 5x7_tr`. The
  first font whose rendered width fits the panel wins. The fallback is
  5x7 with visual truncation if even that overflows (unlikely — 5x7
  fits 12 chars; names cap at 15).
- Centered horizontally; baseline ~y=28-30 depending on font, which
  puts the strip roughly in the middle of the 48 px panel.
- `clearBuffer` → `drawStr` → `sendBuffer`. Same I²C cost as the icon
  grid (~10 ms).

## Why transient instead of permanent

Permanent header would either compress the 3×3 icon grid (icons drop
from 16 px to ~12 px, legibility hit) or push it off-screen. The
banner-on-nav option:
- Keeps the icon grid full-size for the steady-state interaction loop.
- Surfaces the name exactly when the user is paying attention to the
  navigation event.
- Costs nothing visually outside the ~1.4 s window.

The OLED-wake trigger covers the "I forgot which page I left it on"
case without requiring a nav round-trip.

## Failure modes

| Scenario | Behaviour |
|---|---|
| Empty / NUL `name` | banner draws nothing (just a blank screen for 1.4 s). Parser rejects empty names so this can't reach the device through normal paths. |
| Banner fires while connState is Discoverable / Connecting | not rendered: `printPage` only calls `renderPage` while `Connected` (status screen takes precedence otherwise). The banner deadline still expires by time, no leftover state. |
| Banner fires while editor is `Running` | currentPage is `Page::Editor` (system) — `pageBannerShow` returns early. No-op. |
| Rapid nav (UP UP UP) | each call refreshes the deadline; banner stays visible until 1.4 s after the last nav. |

## Memory cost

+1.5 KB flash, +8 B RAM. The function and font selection are trivial;
fonts (`u8g2_font_*_tr`) ship with U8g2 already. No additional `lib_deps`.

## Out of scope

- Per-page colour / theme.
- Animated transitions.
- Settings / list-picker page banners (those pages already render their
  own labels via `renderStatusScreen` / picker headers).
