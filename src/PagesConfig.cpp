#include "PagesConfig.h"
#include "Icons.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <BLECombo.h>
#include <LittleFS.h>
#include <string.h>

// Runtime binding arrays — public for Pages.cpp's pageDefs[] to reference.
Binding mouseBindingsRt[9];
Binding mediaBindingsRt[9];
Binding remoteBindingsRt[9];

// 'f' literal needs storage so &KEY_F_LOWER is well-defined for the
// keyPtr field; mirrors the same trick used by the legacy compile-time
// table.
static const uint8_t KEY_F_LOWER = 'f';

// Compiled-in default JSON. Written to FS on first boot. Kept in sync
// with data/pages.json — `pio run -t buildfs && uploadfs` ships the
// same content from the data/ directory for explicit FS provisioning.
static const char DEFAULT_PAGES_JSON[] PROGMEM = R"JSON({
  "version": 1,
  "pages": {
    "mouse": [
      {"icon": "circle_x",       "action": "key",          "key": "ESC"},
      {"icon": "chevron_top",    "action": "nav_prev"},
      {"icon": "loop",           "action": "toggle_scroll"},
      {"icon": "target",         "action": "mouse_click",  "button": "left"},
      {"icon": "menu",           "action": "mouse_click",  "button": "right"},
      {"icon": "action_undo",    "action": "mouse_click",  "button": "back"},
      {"icon": "move",           "action": "toggle_drag"},
      {"icon": "chevron_bottom", "action": "nav_next"},
      {"icon": "action_redo",    "action": "mouse_click",  "button": "forward"}
    ],
    "media": [
      {"icon": "circle_x",            "action": "key",       "key": "ESC"},
      {"icon": "chevron_top",         "action": "nav_prev"},
      {"icon": "fullscreen_enter",    "action": "key",       "key": "F"},
      {"icon": "media_skip_backward", "action": "key",       "key": "LEFT_ARROW"},
      {"icon": "media_play",          "action": "media_key", "media": "PLAY_PAUSE"},
      {"icon": "media_skip_forward",  "action": "key",       "key": "RIGHT_ARROW"},
      {"icon": "volume_low",          "action": "media_key", "media": "VOLUME_DOWN"},
      {"icon": "chevron_bottom",      "action": "nav_next"},
      {"icon": "volume_high",         "action": "media_key", "media": "VOLUME_UP"}
    ],
    "remote": [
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
  }
})JSON";

// String-to-symbol resolution tables. The editor (Phase 2) will pick from
// these — extending a table is the only thing needed when a new key,
// icon, etc. should be exposable.

struct ActionEntry { const char* name; ActionKind kind; };
static const ActionEntry actionTable[] = {
  {"key",           ActionKind::Key},
  {"media_key",     ActionKind::MediaKey},
  {"mouse_click",   ActionKind::MouseClick},
  {"toggle_scroll", ActionKind::ToggleScroll},
  {"toggle_drag",   ActionKind::ToggleDrag},
  {"nav_prev",      ActionKind::NavPrev},
  {"nav_next",      ActionKind::NavNext},
  {"wifi_request",  ActionKind::WifiRequest},
};

struct KeyEntry { const char* name; const uint8_t* ptr; };
static const KeyEntry keyTable[] = {
  {"ESC",         &KEY_ESC},
  {"LEFT_ARROW",  &KEY_LEFT_ARROW},
  {"RIGHT_ARROW", &KEY_RIGHT_ARROW},
  {"F",           &KEY_F_LOWER},
};

struct MediaEntry { const char* name; const MediaKeyReport* ptr; };
static const MediaEntry mediaTable[] = {
  {"PLAY_PAUSE",  &KEY_MEDIA_PLAY_PAUSE},
  {"VOLUME_UP",   &KEY_MEDIA_VOLUME_UP},
  {"VOLUME_DOWN", &KEY_MEDIA_VOLUME_DOWN},
};

