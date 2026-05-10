#include "Pages.h"
#include "Keypad.h"
#include <BLECombo.h>
#include "BlePage.h"
#include "EditorPage.h"
#include "Icons.h"
#include "ListPicker.h"
#include "PagesConfig.h"
#include "Settings.h"
#include "TypeStringPicker.h"
#include "WifiRemote.h"
#include "Display.h"
#include "WifiPage.h"

// Every page's bindings array is indexed by slot 0..8 in row-major order:
//   slot 0 = A   slot 1 = UP   slot 2 = B
//   slot 3 = LT  slot 4 = OK   slot 5 = RT
//   slot 6 = C   slot 7 = DN   slot 8 = D
// findBinding() exploits this to resolve a button to its binding in O(1).
//
// The Mouse, Media, and Remote tables are loaded from /pages.json on
// boot (see PagesConfig). The pageDefs[] entries below point at the
// runtime-populated arrays. Wifi/BLE/Settings stay compile-time —
// those pages have functional roles where remapping doesn't make sense.

// Page::Settings — air-mouse tuning + BLE re-pairing. Bottom row icons exist
// but are not drawn: renderPage() replaces the bottom row with a "S:NNN D:NN"
// overlay. Bindings still execute when those buttons are pressed.
//   A : forget bonds      UP: nav-prev          B : cycle brightness
//   LT: sens -10          OK: enter pairing     RT: sens +10
//   C : delay -5          DN: nav-next          D : delay +5
static const Binding settingsBindings[] = {
  {ICON_TRASH,            "", {ActionKind::ForgetBonds,      {}}},
  {ICON_CHEVRON_TOP,      "", {ActionKind::NavPrev,          {}}},
  {ICON_SUN,              "", {ActionKind::CycleBrightness,  {}}},
  {ICON_MINUS,            "", {ActionKind::AdjustSens,   {.delta = -10}}},
  {ICON_BLUETOOTH,        "", {ActionKind::EnterPairing, {}}},
  {ICON_PLUS,             "", {ActionKind::AdjustSens,   {.delta = +10}}},
  {ICON_BOLT,             "", {ActionKind::AdjustDelay,  {.delta = -5}}},
  {ICON_CHEVRON_BOTTOM,   "", {ActionKind::NavNext,      {}}},
  {ICON_TIMER,            "", {ActionKind::AdjustDelay,  {.delta = +5}}},
};

// Page::Wifi — saved Wi-Fi configs as a list-picker. The page itself
// renders the list (see renderPage in main.cpp); these bindings only
// route button presses through the picker's three-action vocabulary
// (Slot, Left/Right paginate, Confirm) plus the universal UP/DN nav.
//   A : row 0 highlight   UP: nav-prev   B : row 1 highlight
//   LT: page back         OK: confirm    RT: page forward
//   C : row 2 highlight   DN: nav-next   D : row 3 highlight
static const Binding wifiBindings[] = {
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 0}}},
  {0, "", {ActionKind::NavPrev,           {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 1}}},
  {0, "", {ActionKind::ListPickerLeft,    {}}},
  {0, "", {ActionKind::ListPickerConfirm, {}}},
  {0, "", {ActionKind::ListPickerRight,   {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 2}}},
  {0, "", {ActionKind::NavNext,           {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 3}}},
};

// Page::BLE — saved BLE bonds as a list-picker. Identical button
// vocabulary to the Wifi page; dispatch routes through BlePage.
static const Binding bleBindings[] = {
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 0}}},
  {0, "", {ActionKind::NavPrev,           {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 1}}},
  {0, "", {ActionKind::ListPickerLeft,    {}}},
  {0, "", {ActionKind::ListPickerConfirm, {}}},
  {0, "", {ActionKind::ListPickerRight,   {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 2}}},
  {0, "", {ActionKind::NavNext,           {}}},
  {0, "", {ActionKind::ListPickerSlot,    {.slot = 3}}},
};

// Page::Editor — opens the on-device pages.json editor. UP/DN navigate
// (with implicit editorPageOnLeave); OK starts/stops the editor mode.
// Long-press A is polled inside editorPageTick (mirrors WifiSetup).
//   A : (none, long-press)  UP: nav-prev   B : —
//   LT: —                    OK: toggle    RT: —
//   C : —                    DN: nav-next  D : —
static const Binding editorBindings[] = {
  {0,                   "", {ActionKind::None,         {}}},
  {ICON_CHEVRON_TOP,    "", {ActionKind::NavPrev,      {}}},
  {0,                   "", {ActionKind::None,         {}}},
  {0,                   "", {ActionKind::None,         {}}},
  {0,                   "", {ActionKind::EditorToggle, {}}},
  {0,                   "", {ActionKind::None,         {}}},
  {0,                   "", {ActionKind::None,         {}}},
  {ICON_CHEVRON_BOTTOM, "", {ActionKind::NavNext,      {}}},
  {0,                   "", {ActionKind::None,         {}}},
};

