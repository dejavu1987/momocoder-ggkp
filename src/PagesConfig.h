#ifndef PAGESCONFIG_H
#define PAGESCONFIG_H

#include "Pages.h"
#include "globals.h"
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

// Runtime binding arrays for the JSON-driven pages. Populated by
// pagesConfigBegin(); contents are stable for the rest of the boot.
extern Binding mouseBindingsRt[9];
extern Binding mediaBindingsRt[9];
extern Binding remoteBindingsRt[9];

#endif // PAGESCONFIG_H
