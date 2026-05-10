#include "Keypad.h"
#include "globals.h"
#include <Arduino.h>
#include "Pages.h"
#include "TypeStringPicker.h"

// Picker-mode bindings: same vocabulary as wifiBindings (A/B/C/D
// highlight slots; LT/RT paginate; OK confirms; UP/DN page-nav).
// Used by handleButtonPress when typeStringPickerActive() is true.
static Binding pickerBindings[9];

static void initPickerBindings() {
  static bool inited = false;
  if (inited) return;
  // Initialize each slot's action via direct field assignment to avoid
  // any aggregate-init friction with the new label[4]/key sub-struct.
  auto setAction = [&](int slotIdx, ActionKind kind) {
    pickerBindings[slotIdx].icon = 0;
    pickerBindings[slotIdx].label[0] = 0;
    pickerBindings[slotIdx].action.kind = kind;
  };
  setAction(0, ActionKind::ListPickerSlot);
  pickerBindings[0].action.p.slot = 0;
  setAction(1, ActionKind::NavPrev);
  setAction(2, ActionKind::ListPickerSlot);
  pickerBindings[2].action.p.slot = 1;
  setAction(3, ActionKind::ListPickerLeft);
  setAction(4, ActionKind::ListPickerConfirm);
  setAction(5, ActionKind::ListPickerRight);
  setAction(6, ActionKind::ListPickerSlot);
  pickerBindings[6].action.p.slot = 2;
  setAction(7, ActionKind::NavNext);
  setAction(8, ActionKind::ListPickerSlot);
  pickerBindings[8].action.p.slot = 3;
  inited = true;
}

volatile unsigned long lastButtonPressTime = 0;

const int buttonNames[NUM_BUTTONS] = {BTN_LT, BTN_RT, BTN_UP, BTN_DN, BTN_A,
                                      BTN_B,  BTN_C,  BTN_D,  BTN_OK};

Page currentPage = Page::User0;

volatile int pressedButton = -1;

void IRAM_ATTR buttonInterrupt() {
  for (int i = 0; i < NUM_BUTTONS; i++) {
    if (digitalRead(buttonNames[i]) == LOW) {
      pressedButton = buttonNames[i];
      break;
    }
  }
  lastButtonPressTime = millis();
}


void handleButtonPressDisconnected(int pressedButton) {
  if (connState == ConnState::Connecting) {
    switch (pressedButton) {
    case BTN_OK:
      enterPairingMode();
      break;
    case BTN_A:
      forgetAllBonds();
      break;
    }
  }
  // ConnState::Discoverable: every button is a no-op.
}

void handleButtonPress(Page page, int pressedButton) {
  if (pressedButton == -1) return;
  if (typeStringPickerActive()) {
    initPickerBindings();
    int slot = slotForButton(pressedButton);
    if (slot < 0) return;
    executeAction(pickerBindings[slot].action);
    return;
  }
  const Binding* b = findBinding(page, pressedButton);
  if (b) executeAction(b->action);
}
