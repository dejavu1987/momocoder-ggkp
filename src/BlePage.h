#ifndef BLEPAGE_H
#define BLEPAGE_H

#include "ListPicker.h"
#include <stdint.h>

// Item kinds shown on the BLE page.
enum class BleItemKind : uint8_t {
  Bond  = 0,  // userId = nickname slot (1..BOND_NICK_MAX)
  Pair  = 1,  // userId unused — triggers enterPairingMode()
  ForgetCurrent = 2, // userId unused — deletes the active bond
};

// Build/refresh the items array from current NimBLE bonds + nickname store.
void blePageRefresh();

// Picker view backing the BLE page.
ListPickerView* blePageGetView();

// Confirm dispatches by item kind.
void blePageOnConfirm();

// Render the BLE page (called from renderPage in main.cpp).
void blePageRender();

// Snapshot for main.cpp's DisplayState repaint-on-change check.
struct BlePageDigest {
  uint16_t pageIdx;
  int8_t   highlightSlot;
  uint16_t activeIdx;
  uint16_t count;
};
BlePageDigest blePageGetDigest();

#endif // BLEPAGE_H
