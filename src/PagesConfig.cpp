#include "PagesConfig.h"
#include "Icons.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <BLECombo.h>
#include <LittleFS.h>
#include <string.h>

// Runtime user-page array — public for Pages.cpp's pageDefs[] to reference.
// Sized to MAX_USER_PAGES; the first numUserPages entries are populated by
// the parser, the rest stay zero-initialised and unreachable via nav.
UserPage userPages[MAX_USER_PAGES];
uint8_t  numUserPages = 0;  // set during pagesConfigBegin's first commit

static uint16_t bindingsRev = 0;
uint16_t pagesConfigBindingsRevision() { return bindingsRev; }

// 'f' literal needs storage so &KEY_F_LOWER is well-defined for the
// keyPtr field; mirrors the same trick used by the legacy compile-time
// table. Digit storage follows the same pattern.
static const uint8_t KEY_F_LOWER = 'f';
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

// Compiled-in default JSON. Written to FS on first boot, on parse
// rejection, and by the editor's Reset. Must stay byte-identical to
// data/pages.json (the source of truth): after editing that file run
//   python3 -I tools/sync_default_pages.py --write
static const char DEFAULT_PAGES_JSON[] PROGMEM = R"JSON({
  "version": 3,
  "user_pages": [
    {
      "name": "Mouse",
      "mouse_enabled": true,
      "slots": [
        {
          "icon": "circle_x",
          "action": "key",
          "key": "ESC"
        },
        {
          "icon": "chevron_top",
          "action": "nav_prev"
        },
        {
          "icon": "loop",
          "action": "toggle_scroll"
        },
        {
          "icon": "target",
          "action": "mouse_click",
          "button": "left"
        },
        {
          "icon": "menu",
          "action": "mouse_click",
          "button": "right"
        },
        {
          "icon": "action_undo",
          "action": "mouse_click",
          "button": "back"
        },
        {
          "icon": "move",
          "action": "toggle_drag"
        },
        {
          "icon": "chevron_bottom",
          "action": "nav_next"
        },
        {
          "icon": "action_redo",
          "action": "mouse_click",
          "button": "forward"
        }
      ]
    },
    {
      "name": "Media",
      "mouse_enabled": false,
      "slots": [
        {
          "icon": "circle_x",
          "action": "key",
          "key": "ESC"
        },
        {
          "icon": "chevron_top",
          "action": "nav_prev"
        },
        {
          "icon": "fullscreen_enter",
          "action": "key",
          "key": "F"
        },
        {
          "icon": "media_skip_backward",
          "action": "key",
          "key": "LEFT_ARROW"
        },
        {
          "icon": "media_play",
          "action": "media_key",
          "media": "PLAY_PAUSE"
        },
        {
          "icon": "media_skip_forward",
          "action": "key",
          "key": "RIGHT_ARROW"
        },
        {
          "icon": "volume_low",
          "action": "media_key",
          "media": "VOLUME_DOWN"
        },
        {
          "icon": "chevron_bottom",
          "action": "nav_next"
        },
        {
          "icon": "volume_high",
          "action": "media_key",
          "media": "VOLUME_UP"
        }
      ]
    },
    {
      "name": "Remote",
      "mouse_enabled": false,
      "slots": [
        {
          "icon": "bookmark",
          "action": "wifi_request",
          "url": "A"
        },
        {
          "icon": "chevron_top",
          "action": "nav_prev"
        },
        {
          "icon": "badge",
          "action": "wifi_request",
          "url": "B"
        },
        {
          "icon": "arrow_left",
          "action": "wifi_request",
          "url": "left"
        },
        {
          "icon": "circle_check",
          "action": "wifi_request",
          "url": "ok"
        },
        {
          "icon": "arrow_right",
          "action": "wifi_request",
          "url": "right"
        },
        {
          "icon": "flag",
          "action": "wifi_request",
          "url": "C"
        },
        {
          "icon": "chevron_bottom",
          "action": "nav_next"
        },
        {
          "icon": "tag",
          "action": "wifi_request",
          "url": "D"
        }
      ]
    },
    {
      "name": "Claude",
      "mouse_enabled": false,
      "slots": [
        {
          "icon": "circle_x",
          "action": "key",
          "key": "ESC"
        },
        {
          "icon": "chevron_top",
          "action": "nav_prev"
        },
        {
          "icon": "circle_check",
          "action": "key",
          "key": "ENTER"
        },
        {
          "icon": "loop",
          "action": "key",
          "key": "TAB",
          "mods": [
            "SHIFT"
          ]
        },
        {
          "icon": "tag",
          "action": "type_string",
          "entries": [
            {
              "label": "clear",
              "text": "/clear\n"
            },
            {
              "label": "compact",
              "text": "/compact\n"
            },
            {
              "label": "model",
              "text": "/model\n"
            },
            {
              "label": "resume",
              "text": "/resume\n"
            },
            {
              "label": "undo",
              "text": "/undo\n"
            },
            {
              "label": "agents",
              "text": "/agents\n"
            }
          ]
        },
        {
          "icon": "chevron_top",
          "action": "key",
          "key": "UP_ARROW"
        },
        {
          "icon": "badge",
          "action": "type_string",
          "entries": [
            {
              "label": "yes",
              "text": "yes\n"
            },
            {
              "label": "no",
              "text": "no\n"
            },
            {
              "label": "continue",
              "text": "continue\n"
            },
            {
              "label": "proceed",
              "text": "proceed\n"
            },
            {
              "label": "try diff",
              "text": "try a different approach\n"
            }
          ]
        },
        {
          "icon": "chevron_bottom",
          "action": "nav_next"
        },
        {
          "label": "123",
          "action": "type_string",
          "entries": [
            {
              "label": "1",
              "text": "1\n"
            },
            {
              "label": "2",
              "text": "2\n"
            },
            {
              "label": "3",
              "text": "3\n"
            },
            {
              "label": "4",
              "text": "4\n"
            }
          ]
        }
      ]
    },
    {
      "name": "Stream",
      "mouse_enabled": false,
      "slots": [
        {
          "icon": "volume_off",
          "action": "key",
          "key": "M",
          "mods": [
            "GUI",
            "ALT",
            "SHIFT"
          ]
        },
        {
          "icon": "chevron_top",
          "action": "nav_prev"
        },
        {
          "icon": "volume_high",
          "action": "key",
          "key": "U",
          "mods": [
            "GUI",
            "ALT",
            "SHIFT"
          ]
        },
        {
          "icon": "ban",
          "action": "key",
          "key": "H",
          "mods": [
            "GUI",
            "ALT",
            "SHIFT"
          ]
        },
        {
          "icon": "media_record",
          "action": "key",
          "key": "S",
          "mods": [
            "GUI",
            "ALT",
            "SHIFT"
          ]
        },
        {
          "icon": "camera_slr",
          "action": "key",
          "key": "C",
          "mods": [
            "GUI",
            "ALT",
            "SHIFT"
          ]
        },
        {
          "icon": "bookmark",
          "action": "key",
          "key": "K",
          "mods": [
            "GUI",
            "ALT",
            "SHIFT"
          ]
        },
        {
          "icon": "chevron_bottom",
          "action": "nav_next"
        },
        {
          "icon": "media_stop",
          "action": "key",
          "key": "X",
          "mods": [
            "GUI",
            "ALT",
            "SHIFT"
          ]
        }
      ]
    }
  ]
})JSON";

