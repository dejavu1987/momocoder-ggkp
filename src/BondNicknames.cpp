#include "BondNicknames.h"
#include <Arduino.h>
#include <Preferences.h>
#include <NimBLEAddress.h>
#include <string.h>

static const char* NS = "bonds";
static Preferences prefs;

struct Entry {
  uint8_t mac[6];
  uint8_t slot;     // 1..BOND_NICK_MAX (0 = empty)
};

static Entry entries[BOND_NICK_MAX];
static bool  loaded = false;

static void load() {
  if (loaded) return;
  prefs.begin(NS, true);
  size_t n = prefs.getBytes("entries", entries, sizeof(entries));
  prefs.end();
  if (n != sizeof(entries)) {
    memset(entries, 0, sizeof(entries));
  }
  loaded = true;
}

static void persist() {
  prefs.begin(NS, false);
  prefs.putBytes("entries", entries, sizeof(entries));
  prefs.end();
}

void bondNicknamesBegin() {
  load();
  uint8_t used = 0;
  for (uint8_t i = 0; i < BOND_NICK_MAX; ++i) if (entries[i].slot) used++;
  Serial.printf("[BONDS] loaded %u nicknames\n", (unsigned)used);
}

static int findEntry(const uint8_t mac[6]) {
  for (uint8_t i = 0; i < BOND_NICK_MAX; ++i) {
    if (entries[i].slot && memcmp(entries[i].mac, mac, 6) == 0) return i;
  }
  return -1;
}

static uint8_t allocSlot() {
  bool used[BOND_NICK_MAX + 1] = {false};
  for (uint8_t i = 0; i < BOND_NICK_MAX; ++i) {
    uint8_t s = entries[i].slot;
    if (s >= 1 && s <= BOND_NICK_MAX) used[s] = true;
  }
  for (uint8_t s = 1; s <= BOND_NICK_MAX; ++s) {
    if (!used[s]) return s;
  }
  return 0;
}

static int findFreeEntry() {
  for (uint8_t i = 0; i < BOND_NICK_MAX; ++i) {
    if (!entries[i].slot) return i;
  }
  return -1;
}

uint8_t bondNicknameFor(const NimBLEAddress& addr) {
  load();
  uint8_t mac[6];
  memcpy(mac, addr.getNative(), 6);
  int idx = findEntry(mac);
  if (idx >= 0) return entries[idx].slot;

  int free = findFreeEntry();
  uint8_t slot = allocSlot();
  if (free < 0 || slot == 0) {
    Serial.println("[BONDS] nickname table full");
    return 0;
  }
  memcpy(entries[free].mac, mac, 6);
  entries[free].slot = slot;
  persist();
  Serial.printf("[BONDS] assigned slot %u to %02X:%02X:%02X:%02X:%02X:%02X\n",
                slot, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return slot;
}

void bondNicknameForget(const NimBLEAddress& addr) {
  load();
  uint8_t mac[6];
  memcpy(mac, addr.getNative(), 6);
  int idx = findEntry(mac);
  if (idx < 0) return;
  Serial.printf("[BONDS] forgot slot %u\n", entries[idx].slot);
  memset(&entries[idx], 0, sizeof(Entry));
  persist();
}

bool bondNicknameLabel(const NimBLEAddress& addr, char* out, size_t outSz) {
  uint8_t slot = bondNicknameFor(addr);
  if (slot == 0) {
    snprintf(out, outSz, "Host ?");
    return false;
  }
  snprintf(out, outSz, "Host %u", (unsigned)slot);
  return true;
}
