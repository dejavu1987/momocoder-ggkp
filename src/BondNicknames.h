#ifndef BONDNICKNAMES_H
#define BONDNICKNAMES_H

#include <stdint.h>
#include <stddef.h>

class NimBLEAddress;

// One nickname per bond, persisted in NVS namespace "bonds". Each entry is
// {6-byte MAC, 1-byte slot} so labels stay stable across reboots and across
// changes to NimBLE's bond order. The slot is the integer N in "Host N".
constexpr uint8_t BOND_NICK_MAX = 8;

void bondNicknamesBegin();

// Returns the slot number (1-based) for `addr`, assigning the lowest free
// slot if this bond is new. Returns 0 only if the table is full (8 bonds).
uint8_t bondNicknameFor(const NimBLEAddress& addr);

// Drop the entry for `addr`. Frees its slot for the next new bond.
void bondNicknameForget(const NimBLEAddress& addr);

// Format "Host N" into out (8 bytes is enough). Returns false if the bond
// has no nickname (table was full when it paired).
bool bondNicknameLabel(const NimBLEAddress& addr, char* out, size_t outSz);

#endif // BONDNICKNAMES_H