// User-page entries point into the runtime userPages[] array, which is
// loaded from /pages.json by PagesConfig. All MAX_USER_PAGES slots are
// pre-wired here; only the first numUserPages are reachable via page
// navigation. Trailing userPages[] entries are zero-initialised, so even
// if findBinding() were called for an inactive slot it would return a
// no-op binding rather than dereferencing garbage.
const PageDef pageDefs[NUM_PAGES] = {
  {Page::User0,    userPages[0].slots, 9},
  {Page::User1,    userPages[1].slots, 9},
  {Page::User2,    userPages[2].slots, 9},
  {Page::User3,    userPages[3].slots, 9},
  {Page::User4,    userPages[4].slots, 9},
  {Page::User5,    userPages[5].slots, 9},
  {Page::User6,    userPages[6].slots, 9},
  {Page::User7,    userPages[7].slots, 9},
  {Page::Editor,   editorBindings,   9},
  {Page::Wifi,     wifiBindings,     9},
  {Page::BLE,      bleBindings,      9},
  {Page::Settings, settingsBindings, 9},
};

int slotForButton(int button) {
  switch (button) {
    case BTN_A:  return 0;
    case BTN_UP: return 1;
    case BTN_B:  return 2;
    case BTN_LT: return 3;
    case BTN_OK: return 4;
    case BTN_RT: return 5;
    case BTN_C:  return 6;
    case BTN_DN: return 7;
    case BTN_D:  return 8;
  }
  return -1;
}

const Binding* findBinding(Page page, int button) {
  int slot = slotForButton(button);
  if (slot < 0) return nullptr;
  const PageDef& def = pageDefs[static_cast<int>(page)];
  if ((uint8_t)slot >= def.count) return nullptr;
  return &def.bindings[slot];
}

// The current page's list-picker view, or nullptr if the page doesn't
// host one. Used by executeAction()'s ListPicker* arms to drive the
// generic primitives without per-page wrapper functions.
static ListPickerView* currentListPickerView() {
  if (typeStringPickerActive()) return typeStringPickerGetView();
  switch (currentPage) {
    case Page::Wifi: return wifiPageGetView();
    case Page::BLE:  return blePageGetView();
    default:         return nullptr;
  }
}

// Apply a signed delta to `value`, refusing decrements when already at/below
// `floor`. Saves to NVS only if the value actually changed. Note the floor is
// a gate, not a hard clamp: e.g. with floor=10, value=15, delta=-10 → value=5.
static void adjustClamped(int& value, int delta, int floor) {
  int prev = value;
  if (delta < 0) {
    if (value > floor) value += delta;
  } else {
    value += delta;
  }
  if (value != prev) settingsSave();
}

void executeAction(const Action& a) {
  switch (a.kind) {
  case ActionKind::None:
    break;
  case ActionKind::Key: {
    uint8_t mm = a.p.key.modMask;
    if (mm & 0x01) bleCombo.keyPress(KEY_LEFT_SHIFT);
    if (mm & 0x02) bleCombo.keyPress(KEY_LEFT_CTRL);
    if (mm & 0x04) bleCombo.keyPress(KEY_LEFT_ALT);
    if (mm & 0x08) bleCombo.keyPress(KEY_LEFT_GUI);
    if (mm == 0) {
      bleCombo.write(*a.p.key.keyPtr);
    } else {
      bleCombo.keyPress(*a.p.key.keyPtr);
      bleCombo.keyReleaseAll();
    }
    break;
  }
  case ActionKind::MediaKey:
    bleCombo.write(*a.p.mediaPtr);
    break;
  case ActionKind::MouseClick:
    bleCombo.mouseClick(a.p.mouseBtn);
    break;
  case ActionKind::ToggleScroll:
    scrollEnabled = !scrollEnabled;
    break;
  case ActionKind::ToggleDrag:
    dragEnabled = !dragEnabled;
    if (dragEnabled) {
      bleCombo.mousePress(MOUSE_LEFT);
    } else {
      bleCombo.mouseRelease(MOUSE_LEFT);
    }
    break;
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
  case ActionKind::AdjustSens:
    adjustClamped(mouseSensitivity, a.p.delta, 10);
    break;
  case ActionKind::AdjustDelay:
    adjustClamped(mouseMoveDelay, a.p.delta, 5);
    break;
  case ActionKind::EnterPairing:
    enterPairingMode();
    break;
  case ActionKind::ForgetBonds:
    forgetAllBonds();
    break;
  case ActionKind::EditorToggle:
    editorPageToggle();
    break;
  case ActionKind::WifiRequest:
    wifiRemoteFire(a.p.urlPart);
    break;
  case ActionKind::CycleBrightness:
    displayCycleBrightness();
    break;
  case ActionKind::ListPickerSlot:
    if (auto* v = currentListPickerView()) listPickerOnSlot(*v, a.p.slot);
    break;
  case ActionKind::ListPickerLeft:
    if (auto* v = currentListPickerView()) listPickerOnLeft(*v);
    break;
  case ActionKind::ListPickerRight:
    if (auto* v = currentListPickerView()) listPickerOnRight(*v);
    break;
  case ActionKind::ListPickerConfirm:
    if (typeStringPickerActive()) {
      typeStringPickerOnConfirm();
      break;
    }
    // Confirm dispatches by item kind, so it stays page-specific.
    switch (currentPage) {
      case Page::Wifi: wifiPageOnConfirm(); break;
      case Page::BLE:  blePageOnConfirm();  break;
      default: break;
    }
    break;
  case ActionKind::TypeString:
    typeStringPickerOpen(a.p.typeString.entries, a.p.typeString.count);
    break;
  }
}
