#include "BlePage.h"
#include "BondNicknames.h"
#include "globals.h"
#include <Arduino.h>
#include <Preferences.h>
#include <NimBLEDevice.h>
#include <stdio.h>
#include <string.h>

// One row per bond + synthetic +Pair / Forget current rows.
static ListPickerItem items[BOND_NICK_MAX + 2];
static char           labels[BOND_NICK_MAX][16];
static NimBLEAddress  bondAddrs[BOND_NICK_MAX];
static uint8_t        bondCount = 0;
static uint16_t       itemCount = 0;
static int8_t         activeRow = -1;       // index into items[]
static ListPickerView view;

// "Active" bond — the one the user last switched to (so the picker can mark
// it and the "Forget current" synthetic row knows what to delete). Persisted
// to NVS so it survives reboots; cleared when the bond is deleted or no
// matching bond exists at boot.
static const char* ACTIVE_NS = "blepage";
static Preferences prefs;
static uint8_t activeMac[6] = {0};
static bool    haveActive = false;

static void loadActive() {
  prefs.begin(ACTIVE_NS, true);
  size_t n = prefs.getBytes("active", activeMac, sizeof(activeMac));
  prefs.end();
  haveActive = (n == sizeof(activeMac));
}
static void saveActive(const uint8_t mac[6]) {
  memcpy(activeMac, mac, 6);
  haveActive = true;
  prefs.begin(ACTIVE_NS, false);
  prefs.putBytes("active", activeMac, sizeof(activeMac));
  prefs.end();
}
static void clearActive() {
  haveActive = false;
  prefs.begin(ACTIVE_NS, false);
  prefs.remove("active");
  prefs.end();
}
static bool macsEqual(const uint8_t a[6], const uint8_t b[6]) {
  return memcmp(a, b, 6) == 0;
}

static void buildItems() {
  itemCount = 0;
  bondCount = 0;
  activeRow = -1;
  int n = NimBLEDevice::getNumBonds();
  for (int i = 0; i < n && bondCount < BOND_NICK_MAX; ++i) {
    NimBLEAddress a = NimBLEDevice::getBondedAddress(i);
    bondAddrs[bondCount] = a;
    bondNicknameLabel(a, labels[bondCount], sizeof(labels[bondCount]));
    items[itemCount] = {labels[bondCount], (uint8_t)BleItemKind::Bond, bondCount};
    if (haveActive && macsEqual(a.getNative(), activeMac)) {
      activeRow = (int8_t)itemCount;
    }
    bondCount++;
    itemCount++;
  }
  items[itemCount++] = {"+Pair new...", (uint8_t)BleItemKind::Pair, 0};
  if (haveActive && activeRow >= 0) {
    items[itemCount++] = {"Forget current", (uint8_t)BleItemKind::ForgetCurrent, 0};
  } else if (haveActive && activeRow < 0) {
    // Active mac points at a bond we no longer have — clean up.
    clearActive();
  }
}

void blePageRefresh() {
  loadActive();
  buildItems();
  uint16_t activeIdx = (activeRow >= 0)
                       ? (uint16_t)activeRow
                       : LIST_PICKER_NO_ACTIVE;
  listPickerInit(view, items, itemCount, activeIdx);
}

ListPickerView* blePageGetView() { return &view; }

// Soft switch: drop active connection and re-advertise. The target bond's
// host gets first chance to reconnect, but any other paired host that's
// nearby and faster will win — true directed advertising would need raw
// NimBLE host stack calls, which we deferred for MVP.
static void switchTo(const NimBLEAddress& a) {
  uint8_t mac[6];
  memcpy(mac, a.getNative(), 6);
  Serial.printf("[BLE] switch to %02X:%02X:%02X:%02X:%02X:%02X\n",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  saveActive(mac);
  auto* server = NimBLEDevice::getServer();
  if (server && server->getConnectedCount() > 0) {
    auto info = server->getPeerInfo(0);
    server->disconnect(info.getConnHandle());
  }
  transitionTo(ConnState::Connecting);
  auto* adv = NimBLEDevice::getAdvertising();
  if (adv && !adv->isAdvertising()) adv->start();
}

void blePageOnConfirm() {
  int32_t idx = listPickerOnOk(view);
  if (idx < 0) return;
  const ListPickerItem& it = items[idx];
  switch ((BleItemKind)it.kind) {
    case BleItemKind::Bond: {
      uint8_t bondIdx = (uint8_t)it.userId;
      if (bondIdx < bondCount) switchTo(bondAddrs[bondIdx]);
      blePageRefresh();
      break;
    }
    case BleItemKind::Pair:
      enterPairingMode();
      break;
    case BleItemKind::ForgetCurrent: {
      if (!haveActive) break;
      NimBLEAddress a(activeMac, BLE_ADDR_PUBLIC);
      Serial.printf("[BLE] forget %02X:%02X:%02X:%02X:%02X:%02X\n",
                    activeMac[0], activeMac[1], activeMac[2],
                    activeMac[3], activeMac[4], activeMac[5]);
      NimBLEDevice::deleteBond(a);
      bondNicknameForget(a);
      clearActive();
      blePageRefresh();
      break;
    }
  }
}

void blePageRender() {
  listPickerRender(view);
}

BlePageDigest blePageGetDigest() {
  return {view.pageIdx, view.highlightSlot, view.activeIdx, view.count};
}
