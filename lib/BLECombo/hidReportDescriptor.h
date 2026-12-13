#ifndef HIDREPORTDESCRIPTOR_H
#define HIDREPORTDESCRIPTOR_H

#include <stdint.h>

// Report IDs:
// All three reports live in ONE HID service / one report map, so every report
// needs a non-zero ID.
#define KEYBOARD_ID 0x01
#define MEDIA_KEYS_ID 0x02
#define MOUSE_ID 0x03

#define N_ELEM_KEYBOARD 127
#define N_ELEM_MOUSE 69

extern const uint8_t hidReportDescriptorKeyboard[N_ELEM_KEYBOARD];
extern const uint8_t hidReportDescriptorMouse[N_ELEM_MOUSE];

#endif
