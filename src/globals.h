#ifndef GLOBALS_H
#define GLOBALS_H

#include <BLECombo.h>
#include <stdint.h>

// User-page count is runtime-variable (1..MAX_USER_PAGES). System pages
// are pinned at fixed enum values above the user-page block so their
// identity stays compile-time. NUM_PAGES is the compile-time slot count
// for pageDefs[]; the actual rotation is numUserPages + NUM_SYSTEM_PAGES.
constexpr int MAX_USER_PAGES   = 8;
constexpr int NUM_SYSTEM_PAGES = 4;
constexpr int NUM_PAGES        = MAX_USER_PAGES + NUM_SYSTEM_PAGES;

enum class Page : int {
  User0 = 0, User1, User2, User3, User4, User5, User6, User7,
  Editor   = MAX_USER_PAGES,     // 8  — on-device pages.json editor
  Wifi     = 9,                  // saved Wi-Fi configs picker
  BLE      = 10,                 // saved BLE bonds picker
  Settings = 11,                 // sensitivity/delay/brightness + BLE pairing
};

extern uint8_t numUserPages;     // 1..MAX_USER_PAGES, set by PagesConfig

inline bool isUserPage(Page p) {
  return static_cast<int>(p) < numUserPages;
}

inline Page &operator++(Page &p) {
  int v = static_cast<int>(p);
  if (v < numUserPages - 1)             v += 1;                     // user → next user
  else if (v < MAX_USER_PAGES)          v = static_cast<int>(Page::Editor);
  else if (v < static_cast<int>(Page::Settings)) v += 1;            // system → next system
  else                                  v = 0;                      // wrap to User0
  p = static_cast<Page>(v);
  return p;
}

inline Page &operator--(Page &p) {
  int v = static_cast<int>(p);
  if (v == 0)                                       v = static_cast<int>(Page::Settings);
  else if (v <= MAX_USER_PAGES)                     v -= 1;          // user (or Editor) → previous
  else if (v <= static_cast<int>(Page::Settings))   v -= 1;          // system → previous system / last user
  // After the predecessor step, if we're now in the inactive user-page
  // tail (Editor decremented into User<n..MAX-1>), jump to the last
  // active user page.
  if (v >= numUserPages && v < MAX_USER_PAGES) v = numUserPages - 1;
  p = static_cast<Page>(v);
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

// Show a transient full-screen banner with the current user page's name.
// Triggered on page nav (when landing on a user page) and on OLED wake.
// No-op when currentPage is a system page. The banner expires after a
// fixed window (see PAGE_BANNER_MS in main.cpp), at which point the
// regular icon grid resumes.
void pageBannerShow();
bool pageBannerActive();

#endif // GLOBALS_H
