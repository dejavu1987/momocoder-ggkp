#ifndef PAGESCONFIG_H
#define PAGESCONFIG_H

#include "Pages.h"
#include "globals.h"
#include <WString.h>
#include <stdint.h>

// Loads /pages.json from LittleFS and populates Mouse/Media/Remote binding
// arrays. On first boot (FS empty) the compiled-in default JSON is written
// to FS so subsequent boots have a real file to load. On parse failure the
// compiled-in defaults are used directly without touching FS.
//
// Wifi/BLE/Settings stay compile-time — those pages have functional roles
// where remapping doesn't make sense.
//
// Call once in setup(), before any code reads bindings.
void pagesConfigBegin();

// Validate + persist + hot-reload a candidate pages.json document.
// Atomic: either the whole document is accepted (file rewritten and
// runtime arrays updated) or nothing changes. On failure, fills errMsg
// with a human-readable reason and errAt with a JSON-ish path like
// "pages.remote[3].icon" (empty if not slot-scoped). Bumps the bindings
// revision counter on success.
bool pagesConfigApply(const char* json, size_t len,
                      String& errMsg, String& errAt);

// Monotonically increasing on every successful pagesConfigApply /
// pagesConfigResetToDefaults. Used by main.cpp's DisplayState cache so
// the OLED repaints after a save.
uint16_t pagesConfigBindingsRevision();

// Runtime user-page array for the JSON-driven pages. Populated by
// pagesConfigBegin(); contents are stable until the next successful
// pagesConfigApply / pagesConfigResetToDefaults. Length is variable
// (numUserPages, 1..MAX_USER_PAGES); trailing entries are zero-initialised
// and unreachable through page navigation. See Phase 2 spec in
// docs/superpowers/specs/2026-05-10-dynamic-pages-phase2-design.md.
extern UserPage userPages[MAX_USER_PAGES];

// Render the current runtime binding arrays to a canonical pages.json
// string (round-trips through pagesConfigApply).
void pagesConfigSerialize(String& out);

// Restore /pages.json to the compiled-in defaults and hot-reload.
// Returns false if the FS write or parse fails (very unusual).
bool pagesConfigResetToDefaults(String& errMsg);

// Render the firmware-curated symbol tables (actions / keys / media /
// mouse_buttons / icons) as JSON. Editor UI uses this to populate
// dropdowns. New symbols require a firmware rebuild — the editor cannot
// extend the set.
void pagesConfigSymbolsJson(String& out);

#endif // PAGESCONFIG_H