// Default names used when migrating a v1 document (which has no per-page
// metadata) to the v2 runtime shape. Order matches v1's mouse/media/remote.
static const char* const V1_DEFAULT_NAMES[3] = {"Mouse", "Media", "Remote"};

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
  {"type_string",   ActionKind::TypeString},
  {"none",          ActionKind::None},
};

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

struct ModEntry { const char* name; uint8_t bit; };
static const ModEntry modTable[] = {
  {"SHIFT", 0x01},
  {"CTRL",  0x02},
  {"ALT",   0x04},
  {"GUI",   0x08},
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
  {"ban",                 ICON_BAN},
  {"badge",               ICON_BADGE},
  {"bookmark",            ICON_BOOKMARK},
  {"camera_slr",          ICON_CAMERA_SLR},
  {"chevron_bottom",      ICON_CHEVRON_BOTTOM},
  {"chevron_top",         ICON_CHEVRON_TOP},
  {"circle_check",        ICON_CIRCLE_CHECK},
  {"circle_x",            ICON_CIRCLE_X},
  {"flag",                ICON_FLAG},
  {"fullscreen_enter",    ICON_FULLSCREEN_ENTER},
  {"loop",                ICON_LOOP},
  {"media_play",          ICON_MEDIA_PLAY},
  {"media_record",        ICON_MEDIA_RECORD},
  {"media_skip_backward", ICON_MEDIA_SKIP_BACKWARD},
  {"media_skip_forward",  ICON_MEDIA_SKIP_FORWARD},
  {"media_stop",          ICON_MEDIA_STOP},
  {"menu",                ICON_MENU},
  {"move",                ICON_MOVE},
  {"tag",                 ICON_TAG},
  {"target",              ICON_TARGET},
  {"volume_high",         ICON_VOLUME_HIGH},
  {"volume_low",          ICON_VOLUME_LOW},
  {"volume_off",          ICON_VOLUME_OFF},
};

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