struct MouseBtnEntry { const char* name; uint8_t val; };
static const MouseBtnEntry mouseBtnTable[] = {
  {"left",    MOUSE_LEFT},
  {"right",   MOUSE_RIGHT},
  {"back",    MOUSE_BACK},
  {"forward", MOUSE_FORWARD},
};

struct IconEntry { const char* name; uint16_t val; };
static const IconEntry iconTable[] = {
  // Only the icons currently used by editable pages. Extend as the editor
  // exposes more.
  {"action_redo",         ICON_ACTION_REDO},
  {"action_undo",         ICON_ACTION_UNDO},
  {"arrow_left",          ICON_ARROW_LEFT},
  {"arrow_right",         ICON_ARROW_RIGHT},
  {"badge",               ICON_BADGE},
  {"bookmark",            ICON_BOOKMARK},
  {"chevron_bottom",      ICON_CHEVRON_BOTTOM},
  {"chevron_top",         ICON_CHEVRON_TOP},
  {"circle_check",        ICON_CIRCLE_CHECK},
  {"circle_x",            ICON_CIRCLE_X},
  {"flag",                ICON_FLAG},
  {"fullscreen_enter",    ICON_FULLSCREEN_ENTER},
  {"loop",                ICON_LOOP},
  {"media_play",          ICON_MEDIA_PLAY},
  {"media_skip_backward", ICON_MEDIA_SKIP_BACKWARD},
  {"media_skip_forward",  ICON_MEDIA_SKIP_FORWARD},
  {"menu",                ICON_MENU},
  {"move",                ICON_MOVE},
  {"tag",                 ICON_TAG},
  {"target",              ICON_TARGET},
  {"volume_high",         ICON_VOLUME_HIGH},
  {"volume_low",          ICON_VOLUME_LOW},
};

template <typename T, size_t N>
static const T* lookup(const T (&table)[N], const char* name) {
  if (!name) return nullptr;
  for (size_t i = 0; i < N; ++i) {
    if (strcmp(table[i].name, name) == 0) return &table[i];
  }
  return nullptr;
}

// Resolve one JSON binding object to a runtime Binding. Returns false on
// any unrecognised field — the caller falls back to the compiled-in
// default for the whole load.
static bool resolveBinding(JsonObjectConst obj, Binding& out) {
  const char* iconName = obj["icon"] | (const char*)nullptr;
  const auto* iconEntry = lookup(iconTable, iconName);
  if (!iconEntry) {
    Serial.printf("[PAGECFG] unknown icon \"%s\"\n",
                  iconName ? iconName : "(null)");
    return false;
  }
  out.icon = iconEntry->val;

  const char* actionName = obj["action"] | (const char*)nullptr;
  const auto* actionEntry = lookup(actionTable, actionName);
  if (!actionEntry) {
    Serial.printf("[PAGECFG] unknown action \"%s\"\n",
                  actionName ? actionName : "(null)");
    return false;
  }
  out.action.kind = actionEntry->kind;

  switch (actionEntry->kind) {
    case ActionKind::Key: {
      const char* k = obj["key"] | (const char*)nullptr;
      const auto* e = lookup(keyTable, k);
      if (!e) {
        Serial.printf("[PAGECFG] unknown key \"%s\"\n", k ? k : "(null)");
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
        return false;
      }
      out.action.p.mouseBtn = e->val;
      break;
    }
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
    case ActionKind::ToggleScroll:
    case ActionKind::ToggleDrag:
    case ActionKind::NavPrev:
    case ActionKind::NavNext:
      // No params.
      break;
    default:
      Serial.printf("[PAGECFG] action \"%s\" not allowed in JSON pages\n",
                    actionName);
      return false;
  }
  return true;
}

