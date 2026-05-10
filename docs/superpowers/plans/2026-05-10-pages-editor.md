# Pages Editor Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build an on-device web editor for `/pages.json` so the user can edit Mouse/Media/Remote bindings from a browser at `http://ggkp.local`, without USB or `pio run -t uploadfs`.

**Architecture:** A new `Page::Editor` slot drives a state machine that brings up Wi-Fi STA + mDNS + a hand-rolled HTTP server only when the user enters the page. Server serves a single-file UI from LittleFS and a small JSON API. Hot-reload is safe because the server is polled from the same `loop()` as keypad dispatch (no concurrent reader/writer).

**Tech Stack:** Arduino-ESP32 (PlatformIO `esp32-s3-devkitc-1`), `WiFi.h` + `WiFiServer`, `ESPmDNS.h`, `LittleFS`, `ArduinoJson@7`, U8g2, NimBLE, BLECombo. No new `lib_deps`.

**Spec:** [`docs/superpowers/specs/2026-05-10-pages-editor-design.md`](../specs/2026-05-10-pages-editor-design.md)

**Hardware-test workflow:** No unit-test framework on this device. Each task ends with a build + flash + smoke-test step; the user has the device on their desk.

---

## Task 1: Refactor `Action::Params::urlPart` from `const char*` to `char[16]`

**Files:**
- Modify: `src/Pages.h:30-38` (the `Action::p` union)
- Modify: `src/Pages.cpp:174` (the `WifiRequest` arm of `executeAction`)
- Modify: `src/PagesConfig.cpp:191-201` (the `WifiRequest` resolve block)

**Why first:** This is a foundational refactor required for hot-reload (Section "Hot-reload safety" in the spec). It's a small change but touches the mouse/media/remote dispatch path, so we land it and confirm no regression before adding any new code.

- [ ] **Step 1: Change the union member type**

In `src/Pages.h`, replace:

```cpp
struct Action {
  ActionKind kind;
  union {
    const uint8_t*        keyPtr;
    const MediaKeyReport* mediaPtr;
    uint8_t               mouseBtn;
    int8_t                delta;
    const char*           urlPart;
    uint8_t               slot;     // ListPickerSlot row 0..3
  } p;
};
```

with:

```cpp
struct Action {
  ActionKind kind;
  union {
    const uint8_t*        keyPtr;
    const MediaKeyReport* mediaPtr;
    uint8_t               mouseBtn;
    int8_t                delta;
    char                  urlPart[16];   // inline storage; max 15 chars + NUL
    uint8_t               slot;
  } p;
};
```

- [ ] **Step 2: Update `executeAction` to pass the inline buffer**

In `src/Pages.cpp`, the `WifiRequest` case becomes:

```cpp
  case ActionKind::WifiRequest:
    wifiRemoteFire(a.p.urlPart);   // unchanged — `char[16]` decays to `const char*`
    break;
```

(No code change here — `a.p.urlPart` already has the right type post-refactor. Confirm by looking at the file; if it still compiles and the field is now an array, no edit needed.)

- [ ] **Step 3: Update `PagesConfig::resolveBinding` to copy the URL inline**

In `src/PagesConfig.cpp`, replace the `WifiRequest` arm (currently lines 191-201):

```cpp
    case ActionKind::WifiRequest: {
      const char* u = obj["url"] | (const char*)nullptr;
      if (!u) {
        Serial.println("[PAGECFG] wifi_request missing url");
        return false;
      }
      // strdup-and-leak: only freed by reboot. Acceptable on a one-shot
      // load — config doesn't reload at runtime today.
      out.action.p.urlPart = strdup(u);
      break;
    }
```

with:

```cpp
    case ActionKind::WifiRequest: {
      const char* u = obj["url"] | (const char*)nullptr;
      if (!u) {
        Serial.println("[PAGECFG] wifi_request missing url");
        return false;
      }
      size_t ulen = strlen(u);
      if (ulen >= sizeof(out.action.p.urlPart)) {
        Serial.printf("[PAGECFG] wifi_request url \"%s\" too long (%u, max %u)\n",
                      u, (unsigned)ulen,
                      (unsigned)(sizeof(out.action.p.urlPart) - 1));
        return false;
      }
      memcpy(out.action.p.urlPart, u, ulen);
      out.action.p.urlPart[ulen] = 0;
      break;
    }
```

- [ ] **Step 4: Build**

```bash
pio run
```

Expected: clean build. No warnings about pointer/array conversion.

- [ ] **Step 5: Flash and smoke-test on hardware**

```bash
pio run -t upload -t monitor
```

On device:
1. Connect a BLE host.
2. Navigate to the Remote page.
3. Press each of A / B / LT / OK / RT / C / D.
4. In serial output, confirm `[WIFI] === fire button="A" ===` etc. and that the request URLs are intact (e.g., `GET /buttonPress/ok`).
5. Confirm the companion app receives the presses (this is the regression check — if `urlPart` is corrupted, the URL would be empty or garbled).

- [ ] **Step 6: Commit**

```bash
git add src/Pages.h src/Pages.cpp src/PagesConfig.cpp
git commit -m "Inline urlPart as char[16]; drop strdup in PagesConfig"
```

---

## Task 2: PagesConfig — split parse from commit, add `pagesConfigApply` + revision counter

**Files:**
- Modify: `src/PagesConfig.h` — add `pagesConfigApply` and `pagesConfigBindingsRevision` declarations
- Modify: `src/PagesConfig.cpp` — refactor `parseAll` into `parseAllToTmp` + `commit`; add the new public functions; thread `errMsg`/`errAt` out-params through `resolveBinding` / `parsePageArray` / `parseAllToTmp`

**Why:** The HTTP `PUT /api/pages` handler needs an atomic "validate, persist, apply" entry point that returns structured errors instead of printing to Serial. We also need a `bindingsRevision` counter so the OLED repaints after a save (consumed in Task 6).

- [ ] **Step 1: Update the public header**

In `src/PagesConfig.h`, after the existing `pagesConfigBegin()` declaration, add:

```cpp
// Validate + persist + hot-reload a candidate pages.json document.
// Atomic: either the whole document is accepted (file rewritten and
// runtime arrays updated) or nothing changes. On failure, fills errMsg
// with a human-readable reason and errAt with a JSON-ish path like
// "pages.remote[3].icon" (empty if not slot-scoped). Bumps the bindings
// revision counter on success.
bool pagesConfigApply(const char* json, size_t len,
                      String& errMsg, String& errAt);

// Monotonically increasing on every successful pagesConfigApply /
// pagesConfigResetToDefaults. Used by main.cpp's DisplayState cache so
// the OLED repaints after a save.
uint16_t pagesConfigBindingsRevision();
```

