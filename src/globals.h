#ifndef GLOBALS_H
#define GLOBALS_H

#include <BLECombo.h>

constexpr int NUM_PAGES = 7;

enum class Page : int {
  Mouse = 0,    // air mouse active
  Media = 1,    // keyboard / media keys
  Remote = 2,   // wifi HTTP remote — connect-on-press to momoggkp.vercel.app
  Editor = 3,   // on-device pages.json editor (Wi-Fi STA + mDNS server)
  Wifi = 4,     // saved Wi-Fi configs: pick which one Remote uses
  BLE = 5,      // saved BLE bonds: switch the active host
  Settings = 6, // air mouse + sensitivity/delay tuning + BLE re-pairing
};

inline Page &operator++(Page &p) {
  p = static_cast<Page>((static_cast<int>(p) + 1) % NUM_PAGES);
  return p;
}

inline Page &operator--(Page &p) {
  p = static_cast<Page>((static_cast<int>(p) - 1 + NUM_PAGES) % NUM_PAGES);
  return p;
}

enum class ConnState : int {
  Booting,      // first ~2 s of setup(), splash visible
  Connecting,   // has bonds, advertising, waiting for known host
  Discoverable, // no bonds OR user pressed OK on Settings page
  Connected,    // bleCombo.isConnected() is true
};

extern ConnState connState;

void transitionTo(ConnState newState);

extern BLECombo bleCombo;
extern bool mouseEnabled;
extern bool scrollEnabled;
extern bool dragEnabled;
extern int mouseSensitivity;
extern int mouseMoveDelay;

void enterPairingMode();
void forgetAllBonds();

#endif // GLOBALS_H
