#include "Keypad.h"
#include "globals.h"
#include <Arduino.h>
#include "Pages.h"
#include "TypeStringPicker.h"

volatile unsigned long lastButtonPressTime = 0;

const int buttonNames[NUM_BUTTONS] = {BTN_LT, BTN_RT, BTN_UP, BTN_DN, BTN_A,
                                      BTN_B,  BTN_C,  BTN_D,  BTN_OK};

// Kept in RTC memory so a deep-sleep wake returns to the page the user was
// on. Any other reset (power-on, flash, crash) reloads the initial value.
RTC_DATA_ATTR Page currentPage = Page::User0;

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
  // Picker overlay takes precedence over page bindings — the page's
  // A/B/C/D etc. would otherwise route to whatever the user has bound
  // (e.g. a Key or another type_string), not the picker's row vocabulary.
  if (typeStringPickerActive()) {
    int slot = slotForButton(pressedButton);
    if (slot < 0) return;
    executeAction(pickerBindings[slot].action);
    return;
  }
  const Binding* b = findBinding(page, pressedButton);
  if (b) executeAction(b->action);
}
