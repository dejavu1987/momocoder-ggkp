# Stream Page Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Add a default "Stream" user page that drives Minimal Streamer's six global shortcuts (⌘⌥⇧ S/X/M/U/H/C) over BLE, plus the firmware and editor support it needs: letters A–Z, five icons, and a `none` action.

**Architecture:** No new action type for the streamer. The page is plain `key` bindings with `GUI`+`ALT`+`SHIFT` modifiers, which `executeAction()` already sends. The work is extending the string→symbol lookup tables in `src/PagesConfig.cpp`, letting `none` slots skip the "icon or label" rule, teaching `data/editor.html` the new icons and the `none` action, and appending the page to both copies of the default JSON. A small Python script keeps `DEFAULT_PAGES_JSON` byte-identical to `data/pages.json` and is the closest thing this project has to a test.

**Tech Stack:** PlatformIO + Arduino-ESP32 (ESP32-S3), ArduinoJson 7, BLECombo (fork), U8g2 `open_iconic_all_2x` glyphs, single-file vanilla-JS editor served from LittleFS, Python 3 (host-side check only).

**Spec:** `docs/superpowers/specs/2026-11-30-stream-page-design.md`. **Handover:** `docs/HANDOVER-stream-page.md`.

---

## Things the engineer must know first

- **`pio` is not on `PATH`.** Use `~/.platformio/penv/bin/pio` (written `pio` below; define `alias pio=~/.platformio/penv/bin/pio` or use the full path). Run it from the project root: `~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP`.
- **There are no unit tests** (`test/` holds a README). Each firmware task's check is "it builds with no new warnings", plus the sync script. Behaviour is checked on the device in Task 8.
- **`data/pages.json` and `DEFAULT_PAGES_JSON` have already drifted.** Commit `f1b6a20` reformatted `data/pages.json` (pretty-printed, 2-space indent) and changed the Claude page's `123` slot (four entries with `\n`, not three without) but did not touch the literal. `data/pages.json` is the newer, deliberate one, so Task 1 makes the literal a copy of it. Flag this in the PR description.
- `data/pages.json` round-trips exactly through `json.dumps(obj, indent=2, ensure_ascii=False)` with no trailing newline. Edit it with Python (Task 6), not by hand, so the formatting stays canonical.
- `/pages.json` on the device is **not** replaced by flashing firmware, only by `uploadfs` (or the editor's Reset). Don't run `uploadfs` against the owner's device without asking (Task 8).
- The six shortcut strings are a contract with `~/dejavu/minimal-streamer/src-tauri/src/shortcuts.rs`. Don't change them here alone.

## File map

| File | Change |
|---|---|
| `tools/sync_default_pages.py` | **Create.** Checks (default) or rewrites (`--write`) the `DEFAULT_PAGES_JSON` literal from `data/pages.json`. |
| `src/PagesConfig.cpp` | Key storage + `keyTable` A–Z; five `iconTable` entries; `{"none", ActionKind::None}` in `actionTable`; `resolveBinding()` looks up the action before the icon/label rule and accepts `None`; `DEFAULT_PAGES_JSON` regenerated. |
| `data/editor.html` | Five SVGs in `ICONS`; `none` hides the Display row and clears icon/label; switching away from `none` restores an icon. |
| `data/pages.json` | Stream page appended as the fifth user page. |
| `CLAUDE.md` | `none` action, 27 icons, A–Z keys, the sync script. |
| `docs/HANDOVER-stream-page.md`, `~/dejavu/CLAUDE.md` | Status update at the end. |

`pagesConfigSerialize` and `pagesConfigSymbolsJson` need **no code change**: both iterate the tables, and `actionNameFor(ActionKind::None)` starts returning `"none"` once the table entry exists (today it falls back to `"key"`, which is only reachable for system pages that are never serialised). The serializer's `default:` arm already writes no params, and it only writes `icon`/`label` when set — exactly `{"action": "none"}` for a blank slot.

---

### Task 0: Branch and baseline

**Files:** none

- [ ] **Step 1: Create the branch**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP switch -c stream-page main
```

Leave the untracked `docs/HANDOVER-stream-page.md` and spec where they are; they get committed in Task 7.

- [ ] **Step 2: Baseline build and flash use**

```bash
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP 2>&1 | tee /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/.pio/build-before.log | tail -15
```

Expected: `[SUCCESS]`. Write down the `Flash: [...] x% (used N bytes from M bytes)` and `RAM:` lines; Task 8 compares against them. If the build fails on `main`, stop and report: commit `f1b6a20` says it was never build-verified.

Also record existing warnings so "no new warnings" can be judged:

```bash
grep -c "warning:" /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/.pio/build-before.log
```

---

### Task 1: Sync script, and resync the existing default

**Files:**
- Create: `tools/sync_default_pages.py`
- Modify: `src/PagesConfig.cpp` (the `DEFAULT_PAGES_JSON` literal, lines ~40–121)

- [ ] **Step 1: Write the script**

`tools/sync_default_pages.py`:

```python
#!/usr/bin/env python3
"""Keep DEFAULT_PAGES_JSON in src/PagesConfig.cpp byte-identical to data/pages.json.

  python3 -I tools/sync_default_pages.py          # check; exit 1 on drift
  python3 -I tools/sync_default_pages.py --write  # rewrite the literal from data/pages.json

data/pages.json is the source of truth. Both must parse as JSON.
"""
import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
CPP = ROOT / "src" / "PagesConfig.cpp"
DATA = ROOT / "data" / "pages.json"
LITERAL = re.compile(
    r'(static const char DEFAULT_PAGES_JSON\[\] PROGMEM = R"JSON\()(.*?)(\)JSON";)',
    re.S,
)


def main() -> int:
    data = DATA.read_text(encoding="utf-8")
    json.loads(data)  # fail loudly on invalid JSON
    if ')JSON"' in data:
        print("data/pages.json contains the raw-string delimiter )JSON\"", file=sys.stderr)
        return 2
    src = CPP.read_text(encoding="utf-8")
    m = LITERAL.search(src)
    if not m:
        print("DEFAULT_PAGES_JSON literal not found in src/PagesConfig.cpp", file=sys.stderr)
        return 2
    if m.group(2) == data:
        print("in sync")
        return 0
    if "--write" in sys.argv[1:]:
        CPP.write_text(src[: m.start(2)] + data + src[m.end(2) :], encoding="utf-8")
        print("rewrote DEFAULT_PAGES_JSON from data/pages.json")
        return 0
    print("DRIFT: DEFAULT_PAGES_JSON != data/pages.json (run with --write)", file=sys.stderr)
    return 1


if __name__ == "__main__":
    sys.exit(main())
```

- [ ] **Step 2: Run it and confirm it detects the existing drift**

```bash
python3 -I /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/tools/sync_default_pages.py; echo "exit=$?"
```

Expected: `DRIFT: ...` and `exit=1`.

- [ ] **Step 3: Rewrite the literal and re-check**

```bash
python3 -I /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/tools/sync_default_pages.py --write
python3 -I /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/tools/sync_default_pages.py; echo "exit=$?"
```

Expected: `rewrote ...`, then `in sync` and `exit=0`. Look at `git diff src/PagesConfig.cpp`: only the literal body changes, now pretty-printed, and the Claude `123` slot has four `\n` entries.

- [ ] **Step 4: Update the comment above the literal**

Replace the comment block directly above `static const char DEFAULT_PAGES_JSON[]` (it still talks about schema v2 and three pages) with:

```cpp
// Compiled-in default JSON. Written to FS on first boot, on parse
// rejection, and by the editor's Reset. Must stay byte-identical to
// data/pages.json (the source of truth): after editing that file run
//   python3 -I tools/sync_default_pages.py --write
```

- [ ] **Step 5: Build**

```bash
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP 2>&1 | tail -15
```

Expected: `[SUCCESS]`. Flash grows by roughly 1.5 KB (the pretty-printed whitespace); that's expected.

- [ ] **Step 6: Commit**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP add tools/sync_default_pages.py src/PagesConfig.cpp
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP commit -m "PagesConfig: resync DEFAULT_PAGES_JSON with data/pages.json, add sync script

f1b6a20 changed data/pages.json without updating the compiled-in copy."
```

---

### Task 2: Letters A–Z in the key table

**Files:**
- Modify: `src/PagesConfig.cpp:18-32` (key storage) and `:145-167` (`keyTable`)

Each letter maps to its **lowercase** ASCII byte, the way `F` already does, so a binding with no `SHIFT` sends no shift. `keyNameFor()` reverse-maps by pointer, so each letter needs its own storage object. `F` keeps `KEY_F_LOWER`; do not add a second `"F"` row.

- [ ] **Step 1: Add the storage**

Directly after `static const uint8_t KEY_F_LOWER = 'f';` add:

```cpp
// Letters A..Z (F above). Lowercase so a binding without SHIFT in its
// mods sends no shift; BLECombo maps ASCII to HID usages.
static const uint8_t KEY_A_LOWER = 'a';
static const uint8_t KEY_B_LOWER = 'b';
static const uint8_t KEY_C_LOWER = 'c';
static const uint8_t KEY_D_LOWER = 'd';
static const uint8_t KEY_E_LOWER = 'e';
static const uint8_t KEY_G_LOWER = 'g';
static const uint8_t KEY_H_LOWER = 'h';
static const uint8_t KEY_I_LOWER = 'i';
static const uint8_t KEY_J_LOWER = 'j';
static const uint8_t KEY_K_LOWER = 'k';
static const uint8_t KEY_L_LOWER = 'l';
static const uint8_t KEY_M_LOWER = 'm';
static const uint8_t KEY_N_LOWER = 'n';
static const uint8_t KEY_O_LOWER = 'o';
static const uint8_t KEY_P_LOWER = 'p';
static const uint8_t KEY_Q_LOWER = 'q';
static const uint8_t KEY_R_LOWER = 'r';
static const uint8_t KEY_S_LOWER = 's';
static const uint8_t KEY_T_LOWER = 't';
static const uint8_t KEY_U_LOWER = 'u';
static const uint8_t KEY_V_LOWER = 'v';
static const uint8_t KEY_W_LOWER = 'w';
static const uint8_t KEY_X_LOWER = 'x';
static const uint8_t KEY_Y_LOWER = 'y';
static const uint8_t KEY_Z_LOWER = 'z';
```

- [ ] **Step 2: Replace the `"F"` row in `keyTable` with the full alphabet**

Replace the single line `  {"F",           &KEY_F_LOWER},` with:

```cpp
  {"A",           &KEY_A_LOWER},
  {"B",           &KEY_B_LOWER},
  {"C",           &KEY_C_LOWER},
  {"D",           &KEY_D_LOWER},
  {"E",           &KEY_E_LOWER},
  {"F",           &KEY_F_LOWER},
  {"G",           &KEY_G_LOWER},
  {"H",           &KEY_H_LOWER},
  {"I",           &KEY_I_LOWER},
  {"J",           &KEY_J_LOWER},
  {"K",           &KEY_K_LOWER},
  {"L",           &KEY_L_LOWER},
  {"M",           &KEY_M_LOWER},
  {"N",           &KEY_N_LOWER},
  {"O",           &KEY_O_LOWER},
  {"P",           &KEY_P_LOWER},
  {"Q",           &KEY_Q_LOWER},
  {"R",           &KEY_R_LOWER},
  {"S",           &KEY_S_LOWER},
  {"T",           &KEY_T_LOWER},
  {"U",           &KEY_U_LOWER},
  {"V",           &KEY_V_LOWER},
  {"W",           &KEY_W_LOWER},
  {"X",           &KEY_X_LOWER},
  {"Y",           &KEY_Y_LOWER},
  {"Z",           &KEY_Z_LOWER},
```

The table order is the editor's dropdown order: specials, then A–Z, then digits.

- [ ] **Step 3: Check for name clashes and build**

```bash
grep -rn "KEY_[A-Z]_LOWER" /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/.pio/libdeps | head
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP 2>&1 | tail -15
```

Expected: grep prints nothing (no library defines these names); build `[SUCCESS]`, no new warnings.

- [ ] **Step 4: Commit**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP add src/PagesConfig.cpp
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP commit -m "PagesConfig: expose letters A-Z as JSON keys"
```

---

### Task 3: Five icons (firmware table + editor SVGs)

**Files:**
- Modify: `src/PagesConfig.cpp` (`iconTable`, ~line 193)
- Modify: `data/editor.html:726-752` (`ICONS` map and its comment)

The glyphs already exist in `src/Icons.h`: `ICON_BAN` 87, `ICON_CAMERA_SLR` 108, `ICON_MEDIA_RECORD` 212, `ICON_MEDIA_STOP` 217, `ICON_VOLUME_OFF` 279. Both halves go in one commit: an `iconTable` entry with no SVG shows a blank in the editor.

- [ ] **Step 1: Add the `iconTable` rows, keeping alphabetical order**

Insert at these positions in `iconTable`:

```cpp
  {"ban",                 ICON_BAN},                 // after "badge"
  {"camera_slr",          ICON_CAMERA_SLR},          // after "bookmark"
  {"media_record",        ICON_MEDIA_RECORD},        // after "media_play"
  {"media_stop",          ICON_MEDIA_STOP},          // after "media_skip_forward"
  {"volume_off",          ICON_VOLUME_OFF},          // after "volume_low"
```

(Drop the trailing `// after ...` comments when pasting.)

- [ ] **Step 2: Add the SVGs to `ICONS` in `data/editor.html`**

Insert, in the same alphabetical spots, matching the existing 16×16 `currentColor` style:

```js
  ban:          '<svg viewBox="0 0 16 16"><circle cx="8" cy="8" r="6.5" fill="none" stroke="currentColor" stroke-width="2"/><path fill="none" stroke="currentColor" stroke-width="2" d="M3.5 3.5l9 9"/></svg>',
  camera_slr:   '<svg viewBox="0 0 16 16"><path fill="currentColor" fill-rule="evenodd" d="M5 3l-1 2H2v9h12V5h-2l-1-2zm3 3.5a3 3 0 1 1 0 6 3 3 0 0 1 0-6z"/><circle cx="8" cy="9.5" r="1.5" fill="currentColor"/></svg>',
  media_record: '<svg viewBox="0 0 16 16"><circle cx="8" cy="8" r="5.5" fill="currentColor"/></svg>',
  media_stop:   '<svg viewBox="0 0 16 16"><rect x="3" y="3" width="10" height="10" fill="currentColor"/></svg>',
  volume_off:   '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 6v4h2l3 3V3L4 6z"/><path fill="none" stroke="currentColor" stroke-width="1.6" stroke-linecap="round" d="M10 6l4 4M14 6l-4 4"/></svg>',
```


- [ ] **Step 3: Update the count in the comment above `ICONS`**

```js
// Inline SVGs for the 27 icons in iconTable (PagesConfig.cpp). Tiny stylised
```

- [ ] **Step 4: Check the two lists match, then build**

```bash
python3 -I - <<'EOF'
import re
p='/Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP'
cpp=open(p+'/src/PagesConfig.cpp').read()
tbl=re.search(r'iconTable\[\] = \{(.*?)\n\};',cpp,re.S).group(1)
fw=set(re.findall(r'\{"(\w+)",\s*ICON_',tbl))
html=open(p+'/data/editor.html').read()
ic=re.search(r'const ICONS = \{(.*?)\n\};',html,re.S).group(1)
ed=set(re.findall(r'^\s*(\w+):\s*\'<svg',ic,re.M))
print(len(fw),len(ed),'missing svg:',fw-ed,'extra svg:',ed-fw)
EOF
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP 2>&1 | tail -15
```

Expected: `27 27 missing svg: set() extra svg: set()`; build `[SUCCESS]`.

- [ ] **Step 5: Eyeball the SVGs (optional, no device needed)**

Write the five SVG strings into a scratch HTML file and look at it in a headless screenshot or ask the owner before opening it in a browser. Adjust shapes if any is unrecognisable at 16 px.

- [ ] **Step 6: Commit**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP add src/PagesConfig.cpp data/editor.html
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP commit -m "Icons: add ban, camera_slr, media_record, media_stop, volume_off"
```

---

### Task 4: The `none` action in firmware

**Files:**
- Modify: `src/PagesConfig.cpp` (`actionTable` ~line 132; `resolveBinding()` ~lines 250–445)

`ActionKind::None` already exists and `executeAction()` already does nothing for it (`src/Pages.cpp:148`). `renderPage()` already skips slots with no icon and no label (`src/main.cpp:368`). What's missing: the name in `actionTable`, a parser that knows the action before it enforces "icon or label", and a `case` so `None` isn't rejected as "not user-mappable".

- [ ] **Step 1: Add the table entry**

Append to `actionTable`, after `type_string`:

```cpp
  {"none",          ActionKind::None},
```

Appending (not inserting) keeps the existing dropdown order; `none` shows last.

- [ ] **Step 2: Look up the action before the icon/label rule**

In `resolveBinding()`, cut this block (currently after the icon block):

```cpp
  const char* actionName = obj["action"] | (const char*)nullptr;
  const auto* actionEntry = lookup(actionTable, actionName);
  if (!actionEntry) {
    Serial.printf("[PAGECFG] unknown action \"%s\"\n",
                  actionName ? actionName : "(null)");
    errMsg = String("unknown action \"") +
             (actionName ? actionName : "(null)") + "\"";
    errAt  = "action";
    return false;
  }
  out.action.kind = actionEntry->kind;
```

and paste it directly after the label block (after `out.label[llen] = 0;\n  }`), i.e. before `const char* iconName = ...`.

- [ ] **Step 3: Exempt `none` from the icon-or-label rule**

Replace:

```cpp
    if (!haveLabel) {
      // Existing system: every slot needs either icon or label.
```

with:

```cpp
    if (!haveLabel && actionEntry->kind != ActionKind::None) {
      // Every slot needs either icon or label, except a `none` slot,
      // which may be blank (it does nothing when pressed).
```

The `out.icon = 0;  // label-only slot` line below it now also covers blank `none` slots; change its comment to `// label-only or blank none slot`.

- [ ] **Step 4: Accept `None` in the params switch**

In the `switch (actionEntry->kind)`, add `None` to the no-params group:

```cpp
    case ActionKind::None:
    case ActionKind::ToggleScroll:
    case ActionKind::ToggleDrag:
    case ActionKind::NavPrev:
    case ActionKind::NavNext:
      // No params.
      break;
```

- [ ] **Step 5: Build and confirm the sync script still passes**

```bash
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP 2>&1 | tail -15
python3 -I /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/tools/sync_default_pages.py
```

Expected: `[SUCCESS]`, no new warnings; `in sync`.

- [ ] **Step 6: Commit**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP add src/PagesConfig.cpp
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP commit -m "PagesConfig: add none action; blank none slots need no icon or label"
```

---

### Task 5: The `none` action in the editor

**Files:**
- Modify: `data/editor.html` (`renderForm()`, ~lines 1004–1080)

The dropdown already lists whatever `/api/symbols` returns, so `none` appears on its own. `PARAM_FIELD` has no `none` entry, so no parameter rows show. Two gaps remain: the Display row (Icon/Label toggle) would still force an icon onto the slot, and switching from `none` back to another action would leave a slot with neither icon nor label, which the firmware rejects on Save.

- [ ] **Step 1: Hide the Display row for `none`**

In `renderForm()`, right after `const segLabel = displayRow.querySelector('[data-mode="label"]');`, add:

```js
  displayRow.style.display = (b.action === 'none') ? 'none' : '';
```

- [ ] **Step 2: Clear / restore icon and label when the action changes**

Replace the `actSel.onchange` handler with:

```js
  actSel.onchange = () => {
    const wasNone = b.action === 'none';
    b.action = actSel.value;
    delete b.key; delete b.mods; delete b.media; delete b.button; delete b.url;
    delete b.entries;
    if (b.action === 'none') {
      // A none slot is blank on the device; don't carry a stale icon over.
      delete b.icon; delete b.label;
    } else if (wasNone && !b.icon && !b.label) {
      // Every other action needs an icon or label to save.
      b.icon = symbols.icons[0].name;
    }
    renderForm();
    renderGrid();
  };
```

A `none` slot imported from JSON *with* an icon keeps it (the grid shows it, the device shows it, the firmware accepts it); it is only cleared when the user picks `none` in the dropdown.

- [ ] **Step 3: Static check**

```bash
grep -n "displayRow.style.display\|wasNone" /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/data/editor.html
```

Expected: three matching lines. The editor can't be exercised without the device's `/api/*` endpoints; it's tested in Task 8.

- [ ] **Step 4: Commit**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP add data/editor.html
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP commit -m "Editor: none action hides display options and needs no icon"
```

---

### Task 6: The Stream page in the defaults

**Files:**
- Modify: `data/pages.json` (append fifth user page)
- Modify: `src/PagesConfig.cpp` (`DEFAULT_PAGES_JSON`, regenerated by the script)

- [ ] **Step 1: Append the page with Python (keeps canonical formatting)**

```bash
python3 -I - <<'EOF'
import json
path = '/Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/data/pages.json'
doc = json.load(open(path, encoding='utf-8'))
assert [p['name'] for p in doc['user_pages']][-1] == 'Claude', 'expected Claude to be last'
assert all(p['name'] != 'Stream' for p in doc['user_pages'])
M = ['GUI', 'ALT', 'SHIFT']
doc['user_pages'].append({
    'name': 'Stream',
    'mouse_enabled': False,
    'slots': [
        {'icon': 'volume_off',     'action': 'key', 'key': 'M', 'mods': M},  # A  Mute
        {'icon': 'chevron_top',    'action': 'nav_prev'},                     # UP
        {'icon': 'volume_high',    'action': 'key', 'key': 'U', 'mods': M},  # B  Unmute
        {'icon': 'ban',            'action': 'key', 'key': 'H', 'mods': M},  # LT Hide camera
        {'icon': 'media_record',   'action': 'key', 'key': 'S', 'mods': M},  # OK Start
        {'icon': 'camera_slr',     'action': 'key', 'key': 'C', 'mods': M},  # RT Show camera
        {'action': 'none'},                                                   # C  blank
        {'icon': 'chevron_bottom', 'action': 'nav_next'},                     # DN
        {'icon': 'media_stop',     'action': 'key', 'key': 'X', 'mods': M},  # D  Stop
    ],
})
assert len(doc['user_pages']) <= 8
open(path, 'w', encoding='utf-8').write(json.dumps(doc, indent=2, ensure_ascii=False))
print('pages:', [p['name'] for p in doc['user_pages']])
EOF
```

Expected: `pages: ['Mouse', 'Media', 'Remote', 'Claude', 'Stream']` (whatever the first four are, Stream is fifth). Check the key order inside each slot matches the other pages (`icon`, `action`, then params) with `git diff data/pages.json`.

- [ ] **Step 2: Check the page against the spec's contract table**

```bash
python3 -I - <<'EOF'
import json
d = json.load(open('/Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/data/pages.json'))
s = d['user_pages'][-1]['slots']
want = {0: 'M', 2: 'U', 3: 'H', 4: 'S', 5: 'C', 8: 'X'}
for i, k in want.items():
    assert s[i]['action'] == 'key' and s[i]['key'] == k and s[i]['mods'] == ['GUI', 'ALT', 'SHIFT'], i
assert s[1]['action'] == 'nav_prev' and s[7]['action'] == 'nav_next'
assert s[6] == {'action': 'none'}
print('contract ok')
EOF
```

Expected: `contract ok`. These six (key, mods) pairs must equal the strings pinned in `~/dejavu/minimal-streamer/src-tauri/src/shortcuts.rs` (⌘⌥⇧ + S/X/M/U/H/C). Open that file and confirm by reading.

- [ ] **Step 3: Regenerate the literal and check**

```bash
python3 -I /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/tools/sync_default_pages.py --write
python3 -I /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/tools/sync_default_pages.py; echo "exit=$?"
```

Expected: `in sync`, `exit=0`.

- [ ] **Step 4: Size check against the editor's PUT limit**

`pagesConfigApply` rejects bodies over 8192 bytes. The editor PUTs compact JSON (`JSON.stringify`), so check the compact size:

```bash
python3 -I -c "import json;print(len(json.dumps(json.load(open('/Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP/data/pages.json')),separators=(',',':'))))"
```

Expected: well under 8192 (about 3 KB). If it's over, stop and report.

- [ ] **Step 5: Build**

```bash
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP 2>&1 | tail -15
```

Expected: `[SUCCESS]`, no new warnings.

- [ ] **Step 6: Commit**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP add data/pages.json src/PagesConfig.cpp
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP commit -m "Default pages: add Stream page for Minimal Streamer

Six Cmd+Opt+Shift shortcuts (S/X/M/U/H/C) matching
minimal-streamer/src-tauri/src/shortcuts.rs; C is a blank none slot."
```

---

### Task 7: Documentation

**Files:**
- Modify: `CLAUDE.md`
- Add: `docs/HANDOVER-stream-page.md`, `docs/superpowers/specs/2026-11-30-stream-page-design.md`, this plan

- [ ] **Step 1: `CLAUDE.md` edits**

1. In the `src/Pages.{h,cpp}` bullet, after the `ActionKind` enum list, add: `` `None` is also user-mappable as the JSON action `none` (a blank slot that does nothing; it is the only action that needs neither icon nor label). ``
2. In "On-device editor", change `22 inline SVGs match the curated `iconTable`` to `27 inline SVGs match the curated `iconTable``.
3. In "Editing tips", in the bullet about lookup tables, add after the `keyTable` mention: `` (`keyTable` exposes letters `A`–`Z`, sent lowercase so only an explicit `SHIFT` mod shifts) ``.
4. Replace "The compiled-in `DEFAULT_PAGES_JSON` literal must stay byte-for-byte in sync with `data/pages.json`" with: "The compiled-in `DEFAULT_PAGES_JSON` literal must stay byte-for-byte in sync with `data/pages.json`: edit `data/pages.json`, then run `python3 -I tools/sync_default_pages.py --write` (no argument just checks)."
5. In the Common commands block, add: `python3 -I tools/sync_default_pages.py   # check DEFAULT_PAGES_JSON == data/pages.json`.

- [ ] **Step 2: Commit docs (handover status is updated in Task 9)**

```bash
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP add CLAUDE.md docs/HANDOVER-stream-page.md docs/superpowers/specs/2026-11-30-stream-page-design.md docs/superpowers/plans/2026-11-30-stream-page.md
git -C /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP commit -m "Docs: Stream page spec, plan, handover; none action, A-Z, sync script"
```

---

### Task 8: On-device checks (needs the device and the owner)

**Files:** none (unless a check fails)

Everything here needs the GGKP on USB. **Ask the owner before Step 2** — it overwrites the device's `/pages.json`.

- [ ] **Step 1: Export the owner's current pages**

On the device: Editor page → OK → open `http://ggkp.local` (the owner opens it) → **Export** → keep the downloaded JSON.

- [ ] **Step 2: Flash firmware and filesystem (after the owner says yes)**

```bash
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP -t upload
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP -t buildfs
~/.platformio/penv/bin/pio run -d /Users/anil/dejavu/PlatformIO/Projects/ESP32-MomoGGKP -t uploadfs
```

- [ ] **Step 3: Run the spec's checks** (`docs/superpowers/specs/2026-11-30-stream-page-design.md`, "Testing")

1. Build: compare flash/RAM to the Task 0 numbers and warning counts; record the delta in the PR.
2. Editor dropdowns list `A`–`Z`, the five new icons (with visible SVGs) and `none`.
3. Set a slot to `none` → Display row disappears → Save succeeds. Set it back to `key` → an icon is preset → Save succeeds. Clear the label on a label-only `key` slot and Save → still rejected with `slot needs icon or label`.
4. Stream page on the OLED: icons as in the spec's grid; C blank; pressing C does nothing.
5. With TextEdit focused and macOS Keyboard Viewer (or a key-event tester) open: each of A/B/LT/OK/RT/D sends only ⌘⌥⇧ + the right letter, nothing typed.
6. With the new Minimal Streamer running and its window hidden: OK starts, A mutes, B unmutes, LT hides camera, RT shows camera, D stops.
7. First boot with no `/pages.json`: after `uploadfs`, use the editor's **Reset** (writes `DEFAULT_PAGES_JSON`) and confirm five user pages with Stream last. Serial monitor (`pio device monitor -b 115200`) shows no `[PAGECFG]` rejection.
8. Mouse, Media, Remote and Claude pages behave as before.

- [ ] **Step 4: Restore the owner's pages**

In the editor: **Import** the Step 1 export, then add the Stream page (Add page → nine slots as in the spec table) or copy it from the defaults, and **Save**. Confirm with the owner.

- [ ] **Step 5: Fix anything that failed**, commit each fix separately with what it fixed.

---

### Task 9: Close out

- [ ] **Step 1: Update `docs/HANDOVER-stream-page.md`** "State" to: built on branch `stream-page`, which device checks passed, flash delta, and anything left (e.g. Windows variant out of scope). Commit.
- [ ] **Step 2: Update `~/dejavu/CLAUDE.md`** (not a git repo): idea 1's Status → "Both halves built"; replace "Next, not built" with the branch/merge state.
- [ ] **Step 3: Ask the owner** whether to push `stream-page` and open a PR. No Claude attribution lines in commits or the PR (owner's global rule). The PR description notes the Task 1 resync of `DEFAULT_PAGES_JSON`.