static bool parsePageArray(JsonArrayConst arr, Binding* out, const char* name) {
  if (arr.size() != 9) {
    Serial.printf("[PAGECFG] page \"%s\" has %u entries, want 9\n",
                  name, (unsigned)arr.size());
    return false;
  }
  for (uint8_t i = 0; i < 9; ++i) {
    if (!resolveBinding(arr[i].as<JsonObjectConst>(), out[i])) {
      Serial.printf("[PAGECFG] page \"%s\" slot %u rejected\n", name, i);
      return false;
    }
  }
  return true;
}

static bool parseAll(const char* json, size_t len) {
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, json, len);
  if (err) {
    Serial.printf("[PAGECFG] parse error: %s\n", err.c_str());
    return false;
  }
  JsonObjectConst pages = doc["pages"];
  if (!pages) {
    Serial.println("[PAGECFG] missing 'pages' object");
    return false;
  }
  Binding tmpMouse[9], tmpMedia[9], tmpRemote[9];
  if (!parsePageArray(pages["mouse"],  tmpMouse,  "mouse"))  return false;
  if (!parsePageArray(pages["media"],  tmpMedia,  "media"))  return false;
  if (!parsePageArray(pages["remote"], tmpRemote, "remote")) return false;
  // Commit only after all three pages parsed cleanly.
  memcpy(mouseBindingsRt,  tmpMouse,  sizeof(tmpMouse));
  memcpy(mediaBindingsRt,  tmpMedia,  sizeof(tmpMedia));
  memcpy(remoteBindingsRt, tmpRemote, sizeof(tmpRemote));
  return true;
}

static bool writeDefaultsToFs() {
  File f = LittleFS.open("/pages.json", "w");
  if (!f) {
    Serial.println("[PAGECFG] could not open /pages.json for write");
    return false;
  }
  size_t n = f.print((const __FlashStringHelper*)DEFAULT_PAGES_JSON);
  f.close();
  Serial.printf("[PAGECFG] wrote default /pages.json (%u bytes)\n",
                (unsigned)n);
  return n > 0;
}

static bool loadFromFs() {
  if (!LittleFS.exists("/pages.json")) return false;
  File f = LittleFS.open("/pages.json", "r");
  if (!f) {
    Serial.println("[PAGECFG] /pages.json open failed");
    return false;
  }
  size_t sz = f.size();
  // Cap; current default is ~1.4 KB. 8 KB allows reasonable expansion.
  if (sz == 0 || sz > 8192) {
    Serial.printf("[PAGECFG] /pages.json size %u rejected\n", (unsigned)sz);
    f.close();
    return false;
  }
  String body = f.readString();
  f.close();
  bool ok = parseAll(body.c_str(), body.length());
  if (ok) Serial.printf("[PAGECFG] loaded /pages.json (%u bytes)\n",
                        (unsigned)sz);
  return ok;
}

void pagesConfigBegin() {
  // Auto-format on mount failure. Safe on first boot (FS unformatted) and
  // after any catastrophic FS corruption — we'll just rewrite defaults.
  if (!LittleFS.begin(true)) {
    Serial.println("[PAGECFG] LittleFS mount failed — using compiled defaults");
    parseAll(DEFAULT_PAGES_JSON, strlen_P(DEFAULT_PAGES_JSON));
    return;
  }
  Serial.printf("[PAGECFG] FS mounted, %u/%u bytes used\n",
                (unsigned)LittleFS.usedBytes(),
                (unsigned)LittleFS.totalBytes());
  if (loadFromFs()) return;

  // Either the file didn't exist (first boot) or the parse rejected it
  // (corrupt / version mismatch / unknown symbol). Either way, rewrite
  // the defaults so the user can read them, and use the in-RAM copy.
  writeDefaultsToFs();
  if (!parseAll(DEFAULT_PAGES_JSON, strlen_P(DEFAULT_PAGES_JSON))) {
    Serial.println("[PAGECFG] FATAL: compiled defaults rejected own parser");
  }
}