template <typename T, size_t N>
static const T* lookup(const T (&table)[N], const char* name) {
  if (!name) return nullptr;
  for (size_t i = 0; i < N; ++i) {
    if (strcmp(table[i].name, name) == 0) return &table[i];
  }
  return nullptr;
}

// Resolve one JSON binding object to a runtime Binding. Returns false on
// any unrecognised field; fills errMsg/errAt with a structured description
// of the failure. Also tees to Serial so existing log lines still appear.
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

  const char* iconName = obj["icon"] | (const char*)nullptr;
  if (!iconName || iconName[0] == 0) {
    if (!haveLabel && actionEntry->kind != ActionKind::None) {
      // Every slot needs either icon or label, except a `none` slot,
      // which may be blank (it does nothing when pressed).
      Serial.println("[PAGECFG] slot missing both icon and label");
      errMsg = "slot needs icon or label";
      errAt  = "icon";
      return false;
    }
    out.icon = 0;  // label-only or blank none slot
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
    case ActionKind::None:
    case ActionKind::ToggleScroll:
    case ActionKind::ToggleDrag:
    case ActionKind::NavPrev:
    case ActionKind::NavNext:
      // No params.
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

struct PagesParse {
  UserPage pages[MAX_USER_PAGES];
  uint8_t  count;  // 1..MAX_USER_PAGES
};

// Scratch buffer for parseAllToTmp(). One PagesParse is ~46 KB after
// the type_string action added 640 B of inline entry storage to every
// Binding's union — too large for the loopTask stack (8 KB default).
// Single-threaded parser (called from setup() and editor PUT/POST
// handlers on the same loop), so sharing a static is safe.
static PagesParse parseScratch;

// Parse a 9-element slot array into a Binding[9]. errAt suffix path matches
// the v2 schema: "user_pages[N].slots[M].<field>".
static bool parseSlotArray(JsonArrayConst arr, Binding* out,
                           uint8_t pageIdx,
                           String& errMsg, String& errAt) {
  if (arr.size() != 9) {
    errMsg  = "page has wrong number of slots";
    char buf[40];
    snprintf(buf, sizeof(buf), "user_pages[%u].slots", (unsigned)pageIdx);
    errAt = buf;
    Serial.printf("[PAGECFG] user_pages[%u].slots has %u entries, want 9\n",
                  pageIdx, (unsigned)arr.size());
    return false;
  }
  for (uint8_t i = 0; i < 9; ++i) {
    if (!resolveBinding(arr[i].as<JsonObjectConst>(), out[i],
                        errMsg, errAt)) {
      char buf[64];
      snprintf(buf, sizeof(buf), "user_pages[%u].slots[%u].%s",
               (unsigned)pageIdx, (unsigned)i,
               errAt.length() ? errAt.c_str() : "(slot)");
      errAt = buf;
      Serial.printf("[PAGECFG] user_pages[%u] slot %u rejected: %s\n",
                    pageIdx, i, errMsg.c_str());
      return false;
    }
  }
  return true;
}

// Validate + copy a name string into a UserPage. Returns false on
// empty/too-long. On success, dst is NUL-terminated.
static bool resolveName(const char* name, char* dst, size_t cap,
                        uint8_t pageIdx,
                        String& errMsg, String& errAt) {
  if (!name || name[0] == 0) {
    errMsg = "empty name";
    char buf[40];
    snprintf(buf, sizeof(buf), "user_pages[%u].name", (unsigned)pageIdx);
    errAt = buf;
    Serial.printf("[PAGECFG] user_pages[%u] empty name\n", pageIdx);
    return false;
  }
  size_t nlen = strlen(name);
  if (nlen >= cap) {  // cap == 16, so name must be 1..15 chars
    errMsg = "name too long";
    char buf[40];
    snprintf(buf, sizeof(buf), "user_pages[%u].name", (unsigned)pageIdx);
    errAt = buf;
    Serial.printf("[PAGECFG] user_pages[%u] name \"%s\" too long\n",
                  pageIdx, name);
    return false;
  }
  memcpy(dst, name, nlen);
  dst[nlen] = 0;
  return true;
}

// Parse a single user_pages entry (v2 shape).
static bool parseUserPage(JsonObjectConst obj, UserPage& out,
                          uint8_t pageIdx,
                          String& errMsg, String& errAt) {
  const char* name = obj["name"] | (const char*)nullptr;
  if (!resolveName(name, out.name, sizeof(out.name), pageIdx, errMsg, errAt)) {
    return false;
  }
  // mouse_enabled must be a real boolean — not missing, not coerced from
  // an int/string. ArduinoJson exposes the underlying type via .is<T>().
  JsonVariantConst me = obj["mouse_enabled"];
  if (me.isNull() || !me.is<bool>()) {
    errMsg = "mouse_enabled must be boolean";
    char buf[48];
    snprintf(buf, sizeof(buf), "user_pages[%u].mouse_enabled",
             (unsigned)pageIdx);
    errAt = buf;
    Serial.printf("[PAGECFG] user_pages[%u].mouse_enabled missing or wrong type\n",
                  pageIdx);
    return false;
  }
  out.mouseEnabled = me.as<bool>();

  JsonArrayConst slots = obj["slots"];
  if (slots.isNull()) {
    errMsg = "missing slots array";
    char buf[48];
    snprintf(buf, sizeof(buf), "user_pages[%u].slots", (unsigned)pageIdx);
    errAt = buf;
    Serial.printf("[PAGECFG] user_pages[%u] missing slots\n", pageIdx);
    return false;
  }
  return parseSlotArray(slots, out.slots, pageIdx, errMsg, errAt);
}

// Shared between v2 and v3 arms: both schemas use the same `user_pages`
// array shape. v3 adds optional `mods` / `label` / `type_string` fields
// which `parseUserPage` already tolerates as absent.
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
  // Zero the trailing entries so any leftover bytes from a previous
  // parse don't survive into the runtime arrays after commit().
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
  // Default to v1 if absent (older test fixtures). v1, v2 and v3 are the
  // only accepted versions.
  int ver = doc["version"] | 1;
  if (ver == 2 || ver == 3) {
    JsonArrayConst pages = doc["user_pages"];
    if (pages.isNull()) {
      errMsg = "missing 'user_pages' array";
      Serial.println("[PAGECFG] missing 'user_pages'");
      return false;
    }
    return parseUserPagesArray(pages, out, errMsg, errAt);
  }
  if (ver == 1) {
    JsonObjectConst pages = doc["pages"];
    if (pages.isNull()) {
      errMsg = "missing 'pages' object";
      Serial.println("[PAGECFG] v1 missing 'pages' object");
      return false;
    }
    static const char* const V1_KEYS[3] = {"mouse", "media", "remote"};
    out.count = 3;
    for (uint8_t i = 3; i < MAX_USER_PAGES; ++i) {
      memset(&out.pages[i], 0, sizeof(out.pages[i]));
    }
    for (uint8_t i = 0; i < 3; ++i) {
      JsonArrayConst slots = pages[V1_KEYS[i]];
      if (slots.isNull()) {
        errMsg = String("missing pages.") + V1_KEYS[i];
        errAt  = String("pages.") + V1_KEYS[i];
        Serial.printf("[PAGECFG] v1 missing pages.%s\n", V1_KEYS[i]);
        return false;
      }
      // Synthesise v2 shape: default name + mouse_enabled = (idx == 0).
      strncpy(out.pages[i].name, V1_DEFAULT_NAMES[i],
              sizeof(out.pages[i].name) - 1);
      out.pages[i].name[sizeof(out.pages[i].name) - 1] = 0;
      out.pages[i].mouseEnabled = (i == 0);
      // Reuse v2 slot validator. It tags errors as user_pages[N].slots[M],
      // which is fine — v1 documents only ever appear during migration and
      // any error here means the document is being rejected anyway.
      if (!parseSlotArray(slots, out.pages[i].slots, i, errMsg, errAt)) {
        return false;
      }
    }
    Serial.println("[PAGECFG] migrated v1 document to v2 runtime shape");
    return true;
  }
  errMsg = String("unsupported version ") + ver;
  Serial.printf("[PAGECFG] unsupported version %d\n", ver);
  return false;
}

