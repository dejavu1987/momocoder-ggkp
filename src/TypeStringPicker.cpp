#include "TypeStringPicker.h"
#include "Keypad.h"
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

// Long-press-A cancel. Mirrors EditorPage.cpp / WifiSetup.cpp's
// edge-detected polling. Threshold matches their inline 1000 ms.
// Statics are file-scope alongside `active` so the cancel state
// resets implicitly when the picker is closed externally (OK confirm
// or NavPrev/NavNext): the next open starts with btnAWasDown=false
// because the `else` branch fires while !active.
void typeStringPickerTick() {
  static unsigned long btnAPressStartMs = 0;
  static bool          btnAWasDown      = false;
  if (active) {
    bool down = (digitalRead(BTN_A) == LOW);
    if (down && !btnAWasDown) {
      btnAWasDown      = true;
      btnAPressStartMs = millis();
    } else if (down && btnAWasDown &&
               (millis() - btnAPressStartMs) >= 1000) {
      Serial.println("[PICKER] long-press A: cancel");
      typeStringPickerClose();
      btnAWasDown      = false;
    } else if (!down && btnAWasDown) {
      btnAWasDown      = false;
    }
  } else {
    btnAWasDown = false;
  }
}
