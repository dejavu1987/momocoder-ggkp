#ifndef PAGES_H
#define PAGES_H

#include <stdint.h>
#include "globals.h"

enum class ActionKind : uint8_t {
  None,
  Key,           // bleCombo.write(*p.key.keyPtr) — single-byte HID code (+ optional modMask)
  MediaKey,      // bleCombo.write(*p.mediaPtr) — multi-byte media report
  MouseClick,    // bleCombo.mouseClick(p.mouseBtn)
  ToggleScroll,  // scrollEnabled = !scrollEnabled
  ToggleDrag,    // dragEnabled = !dragEnabled; press/release MOUSE_LEFT
  NavPrev,       // --currentPage
  NavNext,       // ++currentPage
  AdjustSens,    // mouseSensitivity += p.delta (clamped >= 10)
  AdjustDelay,   // mouseMoveDelay   += p.delta (clamped >= 5)
  EnterPairing,  // enterPairingMode()
  ForgetBonds,   // forgetAllBonds()
  EditorToggle,  // editor page OK — start if Idle/Failed, stop if Running
  WifiRequest,   // wifiRemoteFire(p.urlPart) — connect-on-press HTTP GET
  CycleBrightness, // displayCycleBrightness() — low→mid→high
  ListPickerSlot,    // p.slot = 0..3 — A/B/C/D row select on a list page
  ListPickerLeft,    // LT — page back in current page's list-picker
  ListPickerRight,   // RT — page forward
  ListPickerConfirm, // OK — commit highlighted row to current page's onConfirm
  TypeString,        // opens TypeStringPicker with p.typeString.entries
};

struct TypeStringEntry {
  char label[16];  // 1..15 chars + NUL
  char text[64];   // 1..63 chars + NUL ('\n' literal => HID Return)
};

constexpr int TYPE_STRING_MAX_ENTRIES = 8;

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
    // 640 B inline (8 x 80 B). Stays inline like urlPart[16] above so
    // PagesConfig hot-reload stays alloc-free.
    struct {
      uint8_t           count;
      TypeStringEntry   entries[TYPE_STRING_MAX_ENTRIES];
    } typeString;
  } p;
};

// One Binding per slot; arrays are indexed by slot 0..8 in row-major order:
//   slot 0 = A   slot 1 = UP   slot 2 = B
//   slot 3 = LT  slot 4 = OK   slot 5 = RT
//   slot 6 = C   slot 7 = DN   slot 8 = D
struct Binding {
  uint16_t icon;     // ICON_* glyph index, 0 = none (or label-only)
  char     label[4]; // optional text label, NUL-terminated, "" if unused
  Action   action;
};

// One user-editable page. Three of these are persisted in /pages.json
// (v2 schema). Order in the userPages[] array == rotation order on the
// device. `name` is editor-side metadata only (display label in the
// editor tab strip; OLED still keys off Page enum for now).
struct UserPage {
  char    name[16];     // 1..15 chars + NUL
  bool    mouseEnabled; // true => air mouse runs while this page is active
  Binding slots[9];
};

struct PageDef {
  Page             id;
  const Binding*   bindings;
  uint8_t          count;
};

extern const PageDef pageDefs[NUM_PAGES];

// Shared list-picker button vocabulary, used by Wifi/BLE pages and the
// TypeStringPicker overlay.
extern const Binding pickerBindings[9];

// Slot index 0..8 for a BTN_* pin number, matching the row-major layout
// above. Returns -1 for unknown buttons.
int slotForButton(int button);

const Binding* findBinding(Page page, int button);
void executeAction(const Action& a);

#endif // PAGES_H
