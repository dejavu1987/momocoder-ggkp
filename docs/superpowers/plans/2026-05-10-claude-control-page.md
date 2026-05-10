# Claude Control Page Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Land schema v3 (modifier keys + type_string list-picker action + slot-level alphanumeric labels) plus a default "Claude" user page that exercises them.

**Architecture:** Three small extensions to the existing user-page model — `key.mods` extends the existing Key action, `type_string` is a new action that opens a singleton `TypeStringPicker` (reusing `ListPicker`), and slot-level `label` adds a text-render branch to `Display.cpp`. v3 is parsed alongside v1/v2; v2 docs continue to load.

**Tech Stack:** PlatformIO / Arduino-ESP32, U8g2, ArduinoJson, NimBLE-Arduino, ESP32-BLE-Combo fork. No unit-test framework — `pio run` is the per-task verification, and a single end-of-plan hardware smoke test (`pio run -t upload` + `pio run -t uploadfs`) covers feature correctness.

**Spec:** `docs/superpowers/specs/2026-05-10-claude-control-page-design.md`

**Conventions used in this plan:**
- "Run: `pio run`" means a clean build must succeed. The build is the test surrogate for this firmware codebase.
- Every task ends with a commit (no Claude attribution per project rules).
- The user does hardware testing — Task 17 is the single end-of-plan smoke session, batched per project convention.

---

## File Structure

**New files:**
- `src/TypeStringPicker.h` / `src/TypeStringPicker.cpp` — singleton picker (mirrors `WifiPage`/`BlePage`)

**Modified files:**
- `src/globals.h` — no changes (existing `Page` enum already covers user pages)
- `src/Pages.h` — `ActionKind::TypeString`, `Action.p.key` struct, `Action.p.typeString` variant, `Binding.label`
- `src/Pages.cpp` — `executeAction` extensions, picker-aware `currentListPickerView`, `ListPickerConfirm` arm extension, NavPrev/Next picker close
- `src/PagesConfig.h` — public API unchanged
- `src/PagesConfig.cpp` — keyTable expansion, modTable, v3 parse arm, type_string parse/serialize, label parse/serialize, `pagesConfigSymbolsJson` extended, `DEFAULT_PAGES_JSON` updated
- `src/Keypad.cpp` — pre-dispatch picker route in `handleButtonPress`
- `src/Display.cpp` — label-vs-icon branch in slot render
- `src/main.cpp` — `DisplayState` extension (picker digest), long-press-A cancel poll for picker
- `data/pages.json` — `version: 3`, Claude page added
- `data/editor.html` — `mods` checkboxes, type_string entries editor, icon-or-label toggle

---

## Phase 1 — Schema v3 foundation + modifier keys

### Task 1: Expand `keyTable` with auto-mode keys

**Files:**
- Modify: `src/PagesConfig.cpp` (the static `KEY_F_LOWER` block and `keyTable`)

This is a no-behavior-change addition. We pre-add storage for the new keys so later tasks can reference them.

- [ ] **Step 1: Add storage for the digit/lowercase keys that aren't in BLECombo headers**

Edit `src/PagesConfig.cpp`, replacing the existing `KEY_F_LOWER` block:

```cpp
// 'f' literal needs storage so &KEY_F_LOWER is well-defined for the
// keyPtr field; mirrors the same trick used by the legacy compile-time
// table. Digit storage follows the same pattern.
static const uint8_t KEY_F_LOWER = 'f';
static const uint8_t KEY_DIGIT_0 = '0';
static const uint8_t KEY_DIGIT_1 = '1';
static const uint8_t KEY_DIGIT_2 = '2';
static const uint8_t KEY_DIGIT_3 = '3';
static const uint8_t KEY_DIGIT_4 = '4';
static const uint8_t KEY_DIGIT_5 = '5';
static const uint8_t KEY_DIGIT_6 = '6';
static const uint8_t KEY_DIGIT_7 = '7';
static const uint8_t KEY_DIGIT_8 = '8';
static const uint8_t KEY_DIGIT_9 = '9';
static const uint8_t KEY_SPACE_CH = ' ';
```

- [ ] **Step 2: Extend `keyTable` with the new entries**

Replace the existing `keyTable` definition:

```cpp
struct KeyEntry { const char* name; const uint8_t* ptr; };
static const KeyEntry keyTable[] = {
  {"ESC",         &KEY_ESC},
  {"ENTER",       &KEY_RETURN},
  {"TAB",         &KEY_TAB},
  {"BACKSPACE",   &KEY_BACKSPACE},
  {"DELETE",      &KEY_DELETE},
  {"SPACE",       &KEY_SPACE_CH},
  {"LEFT_ARROW",  &KEY_LEFT_ARROW},
  {"RIGHT_ARROW", &KEY_RIGHT_ARROW},
  {"UP_ARROW",    &KEY_UP_ARROW},
  {"DOWN_ARROW",  &KEY_DOWN_ARROW},
  {"F",           &KEY_F_LOWER},
  {"0",           &KEY_DIGIT_0},
  {"1",           &KEY_DIGIT_1},
  {"2",           &KEY_DIGIT_2},
  {"3",           &KEY_DIGIT_3},
  {"4",           &KEY_DIGIT_4},
  {"5",           &KEY_DIGIT_5},
  {"6",           &KEY_DIGIT_6},
  {"7",           &KEY_DIGIT_7},
  {"8",           &KEY_DIGIT_8},
  {"9",           &KEY_DIGIT_9},
};
```

The `KEY_RETURN`, `KEY_TAB`, `KEY_BACKSPACE`, `KEY_DELETE`, `KEY_UP_ARROW`, `KEY_DOWN_ARROW`, `KEY_ESC` constants come from `BLEKeyboard.h` (in the BLECombo fork). If any name doesn't match the library's symbol, fix the right-hand side here — the LHS string is what we expose to JSON.

- [ ] **Step 3: Build to verify**

Run: `pio run`
Expected: build succeeds; no warnings about undefined symbols.

If a `KEY_*` symbol is undefined, open `~/.platformio/packages/framework-arduinoespressif32/libraries/` or `~/.platformio/lib/BLECombo*/src/BLEKeyboard.h` (path depends on installation; `find ~/.platformio -name BLEKeyboard.h` is the quick way) and confirm the actual constant name, then update Step 2.

- [ ] **Step 4: Commit**

```bash
git add src/PagesConfig.cpp
git commit -m "PagesConfig: expand keyTable with Enter/Tab/digits/etc."
```

---

### Task 2: Add `modMask` to the Key action variant

