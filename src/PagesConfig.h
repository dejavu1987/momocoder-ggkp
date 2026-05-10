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

// Runtime binding arrays for the JSON-driven pages. Populated by
// pagesConfigBegin(); contents are stable for the rest of the boot.
extern Binding mouseBindingsRt[9];
extern Binding mediaBindingsRt[9];
extern Binding remoteBindingsRt[9];

#endif // PAGESCONFIG_H