static void commit(const PagesParse& p) {
  for (uint8_t i = 0; i < MAX_USER_PAGES; ++i) {
    userPages[i] = p.pages[i];
  }
  numUserPages = p.count;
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
  // Cap. The pretty-printed default (data/pages.json via uploadfs) is
  // ~7 KB for five pages; editor saves are compact and capped at 8 KB by
  // the PUT path. 16 KB leaves room for all eight pages pretty-printed,
  // so an over-size file isn't silently replaced by the defaults.
  if (sz == 0 || sz > 16384) {
    Serial.printf("[PAGECFG] /pages.json size %u rejected\n", (unsigned)sz);
    f.close();
    return false;
  }
  String body = f.readString();
  f.close();
  PagesParse& tmp = parseScratch;
  String em, ea;
  bool ok = parseAllToTmp(body.c_str(), body.length(), tmp, em, ea);
  if (ok) {
    commit(tmp);
    Serial.printf("[PAGECFG] loaded /pages.json (%u bytes)\n",
                  (unsigned)sz);
  }
  return ok;
}

void pagesConfigBegin() {
  // Auto-format on mount failure. Safe on first boot (FS unformatted) and
  // after any catastrophic FS corruption — we'll just rewrite defaults.
  if (!LittleFS.begin(true)) {
    Serial.println("[PAGECFG] LittleFS mount failed — using compiled defaults");
    PagesParse& tmp = parseScratch;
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

  // Either the file didn't exist (first boot) or the parse rejected it
  // (corrupt / version mismatch / unknown symbol). Either way, rewrite
  // the defaults so the user can read them, and use the in-RAM copy.
  writeDefaultsToFs();
  PagesParse& tmp = parseScratch;
  String em, ea;
  if (!parseAllToTmp(DEFAULT_PAGES_JSON, strlen_P(DEFAULT_PAGES_JSON),
                     tmp, em, ea)) {
    Serial.println("[PAGECFG] FATAL: compiled defaults rejected own parser");
    return;
  }
  commit(tmp);
}

bool pagesConfigApply(const char* json, size_t len,
                      String& errMsg, String& errAt) {
  errMsg = ""; errAt = "";
  if (len == 0 || len > 8192) {
    errMsg = "body size out of range";
    return false;
  }
  PagesParse& tmp = parseScratch;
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

static void serializeSlots(JsonArray arr, const Binding* slots) {
  for (uint8_t i = 0; i < 9; ++i) {
    JsonObject o = arr.add<JsonObject>();
    if (slots[i].label[0] != 0) {
      o["label"] = (const char*)slots[i].label;
    }
    if (slots[i].icon != 0) {
      const char* iconName = iconNameFor(slots[i].icon);
      if (iconName) o["icon"] = iconName;
    }
    const char* actionName = actionNameFor(slots[i].action.kind);
    o["action"] = actionName ? actionName : "key";

    switch (slots[i].action.kind) {
      case ActionKind::Key: {
        o["key"] = keyNameFor(slots[i].action.p.key.keyPtr);
        uint8_t mm = slots[i].action.p.key.modMask;
        if (mm != 0) {
          JsonArray mods = o["mods"].to<JsonArray>();
          for (const auto& e : modTable) if (mm & e.bit) mods.add(e.name);
        }
        break;
      }
      case ActionKind::MediaKey:
        o["media"] = mediaNameFor(slots[i].action.p.mediaPtr); break;
      case ActionKind::MouseClick:
        o["button"] = mouseBtnNameFor(slots[i].action.p.mouseBtn); break;
      case ActionKind::WifiRequest:
        o["url"] = (const char*)slots[i].action.p.urlPart; break;
      case ActionKind::TypeString: {
        JsonArray entries = o["entries"].to<JsonArray>();
        for (uint8_t k = 0; k < slots[i].action.p.typeString.count; ++k) {
          JsonObject eo = entries.add<JsonObject>();
          eo["label"] = (const char*)slots[i].action.p.typeString.entries[k].label;
          eo["text"]  = (const char*)slots[i].action.p.typeString.entries[k].text;
        }
        break;
      }
      default: break;  // toggle_*/nav_* take no params
    }
  }
}

void pagesConfigSerialize(String& out) {
  JsonDocument doc;
  doc["version"] = 3;
  JsonArray pages = doc["user_pages"].to<JsonArray>();
  for (uint8_t i = 0; i < numUserPages; ++i) {
    JsonObject p = pages.add<JsonObject>();
    p["name"]          = (const char*)userPages[i].name;
    p["mouse_enabled"] = userPages[i].mouseEnabled;
    serializeSlots(p["slots"].to<JsonArray>(), userPages[i].slots);
  }
  out = "";
  serializeJson(doc, out);
}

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
  JsonArray mods = doc["mods"].to<JsonArray>();
  for (const auto& e : modTable) mods.add(e.name);
  JsonArray icons = doc["icons"].to<JsonArray>();
  for (const auto& e : iconTable) {
    JsonObject o = icons.add<JsonObject>();
    o["name"]  = e.name;
    o["glyph"] = e.val;
  }
  out = "";
  serializeJson(doc, out);
}

bool pagesConfigResetToDefaults(String& errMsg) {
  errMsg = "";
  if (!writeDefaultsToFs()) {
    errMsg = "could not write defaults to FS";
    return false;
  }
  PagesParse& tmp = parseScratch;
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
