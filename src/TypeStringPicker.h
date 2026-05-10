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

// Per-loop tick — polls BTN_A for long-press cancel while the picker
// is open. Mirrors editorPageTick / wifiSetupTick.
void typeStringPickerTick();

#endif
