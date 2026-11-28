# Copilot Instructions — GGKP firmware + on-device editor

## Design Context (frontend / editor only)

The firmware is C++ for ESP32-S3 — copilot suggestions there should follow
`CLAUDE.md` at the repo root. The block below applies specifically to the
on-device editor at `data/editor.html`, which is served from LittleFS over
LAN at `http://ggkp.local`.

The full design system lives in `.impeccable.md` at the repo root. The
condensed version below is what every editor UI change must follow.

### Users

A solo hardware tinkerer (the project owner) and the public who visits the
companion site as a portfolio piece. The editor is opened on a phone next to
the device while reconfiguring per-page bindings. The unifying job: configure
a niche, hand-built piece of hardware.

### Brand Personality

**Three words: industrial · mechanical · hand-built.**

The interface should feel like a piece of lab equipment from the 1970s — a
Tektronix scope, an HP test rig, a Pelican-cased field instrument, or a
ham-radio control panel. Surfaces look machined, not rendered. Labels look
silk-screened, not typeset.

Tone: **terse, technical, confident, slightly nocturnal.** No hand-holding
microcopy. No "Welcome!" headers.

The hardware has exactly one wired LED, and it's red. **Red is the only
signal color**, used sparingly for active state, primary actions, and live
indicators.

### Aesthetic Direction

**Theme: dark only.**

**Palette** (Tailwind tokens in `tailwind.config` inside `data/editor.html`):

| Token | Use |
|---|---|
| `bg-background` | page background, anodized graphite |
| `bg-surface` | cards, panels |
| `bg-surface-raised` | active rows, raised controls |
| `border-rule` | hairlines, dividers |
| `text-ink` | primary text |
| `text-ink-dim` | secondary text |
| `text-ink-faint` | captions, micro-labels |
| `bg-signal`, `text-signal` | LED-red — active/primary only |
| `bg-caution`, `text-caution` | amber — warnings/destructive only |

**Typography**:
- `font-display` — Antonio (industrial wide-condensed sans). Headings,
  page titles, slot labels, large readouts.
- `font-body` — Mona Sans (industrial grotesque). Body, form inputs.
- `font-mono` — JetBrains Mono. Raw JSON only.
- `.label-stamp` — pre-built utility for stamped uppercase tracked micro-labels.

### Design Principles

1. **One signal color, used scarcely.** Red for active state and primary
   action only. Multiplying accents dilutes the device's identity.
2. **Hairlines over fills.** 1px `border-rule`. Filled backgrounds for
   buttons and active tabs only.
3. **Labels look stamped.** Antonio for slot indices, page names, section
   headings. Uppercase + letter-spacing for caption metadata only.
4. **Density is luxury.** Refuse to pad to feel "spacious."
5. **Information first, decoration last.** Every visual element must answer
   "what does this tell me?"
6. **The grid is the keypad.** A/UP/B / LT/OK/RT / C/DN/D — life-sized,
   labeled. Don't abstract it away.
7. **Motion exponential, restrained.** `cubic-bezier(0.16, 1, 0.3, 1)`,
   120ms / 240ms. Honor reduced-motion.

### Editor implementation constraints

- Single self-contained `data/editor.html` served from LittleFS.
- Tailwind Play CDN (`https://cdn.tailwindcss.com`) + Google Fonts via `<link>`.
- No build step. No bundler. No external assets beyond CDN scripts.
- All JS runs inline; preserve every existing DOM ID — the firmware's
  hand-rolled HTTP server depends on the exact endpoints, but the editor's
  state machine depends on the JS variable shape.
- Class hooks the JS toggles (`tab`, `tab.active`, `cell`, `cell.active`,
  `banner`, `banner.error`, `banner.toast`, `dlg`, `dlg.open`) MUST stay —
  they're defined in the inline `<style type="text/tailwindcss">` block.

### Anti-references — never produce

- Default shadcn / Vercel / Linear neutral-gray.
- AI cyan-on-black, purple-to-blue gradients, neon glow accents on dark.
- "Maker dashboard" aesthetic: friendly card grids, emoji status indicators.
- Glassmorphism, frosted blur, drop-shadowed pill buttons.
- **Side-stripe `border-left` accent bars on cards/alerts. (Always banned.)**
- **Gradient text. (Always banned.)**
- **Banned fonts**: Inter, Geist, DM Sans, Plus Jakarta, Outfit, Fraunces,
  Newsreader, IBM Plex *, Space Mono, Cormorant.