(`String` is already in scope via `<Arduino.h>`-bringing-it-in elsewhere; if the header doesn't already include it transitively, add `#include <WString.h>`.)

- [ ] **Step 2: In `src/PagesConfig.cpp`, introduce a tmp-arrays struct and split parseAll**

Replace the existing `parsePageArray` and `parseAll` (lines 216-252) with:

```cpp
struct PagesParse {
  Binding mouse[9];
  Binding media[9];
  Binding remote[9];
};

static bool parsePageArray(JsonArrayConst arr, Binding* out,
                           const char* name,
                           String& errMsg, String& errAt) {
  if (arr.size() != 9) {
    errMsg  = "page has wrong size";
    errAt   = String("pages.") + name;
    Serial.printf("[PAGECFG] page \"%s\" has %u entries, want 9\n",
                  name, (unsigned)arr.size());
    return false;
  }
  for (uint8_t i = 0; i < 9; ++i) {
    if (!resolveBinding(arr[i].as<JsonObjectConst>(), out[i],
                        errMsg, errAt)) {
      // resolveBinding sets errMsg; we add the slot to errAt.
      char buf[40];
      snprintf(buf, sizeof(buf), "pages.%s[%u].%s",
               name, (unsigned)i,
               errAt.length() ? errAt.c_str() : "(slot)");
      errAt = buf;
      Serial.printf("[PAGECFG] page \"%s\" slot %u rejected: %s\n",
                    name, i, errMsg.c_str());
      return false;
    }
  }
  return true;
}

static bool parseAllToTmp(const char* json, size_t len, PagesParse& out,
                          String& errMsg, String& errAt) {
  errMsg = ""; errAt = "";
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, json, len);
  if (err) {
    errMsg = err.c_str();
    Serial.printf("[PAGECFG] parse error: %s\n", err.c_str());
    return false;
  }
  JsonObjectConst pages = doc["pages"];
  if (!pages) {
    errMsg = "missing 'pages' object";
    Serial.println("[PAGECFG] missing 'pages' object");
    return false;
  }
  if (!parsePageArray(pages["mouse"],  out.mouse,  "mouse",  errMsg, errAt)) return false;
  if (!parsePageArray(pages["media"],  out.media,  "media",  errMsg, errAt)) return false;
  if (!parsePageArray(pages["remote"], out.remote, "remote", errMsg, errAt)) return false;
  return true;
}

static void commit(const PagesParse& p) {
  memcpy(mouseBindingsRt,  p.mouse,  sizeof(p.mouse));
  memcpy(mediaBindingsRt,  p.media,  sizeof(p.media));
  memcpy(remoteBindingsRt, p.remote, sizeof(p.remote));
}
```

- [ ] **Step 3: Refactor `resolveBinding` to fill `errMsg`/`errAt`**

Replace the existing `resolveBinding` (lines 140-214) with the version below — same logic, but writes errors into out-params (and tees to Serial so existing log lines still appear):

```cpp
static bool resolveBinding(JsonObjectConst obj, Binding& out,
                           String& errMsg, String& errAt) {
  const char* iconName = obj["icon"] | (const char*)nullptr;
  const auto* iconEntry = lookup(iconTable, iconName);
  if (!iconEntry) {
    Serial.printf("[PAGECFG] unknown icon \"%s\"\n",
                  iconName ? iconName : "(null)");
    errMsg = String("unknown icon \"") +
             (iconName ? iconName : "(null)") + "\"";
    errAt  = "icon";
    return false;
  }
  out.icon = iconEntry->val;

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

  switch (actionEntry->kind) {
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
    case ActionKind::MediaKey: {
      const char* m = obj["media"] | (const char*)nullptr;
      const auto* e = lookup(mediaTable, m);
      if (!e) {
        Serial.printf("[PAGECFG] unknown media key \"%s\"\n", m ? m : "(null)");
        errMsg = String("unknown media \"") + (m ? m : "(null)") + "\"";
        errAt  = "media";
        return false;
      }
      out.action.p.mediaPtr = e->ptr;
      break;
    }
    case ActionKind::MouseClick: {
      const char* b = obj["button"] | (const char*)nullptr;
      const auto* e = lookup(mouseBtnTable, b);
      if (!e) {
        Serial.printf("[PAGECFG] unknown mouse button \"%s\"\n",
                      b ? b : "(null)");
        errMsg = String("unknown mouse button \"") +
                 (b ? b : "(null)") + "\"";
        errAt  = "button";
        return false;
      }
      out.action.p.mouseBtn = e->val;
      break;
    }
    case ActionKind::WifiRequest: {
      const char* u = obj["url"] | (const char*)nullptr;
      if (!u) {
        Serial.println("[PAGECFG] wifi_request missing url");
        errMsg = "missing url";
        errAt  = "url";
        return false;
      }
      size_t ulen = strlen(u);
      if (ulen >= sizeof(out.action.p.urlPart)) {
        Serial.printf("[PAGECFG] wifi_request url \"%s\" too long\n", u);
        errMsg = "url too long (max 15 chars)";
        errAt  = "url";
        return false;
      }
      memcpy(out.action.p.urlPart, u, ulen);
      out.action.p.urlPart[ulen] = 0;
      break;
    }
    case ActionKind::ToggleScroll:
    case ActionKind::ToggleDrag:
    case ActionKind::NavPrev:
    case ActionKind::NavNext:
      break;
    default:
      Serial.printf("[PAGECFG] action \"%s\" not allowed in JSON pages\n",
                    actionName);
      errMsg = String("action \"") + actionName + "\" not user-mappable";
      errAt  = "action";
      return false;
  }
  return true;
}
```

- [ ] **Step 4: Replace internal callers and add the bindings-revision counter**

At the top of `src/PagesConfig.cpp` (after the runtime arrays, around line 12):

```cpp
static uint16_t bindingsRev = 0;
uint16_t pagesConfigBindingsRevision() { return bindingsRev; }
```

Replace `loadFromFs()` (lines 267-287) with:

```cpp
static bool loadFromFs() {
  if (!LittleFS.exists("/pages.json")) return false;
  File f = LittleFS.open("/pages.json", "r");
  if (!f) {
    Serial.println("[PAGECFG] /pages.json open failed");
    return false;
  }
  size_t sz = f.size();
  if (sz == 0 || sz > 8192) {
    Serial.printf("[PAGECFG] /pages.json size %u rejected\n", (unsigned)sz);
    f.close();
    return false;
  }
  String body = f.readString();
  f.close();
  PagesParse tmp;
  String em, ea;
  bool ok = parseAllToTmp(body.c_str(), body.length(), tmp, em, ea);
  if (ok) {
    commit(tmp);
    Serial.printf("[PAGECFG] loaded /pages.json (%u bytes)\n",
                  (unsigned)sz);
  }
  return ok;
}
```

And update `pagesConfigBegin()` (lines 289-309) to also use the new tmp/commit shape for the in-RAM defaults path:

```cpp
void pagesConfigBegin() {
  if (!LittleFS.begin(true)) {
    Serial.println("[PAGECFG] LittleFS mount failed — using compiled defaults");
    PagesParse tmp;
    String em, ea;
    if (parseAllToTmp(DEFAULT_PAGES_JSON, strlen_P(DEFAULT_PAGES_JSON),
                      tmp, em, ea)) {
      commit(tmp);
    }
    return;
  }
  Serial.printf("[PAGECFG] FS mounted, %u/%u bytes used\n",
                (unsigned)LittleFS.usedBytes(),
                (unsigned)LittleFS.totalBytes());
  if (loadFromFs()) return;

  writeDefaultsToFs();
  PagesParse tmp;
  String em, ea;
  if (!parseAllToTmp(DEFAULT_PAGES_JSON, strlen_P(DEFAULT_PAGES_JSON),
                     tmp, em, ea)) {
    Serial.println("[PAGECFG] FATAL: compiled defaults rejected own parser");
    return;
  }
  commit(tmp);
}
```

- [ ] **Step 5: Implement `pagesConfigApply`**

Append to `src/PagesConfig.cpp` (after `pagesConfigBegin`):

```cpp
bool pagesConfigApply(const char* json, size_t len,
                      String& errMsg, String& errAt) {
  errMsg = ""; errAt = "";
  if (len == 0 || len > 8192) {
    errMsg = "body size out of range";
    return false;
  }
  PagesParse tmp;
  if (!parseAllToTmp(json, len, tmp, errMsg, errAt)) return false;

  // Persist the user's exact bytes before committing the parsed runtime
  // arrays. If the FS write fails, runtime stays on the previous config.
  File f = LittleFS.open("/pages.json", "w");
  if (!f) {
    errMsg = "could not open /pages.json for write";
    errAt  = "";
    return false;
  }
  size_t n = f.write((const uint8_t*)json, len);
  f.close();
  if (n != len) {
    errMsg = "FS write incomplete";
    errAt  = "";
    return false;
  }

  commit(tmp);
  bindingsRev++;
  Serial.printf("[PAGECFG] applied (%u bytes), rev=%u\n",
                (unsigned)len, (unsigned)bindingsRev);
  return true;
}
```

- [ ] **Step 6: Build**

```bash
pio run
```

Expected: clean build.

- [ ] **Step 7: Flash and smoke-test**

```bash
pio run -t upload -t monitor
```

Reboot. Confirm `[PAGECFG] loaded /pages.json (NNNN bytes)` line. Cycle through Mouse/Media/Remote pages and verify icons render correctly (regression check on the parseAll refactor).

- [ ] **Step 8: Commit**

```bash
git add src/PagesConfig.h src/PagesConfig.cpp
git commit -m "PagesConfig: split parse from commit, add apply() with structured errors"
```

---

## Task 3: PagesConfig — `pagesConfigSerialize` and `pagesConfigResetToDefaults`

**Files:**
- Modify: `src/PagesConfig.h` — add two declarations
- Modify: `src/PagesConfig.cpp` — implement reverse lookups (glyph→name, key-ptr→name, etc.) and the two functions

**Why:** Server-side `GET /api/pages` needs to serialise the current runtime arrays back to JSON; `POST /api/reset` needs a way to restore defaults.

- [ ] **Step 1: Add the declarations**

Append to `src/PagesConfig.h`:

```cpp
// Render the current runtime binding arrays to a canonical pages.json
// string (round-trips through pagesConfigApply).
void pagesConfigSerialize(String& out);

// Restore /pages.json to the compiled-in defaults and hot-reload.
// Returns false if the FS write or parse fails (very unusual).
bool pagesConfigResetToDefaults(String& errMsg);
```

- [ ] **Step 2: Add reverse-lookup helpers**

After the lookup tables in `src/PagesConfig.cpp` (after `mouseBtnTable`, before `lookup<>` template), add:

```cpp
static const char* iconNameFor(uint16_t glyph) {
  for (const auto& e : iconTable) if (e.val == glyph) return e.name;
  return nullptr;
}
static const char* actionNameFor(ActionKind k) {
  for (const auto& e : actionTable) if (e.kind == k) return e.name;
  return nullptr;
}
static const char* keyNameFor(const uint8_t* ptr) {
  for (const auto& e : keyTable) if (e.ptr == ptr) return e.name;
  return nullptr;
}
static const char* mediaNameFor(const MediaKeyReport* ptr) {
  for (const auto& e : mediaTable) if (e.ptr == ptr) return e.name;
  return nullptr;
}
static const char* mouseBtnNameFor(uint8_t v) {
  for (const auto& e : mouseBtnTable) if (e.val == v) return e.name;
  return nullptr;
}
```

- [ ] **Step 3: Implement `pagesConfigSerialize`**

Append to `src/PagesConfig.cpp`:

```cpp
static void serializePage(JsonArray arr, const Binding* page) {
  for (uint8_t i = 0; i < 9; ++i) {
    JsonObject o = arr.add<JsonObject>();
    const char* iconName = iconNameFor(page[i].icon);
    o["icon"] = iconName ? iconName : "circle_x";  // shouldn't happen
    const char* actionName = actionNameFor(page[i].action.kind);
    o["action"] = actionName ? actionName : "key";

    switch (page[i].action.kind) {
      case ActionKind::Key:
        o["key"] = keyNameFor(page[i].action.p.keyPtr); break;
      case ActionKind::MediaKey:
        o["media"] = mediaNameFor(page[i].action.p.mediaPtr); break;
      case ActionKind::MouseClick:
        o["button"] = mouseBtnNameFor(page[i].action.p.mouseBtn); break;
      case ActionKind::WifiRequest:
        o["url"] = (const char*)page[i].action.p.urlPart; break;
      default: break;  // toggle_*/nav_* take no params
    }
  }
}

void pagesConfigSerialize(String& out) {
  JsonDocument doc;
  doc["version"] = 1;
  JsonObject pages = doc["pages"].to<JsonObject>();
  serializePage(pages["mouse" ].to<JsonArray>(), mouseBindingsRt);
  serializePage(pages["media" ].to<JsonArray>(), mediaBindingsRt);
  serializePage(pages["remote"].to<JsonArray>(), remoteBindingsRt);
  out = "";
  serializeJson(doc, out);
}
```

- [ ] **Step 4: Implement `pagesConfigResetToDefaults`**

Append to `src/PagesConfig.cpp`:

```cpp
bool pagesConfigResetToDefaults(String& errMsg) {
  errMsg = "";
  if (!writeDefaultsToFs()) {
    errMsg = "could not write defaults to FS";
    return false;
  }
  PagesParse tmp;
  String em, ea;
  if (!parseAllToTmp(DEFAULT_PAGES_JSON, strlen_P(DEFAULT_PAGES_JSON),
                     tmp, em, ea)) {
    errMsg = String("defaults rejected own parser: ") + em;
    return false;
  }
  commit(tmp);
  bindingsRev++;
  Serial.printf("[PAGECFG] reset to defaults, rev=%u\n",
                (unsigned)bindingsRev);
  return true;
}
```

- [ ] **Step 5: Build and quick smoke-check**

```bash
pio run
```

This task adds no runtime callers yet — verifying it compiles is enough. We'll exercise these functions from the server in Tasks 9–11.

- [ ] **Step 6: Commit**

```bash
git add src/PagesConfig.h src/PagesConfig.cpp
git commit -m "PagesConfig: add serialize() and resetToDefaults()"
```

---

## Task 4: PagesConfig — `/api/symbols` JSON

**Files:**
- Modify: `src/PagesConfig.h` — add `pagesConfigSymbolsJson` declaration
- Modify: `src/PagesConfig.cpp` — implement using existing tables

- [ ] **Step 1: Add the declaration**

In `src/PagesConfig.h`:

```cpp
// Render the firmware-curated symbol tables (actions / keys / media /
// mouse_buttons / icons) as JSON. Editor UI uses this to populate
// dropdowns. New symbols require a firmware rebuild — the editor cannot
// extend the set.
void pagesConfigSymbolsJson(String& out);
```

- [ ] **Step 2: Implement**

Append to `src/PagesConfig.cpp`:

```cpp
void pagesConfigSymbolsJson(String& out) {
  JsonDocument doc;
  JsonArray actions = doc["actions"].to<JsonArray>();
  for (const auto& e : actionTable) actions.add(e.name);
  JsonArray keys = doc["keys"].to<JsonArray>();
  for (const auto& e : keyTable)    keys.add(e.name);
  JsonArray media = doc["media"].to<JsonArray>();
  for (const auto& e : mediaTable)  media.add(e.name);
  JsonArray mb = doc["mouse_buttons"].to<JsonArray>();
  for (const auto& e : mouseBtnTable) mb.add(e.name);
  JsonArray icons = doc["icons"].to<JsonArray>();
  for (const auto& e : iconTable) {
    JsonObject o = icons.add<JsonObject>();
    o["name"]  = e.name;
    o["glyph"] = e.val;
  }
  out = "";
  serializeJson(doc, out);
}
```

- [ ] **Step 3: Build**

```bash
pio run
```

- [ ] **Step 4: Commit**

```bash
git add src/PagesConfig.h src/PagesConfig.cpp
git commit -m "PagesConfig: add symbolsJson() for /api/symbols"
```

---

## Task 5: Editor page skeleton — `Page::Editor`, binding table, navigable

**Files:**
- Modify: `src/globals.h:6-15` — bump `NUM_PAGES` to 7, insert `Editor = 3` between Remote and Wifi
- Modify: `src/Pages.h` — add `ActionKind::EditorToggle`
- Create: `src/EditorPage.h`
- Create: `src/EditorPage.cpp`
- Modify: `src/Pages.cpp` — add editor binding table, pageDefs entry, EditorToggle case in `executeAction`, page-leave wiring in NavPrev/NavNext
- Modify: `src/main.cpp` — include `EditorPage.h`, dispatch render for `Page::Editor`, call `editorPageTick()` in `loop()`

**Why:** Get the page existing, navigable, and rendering a placeholder before wiring any Wi-Fi or HTTP. This is observable on the OLED and lets us catch the enum/binding regression risk in isolation.

- [ ] **Step 1: Update `globals.h` to add the enum value and bump `NUM_PAGES`**

Replace lines 6-15 in `src/globals.h`:

```cpp
constexpr int NUM_PAGES = 6;

enum class Page : int {
  Mouse = 0,    // air mouse active
  Media = 1,    // keyboard / media keys
  Remote = 2,   // wifi HTTP remote — connect-on-press to momoggkp.vercel.app
  Wifi = 3,     // saved Wi-Fi configs: pick which one Remote uses
  BLE = 4,      // saved BLE bonds: switch the active host
  Settings = 5, // air mouse + sensitivity/delay tuning + BLE re-pairing
};
```

with:

```cpp
constexpr int NUM_PAGES = 7;

enum class Page : int {
  Mouse = 0,    // air mouse active
  Media = 1,    // keyboard / media keys
  Remote = 2,   // wifi HTTP remote — connect-on-press to momoggkp.vercel.app
  Editor = 3,   // on-device pages.json editor (Wi-Fi STA + mDNS server)
  Wifi = 4,     // saved Wi-Fi configs: pick which one Remote uses
  BLE = 5,      // saved BLE bonds: switch the active host
  Settings = 6, // air mouse + sensitivity/delay tuning + BLE re-pairing
};
```

- [ ] **Step 2: Add `ActionKind::EditorToggle` to `Pages.h`**

In `src/Pages.h`, add to the `enum class ActionKind` (before the `ListPicker*` entries):

```cpp
  EditorToggle,    // editor page OK — start if Idle/Failed, stop if Running
```

- [ ] **Step 3: Create `src/EditorPage.h`**

```cpp
#ifndef EDITORPAGE_H
#define EDITORPAGE_H

#include <IPAddress.h>
#include <stdint.h>

enum class EditorPhase : uint8_t {
  Idle = 0,
  Starting,
  Running,
  Stopping,
  Failed,
};

// State machine + OLED render for Page::Editor. Lifecycle:
//   OK    -> editorPageToggle() -> Idle/Failed -> Starting -> Running
//                                  Running     -> Stopping -> Idle
//   long-press A or page-nav exit:
//                                  any non-Idle -> Stopping -> Idle
void editorPageToggle();
void editorPageStop();          // idempotent; called by long-press and page-leave
void editorPageOnLeave();       // alias for editorPageStop, called by NavPrev/NavNext

void editorPageTick();          // call every loop() iteration
void editorPageRender();        // call from main.cpp's renderPage when on Editor

EditorPhase editorPageGetPhase();
IPAddress   editorPageGetIp();           // valid only in Running
const char* editorPageGetFailReason();   // empty unless Failed

#endif // EDITORPAGE_H
```

- [ ] **Step 4: Create a no-op `src/EditorPage.cpp` with placeholder render**

```cpp
#include "EditorPage.h"
#include "Display.h"
#include <Arduino.h>

static EditorPhase phase = EditorPhase::Idle;
static IPAddress   editorIp;
static char        failReason[32] = "";

EditorPhase editorPageGetPhase()     { return phase; }
IPAddress   editorPageGetIp()        { return editorIp; }
const char* editorPageGetFailReason() { return failReason; }

void editorPageToggle() {
  // Filled in Task 6.
  Serial.println("[EDITOR] toggle (stub)");
}

void editorPageStop() {
  // Filled in Task 6.
}

void editorPageOnLeave() { editorPageStop(); }

void editorPageTick() {
  // Filled in Task 6.
}

void editorPageRender() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_5x7_tr);
  u8g2.drawStr(14, 8, "EDITOR");

  switch (phase) {
    case EditorPhase::Idle:
      u8g2.drawStr(0, 24, "OK to start");
      break;
    case EditorPhase::Starting:
      u8g2.drawStr(0, 24, "Connecting...");
      break;
    case EditorPhase::Running: {
      u8g2.drawStr(0, 18, "ggkp.local");
      char buf[20];
      snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
               editorIp[0], editorIp[1], editorIp[2], editorIp[3]);
      u8g2.drawStr(0, 32, buf);
      u8g2.drawStr(0, 46, "Long A: stop");
      break;
    }
    case EditorPhase::Stopping:
      u8g2.drawStr(0, 24, "Stopping...");
      break;
    case EditorPhase::Failed:
      u8g2.drawStr(0, 24, failReason[0] ? failReason : "Failed");
      break;
  }
  u8g2.sendBuffer();
}
```

- [ ] **Step 5: Add the editor binding table and pageDefs entry in `Pages.cpp`**

In `src/Pages.cpp`, after the `bleBindings` array (line 73) and before `pageDefs[]` (line 75), add:

```cpp
// Page::Editor — opens the on-device pages.json editor. UP/DN navigate
// (with implicit editorPageOnLeave); OK starts/stops the editor mode.
// Long-press A is polled inside editorPageTick (mirrors WifiSetup).
//   A : (none, long-press)  UP: nav-prev   B : —
//   LT: —                    OK: toggle    RT: —
//   C : —                    DN: nav-next  D : —
static const Binding editorBindings[] = {
  {0,                   {ActionKind::None,         {}}},
  {ICON_CHEVRON_TOP,    {ActionKind::NavPrev,      {}}},
  {0,                   {ActionKind::None,         {}}},
  {0,                   {ActionKind::None,         {}}},
  {0,                   {ActionKind::EditorToggle, {}}},
  {0,                   {ActionKind::None,         {}}},
  {0,                   {ActionKind::None,         {}}},
  {ICON_CHEVRON_BOTTOM, {ActionKind::NavNext,      {}}},
  {0,                   {ActionKind::None,         {}}},
};
```

Then update the `pageDefs[]` array (currently lines 75-82) to seven entries in the new order:

```cpp
const PageDef pageDefs[NUM_PAGES] = {
  {Page::Mouse,    mouseBindingsRt,  9},
  {Page::Media,    mediaBindingsRt,  9},
  {Page::Remote,   remoteBindingsRt, 9},
  {Page::Editor,   editorBindings,   9},
  {Page::Wifi,     wifiBindings,     9},
  {Page::BLE,      bleBindings,      9},
  {Page::Settings, settingsBindings, 9},
};
```

- [ ] **Step 6: Wire `EditorToggle` and the page-leave hook in `executeAction`**

In `src/Pages.cpp`, add `#include "EditorPage.h"` near the other includes (around line 11), then update the `NavPrev` / `NavNext` arms (currently lines 155-160) to call `editorPageOnLeave()` first when leaving the editor:

```cpp
  case ActionKind::NavPrev:
    if (currentPage == Page::Editor) editorPageOnLeave();
    --currentPage;
    break;
  case ActionKind::NavNext:
    if (currentPage == Page::Editor) editorPageOnLeave();
    ++currentPage;
    break;
```

Add a new case for `EditorToggle` (between `ForgetBonds` and `WifiRequest`):

```cpp
  case ActionKind::EditorToggle:
    editorPageToggle();
    break;
```

- [ ] **Step 7: Hook the editor render and tick into `main.cpp`**

In `src/main.cpp`, add the include near the others (around line 24):

```cpp
#include "EditorPage.h"
```

In `renderPage()` (lines 275-312), add the editor branch right after the BLE one (around line 283):

```cpp
  if (s.page == Page::Editor) {
    editorPageRender();
    return;
  }
```

In `loop()` (lines 347-439), add `editorPageTick()` near the existing `wifiSetupTick()` call (around line 349):

```cpp
  editorPageTick();
```

- [ ] **Step 8: Update `currentPage` to be defined somewhere reasonable**

`currentPage` is referenced as `extern` in several places. Confirm with:

```bash
grep -n 'currentPage' src/*.cpp src/*.h
```

Expected: an existing definition in `Keypad.cpp` (or similar). No code change here — the new `Page::Editor` enum value is automatic.

- [ ] **Step 9: Build**

```bash
pio run
```

Expected: clean build. Likely warnings about unused `editorIp` etc. while phase always stays Idle — those resolve in Task 6.

- [ ] **Step 10: Flash and smoke-test**

```bash
pio run -t upload -t monitor
```

On device:
1. Boot, connect to BLE host.
2. Cycle UP through pages: Mouse → Media → Remote → **Editor** (shows "EDITOR / OK to start") → Wifi → BLE → Settings → Mouse.
3. Press OK on Editor: serial should show `[EDITOR] toggle (stub)`. OLED stays on Idle screen.
4. Cycle backwards (DN) — same set in reverse.
5. Verify Mouse / Media / Remote / Wifi / BLE / Settings all still work normally.

- [ ] **Step 11: Commit**

```bash
git add src/globals.h src/Pages.h src/Pages.cpp src/EditorPage.h src/EditorPage.cpp src/main.cpp
git commit -m "Add Page::Editor skeleton (navigable, OK no-op)"
```

---

## Task 6: Editor state machine + DisplayState extensions + idle/sleep suppression

**Files:**
- Modify: `src/EditorPage.cpp` — implement `editorPageToggle`, `editorPageStop`, `editorPageTick` to drive Idle → Starting → Running → Stopping (and Failed). Bring up Wi-Fi STA, mDNS, capture IP. CPU bump/restore via `HwUtil`.
- Modify: `src/main.cpp` — extend `DisplayState` with `editorPhase`, `bindingsRevision`; suppress OLED idle and deep sleep when `Running`; populate the new fields in `printPage`.

**Why:** This is the heart of the page. After this task, the user can enter editor mode and reach `ggkp.local`, even though no HTTP server is running yet (server lands in Task 8).

- [ ] **Step 1: Replace `EditorPage.cpp` with the real state machine**

Overwrite `src/EditorPage.cpp` with:

```cpp
#include "EditorPage.h"
#include "Display.h"
#include "HwUtil.h"
#include "Keypad.h"
#include "WifiConfigs.h"
#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>

static EditorPhase phase = EditorPhase::Idle;
static unsigned long phaseEnteredMs = 0;
static IPAddress     editorIp;
static char          failReason[32] = "";
static bool          mdnsUp = false;
static bool          cpuBumped = false;

// Long-press A polling state — see editorPageTick.
static unsigned long btnAPressStartMs = 0;
static bool          btnAWasDown = false;

static const unsigned long ASSOC_TIMEOUT_MS = 8000;

EditorPhase editorPageGetPhase()      { return phase; }
IPAddress   editorPageGetIp()         { return editorIp; }
const char* editorPageGetFailReason() { return failReason; }

static void enterPhase(EditorPhase p) {
  Serial.printf("[EDITOR] %u -> %u\n", (unsigned)phase, (unsigned)p);
  phase = p;
  phaseEnteredMs = millis();
}

static void teardownNetwork() {
  if (mdnsUp) {
    MDNS.end();
    mdnsUp = false;
  }
  wifiPowerOff();
  if (cpuBumped) {
    cpuRestore("EDITOR");
    cpuBumped = false;
  }
  editorIp = IPAddress();
}

void editorPageToggle() {
  switch (phase) {
    case EditorPhase::Idle:
    case EditorPhase::Failed:
      // Transition into Starting. Tick will do the work.
      failReason[0] = 0;
      enterPhase(EditorPhase::Starting);
      break;
    case EditorPhase::Running:
      enterPhase(EditorPhase::Stopping);
      break;
    default:
      break;  // Starting/Stopping ignore further toggles
  }
}

void editorPageStop() {
  if (phase == EditorPhase::Idle || phase == EditorPhase::Failed) return;
  enterPhase(EditorPhase::Stopping);
}

void editorPageOnLeave() {
  // Synchronous teardown: caller is about to navigate away, so we can't
  // rely on the next tick to finish stopping.
  if (phase == EditorPhase::Idle || phase == EditorPhase::Failed) return;
  Serial.println("[EDITOR] leave: synchronous teardown");
  teardownNetwork();
  enterPhase(EditorPhase::Idle);
}

void editorPageTick() {
  // Long-press A (>= 1 s) cancels any non-Idle state. Polled rather than
  // ISR-wired so we don't fight the existing keypad ISR for the button.
  if (phase != EditorPhase::Idle) {
    bool down = (digitalRead(BTN_A) == LOW);
    if (down && !btnAWasDown) {
      btnAWasDown = true;
      btnAPressStartMs = millis();
    } else if (!down && btnAWasDown) {
      btnAWasDown = false;
    } else if (down && btnAWasDown &&
               (millis() - btnAPressStartMs) >= 1000) {
      Serial.println("[EDITOR] long-press A: stop");
      btnAWasDown = false;
      editorPageStop();
    }
  } else {
    btnAWasDown = false;
  }

  switch (phase) {
    case EditorPhase::Starting: {
      static unsigned long startedMs = 0;
      if (startedMs != phaseEnteredMs) {
        startedMs = phaseEnteredMs;
        const WifiConfig* cfg = wifiConfigsGetActive();
        if (!cfg) {
          strncpy(failReason, "No Wi-Fi cfg", sizeof(failReason) - 1);
          enterPhase(EditorPhase::Failed);
          break;
        }
        cpuBumpTo(240, "EDITOR");
        cpuBumped = true;
        WiFi.mode(WIFI_STA);
        WiFi.begin(cfg->ssid, cfg->password, (int32_t)cfg->channel,
                   const_cast<uint8_t*>(cfg->bssid));
        Serial.printf("[EDITOR] associating with \"%s\"\n", cfg->ssid);
        break;
      }
      if (WiFi.status() == WL_CONNECTED) {
        editorIp = WiFi.localIP();
        if (MDNS.begin("ggkp")) {
          MDNS.addService("http", "tcp", 80);
          mdnsUp = true;
          Serial.printf("[EDITOR] mDNS up as ggkp.local, IP=%s\n",
                        editorIp.toString().c_str());
        } else {
          Serial.println("[EDITOR] mDNS begin failed; IP-only access");
        }
        enterPhase(EditorPhase::Running);
        break;
      }
      if (millis() - phaseEnteredMs > ASSOC_TIMEOUT_MS) {
        Serial.println("[EDITOR] associate timeout");
        teardownNetwork();
        strncpy(failReason, "Wi-Fi failed", sizeof(failReason) - 1);
        enterPhase(EditorPhase::Failed);
      }
      break;
    }
    case EditorPhase::Running:
      // Server tick lands in Task 7.
      break;
    case EditorPhase::Stopping: {
      teardownNetwork();
      enterPhase(EditorPhase::Idle);
      break;
    }
    case EditorPhase::Failed:
    case EditorPhase::Idle:
    default:
      break;
  }
}

void editorPageRender() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_5x7_tr);
  u8g2.drawStr(14, 8, "EDITOR");

  switch (phase) {
    case EditorPhase::Idle:
      u8g2.drawStr(0, 26, "OK to start");
      break;
    case EditorPhase::Starting:
      u8g2.drawStr(0, 26, "Connecting...");
      break;
    case EditorPhase::Running: {
      u8g2.drawStr(0, 18, "ggkp.local");
      char buf[20];
      snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
               editorIp[0], editorIp[1], editorIp[2], editorIp[3]);
      u8g2.drawStr(0, 32, buf);
      u8g2.drawStr(0, 46, "Long A: stop");
      break;
    }
    case EditorPhase::Stopping:
      u8g2.drawStr(0, 26, "Stopping...");
      break;
    case EditorPhase::Failed:
      u8g2.drawStr(0, 26, failReason[0] ? failReason : "Failed");
      break;
  }
  u8g2.sendBuffer();
}
```

- [ ] **Step 2: Extend `DisplayState` and gate idle/sleep timers in `main.cpp`**

In `src/main.cpp`'s `DisplayState` (lines 214-251), add fields and update `operator!=`:

```cpp
struct DisplayState {
  ConnState conn;
  Page page;
  bool scroll;
  bool drag;
  int sensitivity;
  int moveDelay;
  uint16_t wifiPickerPage;
  int8_t   wifiHighlight;
  uint16_t wifiActiveIdx;
  uint16_t wifiCount;
  uint16_t blePickerPage;
  int8_t   bleHighlight;
  uint16_t bleActiveIdx;
  uint16_t bleCount;
  uint8_t  setupState;
  uint16_t setupPickerPage;
  int8_t   setupHighlight;
  uint8_t  setupShowQr;
  uint8_t  editorPhase;
  uint16_t bindingsRevision;

  bool operator!=(const DisplayState &o) const {
    return conn != o.conn || page != o.page || scroll != o.scroll ||
           drag != o.drag || sensitivity != o.sensitivity ||
           moveDelay != o.moveDelay ||
           wifiPickerPage != o.wifiPickerPage ||
           wifiHighlight  != o.wifiHighlight  ||
           wifiActiveIdx  != o.wifiActiveIdx  ||
           wifiCount      != o.wifiCount      ||
           blePickerPage  != o.blePickerPage  ||
           bleHighlight   != o.bleHighlight   ||
           bleActiveIdx   != o.bleActiveIdx   ||
           bleCount       != o.bleCount       ||
           setupState     != o.setupState     ||
           setupPickerPage!= o.setupPickerPage||
           setupHighlight != o.setupHighlight ||
           setupShowQr    != o.setupShowQr    ||
           editorPhase    != o.editorPhase    ||
           bindingsRevision != o.bindingsRevision;
  }
};
```

In `printPage()` (lines 314-345), update the `last` initializer (add the two new tail fields, value `0xFF` and `0xFFFF`) and the `now` constructor:

```cpp
  static DisplayState last = {ConnState::Booting, Page::Mouse,
                              false, false, -1, -1,
                              0xFFFF, -2, 0xFFFF, 0xFFFF,
                              0xFFFF, -2, 0xFFFF, 0xFFFF,
                              0xFF, 0xFFFF, -2, 0xFF,
                              0xFF, 0xFFFF};
  WifiPageDigest wd = wifiPageGetDigest();
  BlePageDigest  bd = blePageGetDigest();
  WifiSetupDigest sd = wifiSetupGetDigest();
  DisplayState now = {connState, currentPage,
                      scrollEnabled, dragEnabled,
                      mouseSensitivity, mouseMoveDelay,
                      wd.pageIdx, wd.highlightSlot,
                      wd.activeIdx, wd.count,
                      bd.pageIdx, bd.highlightSlot,
                      bd.activeIdx, bd.count,
                      sd.state, sd.pickerPage, sd.highlight,
                      sd.showQr,
                      (uint8_t)editorPageGetPhase(),
                      pagesConfigBindingsRevision()};
```

Add the `#include "PagesConfig.h"` near the top of `main.cpp` if not already present (it should be, since `pagesConfigBegin` is called).

- [ ] **Step 3: Suppress OLED idle and deep sleep when editor is Running**

In `src/main.cpp`'s `loop()`, find the OLED idle block (lines 419-427) and the deep-sleep block (lines 429-436). Add a helper:

```cpp
static bool anyModeActive() {
  return wifiSetupIsActive() ||
         editorPageGetPhase() == EditorPhase::Running ||
         editorPageGetPhase() == EditorPhase::Starting ||
         editorPageGetPhase() == EditorPhase::Stopping;
}
```

Place it near the top of the file after the existing helpers.

Then update both timer guards:

```cpp
  if (!oledAsleep && connState != ConnState::Booting &&
      !anyModeActive() &&
      millis() - lastButtonPressTime >= OLED_IDLE_MS) {
    // ... unchanged body
  }

  if (connState != ConnState::Booting && !anyModeActive() &&
      millis() - lastButtonPressTime >= idleTimeoutMs(connState)) {
    // ... unchanged body
  }
```

(Replace the existing `!wifiSetupIsActive()` predicates.)

- [ ] **Step 4: Build**

```bash
pio run
```

Expected: clean build. The `EditorPage.cpp` includes `<ESPmDNS.h>` and `<WiFi.h>` — both bundled with arduino-esp32, no `lib_deps` change.

- [ ] **Step 5: Flash and smoke-test on hardware**

```bash
pio run -t upload -t monitor
```

Pre-req: a Wi-Fi config exists (use the Wifi page if not). Then:

1. Navigate to Editor page. OLED shows "EDITOR / OK to start".
2. Press OK. Serial: `[EDITOR] 0 -> 1` (Idle→Starting), `[EDITOR] associating with "..."`. OLED shows "Connecting...".
3. After a couple of seconds: serial `[EDITOR] mDNS up as ggkp.local, IP=192.168.x.y`, `[EDITOR] 1 -> 2`. OLED shows `ggkp.local / 192.168.x.y / Long A: stop`.
4. From a Mac on the same network: `ping ggkp.local` → replies. (Server isn't running yet; HTTP will come in Task 8.)
5. Press OK again: serial `[EDITOR] 2 -> 3` (Stopping). OLED shows "Stopping...". Then `[EDITOR] 3 -> 0`. Back to Idle.
6. Press OK again to re-enter Running, then press DN: editor stops cleanly (`[EDITOR] leave: synchronous teardown`), nav advances to Wifi.
7. Wait 30+ seconds on Editor in Running phase: OLED stays on (idle suppression confirmed).
8. Test failure path: delete the active Wi-Fi config (Wifi page → Delete current). Return to Editor, press OK. After 8 s, OLED shows "Wi-Fi failed".

- [ ] **Step 6: Commit**

```bash
git add src/EditorPage.cpp src/main.cpp
git commit -m "Editor page: state machine, mDNS, idle/sleep suppression"
```

---

## Task 7: EditorServer skeleton — GET / placeholder, 404 elsewhere

**Files:**
- Create: `src/EditorServer.h`
- Create: `src/EditorServer.cpp`
- Modify: `src/EditorPage.cpp` — call `editorServerStart`/`Stop`/`Tick`

**Why:** Bring up the HTTP server in isolation with a hard-coded "Editor placeholder" response so we can confirm routing, parsing, and lifecycle before adding any real handlers.

- [ ] **Step 1: Create `src/EditorServer.h`**

```cpp
#ifndef EDITORSERVER_H
#define EDITORSERVER_H

void editorServerStart();
void editorServerStop();
void editorServerTick();   // call each loop() while editor Running

#endif // EDITORSERVER_H
```

- [ ] **Step 2: Create `src/EditorServer.cpp` with request reader and routing skeleton**

```cpp
#include "EditorServer.h"
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiServer.h>
#include <WiFiClient.h>

static WiFiServer server(80);
static bool       running = false;

static const size_t MAX_HEADER     = 2048;
static const size_t MAX_BODY       = 8192;
static const unsigned long REQ_TIMEOUT_MS = 5000;

void editorServerStart() {
  if (running) return;
  server.begin();
  running = true;
  Serial.println("[EDITOR-SRV] listening on :80");
}

void editorServerStop() {
  if (!running) return;
  server.stop();
  running = false;
  Serial.println("[EDITOR-SRV] stopped");
}

// Read and parse one HTTP request. Caller is responsible for closing the
// client. Returns true on a complete header read; on PUT the body is
// available in `body` (capped to MAX_BODY).
struct Req {
  String method;
  String path;
  size_t contentLen;
  String body;
};

static bool readRequest(WiFiClient& cli, Req& r) {
  unsigned long deadline = millis() + REQ_TIMEOUT_MS;
  String header;
  while (millis() < deadline) {
    while (cli.available()) {
      int c = cli.read();
      if (c < 0) break;
      header += (char)c;
      if (header.length() >= 4 && header.endsWith("\r\n\r\n")) goto headerDone;
      if (header.length() > MAX_HEADER) return false;
    }
    delay(2);
  }
  return false;
 headerDone:
  int sp1 = header.indexOf(' ');
  int sp2 = header.indexOf(' ', sp1 + 1);
  if (sp1 < 0 || sp2 < 0) return false;
  r.method = header.substring(0, sp1);
  r.path   = header.substring(sp1 + 1, sp2);

  r.contentLen = 0;
  int cl = header.indexOf("Content-Length:");
  if (cl < 0) cl = header.indexOf("content-length:");
  if (cl >= 0) {
    int eol = header.indexOf("\r\n", cl);
    r.contentLen = (size_t)header.substring(cl + 15, eol).toInt();
  }

  if (r.contentLen > 0) {
    if (r.contentLen > MAX_BODY) {
      // Don't read the body. Return true so the caller can send 413
      // based on r.contentLen instead of the generic 400 path.
      return true;
    }
    r.body.reserve(r.contentLen);
    deadline = millis() + REQ_TIMEOUT_MS;
    while (r.body.length() < r.contentLen && millis() < deadline) {
      while (cli.available() && r.body.length() < r.contentLen) {
        int c = cli.read();
        if (c < 0) break;
        r.body += (char)c;
      }
      delay(2);
    }
    if (r.body.length() < r.contentLen) return false;
  }
  return true;
}

static void sendStatus(WiFiClient& cli, int code, const char* phrase,
                       const char* contentType, const String& body) {
  cli.printf("HTTP/1.1 %d %s\r\n", code, phrase);
  cli.printf("Content-Type: %s\r\n", contentType);
  cli.printf("Content-Length: %u\r\n", (unsigned)body.length());
  cli.print("Connection: close\r\n\r\n");
  cli.print(body);
}

static void send404(WiFiClient& cli) {
  sendStatus(cli, 404, "Not Found", "text/plain", String("not found\n"));
}

static void send413(WiFiClient& cli) {
  sendStatus(cli, 413, "Payload Too Large", "application/json",
             String("{\"ok\":false,\"error\":\"body too large\"}"));
}

static void serveRoot(WiFiClient& cli) {
  // Replaced in Task 12 to serve data/editor.html. Placeholder for now.
  String body = F("<!DOCTYPE html><html><body>"
                  "<h1>GGKP editor (placeholder)</h1>"
                  "<p>Server is up.</p></body></html>");
  sendStatus(cli, 200, "OK", "text/html", body);
}

static void dispatch(WiFiClient& cli, const Req& r) {
  Serial.printf("[EDITOR-SRV] %s %s len=%u\n",
                r.method.c_str(), r.path.c_str(), (unsigned)r.contentLen);
  if (r.method == "GET" && r.path == "/") {
    serveRoot(cli);
    return;
  }
  send404(cli);
}

void editorServerTick() {
  if (!running) return;
  WiFiClient cli = server.available();
  if (!cli) return;
  Req r;
  if (!readRequest(cli, r)) {
    // Best-effort: send 400 if anything is still readable.
    sendStatus(cli, 400, "Bad Request", "text/plain", String("bad request\n"));
    cli.flush();
    cli.stop();
    return;
  }
  if (r.contentLen > MAX_BODY) {
    send413(cli);
    cli.flush();
    cli.stop();
    return;
  }
  dispatch(cli, r);
  cli.flush();
  cli.stop();
}
```

- [ ] **Step 3: Hook the server into `EditorPage.cpp` lifecycle**

Add `#include "EditorServer.h"` to `src/EditorPage.cpp`. Then in the state machine, call `editorServerStart()` on Starting→Running and `editorServerStop()` on Stopping (before `wifiPowerOff`), and `editorServerTick()` while Running.

In `editorPageTick()`'s `Starting` case, replace the `enterPhase(EditorPhase::Running);` line with the two lines below — start the server first so the next tick (which will run `editorServerTick`) finds it ready:

```cpp
        editorServerStart();
        enterPhase(EditorPhase::Running);
```

In `editorPageTick()`'s `Running` case (currently empty):

```cpp
    case EditorPhase::Running:
      editorServerTick();
      break;
```

In `teardownNetwork()`, before `wifiPowerOff()`:

```cpp
  editorServerStop();
```

- [ ] **Step 4: Build**

```bash
pio run
```

- [ ] **Step 5: Flash and smoke-test**

```bash
pio run -t upload -t monitor
```

1. Enter editor mode (Editor page → OK). Wait for `Running`.
2. From a Mac: `curl -v http://ggkp.local/`
   - Expect 200 OK, body containing "GGKP editor (placeholder)".
3. `curl -v http://ggkp.local/anything` → 404 with "not found".
4. Serial shows `[EDITOR-SRV] GET / len=0`.
5. Stop the editor (long-press A): `[EDITOR-SRV] stopped`.

- [ ] **Step 6: Commit**

```bash
git add src/EditorServer.h src/EditorServer.cpp src/EditorPage.cpp
git commit -m "EditorServer: HTTP skeleton, GET / placeholder, 404 elsewhere"
```

---

## Task 8: GET `/api/symbols` and GET `/api/pages`

**Files:**
- Modify: `src/EditorServer.cpp` — extend `dispatch` with the two read-only JSON endpoints

- [ ] **Step 1: Add JSON helper and route handlers**

Add `#include "PagesConfig.h"` to the top of `src/EditorServer.cpp`.

Add a JSON helper near the existing send-helpers:

```cpp
static void sendJson(WiFiClient& cli, int code, const char* phrase,
                     const String& body) {
  sendStatus(cli, code, phrase, "application/json", body);
}
```

Update `dispatch()` to add the two new routes:

```cpp
static void dispatch(WiFiClient& cli, const Req& r) {
  Serial.printf("[EDITOR-SRV] %s %s len=%u\n",
                r.method.c_str(), r.path.c_str(), (unsigned)r.contentLen);
  if (r.method == "GET" && r.path == "/") {
    serveRoot(cli);
    return;
  }
  if (r.method == "GET" && r.path == "/api/pages") {
    String body;
    pagesConfigSerialize(body);
    sendJson(cli, 200, "OK", body);
    return;
  }
  if (r.method == "GET" && r.path == "/api/symbols") {
    String body;
    pagesConfigSymbolsJson(body);
    sendJson(cli, 200, "OK", body);
    return;
  }
  send404(cli);
}
```

- [ ] **Step 2: Build**

```bash
pio run
```

- [ ] **Step 3: Flash and smoke-test**

```bash
pio run -t upload -t monitor
```

Enter editor mode. From the Mac:

```bash
curl -s http://ggkp.local/api/pages | jq .
curl -s http://ggkp.local/api/symbols | jq .
```

Expected:
- `/api/pages` returns the same shape as `data/pages.json` (`{"version":1,"pages":{"mouse":[...],"media":[...],"remote":[...]}}`).
- `/api/symbols` returns `{"actions":[...],"keys":[...],"media":[...],"mouse_buttons":[...],"icons":[...]}` matching the firmware-curated tables.

- [ ] **Step 4: Commit**

```bash
git add src/EditorServer.cpp
git commit -m "EditorServer: GET /api/pages and GET /api/symbols"
```

---

## Task 9: PUT `/api/pages` — validate, persist, hot-reload

**Files:**
- Modify: `src/EditorServer.cpp` — add `PUT /api/pages` handler that calls `pagesConfigApply`

- [ ] **Step 1: Add the PUT handler**

In `src/EditorServer.cpp`, extend `dispatch()` (before the trailing `send404`):

```cpp
  if (r.method == "PUT" && r.path == "/api/pages") {
    String em, ea;
    bool ok = pagesConfigApply(r.body.c_str(), r.body.length(), em, ea);
    if (ok) {
      sendJson(cli, 200, "OK", String("{\"ok\":true}"));
    } else {
      String body;
      JsonDocument doc;
      doc["ok"]    = false;
      doc["error"] = em;
      doc["at"]    = ea;
      serializeJson(doc, body);
      sendJson(cli, 400, "Bad Request", body);
    }
    return;
  }
```

(The 413 path is already handled before `dispatch` runs, in `editorServerTick`.)

You'll need `#include <ArduinoJson.h>` near the top of the file.

- [ ] **Step 2: Build**

```bash
pio run
```

- [ ] **Step 3: Flash and smoke-test**

```bash
pio run -t upload -t monitor
```

Enter editor mode. Test cases (run from Mac):

**Happy path:** edit Mouse slot 0 from `key:ESC` to `mouse_click:right`:

```bash
curl -s http://ggkp.local/api/pages > /tmp/pages.json
# Edit /tmp/pages.json: change first mouse entry's action+key fields to action:"mouse_click", remove "key", add "button":"right"
curl -X PUT -H "Content-Type: application/json" --data @/tmp/pages.json http://ggkp.local/api/pages
# Expected: {"ok":true}
```

Then nav UP off Editor → stops cleanly → nav to Mouse → press A → confirm right-click on macOS. The hot-reload landed.

**Validation rejection:**

```bash
curl -X PUT -H "Content-Type: application/json" \
  --data '{"version":1,"pages":{"mouse":[{"icon":"nonexistent","action":"key","key":"ESC"}],"media":[],"remote":[]}}' \
  http://ggkp.local/api/pages
# Expected: 400 with body like {"ok":false,"error":"unknown icon \"nonexistent\"","at":"pages.mouse[0].icon"}
```

Confirm bindings are unchanged.

**Oversize:**

```bash
head -c 9000 /dev/urandom | base64 | head -c 9000 > /tmp/big.json
curl -i -X PUT --data @/tmp/big.json http://ggkp.local/api/pages
# Expected: 413 Payload Too Large
```

- [ ] **Step 4: Commit**

```bash
git add src/EditorServer.cpp
git commit -m "EditorServer: PUT /api/pages with validation + hot-reload"
```

---

## Task 10: POST `/api/reset`

**Files:**
- Modify: `src/EditorServer.cpp` — add the reset handler

- [ ] **Step 1: Add the route**

In `src/EditorServer.cpp`'s `dispatch()`, before `send404`:

```cpp
  if (r.method == "POST" && r.path == "/api/reset") {
    String em;
    if (pagesConfigResetToDefaults(em)) {
      sendJson(cli, 200, "OK", String("{\"ok\":true}"));
    } else {
      String body;
      JsonDocument doc;
      doc["ok"]    = false;
      doc["error"] = em;
      serializeJson(doc, body);
      sendJson(cli, 500, "Internal Server Error", body);
    }
    return;
  }
```

- [ ] **Step 2: Build, flash, smoke-test**

```bash
pio run -t upload -t monitor
```

After a previous edit, run:

```bash
curl -X POST http://ggkp.local/api/reset
# Expected: {"ok":true}
curl -s http://ggkp.local/api/pages | jq .pages.mouse[0]
# Expected: {"icon":"circle_x","action":"key","key":"ESC"}
```

Nav back to Mouse — first slot icon is `circle_x` again.

- [ ] **Step 3: Commit**

```bash
git add src/EditorServer.cpp
git commit -m "EditorServer: POST /api/reset"
```

---

## Task 11: Editor UI — `data/editor.html`

**Files:**
- Create: `data/editor.html`
- Modify: `src/EditorServer.cpp` — replace `serveRoot` to read the file from LittleFS

**Why:** The actual GUI. Single self-contained file, no build pipeline. Inline SVGs for the 22 icons used by the JSON-driven pages.

- [ ] **Step 1: Create `data/editor.html`**

Write the file with the following content:

```html
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>GGKP Pages Editor</title>
<style>
:root { --bg:#fafafa; --fg:#222; --muted:#666; --accent:#007aff;
        --border:#d0d0d0; --bad:#c0392b; --good:#27ae60; }
*{box-sizing:border-box}
body{font-family:-apple-system,system-ui,sans-serif;margin:0;
     background:var(--bg);color:var(--fg);padding:1em;max-width:540px;
     margin:0 auto}
h1{font-size:1.1em;margin:.2em 0 .8em;display:flex;
   justify-content:space-between;align-items:center}
button{padding:.5em 1em;font-size:1em;border:1px solid var(--border);
       background:#fff;border-radius:.4em;cursor:pointer}
button.primary{background:var(--accent);color:#fff;border-color:var(--accent)}
button.danger{background:var(--bad);color:#fff;border-color:var(--bad)}
.tabs{display:flex;gap:.4em;margin-bottom:.6em}
.tabs button{flex:1}
.tabs button.active{background:var(--accent);color:#fff;border-color:var(--accent)}
.grid{display:grid;grid-template-columns:repeat(3,1fr);gap:.4em;
      margin:.6em 0}
.cell{aspect-ratio:1/1;border:1px solid var(--border);border-radius:.4em;
      background:#fff;display:flex;flex-direction:column;align-items:center;
      justify-content:center;cursor:pointer;position:relative;font-size:.7em;
      color:var(--muted);padding:.2em}
.cell.active{border-color:var(--accent);box-shadow:0 0 0 2px var(--accent)}
.cell svg{width:60%;height:60%}
.cell .label{position:absolute;top:.2em;left:.3em;font-weight:bold;
             color:var(--fg)}
.form{padding:.8em;border:1px solid var(--border);border-radius:.4em;
      background:#fff}
.form label{display:block;margin:.5em 0;font-size:.9em}
.form select,.form input[type=text]{width:100%;padding:.5em;font-size:1em;
                                     border:1px solid var(--border);
                                     border-radius:.3em}
.actions{display:flex;gap:.5em;margin-top:.8em;flex-wrap:wrap}
.actions button{flex:1;min-width:6em}
.banner{padding:.6em;border-radius:.4em;margin:.6em 0;display:none}
.banner.error{background:#fee;color:var(--bad);border:1px solid var(--bad);
              display:block}
.banner.toast{background:#e8f7ee;color:var(--good);border:1px solid var(--good);
              display:block}
input[type=file]{display:none}
.dlg{position:fixed;inset:0;background:rgba(0,0,0,.4);display:none;
     align-items:center;justify-content:center}
.dlg.open{display:flex}
.dlg-inner{background:#fff;padding:1em;border-radius:.6em;max-width:90%}
</style>
</head>
<body>
<h1>GGKP Editor <button id="reset" class="danger">Reset…</button></h1>

<div id="banner" class="banner"></div>

<div class="tabs" id="tabs"></div>
<div class="grid" id="grid"></div>

<div class="form" id="form" style="display:none">
  <div><strong>Selected: <span id="sel-label">—</span></strong></div>
  <label>Icon
    <select id="f-icon"></select>
  </label>
  <label>Action
    <select id="f-action"></select>
  </label>
  <label id="f-key-row" style="display:none">Key
    <select id="f-key"></select>
  </label>
  <label id="f-media-row" style="display:none">Media
    <select id="f-media"></select>
  </label>
  <label id="f-button-row" style="display:none">Button
    <select id="f-button"></select>
  </label>
  <label id="f-url-row" style="display:none">URL part (max 15 chars)
    <input type="text" id="f-url" maxlength="15">
  </label>
</div>

<div class="actions">
  <button id="save" class="primary">Save</button>
  <button id="export">Export</button>
  <button id="import-btn">Import…</button>
  <input type="file" id="import" accept="application/json">
</div>

<div class="dlg" id="confirm">
  <div class="dlg-inner">
    <p><strong>Reset all bindings to defaults?</strong></p>
    <p>This wipes any edits.</p>
    <div class="actions">
      <button id="confirm-no">Cancel</button>
      <button id="confirm-yes" class="danger">Reset</button>
    </div>
  </div>
</div>

<script>
// Inline SVGs for the 22 icons in iconTable (PagesConfig.cpp). Tiny stylised
// monochrome glyphs — they approximate the U8g2 open_iconic shapes.
const ICONS = {
  action_redo:  '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M8 3v2c-2.8 0-5 2.2-5 5h2a3 3 0 0 1 3-3v2l4-3-4-3z"/></svg>',
  action_undo:  '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M8 3v2c2.8 0 5 2.2 5 5h-2a3 3 0 0 0-3-3v2L4 6l4-3z"/></svg>',
  arrow_left:   '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M7 2l-5 6 5 6V10h7V6H7z"/></svg>',
  arrow_right:  '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M9 2l5 6-5 6v-4H2V6h7z"/></svg>',
  badge:        '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M8 1l2 4 4 .5-3 3 .8 4-3.8-2-3.8 2 .8-4-3-3 4-.5z"/></svg>',
  bookmark:     '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M4 1v14l4-3 4 3V1z"/></svg>',
  chevron_top:    '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 11l6-6 6 6-2 2-4-4-4 4z"/></svg>',
  chevron_bottom: '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 5l6 6 6-6-2-2-4 4-4-4z"/></svg>',
  circle_check: '<svg viewBox="0 0 16 16"><circle cx="8" cy="8" r="7" fill="none" stroke="currentColor" stroke-width="2"/><path fill="none" stroke="currentColor" stroke-width="2" d="M4 8l3 3 5-5"/></svg>',
  circle_x:     '<svg viewBox="0 0 16 16"><circle cx="8" cy="8" r="7" fill="none" stroke="currentColor" stroke-width="2"/><path fill="none" stroke="currentColor" stroke-width="2" d="M5 5l6 6M11 5l-6 6"/></svg>',
  flag:         '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M3 1v14h2V9h7l-2-3 2-3H5V1z"/></svg>',
  fullscreen_enter:'<svg viewBox="0 0 16 16"><path fill="none" stroke="currentColor" stroke-width="2" d="M2 6V2h4M14 6V2h-4M2 10v4h4M14 10v4h-4"/></svg>',
  loop:         '<svg viewBox="0 0 16 16"><path fill="none" stroke="currentColor" stroke-width="2" d="M4 6a4 4 0 0 1 8 0v4a4 4 0 0 1-8 0M3 5l1 1 1-1M13 11l-1-1-1 1"/></svg>',
  media_play:   '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M3 2v12l11-6z"/></svg>',
  media_skip_backward:'<svg viewBox="0 0 16 16"><path fill="currentColor" d="M4 2v12l8-6zM3 2v12h-1V2z"/></svg>',
  media_skip_forward: '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 2l8 6-8 6zM13 2v12h1V2z"/></svg>',
  menu:         '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 4h12v2H2zM2 7h12v2H2zM2 10h12v2H2z"/></svg>',
  move:         '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M8 1l3 3H9v3h3V5l3 3-3 3V9H9v3h2l-3 3-3-3h2V9H4v2L1 8l3-3v2h3V4H5z"/></svg>',
  tag:          '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 2v6l8 8 6-6-8-8zm2 1.5a1.5 1.5 0 1 1 0 3 1.5 1.5 0 0 1 0-3z"/></svg>',
  target:       '<svg viewBox="0 0 16 16"><circle cx="8" cy="8" r="6" fill="none" stroke="currentColor" stroke-width="1.5"/><circle cx="8" cy="8" r="2" fill="currentColor"/></svg>',
  volume_high:  '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 6v4h2l3 3V3L4 6zm9 2a4 4 0 0 0-2-3.5v7A4 4 0 0 0 11 8zm1-6v1.5a6.5 6.5 0 0 1 0 13V16a8 8 0 0 0 0-14z"/></svg>',
  volume_low:   '<svg viewBox="0 0 16 16"><path fill="currentColor" d="M2 6v4h2l3 3V3L4 6zm9 2a4 4 0 0 0-2-3.5v7A4 4 0 0 0 11 8z"/></svg>',
};

const SLOT_LABELS = ['A','UP','B','LT','OK','RT','C','DN','D'];
const PAGE_NAMES = ['mouse','media','remote'];
const PARAM_FIELD = {
  key:           'key',
  media_key:     'media',
  mouse_click:   'button',
  wifi_request:  'url',
};

let symbols = null;
let model = null;          // {version, pages: {mouse:[...],media:[...],remote:[...]}}
let currentPage = 'mouse';
let currentSlot = 0;

function el(id){ return document.getElementById(id); }

function showBanner(kind, text) {
  const b = el('banner');
  b.className = 'banner ' + kind;
  b.textContent = text;
  if (kind === 'toast') setTimeout(() => b.className = 'banner', 2000);
}

function buildTabs() {
  const t = el('tabs');
  t.innerHTML = '';
  PAGE_NAMES.forEach(name => {
    const b = document.createElement('button');
    b.textContent = name[0].toUpperCase() + name.slice(1);
    b.onclick = () => { currentPage = name; currentSlot = 0; render(); };
    if (name === currentPage) b.classList.add('active');
    t.appendChild(b);
  });
}

function renderGrid() {
  const g = el('grid');
  g.innerHTML = '';
  const page = model.pages[currentPage] || [];
  for (let i = 0; i < 9; i++) {
    const cell = document.createElement('div');
    cell.className = 'cell' + (i === currentSlot ? ' active' : '');
    cell.onclick = () => { currentSlot = i; render(); };
    const lbl = document.createElement('span');
    lbl.className = 'label';
    lbl.textContent = SLOT_LABELS[i];
    cell.appendChild(lbl);
    const b = page[i];
    if (b && ICONS[b.icon]) {
      const wrap = document.createElement('div');
      wrap.style.width = '100%';
      wrap.style.height = '70%';
      wrap.style.display = 'flex';
      wrap.style.alignItems = 'center';
      wrap.style.justifyContent = 'center';
      wrap.innerHTML = ICONS[b.icon];
      cell.appendChild(wrap);
    }
    if (b) {
      const sub = document.createElement('div');
      sub.style.fontSize = '.65em';
      sub.textContent = b.action;
      cell.appendChild(sub);
    }
    g.appendChild(cell);
  }
}

function renderForm() {
  const f = el('form');
  f.style.display = 'block';
  el('sel-label').textContent =
    `${currentPage} / ${SLOT_LABELS[currentSlot]} (slot ${currentSlot})`;
  const b = model.pages[currentPage][currentSlot];

  // Icon dropdown
  const iconSel = el('f-icon');
  iconSel.innerHTML = '';
  symbols.icons.forEach(ic => {
    const o = document.createElement('option');
    o.value = ic.name; o.textContent = ic.name;
    if (ic.name === b.icon) o.selected = true;
    iconSel.appendChild(o);
  });
  iconSel.onchange = () => { b.icon = iconSel.value; renderGrid(); };

  // Action dropdown
  const actSel = el('f-action');
  actSel.innerHTML = '';
  symbols.actions.forEach(a => {
    const o = document.createElement('option');
    o.value = a; o.textContent = a;
    if (a === b.action) o.selected = true;
    actSel.appendChild(o);
  });
  actSel.onchange = () => {
    b.action = actSel.value;
    // Reset param fields when action changes.
    delete b.key; delete b.media; delete b.button; delete b.url;
    renderForm();
    renderGrid();
  };

  // Param row visibility + population
  const param = PARAM_FIELD[b.action];
  ['f-key-row','f-media-row','f-button-row','f-url-row'].forEach(id =>
    el(id).style.display = 'none'
  );
  if (param === 'key') {
    el('f-key-row').style.display = 'block';
    const sel = el('f-key'); sel.innerHTML = '';
    symbols.keys.forEach(k => {
      const o = document.createElement('option');
      o.value = k; o.textContent = k;
      if (k === b.key) o.selected = true;
      sel.appendChild(o);
    });
    if (!b.key) b.key = symbols.keys[0];
    sel.onchange = () => { b.key = sel.value; };
  } else if (param === 'media') {
    el('f-media-row').style.display = 'block';
    const sel = el('f-media'); sel.innerHTML = '';
    symbols.media.forEach(k => {
      const o = document.createElement('option');
      o.value = k; o.textContent = k;
      if (k === b.media) o.selected = true;
      sel.appendChild(o);
    });
    if (!b.media) b.media = symbols.media[0];
    sel.onchange = () => { b.media = sel.value; };
  } else if (param === 'button') {
    el('f-button-row').style.display = 'block';
    const sel = el('f-button'); sel.innerHTML = '';
    symbols.mouse_buttons.forEach(k => {
      const o = document.createElement('option');
      o.value = k; o.textContent = k;
      if (k === b.button) o.selected = true;
      sel.appendChild(o);
    });
    if (!b.button) b.button = symbols.mouse_buttons[0];
    sel.onchange = () => { b.button = sel.value; };
  } else if (param === 'url') {
    el('f-url-row').style.display = 'block';
    const inp = el('f-url');
    inp.value = b.url || '';
    inp.oninput = () => { b.url = inp.value; };
  }
}

function render() {
  if (!symbols || !model) return;
  buildTabs();
  renderGrid();
  renderForm();
}

async function load() {
  try {
    const [s, p] = await Promise.all([
      fetch('/api/symbols').then(r => r.json()),
      fetch('/api/pages').then(r => r.json()),
    ]);
    symbols = s; model = p;
    render();
  } catch (e) {
    showBanner('error', 'Failed to load: ' + e);
  }
}

el('save').onclick = async () => {
  try {
    const r = await fetch('/api/pages', {
      method: 'PUT',
      headers: {'Content-Type':'application/json'},
      body: JSON.stringify(model),
    });
    const j = await r.json();
    if (j.ok) showBanner('toast', 'Saved');
    else showBanner('error',
      `Error at ${j.at || '?'}: ${j.error || 'unknown'}`);
  } catch (e) {
    showBanner('error', 'Save failed: ' + e);
  }
};

el('export').onclick = () => {
  const blob = new Blob([JSON.stringify(model, null, 2)],
                        {type:'application/json'});
  const a = document.createElement('a');
  a.href = URL.createObjectURL(blob);
  a.download = 'pages.json';
  a.click();
};

el('import-btn').onclick = () => el('import').click();
el('import').onchange = e => {
  const f = e.target.files[0];
  if (!f) return;
  const reader = new FileReader();
  reader.onload = () => {
    try {
      const parsed = JSON.parse(reader.result);
      if (!parsed.pages) throw new Error('not a pages.json');
      model = parsed; render();
      showBanner('toast', 'Imported (click Save to persist)');
    } catch (err) {
      showBanner('error', 'Import failed: ' + err);
    }
  };
  reader.readAsText(f);
};

el('reset').onclick = () => el('confirm').classList.add('open');
el('confirm-no').onclick = () => el('confirm').classList.remove('open');
el('confirm-yes').onclick = async () => {
  el('confirm').classList.remove('open');
  try {
    const r = await fetch('/api/reset', {method:'POST'});
    const j = await r.json();
    if (j.ok) { await load(); showBanner('toast', 'Reset'); }
    else showBanner('error', j.error || 'reset failed');
  } catch (e) {
    showBanner('error', 'Reset failed: ' + e);
  }
};

document.addEventListener('DOMContentLoaded', load);
</script>
</body>
</html>
```

- [ ] **Step 2: Update `serveRoot` in `EditorServer.cpp` to read from LittleFS**

Replace the existing `serveRoot` function with:

```cpp
static void serveRoot(WiFiClient& cli) {
  File f = LittleFS.open("/editor.html", "r");
  if (!f) {
    sendStatus(cli, 500, "Internal Server Error", "text/plain",
               String("/editor.html missing — run 'pio run -t uploadfs'\n"));
    return;
  }
  size_t sz = f.size();
  cli.printf("HTTP/1.1 200 OK\r\n"
             "Content-Type: text/html; charset=utf-8\r\n"
             "Content-Length: %u\r\n"
             "Connection: close\r\n\r\n",
             (unsigned)sz);
  uint8_t buf[512];
  while (f.available()) {
    size_t n = f.read(buf, sizeof(buf));
    cli.write(buf, n);
  }
  f.close();
}
```

Add `#include <LittleFS.h>` near the top of the file.

- [ ] **Step 3: Build the FS image and flash both**

```bash
pio run -t buildfs
pio run -t uploadfs
pio run -t upload -t monitor
```

(Alternatively, `pio run -t upload -t uploadfs -t monitor` to chain. uploadfs and upload can run in either order; do uploadfs first so the file is on the FS before the new firmware tries to read it.)

- [ ] **Step 4: Smoke-test the UI**

Enter editor mode. From Safari and from your phone:

1. Open `http://ggkp.local/`. UI loads with three tabs and the 3×3 grid pre-populated with current bindings (icons rendered, action labels under each).
2. Click slot LT (slot 3) on Mouse. Form appears below: Icon=`target`, Action=`mouse_click`, Button=`left`.
3. Change Action to `key`, Key dropdown appears, pick `ESC`.
4. Click Save. Toast "Saved".
5. Nav off Editor (DN), nav to Mouse, press LT. Confirm `ESC` is fired (e.g., closes a fullscreen window).
6. Reopen the editor, click Reset… → Reset. UI reverts; LT becomes `mouse_click:left` again.
7. Click Export — JSON file downloads. Open it; spot-check the contents.
8. Edit the file locally, change one icon, save. Click Import…, choose the file, then Save. Confirm the change.
9. Validation: temporarily edit `model.pages.mouse[0].icon` in DevTools to `"foo"` and click Save → red banner "Error at pages.mouse[0].icon: unknown icon \"foo\"".

- [ ] **Step 5: Commit**

```bash
git add data/editor.html src/EditorServer.cpp
git commit -m "Editor UI: data/editor.html + serve from LittleFS"
```

---

## Task 12: End-to-end regression sweep

**Files:** none (verification only)

**Why:** Spec lists a 10-item smoke-test ladder. Run it now that everything is wired, before declaring done.

- [ ] **Step 1: Reflash a clean image**

```bash
pio run -t clean
pio run -t buildfs
pio run -t uploadfs
pio run -t upload -t monitor
```

- [ ] **Step 2: Walk the spec's smoke-test list, in order**

(Items from `docs/superpowers/specs/2026-05-10-pages-editor-design.md` § Testing.)

1. Boot — Mouse / Media / Remote dispatch all still work.
2. Enter editor mode — OLED transitions Idle → Connecting → ggkp.local + IP.
3. `ping ggkp.local` from Mac succeeds.
4. Open `http://ggkp.local/` in Safari; same in iPhone Safari (on the same Wi-Fi).
5. Edit Mouse slot 0 from `key:ESC` to `mouse_click:right`, save, nav to Mouse, press A → confirm right-click.
6. Hot-reload mid-session: edit, save (still on Editor), nav to Mouse, observe new icon.
7. Reset to defaults via UI confirm modal — bindings revert.
8. `curl -X PUT --data '{...invalid icon...}' http://ggkp.local/api/pages` → 400 + at-path; bindings unchanged.
9. Editor with no BLE host paired — still works (advertising continues; editor is independent of HID state).
10. Long-press A and page-nav exit — both leave Wi-Fi off, CPU restored, no pending sockets (`netstat -an | grep .80` from the device side via serial; or just verify `ping ggkp.local` fails after exit).
11. Power-loss test: `curl --limit-rate 100 -X PUT --data @/tmp/pages.json http://ggkp.local/api/pages` while pulling power mid-write. Reboot. Verify boot succeeds with defaults restored (the truncated file fails parseAll, defaults are rewritten).

- [ ] **Step 3: If everything passes, commit a small "tests passing" marker (optional)**

If you maintain a TESTING log, append a note. Otherwise, this task only confirms — no commit needed.

- [ ] **Step 4: Tag the milestone**

```bash
git tag -a editor-v1 -m "Pages editor v1 (on-device GUI, mDNS, hot-reload)"
```

(Tag is optional — push only if user requests.)

---

## File summary

**Created:**
- `src/EditorPage.h` (Task 5)
- `src/EditorPage.cpp` (Task 5, 6, 7)
- `src/EditorServer.h` (Task 7)
- `src/EditorServer.cpp` (Task 7, 8, 9, 10, 11)
- `data/editor.html` (Task 11)

**Modified:**
- `src/globals.h` — `Page::Editor` + `NUM_PAGES = 7` (Task 5)
- `src/Pages.h` — `urlPart` is `char[16]`; new `ActionKind::EditorToggle` (Tasks 1, 5)
- `src/Pages.cpp` — editor binding table, pageDefs, EditorToggle case, page-leave wiring (Task 5)
- `src/PagesConfig.h` — `pagesConfigApply`, `pagesConfigBindingsRevision`, `pagesConfigSerialize`, `pagesConfigResetToDefaults`, `pagesConfigSymbolsJson` (Tasks 2, 3, 4)
- `src/PagesConfig.cpp` — `urlPart` inline copy, parse/commit split, all of the above functions (Tasks 1, 2, 3, 4)
- `src/main.cpp` — `editorPageTick`/`editorPageRender` integration, `DisplayState` extensions, idle/sleep suppression (Tasks 5, 6)