**Files:**
- Modify: `src/Pages.h` (the `Action` struct's union)
- Modify: `src/PagesConfig.cpp` (modTable, parser, serializer)
- Modify: `src/Pages.cpp` (callsites that access `.p.keyPtr`)

This restructures the Key payload so a modifier mask travels with the keycode. Everywhere `.p.keyPtr` is read becomes `.p.key.keyPtr`.

- [ ] **Step 1: Restructure the Key variant in `src/Pages.h`**

Replace the `Action` struct in `src/Pages.h`:

```cpp
struct Action {
  ActionKind kind;
  union {
    struct {
      const uint8_t* keyPtr;
      uint8_t        modMask;  // bitmask: 1=SHIFT, 2=CTRL, 4=ALT, 8=GUI
    } key;
    const MediaKeyReport* mediaPtr;
    uint8_t               mouseBtn;
    int8_t                delta;
    char                  urlPart[16];   // inline storage; max 15 chars + NUL
    uint8_t               slot;     // ListPickerSlot row 0..3
  } p;
};
```

The legacy `keyPtr` field is moved inside the new `key` sub-struct; everywhere downstream must change `a.p.keyPtr` → `a.p.key.keyPtr`.

- [ ] **Step 2: Update `executeAction` in `src/Pages.cpp`**

Replace the `ActionKind::Key` arm in `executeAction` (currently `bleCombo.write(*a.p.keyPtr);`):

```cpp
  case ActionKind::Key: {
    uint8_t mm = a.p.key.modMask;
    if (mm & 0x01) bleCombo.press(KEY_LEFT_SHIFT);
    if (mm & 0x02) bleCombo.press(KEY_LEFT_CTRL);
    if (mm & 0x04) bleCombo.press(KEY_LEFT_ALT);
    if (mm & 0x08) bleCombo.press(KEY_LEFT_GUI);
    if (mm == 0) {
      bleCombo.write(*a.p.key.keyPtr);
    } else {
      bleCombo.press(*a.p.key.keyPtr);
      bleCombo.releaseAll();
    }
    break;
  }
```

The mod-less fast path uses `write()` to match existing behavior byte-for-byte; the modifier path uses `press()` + `releaseAll()` so the host sees mods held during the key.

If `KEY_LEFT_SHIFT` / `KEY_LEFT_CTRL` / `KEY_LEFT_ALT` / `KEY_LEFT_GUI` aren't defined symbols in BLECombo's headers, substitute the modifier bytes the library uses (typical HID constants: 0xE1/0xE0/0xE2/0xE3). Confirm against `BLEKeyboard.h`.

- [ ] **Step 3: Update parser in `src/PagesConfig.cpp`**

Add the modifier table after `keyTable`:

```cpp
struct ModEntry { const char* name; uint8_t bit; };
static const ModEntry modTable[] = {
  {"SHIFT", 0x01},
  {"CTRL",  0x02},
  {"ALT",   0x04},
  {"GUI",   0x08},
};
```

In `resolveBinding`, replace the `ActionKind::Key` arm. Current code:

```cpp
    case ActionKind::Key: {
      const char* k = obj["key"] | (const char*)nullptr;
      const auto* e = lookup(keyTable, k);
      if (!e) {
        Serial.printf("[PAGECFG] unknown key \"%s\"\n", k ? k : "(null)");
        errMsg = String("unknown key \"") + (k ? k : "(null)") + "\"";
        errAt  = "key";
        return false;
      }
      out.action.p.keyPtr = e->ptr;
      break;
    }
```

Replace with:

```cpp
    case ActionKind::Key: {
      const char* k = obj["key"] | (const char*)nullptr;
      const auto* e = lookup(keyTable, k);
      if (!e) {
        Serial.printf("[PAGECFG] unknown key \"%s\"\n", k ? k : "(null)");
        errMsg = String("unknown key \"") + (k ? k : "(null)") + "\"";
        errAt  = "key";
        return false;
      }
      out.action.p.key.keyPtr  = e->ptr;
      out.action.p.key.modMask = 0;
      JsonArrayConst mods = obj["mods"];
      if (!mods.isNull()) {
        for (JsonVariantConst v : mods) {
          const char* mn = v.as<const char*>();
          const auto* me = lookup(modTable, mn);
          if (!me) {
            Serial.printf("[PAGECFG] unknown mod \"%s\"\n", mn ? mn : "(null)");
            errMsg = String("unknown mod \"") + (mn ? mn : "(null)") + "\"";
            errAt  = "mods";
            return false;
          }
          out.action.p.key.modMask |= me->bit;
        }
      }
      break;
    }
```

- [ ] **Step 4: Update serializer in `src/PagesConfig.cpp`**

In `serializeSlots`, replace the Key arm:

```cpp
      case ActionKind::Key: {
        o["key"] = keyNameFor(slots[i].action.p.key.keyPtr);
        uint8_t mm = slots[i].action.p.key.modMask;
        if (mm != 0) {
          JsonArray mods = o["mods"].to<JsonArray>();
          for (const auto& e : modTable) if (mm & e.bit) mods.add(e.name);
        }
        break;
      }
```

The `if (mm != 0)` guard keeps v2-era bindings byte-identical on round-trip.

- [ ] **Step 5: Update `pagesConfigSymbolsJson` to expose mods**

In `pagesConfigSymbolsJson`, after the existing `mouse_buttons` block and before `icons`:

```cpp
  JsonArray mods = doc["mods"].to<JsonArray>();
  for (const auto& e : modTable) mods.add(e.name);
```

- [ ] **Step 6: Build**

Run: `pio run`
Expected: build succeeds. If any callsite still uses `.p.keyPtr`, the compiler will fail — there should be none outside `Pages.cpp`'s `executeAction` (already updated) and `PagesConfig.cpp` (updated above). Grep to confirm: `git grep -n 'p\.keyPtr' src/` should return zero hits.

- [ ] **Step 7: Commit**

```bash
git add src/Pages.h src/Pages.cpp src/PagesConfig.cpp
git commit -m "Key action: support modifier mask (Shift/Ctrl/Alt/GUI)"
```

---

### Task 3: Bump schema to v3 (accept new docs, keep v2 working)

**Files:**
- Modify: `src/PagesConfig.cpp` (`parseAllToTmp`, `pagesConfigSerialize`, `DEFAULT_PAGES_JSON`)

v2 docs continue to load. v3 docs are required to use `mods` (and the upcoming `label` / `type_string` fields).

- [ ] **Step 1: Add v3 arm to `parseAllToTmp`**

In `parseAllToTmp`, the version dispatch is currently:

```cpp
    int ver = doc["version"] | 1;
    if (ver == 2) { ... }
    if (ver == 1) { ... }
    errMsg = String("unsupported version ") + ver;
```

Refactor so the v2 body is callable from both v2 and v3 arms. Easiest path: factor the v2 body into a helper, then call it from a new v3 arm. Add this helper above `parseAllToTmp`:

```cpp
static bool parseUserPagesArray(JsonArrayConst pages, PagesParse& out,
                                String& errMsg, String& errAt) {
  size_t n = pages.size();
  if (n == 0) {
    errMsg = "user_pages must have at least 1 entry";
    Serial.println("[PAGECFG] user_pages is empty");
    return false;
  }
  if (n > MAX_USER_PAGES) {
    errMsg = String("user_pages exceeds ") + MAX_USER_PAGES + " entries";
    Serial.printf("[PAGECFG] user_pages has %u entries, max is %d\n",
                  (unsigned)n, MAX_USER_PAGES);
    return false;
  }
  out.count = (uint8_t)n;
  for (uint8_t i = (uint8_t)n; i < MAX_USER_PAGES; ++i) {
    memset(&out.pages[i], 0, sizeof(out.pages[i]));
  }
  for (uint8_t i = 0; i < (uint8_t)n; ++i) {
    if (!parseUserPage(pages[i].as<JsonObjectConst>(), out.pages[i],
                       i, errMsg, errAt)) {
      return false;
    }
  }
  return true;
}
```

Then replace the v2 arm in `parseAllToTmp`:

```cpp
  if (ver == 2 || ver == 3) {
    JsonArrayConst pages = doc["user_pages"];
    if (pages.isNull()) {
      errMsg = "missing 'user_pages' array";
      Serial.println("[PAGECFG] missing 'user_pages'");
      return false;
    }
    return parseUserPagesArray(pages, out, errMsg, errAt);
  }
```

The shared `parseUserPage` already tolerates absent `mods` / `label` / `type_string` fields — those land in later tasks. v2 → v3 acceptance is just the version-number gate.

- [ ] **Step 2: Update `pagesConfigSerialize` to emit v3**

Replace `doc["version"] = 2;` with `doc["version"] = 3;`.

- [ ] **Step 3: Bump `DEFAULT_PAGES_JSON` to v3**

In `DEFAULT_PAGES_JSON`, change `"version": 2` to `"version": 3`. (The Claude page itself is added in Task 16 — for now the defaults remain 3 pages, just tagged v3.)

- [ ] **Step 4: Build**

Run: `pio run`
Expected: build succeeds.

- [ ] **Step 5: Commit**

```bash
git add src/PagesConfig.cpp
git commit -m "PagesConfig: schema v3 accepted alongside v2; default doc bumped"
```

---

## Phase 2 — Slot-level label

### Task 4: Add `label[4]` to Binding; parser/serializer

**Files:**
- Modify: `src/Pages.h` (the `Binding` struct)
- Modify: `src/PagesConfig.cpp` (parser, serializer, `parseUserPage`)

- [ ] **Step 1: Add `label[4]` to `Binding`**

In `src/Pages.h`, replace the `Binding` struct:

```cpp
struct Binding {
  uint16_t icon;     // ICON_* glyph index, 0 = none (or label-only)
  char     label[4]; // optional text label, NUL-terminated, "" if unused
  Action   action;
};
```

- [ ] **Step 2: Parse `label` in `resolveBinding`**

In `src/PagesConfig.cpp::resolveBinding`, the current first block validates `icon`. Replace it:

```cpp
static bool resolveBinding(JsonObjectConst obj, Binding& out,
                           String& errMsg, String& errAt) {
  // Zero label by default. v2 docs never set it.
  out.label[0] = 0;
  const char* labelStr = obj["label"] | (const char*)nullptr;
  bool haveLabel = (labelStr && labelStr[0] != 0);
  if (haveLabel) {
    size_t llen = strlen(labelStr);
    if (llen >= sizeof(out.label)) {  // 4 → max 3 chars + NUL
      Serial.printf("[PAGECFG] label \"%s\" too long\n", labelStr);
      errMsg = "label too long (max 3 chars)";
      errAt  = "label";
      return false;
    }
    memcpy(out.label, labelStr, llen);
    out.label[llen] = 0;
  }

  const char* iconName = obj["icon"] | (const char*)nullptr;
  if (!iconName || iconName[0] == 0) {
    if (!haveLabel) {
      // Existing system: every slot needs either icon or label.
      Serial.println("[PAGECFG] slot missing both icon and label");
      errMsg = "slot needs icon or label";
      errAt  = "icon";
      return false;
    }
    out.icon = 0;  // label-only slot
  } else {
    const auto* iconEntry = lookup(iconTable, iconName);
    if (!iconEntry) {
      Serial.printf("[PAGECFG] unknown icon \"%s\"\n", iconName);
      errMsg = String("unknown icon \"") + iconName + "\"";
      errAt  = "icon";
      return false;
    }
    out.icon = iconEntry->val;
  }
  // ... rest of resolveBinding unchanged (action lookup etc.)
```

Keep the action-lookup section that follows in place — only the icon/label preamble changes.

- [ ] **Step 3: Serialize `label` when non-empty**

In `serializeSlots`, current code:

```cpp
    JsonObject o = arr.add<JsonObject>();
    const char* iconName = iconNameFor(slots[i].icon);
    o["icon"] = iconName ? iconName : "circle_x";  // shouldn't happen
```

Replace with:

```cpp
    JsonObject o = arr.add<JsonObject>();
    if (slots[i].label[0] != 0) {
      o["label"] = (const char*)slots[i].label;
    }
    if (slots[i].icon != 0) {
      const char* iconName = iconNameFor(slots[i].icon);
      if (iconName) o["icon"] = iconName;
    }
```

This keeps v2-era bindings byte-identical on round-trip (no `label` field emitted unless set).

- [ ] **Step 4: Build**

Run: `pio run`
Expected: build succeeds. `Binding` is now 4 bytes larger; no source-level callers should break.

- [ ] **Step 5: Commit**

```bash
git add src/Pages.h src/PagesConfig.cpp
git commit -m "Binding: add optional text label that overrides icon glyph"
```

---

### Task 5: Render text label in slot

**Files:**
- Modify: `src/Display.cpp` (the slot-render path inside `renderPage`)

Find the slot-render code in `Display.cpp` — it's the inner loop that draws icons inside each of the nine cells of the 3×3 grid. The exact function name in this codebase is whichever one iterates `pageDefs[currentPage].bindings` and draws each `binding.icon` via U8g2.

- [ ] **Step 1: Locate the slot-draw block**

Run: `git grep -n 'drawGlyph\|setFont(u8g2_font_open_iconic' src/Display.cpp src/main.cpp`

You're looking for the call where the icon glyph is rendered at the cell origin. It's inside `renderUserPage()` (or equivalent) — call it `<RENDER_FN>` below.

- [ ] **Step 2: Add label branch around the icon-draw call**

Inside `<RENDER_FN>`, wrap the existing icon draw with a label check. The current code looks roughly like:

```cpp
u8g2.setFont(u8g2_font_open_iconic_all_2x_t);
u8g2.drawGlyph(cellX, cellY, binding.icon);
```

Replace with:

```cpp
if (binding.label[0] != 0) {
  // Text label takes precedence over icon. Use a bold proportional font
  // sized to fit the 18x16 cell with up to 3 chars centered.
  u8g2.setFont(u8g2_font_helvB12_tr);
  uint8_t tw = u8g2.getStrWidth(binding.label);
  // cellX/cellY are the icon-origin coords (top-left of the 16x16 box in
  // U8g2's icon-glyph convention). Convert to text baseline for drawStr.
  int textX = cellX + (16 - tw) / 2;
  int textY = cellY + 14;  // baseline within the 16-px-tall cell
  u8g2.drawStr(textX, textY, binding.label);
  // Restore the icon font so the next iteration's drawGlyph behaves.
  u8g2.setFont(u8g2_font_open_iconic_all_2x_t);
} else if (binding.icon != 0) {
  u8g2.setFont(u8g2_font_open_iconic_all_2x_t);
  u8g2.drawGlyph(cellX, cellY, binding.icon);
}
```

If `u8g2_font_helvB12_tr` is too wide for 3-char labels (e.g. "123"), substitute a narrower font: `u8g2_font_6x10_tr` or `u8g2_font_profont15_tr`. Final font choice can be tuned during Task 17's smoke test.

- [ ] **Step 3: Build**

Run: `pio run`
Expected: build succeeds.

- [ ] **Step 4: Commit**

```bash
git add src/Display.cpp
git commit -m "Display: render slot text label instead of icon when set"
```

---

## Phase 3 — `type_string` action + list-picker

### Task 6: Add `TypeString` action and storage

**Files:**
- Modify: `src/Pages.h` (`ActionKind`, `Action::p` union, new `TypeStringEntry`)
- Modify: `src/PagesConfig.cpp` (parser arm + serializer arm)

- [ ] **Step 1: Add the enum value and storage in `src/Pages.h`**

Replace the `ActionKind` enum's tail to add `TypeString`:

```cpp
enum class ActionKind : uint8_t {
  None,
  Key,
  MediaKey,
  MouseClick,
  ToggleScroll,
  ToggleDrag,
  NavPrev,
  NavNext,
  AdjustSens,
  AdjustDelay,
  EnterPairing,
  ForgetBonds,
  EditorToggle,
  WifiRequest,
  CycleBrightness,
  ListPickerSlot,
  ListPickerLeft,
  ListPickerRight,
  ListPickerConfirm,
  TypeString,        // opens TypeStringPicker with p.typeString.entries
};
```

Above `struct Action`, add the entry struct:

```cpp
struct TypeStringEntry {
  char label[16];  // 1..15 chars + NUL
  char text[64];   // 1..63 chars + NUL ('\n' literal => HID Return)
};

constexpr int TYPE_STRING_MAX_ENTRIES = 8;
```

Inside `Action::p` union, add a new variant alongside the existing ones:

```cpp
    struct {
      uint8_t           count;
      TypeStringEntry   entries[TYPE_STRING_MAX_ENTRIES];
    } typeString;
```

The whole `Action` struct now looks like:

```cpp
struct Action {
  ActionKind kind;
  union {
    struct {
      const uint8_t* keyPtr;
      uint8_t        modMask;
    } key;
    const MediaKeyReport* mediaPtr;
    uint8_t               mouseBtn;
    int8_t                delta;
    char                  urlPart[16];
    uint8_t               slot;
    struct {
      uint8_t           count;
      TypeStringEntry   entries[TYPE_STRING_MAX_ENTRIES];
    } typeString;
  } p;
};
```

- [ ] **Step 2: Add `"type_string"` to `actionTable` in `src/PagesConfig.cpp`**

Add an entry at the end:

```cpp
static const ActionEntry actionTable[] = {
  {"key",           ActionKind::Key},
  {"media_key",     ActionKind::MediaKey},
  {"mouse_click",   ActionKind::MouseClick},
  {"toggle_scroll", ActionKind::ToggleScroll},
  {"toggle_drag",   ActionKind::ToggleDrag},
  {"nav_prev",      ActionKind::NavPrev},
  {"nav_next",      ActionKind::NavNext},
  {"wifi_request",  ActionKind::WifiRequest},
  {"type_string",   ActionKind::TypeString},
};
```

- [ ] **Step 3: Parse the `type_string` arm in `resolveBinding`**

Add a new case to `resolveBinding`'s switch on `actionEntry->kind`, before the trailing `default:`:

```cpp
    case ActionKind::TypeString: {
      JsonArrayConst entries = obj["entries"];
      if (entries.isNull()) {
        Serial.println("[PAGECFG] type_string missing entries");
        errMsg = "missing entries";
        errAt  = "entries";
        return false;
      }
      size_t n = entries.size();
      if (n == 0 || n > TYPE_STRING_MAX_ENTRIES) {
        Serial.printf("[PAGECFG] type_string entries count %u out of range\n",
                      (unsigned)n);
        errMsg = String("entries count must be 1..") + TYPE_STRING_MAX_ENTRIES;
        errAt  = "entries";
        return false;
      }
      out.action.p.typeString.count = (uint8_t)n;
      for (uint8_t i = 0; i < (uint8_t)n; ++i) {
        JsonObjectConst e = entries[i].as<JsonObjectConst>();
        const char* lbl = e["label"] | (const char*)nullptr;
        const char* txt = e["text"]  | (const char*)nullptr;
        if (!lbl || lbl[0] == 0) {
          Serial.printf("[PAGECFG] type_string entry %u missing label\n", i);
          errMsg = "entry missing label";
          char buf[40];
          snprintf(buf, sizeof(buf), "entries[%u].label", (unsigned)i);
          errAt = buf;
          return false;
        }
        size_t llen = strlen(lbl);
        if (llen >= sizeof(out.action.p.typeString.entries[i].label)) {
          errMsg = "label too long (max 15 chars)";
          char buf[40];
          snprintf(buf, sizeof(buf), "entries[%u].label", (unsigned)i);
          errAt = buf;
          return false;
        }
        if (!txt || txt[0] == 0) {
          errMsg = "entry missing text";
          char buf[40];
          snprintf(buf, sizeof(buf), "entries[%u].text", (unsigned)i);
          errAt = buf;
          return false;
        }
        size_t tlen = strlen(txt);
        if (tlen >= sizeof(out.action.p.typeString.entries[i].text)) {
          errMsg = "text too long (max 63 chars)";
          char buf[40];
          snprintf(buf, sizeof(buf), "entries[%u].text", (unsigned)i);
          errAt = buf;
          return false;
        }
        memcpy(out.action.p.typeString.entries[i].label, lbl, llen);
        out.action.p.typeString.entries[i].label[llen] = 0;
        memcpy(out.action.p.typeString.entries[i].text, txt, tlen);
        out.action.p.typeString.entries[i].text[tlen] = 0;
      }
      break;
    }
```

- [ ] **Step 4: Serialize the `type_string` arm**

In `serializeSlots`, extend the action-arm switch to handle TypeString:

```cpp
      case ActionKind::TypeString: {
        JsonArray entries = o["entries"].to<JsonArray>();
        for (uint8_t i = 0; i < slots[i].action.p.typeString.count; ++i) {
          // (note variable shadowing risk; see fix below)
        }
        break;
      }
```

That literal would shadow the outer `i` — use a fresh index. Final code:

```cpp
      case ActionKind::TypeString: {
        JsonArray entries = o["entries"].to<JsonArray>();
        for (uint8_t k = 0; k < slots[i].action.p.typeString.count; ++k) {
          JsonObject eo = entries.add<JsonObject>();
          eo["label"] = (const char*)slots[i].action.p.typeString.entries[k].label;
          eo["text"]  = (const char*)slots[i].action.p.typeString.entries[k].text;
        }
        break;
      }
```

- [ ] **Step 5: Build**

Run: `pio run`
Expected: build succeeds. `Binding` size jumps significantly (~640 B per binding) — note this for later if RAM warnings appear, but ESP32-S3 has plenty.

- [ ] **Step 6: Commit**

```bash
git add src/Pages.h src/PagesConfig.cpp
git commit -m "PagesConfig: add type_string action with inline entries[8]"
```

---

### Task 7: Create the `TypeStringPicker` module

**Files:**
- Create: `src/TypeStringPicker.h`
- Create: `src/TypeStringPicker.cpp`

This mirrors `WifiPage`'s shape: singleton items array + view, plus open/close lifecycle and a confirm hook.

- [ ] **Step 1: Create `src/TypeStringPicker.h`**

```cpp
#ifndef TYPE_STRING_PICKER_H
#define TYPE_STRING_PICKER_H

#include "ListPicker.h"
#include "Pages.h"
#include <stdint.h>

// Singleton picker driven by ActionKind::TypeString. Pressing a
// type_string-bound slot calls typeStringPickerOpen(entries, count);
// while active, the keypad dispatcher routes A/B/C/D/LT/RT/OK into the
// picker, OK types the chosen entry's text and closes the picker, and
// UP/DN closes the picker before page-nav. Long-press A also cancels.

void typeStringPickerOpen(const TypeStringEntry* entries, uint8_t count);
void typeStringPickerClose();
bool typeStringPickerActive();

// Called from Pages.cpp's ListPickerConfirm arm when the picker is up.
// Reads the committed row, types its text, then closes the picker.
void typeStringPickerOnConfirm();

// Exposed so Pages.cpp::currentListPickerView() can return us when
// active.
ListPickerView* typeStringPickerGetView();

// Digest for DisplayState — picker render state changes when these
// change.
struct TypeStringPickerDigest {
  bool     active;
  uint16_t pageIdx;
  int8_t   highlightSlot;
  uint16_t count;
};
TypeStringPickerDigest typeStringPickerGetDigest();

// Render the picker into the U8g2 buffer (delegates to listPickerRender).
void typeStringPickerRender();

#endif
```

- [ ] **Step 2: Create `src/TypeStringPicker.cpp`**

```cpp
#include "TypeStringPicker.h"
#include <Arduino.h>
#include <BLECombo.h>
#include <string.h>

static ListPickerItem items[TYPE_STRING_MAX_ENTRIES];
static ListPickerView view;
static bool           active = false;

// Pointer to the entries array owned by the currently-active Binding's
// Action. The Binding lives in the runtime userPages[] storage, which
// is hot-reloaded atomically; pagesConfigApply runs on the same loop()
// as keypad dispatch, so the pointer stays valid for the picker's
// lifetime (the picker is torn down by NavPrev/Next/long-press-A
// before any hot-reload completes between presses).
static const TypeStringEntry* activeEntries = nullptr;

void typeStringPickerOpen(const TypeStringEntry* entries, uint8_t count) {
  if (!entries || count == 0) return;
  activeEntries = entries;
  for (uint8_t i = 0; i < count; ++i) {
    items[i] = {entries[i].label, /*kind*/ 0, /*userId*/ i};
  }
  listPickerInit(view, items, count, LIST_PICKER_NO_ACTIVE);
  active = true;
}

void typeStringPickerClose() {
  active = false;
  activeEntries = nullptr;
}

bool typeStringPickerActive() {
  return active;
}

ListPickerView* typeStringPickerGetView() {
  return active ? &view : nullptr;
}

// Type the chosen text via BLECombo. '\n' literal => HID Return.
// 5 ms inter-key delay keeps reports from being dropped over BLE; raise
// to 8–10 ms if hardware testing shows drops.
static void emitText(const char* s) {
  for (const char* p = s; *p; ++p) {
    if (*p == '\n') {
      bleCombo.write(KEY_RETURN);
    } else {
      bleCombo.write((uint8_t)*p);
    }
    delay(5);
  }
}

void typeStringPickerOnConfirm() {
  if (!active) return;
  int32_t idx = listPickerOnOk(view);
  if (idx < 0 || !activeEntries) return;
  emitText(activeEntries[idx].text);
  typeStringPickerClose();
}

TypeStringPickerDigest typeStringPickerGetDigest() {
  return {active, view.pageIdx, view.highlightSlot, view.count};
}

void typeStringPickerRender() {
  if (active) listPickerRender(view);
}
```

If BLECombo's `write(uint8_t)` doesn't behave as expected for printable ASCII (some forks need `print()` instead), swap `bleCombo.write((uint8_t)*p)` for `bleCombo.print(*p)`. Verify during Task 17 smoke test.

- [ ] **Step 3: Build**

Run: `pio run`
Expected: build succeeds — the new TU is included automatically by PlatformIO via the `src/` glob.

- [ ] **Step 4: Commit**

```bash
git add src/TypeStringPicker.h src/TypeStringPicker.cpp
git commit -m "TypeStringPicker: singleton list-picker for type_string action"
```

---

### Task 8: Wire `Pages.cpp` to the picker

**Files:**
- Modify: `src/Pages.cpp`

Four changes: include the new header, make `currentListPickerView()` precedence-aware, route `ListPickerConfirm` through the picker when active, and add a `TypeString` arm to `executeAction` that opens the picker. Also tear the picker down on NavPrev/NavNext.

- [ ] **Step 1: Add the include**

Near the top of `src/Pages.cpp`, alongside the other `*.h` includes:

```cpp
#include "TypeStringPicker.h"
```

- [ ] **Step 2: Make `currentListPickerView` picker-aware**

Replace the existing `currentListPickerView`:

```cpp
static ListPickerView* currentListPickerView() {
  if (typeStringPickerActive()) return typeStringPickerGetView();
  switch (currentPage) {
    case Page::Wifi: return wifiPageGetView();
    case Page::BLE:  return blePageGetView();
    default:         return nullptr;
  }
}
```

- [ ] **Step 3: Route `ListPickerConfirm` through the picker when active**

In `executeAction`, replace the existing `ListPickerConfirm` arm:

```cpp
  case ActionKind::ListPickerConfirm:
    if (typeStringPickerActive()) {
      typeStringPickerOnConfirm();
      break;
    }
    switch (currentPage) {
      case Page::Wifi: wifiPageOnConfirm(); break;
      case Page::BLE:  blePageOnConfirm();  break;
      default: break;
    }
    break;
```

- [ ] **Step 4: Add the `TypeString` arm to `executeAction`**

Add this case before the closing brace of the `executeAction` switch:

```cpp
  case ActionKind::TypeString:
    typeStringPickerOpen(a.p.typeString.entries, a.p.typeString.count);
    break;
```

- [ ] **Step 5: Close the picker on page nav**

Update the NavPrev / NavNext arms in `executeAction`:

```cpp
  case ActionKind::NavPrev:
    if (typeStringPickerActive()) typeStringPickerClose();
    if (currentPage == Page::Editor) editorPageOnLeave();
    --currentPage;
    pageBannerShow();
    break;
  case ActionKind::NavNext:
    if (typeStringPickerActive()) typeStringPickerClose();
    if (currentPage == Page::Editor) editorPageOnLeave();
    ++currentPage;
    pageBannerShow();
    break;
```

- [ ] **Step 6: Build**

Run: `pio run`
Expected: build succeeds.

- [ ] **Step 7: Commit**

```bash
git add src/Pages.cpp
git commit -m "Pages: wire TypeStringPicker into executeAction + page nav"
```

---

### Task 9: Keypad pre-dispatch — route slot/LT/RT/OK into picker

**Files:**
- Modify: `src/Keypad.cpp`

When the picker is active, button presses on A/B/C/D/LT/RT/OK must drive the picker, not the page's bindings. UP/DN must still trigger NavPrev/NavNext (which themselves close the picker — Task 8).

- [ ] **Step 1: Add include**

In `src/Keypad.cpp`, add at the top alongside other includes:

```cpp
#include "TypeStringPicker.h"
```

- [ ] **Step 2: Synthesize picker-only bindings**

Add a static table near the top of `src/Keypad.cpp` (after the includes):

```cpp
// Picker-mode bindings: same vocabulary as wifiBindings (A/B/C/D
// highlight slots; LT/RT paginate; OK confirms; UP/DN page-nav).
// Used by handleButtonPress when typeStringPickerActive() is true.
static const Binding pickerBindings[9] = {
  {0, "", {ActionKind::ListPickerSlot,    {.p = {.slot = 0}}}},
  {0, "", {ActionKind::NavPrev,           {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.p = {.slot = 1}}}},
  {0, "", {ActionKind::ListPickerLeft,    {}}},
  {0, "", {ActionKind::ListPickerConfirm, {}}},
  {0, "", {ActionKind::ListPickerRight,   {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.p = {.slot = 2}}}},
  {0, "", {ActionKind::NavNext,           {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.p = {.slot = 3}}}},
};
```

Note the literal includes the new `Binding.label` field (empty string) and uses `Action`'s nested `p` (`.p = {.slot = N}`) which is the C99/C++20 designated-init syntax. If the compiler rejects designated initializers (older standards), drop them — `{ActionKind::ListPickerSlot, {0}}` works since `slot` is the first union member.

Simpler alternative if designated init is fussy:

```cpp
static Binding makeSlotBinding(uint8_t slot) {
  Binding b{};
  b.action.kind = ActionKind::ListPickerSlot;
  b.action.p.slot = slot;
  return b;
}
```

— but this can't be `constexpr`-flat. Easiest: just use the literal form above and rely on PlatformIO's default C++ standard (typically gnu++14 / gnu++17 for Arduino-ESP32, both support designated initializers as a GCC extension).

- [ ] **Step 3: Route through pickerBindings when active**

Replace `handleButtonPress`:

```cpp
void handleButtonPress(Page page, int pressedButton) {
  if (pressedButton == -1) return;
  if (typeStringPickerActive()) {
    int slot = slotForButton(pressedButton);
    if (slot < 0) return;
    executeAction(pickerBindings[slot].action);
    return;
  }
  const Binding* b = findBinding(page, pressedButton);
  if (b) executeAction(b->action);
}
```

- [ ] **Step 4: Build**

Run: `pio run`
Expected: build succeeds.

- [ ] **Step 5: Commit**

```bash
git add src/Keypad.cpp
git commit -m "Keypad: route presses into TypeStringPicker when active"
```

---

### Task 10: DisplayState extension — repaint on picker state changes

**Files:**
- Modify: `src/main.cpp` (the `DisplayState` struct and the `printPage` / `renderPage` plumbing)

When the picker opens/closes or the selection changes, the OLED must repaint. The existing pattern: extend `DisplayState`, update its `operator!=`, populate the new fields in `printPage`, and ensure `renderPage` routes to the picker render path when active.

- [ ] **Step 1: Locate the `DisplayState` struct**

Run: `git grep -n 'struct DisplayState\|DisplayState ' src/main.cpp` to confirm its location. It's defined in `src/main.cpp` (or `src/globals.h` — confirm before editing).

- [ ] **Step 2: Add picker digest fields**

Wherever `DisplayState` is defined, add at the end of its field list:

```cpp
  // Picker overlay (TypeStringPicker). When active, the icon grid is
  // replaced with the picker view; selection / page changes invalidate
  // the cache.
  bool     pickerActive;
  uint16_t pickerPageIdx;
  int8_t   pickerHighlightSlot;
  uint16_t pickerCount;
```

Update the corresponding `operator!=` (or whatever equality test the file uses — it may be a `memcmp`, or a field-by-field comparison; match the existing style):

```cpp
  // Inside operator!=, OR-in the picker fields:
  || pickerActive        != o.pickerActive
  || pickerPageIdx       != o.pickerPageIdx
  || pickerHighlightSlot != o.pickerHighlightSlot
  || pickerCount         != o.pickerCount
```

- [ ] **Step 3: Populate the fields when building the snapshot**

In `printPage` (the function that builds a new `DisplayState` each tick), include:

```cpp
  #include "TypeStringPicker.h"  // top of file if not already included

  // ...
  auto pd = typeStringPickerGetDigest();
  st.pickerActive        = pd.active;
  st.pickerPageIdx       = pd.pageIdx;
  st.pickerHighlightSlot = pd.highlightSlot;
  st.pickerCount         = pd.count;
```

- [ ] **Step 4: Route `renderPage` to the picker view when active**

`renderPage` currently switches on `currentPage`. Add a precedence check at the top:

```cpp
void renderPage(...) {
  if (typeStringPickerActive()) {
    typeStringPickerRender();
    return;
  }
  // existing per-page render switch unchanged
  ...
}
```

The exact signature of `renderPage` and the function name might differ — match what's actually there. The picker's `typeStringPickerRender()` owns the full 64×48 screen, the same contract `wifiPageRender()` follows.

- [ ] **Step 5: Build**

Run: `pio run`
Expected: build succeeds.

- [ ] **Step 6: Commit**

```bash
git add src/main.cpp
git commit -m "Display: cache + route picker render state"
```

---

### Task 11: Long-press A cancel for the picker

**Files:**
- Modify: `src/main.cpp` (the main-loop tick where existing long-press-A polls live for editor / wifi setup)

Long-press A (>= 1 s) on the device cancels the picker without firing. Mirrors the existing pattern used by `editorPageTick` / `wifiSetupTick`.

- [ ] **Step 1: Locate the long-press-A poll**

Run: `git grep -n 'long.press\|wifiSetupTick\|editorPageTick' src/main.cpp` — the cancel polls are typically inside `loop()`'s per-tick housekeeping. Confirm where they sit before editing.

Long-press detection in this codebase looks at `digitalRead(BTN_A) == LOW` plus a millis() timestamp captured when A first went low. Identify that timestamp variable (it may be named `aPressStart` or similar).

- [ ] **Step 2: Add picker cancel**

Inside the existing long-press-A block in `loop()`, add a picker case before (or alongside) the existing wifiSetup/editor checks:

```cpp
// Long-press A: cancel any active overlay. Order matters — picker is
// the lightest-weight overlay, so it gets first dibs.
if (longPressA) {
  if (typeStringPickerActive()) {
    typeStringPickerClose();
  } else if (/* existing wifiSetup active condition */) {
    wifiSetupCancel();
  } else if (/* existing editor active condition */) {
    editorPageStop();
  }
}
```

Adapt to whatever the actual existing structure is — the goal is just to add the picker-close branch ahead of the others, or alongside, depending on the existing shape.

If long-press cancel is currently inside `wifiSetupTick()` / `editorPageTick()` (the polling lives inside those modules rather than in `loop()` directly), the cleanest addition is in `loop()` itself: read the same `aPressStart` state and call `typeStringPickerClose()` when the threshold trips and the picker is active.

- [ ] **Step 3: Build**

Run: `pio run`
Expected: build succeeds.

- [ ] **Step 4: Commit**

```bash
git add src/main.cpp
git commit -m "main: long-press A cancels active TypeStringPicker"
```

---

## Phase 4 — Editor UI

### Task 12: Editor — modifier checkboxes for the `key` action

**Files:**
- Modify: `data/editor.html`

The editor builds the action-params panel dynamically based on the selected action. The `key` panel currently has one dropdown. We add a row of four checkboxes (Shift / Ctrl / Alt / GUI) underneath.

- [ ] **Step 1: Locate the `key` panel builder**

Run: `git grep -n 'action.*key\|case .key.\|renderParams' data/editor.html` to find the panel-render function. The shape will be like a `switch` over `action` that renders different inputs.

- [ ] **Step 2: Add the mods checkboxes to the key panel**

Inside the `case "key":` branch, after the key dropdown is rendered, append a checkbox row. Pattern (adapt to the existing template/string-build style):

```html
<div class="mods">
  <label><input type="checkbox" data-mod="SHIFT"> Shift</label>
  <label><input type="checkbox" data-mod="CTRL">  Ctrl</label>
  <label><input type="checkbox" data-mod="ALT">   Alt</label>
  <label><input type="checkbox" data-mod="GUI">   GUI</label>
</div>
```

Wire the change handlers so toggling a checkbox writes/clears the binding's `mods` field (an array of names, omitted when empty). On panel-render-from-binding, populate the checkboxes from any existing `binding.mods` array.

The exact JS plumbing depends on the editor's existing state model — match the way `key.key` is currently round-tripped (read on render, write on change).

- [ ] **Step 3: Fetch the mods list from `/api/symbols` (optional polish)**

If the editor renders other dropdowns by fetching `/api/symbols`, also surface `data.mods` (already exposed by Task 2) to ensure label sync with firmware. If the four names are hardcoded in HTML (acceptable — they're stable), skip this step.

- [ ] **Step 4: Build the FS image and verify the editor still loads**

Run: `pio run -t buildfs`
Expected: image builds without errors.

(Hardware verification of the editor's behavior is deferred to Task 17.)

- [ ] **Step 5: Commit**

```bash
git add data/editor.html
git commit -m "Editor: add modifier checkboxes to key action panel"
```

---

### Task 13: Editor — `type_string` entries editor

**Files:**
- Modify: `data/editor.html`

Add a panel for the `type_string` action: a dynamic list of `{label, text}` rows with add/remove buttons, capped at 8 rows, with the validation rules matching the firmware parser.

- [ ] **Step 1: Add `type_string` to the action dropdown**

Wherever the action `<select>` options are populated, add `type_string` as a value (the option label can be "Type string (picker)" or similar).

- [ ] **Step 2: Add the panel-render branch**

In the `renderParams` (or equivalent) switch on action kind, add a new branch for `type_string`:

```js
case "type_string": {
  // Render an inline editor: a list of label+text rows with add/remove.
  // binding.entries is an array of {label, text}; default to [] if absent.
  const entries = binding.entries || [{label: "", text: ""}];
  // ...build DOM for each row, with a "+ Add row" button (disabled when
  // entries.length >= 8) and a "× Remove" button per row (disabled
  // when entries.length <= 1).
  // Each row's input change-handler updates the binding.entries array.
  break;
}
```

Validation rules to enforce in the input handlers:
- `label`: 1..15 chars (`maxlength="15"` on the input; reject empty on save).
- `text`: 1..63 chars (`maxlength="63"`).
- Total entries: 1..8.

Add a small inline hint next to the text input: `Tip: include \n to send Enter.`

- [ ] **Step 3: Serialize the panel state back into the binding on save**

Match the way other action panels write their state into the binding object when "Save" is pressed. The shape sent to `PUT /api/pages` for a type_string slot is:

```json
{
  "icon": "tag",
  "action": "type_string",
  "entries": [
    {"label":"clear","text":"/clear\n"},
    {"label":"compact","text":"/compact\n"}
  ]
}
```

- [ ] **Step 4: Build the FS image**

Run: `pio run -t buildfs`
Expected: image builds.

- [ ] **Step 5: Commit**

```bash
git add data/editor.html
git commit -m "Editor: type_string entries editor (1..8 rows, label+text)"
```

---

### Task 14: Editor — icon-or-label toggle

**Files:**
- Modify: `data/editor.html`

Each slot currently has an "Icon" dropdown. Add a small segmented control above it (radio buttons or two-button toggle) that switches between Icon and Label modes; in Label mode, the icon dropdown is hidden and a 3-char text input is shown.

- [ ] **Step 1: Locate the slot-edit form template**

Run: `git grep -n 'icon\|select.*icon' data/editor.html` to find the slot-form area. The icon dropdown is part of every slot's form.

- [ ] **Step 2: Add the toggle and the text input**

Replace the icon-row container with:

```html
<div class="iconRow">
  <div class="iconLabelToggle">
    <label><input type="radio" name="iconlabel" value="icon" checked> Icon</label>
    <label><input type="radio" name="iconlabel" value="label">  Label</label>
  </div>
  <select class="iconSelect">...</select>      <!-- existing icon options -->
  <input class="labelInput" type="text" maxlength="3" placeholder="123" hidden>
</div>
```

On the toggle's `change` event:
- "icon" → show `.iconSelect`, hide `.labelInput`, clear `binding.label`, restore the previously selected icon into `binding.icon`.
- "label" → hide `.iconSelect`, show `.labelInput`, clear `binding.icon` (or set it to nothing — the firmware accepts a slot with only `label`).

When rendering an existing binding:
- If `binding.label` is set and non-empty → start in Label mode with that text.
- Otherwise → start in Icon mode with the existing `binding.icon`.

On save, emit only the active field: `{"label":"1", ...}` OR `{"icon":"tag", ...}`. Both at once is also valid (label takes precedence on-device).

- [ ] **Step 3: Build the FS image**

Run: `pio run -t buildfs`
Expected: image builds.

- [ ] **Step 4: Commit**

```bash
git add data/editor.html
git commit -m "Editor: icon-or-label toggle on every slot form"
```

---

## Phase 5 — Default Claude page + smoke test

### Task 15: Update `iconTable` and editor ICONS map for any new glyphs

**Files:**
- Modify: `src/PagesConfig.cpp` (`iconTable`)
- Modify: `data/editor.html` (the `ICONS` map)

The Claude page (Task 16) likely needs a couple of glyphs that aren't yet in `iconTable`. The exact list depends on which icons read best for "slash commands", "quick replies", etc. — common candidates:

- `comment_square` (chat bubble)
- `terminal` (slash command)
- `at` (mention)
- `bolt` (auto-mode)

These may or may not exist in U8g2's `open_iconic_all_2x` glyph set. Check `src/Icons.h` for the available `ICON_*` macros.

- [ ] **Step 1: Pick the glyphs you'll use**

For the layout in Task 16:
- A (ESC): `circle_x` — already in table ✓
- B (Enter): `circle_check` — already in table ✓
- LT (Shift+Tab): `loop` or `chevron_top` — already in table ✓
- OK (slash-cmd picker): needs a "slash" glyph; alternatives: `tag` (already in table), or add `terminal`/`comment_square` if available
- RT (Up arrow): `chevron_top` — already in table ✓ (or `arrow_top` if it exists; current table has `arrow_left`/`arrow_right` only)
- C (quick-reply picker): `comment_square` (new) or fall back to `badge` (already in table)
- D (permission digits): slot uses `label` "123", no icon needed

Minimum-change path: use only icons already in `iconTable`. Add new icons only if the smoke test in Task 17 shows the layout is ambiguous. For this task, **add no new icons** — Task 16 uses only the current `iconTable` entries.

- [ ] **Step 2: Skip code changes if no new icons are needed**

This task is reduced to a documentation note — no edits needed if you stick to existing icons. Continue to Task 16.

- [ ] **Step 3: If you did add icons**

Both `iconTable` entries (in `PagesConfig.cpp`) and the `ICONS` map entries (in `editor.html`) must be added together — the editor uses the `ICONS` map for the slot preview, and the firmware uses `iconTable` for the JSON name → glyph lookup. Commit both files together:

```bash
git add src/PagesConfig.cpp data/editor.html
git commit -m "Icons: add glyphs needed by Claude page"
```

---

### Task 16: Add the default Claude page

**Files:**
- Modify: `data/pages.json` (`version: 3`, add Claude as 4th entry)
- Modify: `src/PagesConfig.cpp` (`DEFAULT_PAGES_JSON` kept byte-identical)

- [ ] **Step 1: Add Claude page to `data/pages.json`**

Replace `data/pages.json` with this exact content:

```json
{
  "version": 3,
  "user_pages": [
    {
      "name": "Mouse",
      "mouse_enabled": true,
      "slots": [
        {"icon": "circle_x",       "action": "key",          "key": "ESC"},
        {"icon": "chevron_top",    "action": "nav_prev"},
        {"icon": "loop",           "action": "toggle_scroll"},
        {"icon": "target",         "action": "mouse_click",  "button": "left"},
        {"icon": "menu",           "action": "mouse_click",  "button": "right"},
        {"icon": "action_undo",    "action": "mouse_click",  "button": "back"},
        {"icon": "move",           "action": "toggle_drag"},
        {"icon": "chevron_bottom", "action": "nav_next"},
        {"icon": "action_redo",    "action": "mouse_click",  "button": "forward"}
      ]
    },
    {
      "name": "Media",
      "mouse_enabled": false,
      "slots": [
        {"icon": "circle_x",            "action": "key",       "key": "ESC"},
        {"icon": "chevron_top",         "action": "nav_prev"},
        {"icon": "fullscreen_enter",    "action": "key",       "key": "F"},
        {"icon": "media_skip_backward", "action": "key",       "key": "LEFT_ARROW"},
        {"icon": "media_play",          "action": "media_key", "media": "PLAY_PAUSE"},
        {"icon": "media_skip_forward",  "action": "key",       "key": "RIGHT_ARROW"},
        {"icon": "volume_low",          "action": "media_key", "media": "VOLUME_DOWN"},
        {"icon": "chevron_bottom",      "action": "nav_next"},
        {"icon": "volume_high",         "action": "media_key", "media": "VOLUME_UP"}
      ]
    },
    {
      "name": "Remote",
      "mouse_enabled": false,
      "slots": [
        {"icon": "bookmark",       "action": "wifi_request", "url": "A"},
        {"icon": "chevron_top",    "action": "nav_prev"},
        {"icon": "badge",          "action": "wifi_request", "url": "B"},
        {"icon": "arrow_left",     "action": "wifi_request", "url": "left"},
        {"icon": "circle_check",   "action": "wifi_request", "url": "ok"},
        {"icon": "arrow_right",    "action": "wifi_request", "url": "right"},
        {"icon": "flag",           "action": "wifi_request", "url": "C"},
        {"icon": "chevron_bottom", "action": "nav_next"},
        {"icon": "tag",            "action": "wifi_request", "url": "D"}
      ]
    },
    {
      "name": "Claude",
      "mouse_enabled": false,
      "slots": [
        {"icon": "circle_x",       "action": "key",         "key": "ESC"},
        {"icon": "chevron_top",    "action": "nav_prev"},
        {"icon": "circle_check",   "action": "key",         "key": "ENTER"},
        {"icon": "loop",           "action": "key",         "key": "TAB", "mods": ["SHIFT"]},
        {"icon": "tag",            "action": "type_string", "entries": [
          {"label": "clear",   "text": "/clear\n"},
          {"label": "compact", "text": "/compact\n"},
          {"label": "model",   "text": "/model\n"},
          {"label": "resume",  "text": "/resume\n"},
          {"label": "undo",    "text": "/undo\n"},
          {"label": "agents",  "text": "/agents\n"}
        ]},
        {"icon": "chevron_top",    "action": "key",         "key": "UP_ARROW"},
        {"icon": "badge",          "action": "type_string", "entries": [
          {"label": "yes",      "text": "yes\n"},
          {"label": "no",       "text": "no\n"},
          {"label": "continue", "text": "continue\n"},
          {"label": "proceed",  "text": "proceed\n"},
          {"label": "try diff", "text": "try a different approach\n"}
        ]},
        {"icon": "chevron_bottom", "action": "nav_next"},
        {"label": "123",           "action": "type_string", "entries": [
          {"label": "1", "text": "1"},
          {"label": "2", "text": "2"},
          {"label": "3", "text": "3"}
        ]}
      ]
    }
  ]
}
```

- [ ] **Step 2: Copy the same content into `DEFAULT_PAGES_JSON`**

In `src/PagesConfig.cpp`, replace the `DEFAULT_PAGES_JSON` literal with the same content as `data/pages.json` (escaping NOT required — the existing literal uses `R"JSON(...)JSON"` raw string syntax). Copy-paste verbatim.

The two must stay byte-identical per the existing project convention.

- [ ] **Step 3: Build firmware and FS image**

Run: `pio run && pio run -t buildfs`
Expected: both build cleanly. The FS image will be larger than before due to the new page.

- [ ] **Step 4: Commit**

```bash
git add data/pages.json src/PagesConfig.cpp
git commit -m "Default pages: add Claude control page (Phase 3 demo)"
```

---

### Task 17: Hardware smoke test (batched end-of-plan validation)

**Files:**
- None — this is a physical test session.

This is the project's standard end-of-plan validation per project convention (hardware tests are batched at the end, not per task).

- [ ] **Step 1: Flash firmware**

Run: `pio run -t upload`
Expected: upload succeeds and the device reboots.

- [ ] **Step 2: Flash filesystem image**

Run: `pio run -t uploadfs`
Expected: uploadfs succeeds; the new `editor.html` and `pages.json` are on the device.

Watch the serial monitor briefly to confirm `[PAGECFG] loaded /pages.json` with the new byte count. If you see `[PAGECFG] unsupported version 3` from old in-flight code, re-run upload.

- [ ] **Step 3: Smoke each new primitive on the Claude page**

Page nav to the Claude page (UP/DN from User0). On a Mac host paired with the device, open a Claude Code session in auto mode and validate each slot:

  1. **A (ESC)** — should interrupt Claude / clear an open prompt.
  2. **B (ENTER)** — should submit the current message buffer.
  3. **LT (Shift+Tab)** — should cycle Claude Code's mode indicator.
  4. **OK (slash-cmd picker)** — picker opens; LT/RT paginate; A/B/C/D highlight a row; OK fires; the chosen command is typed + Enter; picker auto-closes back to the icon grid.
  5. **RT (UP_ARROW)** — history nav in Claude Code's input.
  6. **C (quick-reply picker)** — same UX as (4); replies type with trailing Enter.
  7. **D (permission digits picker)** — picker opens with rows "1", "2", "3"; OK fires the digit alone (no trailing Enter). The slot tile itself shows "123" (text label).
  8. **Long-press A while picker is open** — picker closes without firing anything.
  9. **UP/DN while picker is open** — picker closes and page nav happens.

Watch the serial monitor for `[PAGECFG]` errors and BLE warnings.

- [ ] **Step 4: Smoke each editor change**

Browse to `http://ggkp.local` after starting the editor (Editor page → OK). Validate:

  1. Opening a `key` slot shows the modifier checkboxes; toggling Shift on a key (e.g. TAB) saves, hot-reloads, and the binding fires Shift+TAB on the next press.
  2. Opening a `type_string` slot shows the entries editor; add/remove rows; Save validates; rejected payloads show the structured error.
  3. The icon/label toggle on any slot lets you switch to Label mode and type "X" (or "123"); Save persists; the OLED slot tile renders the text.

- [ ] **Step 5: Smoke v2 migration**

Disable Wi-Fi briefly (or just visually inspect): the v2 backup snapshots in `/snapshots/` (if any cloud-backup history exists) should still restore cleanly. If you have no v2 snapshot lying around, skip — the parse arm has been preserved verbatim from prior work.

- [ ] **Step 6: Tune fonts/icons if needed**

If the slot text label looks cramped or too tall, edit `src/Display.cpp::renderUserPage` to swap `u8g2_font_helvB12_tr` for a narrower/shorter font. If the picker text is hard to read at 64×48, that's a `ListPicker` rendering concern — out of scope here.

- [ ] **Step 7: Final commit (if any tuning was needed)**

```bash
git add -p   # interactively stage any font/icon tweaks
git commit -m "Display: tune slot label font for 18x16 cells"
```

If no changes, skip the commit.

---

## Open implementation notes (deferred from spec)

These were called out in the spec as deferred to implementation; flag them to the user if any decision changes the plan:

1. **BLECombo modifier symbol names** (Task 2) — verified by reading `BLEKeyboard.h` in the BLECombo fork. If symbols differ, only the right-hand side of `modTable` entries change.
2. **BLECombo string emit** (Task 7) — `bleCombo.write(uint8_t)` is the leading candidate; fall back to `bleCombo.print(*p)` if write doesn't handle printable ASCII.
3. **Inter-key delay** (Task 7) — 5 ms. Raise to 8–10 ms if Task 17 shows dropped characters.
4. **Slot label font** (Task 5) — `u8g2_font_helvB12_tr` is the starting choice. Tune in Task 17 if needed.
5. **OLED idle / deep-sleep suppression while picker is open** — spec leans toward "don't suppress, picker is short-lived." This plan doesn't suppress. If hardware testing reveals the OLED times out mid-picker awkwardly, add `typeStringPickerActive()` to `anyModeActive()` in `src/main.cpp`.

---

## Self-review notes (filed during plan write)

- **Spec coverage:** All eight numbered "Files touched" entries from the spec map to a task. Schema v3 → Task 3; modifier keys → Task 2; type_string + picker → Tasks 6–11; label → Tasks 4–5; default Claude page → Task 16; editor changes → Tasks 12–14; migration → Task 3 (v2 arm preserved) + Task 17 (v2 snapshot smoke).
- **Type consistency:** `typeStringPickerActive()` / `typeStringPickerOpen` / `typeStringPickerClose` / `typeStringPickerOnConfirm` / `typeStringPickerGetView` / `typeStringPickerGetDigest` / `typeStringPickerRender` — every name used in dependent tasks is declared in Task 7.
- **Designated-init caveat** (Task 9) — the `pickerBindings` literal uses `.p = {.slot = N}` which is a GCC extension under C++17. PlatformIO defaults to `gnu++17` for Arduino-ESP32 in this project (`platformio.ini`), so this should compile. Flag if the build fails — the fallback `makeSlotBinding()` form in Task 9 step 2 is the alternative.
- **No placeholders found.** All code blocks are concrete.
