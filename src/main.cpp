#include <BLECombo.h>
#include <Wire.h>
#include <keyvals.cpp>

#include "globals.h"

BLECombo bleCombo("MomoCoderGGKP");

#define B_PIN 3
#define R_PIN 45
#define G_PIN 47

#include <NimBLEBeacon.h> // Additional BLE functionaity using NimBLE
#include <NimBLEDevice.h> // Additional BLE functionaity using NimBLE
#include <NimBLEUtils.h>  // Additional BLE functionaity using NimBLE

#include <esp_bt_device.h> // Additional BLE functionaity
#include <esp_bt_main.h>   // Additional BLE functionaity
#include <esp_sleep.h>
#include <driver/rtc_io.h>

#define I2C_SCL 1
#define I2C_SDA 2

#include "Display.h"
#include "EditorPage.h"
#include "Icons.h"
#include "Keypad.h"
#include "Pages.h"
#include "PagesConfig.h"
#include "Settings.h"
#include "TypeStringPicker.h"
#include "WifiConfigs.h"
#include "WifiPage.h"
#include "WifiSetup.h"

#include "AirMouse.h"

// Loop timing
constexpr unsigned long DEBOUNCE_MS = 200;
// Idle power saving, both timed from the last button press: the OLED goes
// into power save after OLED_IDLE_MS and the chip deep-sleeps after
// IDLE_SLEEP_MS. Any button wakes either one.
constexpr unsigned long OLED_IDLE_MS  = 30000UL;
constexpr unsigned long IDLE_SLEEP_MS = 60000UL;
constexpr unsigned long DEEP_SLEEP_HOLD_MS = 200;

// True while a network mode is running, so the idle timers are held off.
// Failed is left out on purpose: a failed editor is idle.
static bool anyModeActive() {
  return wifiSetupIsActive() ||
         editorPageGetPhase() == EditorPhase::Running ||
         editorPageGetPhase() == EditorPhase::Starting ||
         editorPageGetPhase() == EditorPhase::Stopping;
}

// Deep sleep with every keypad button as a wake source (ext1, any pin low).
// All nine pins are RTC GPIOs on the ESP32-S3. The RTC peripheral domain
// stays powered so the RTC pull-ups keep the idle pins high.
static void enterDeepSleep() {
  // currentPage survives deep sleep (RTC memory). Do not wake on a system
  // page (Editor/Wifi/Settings): fall back to the first user page.
  if (!isUserPage(currentPage)) currentPage = Page::User0;

  uint64_t wakeMask = 0;
  for (int i = 0; i < NUM_BUTTONS; i++) {
    gpio_num_t pin = static_cast<gpio_num_t>(buttonNames[i]);
    rtc_gpio_pullup_en(pin);
    rtc_gpio_pulldown_dis(pin);
    wakeMask |= 1ULL << buttonNames[i];
  }
  esp_sleep_pd_config(ESP_PD_DOMAIN_RTC_PERIPH, ESP_PD_OPTION_ON);
  esp_sleep_enable_ext1_wakeup(wakeMask, ESP_EXT1_WAKEUP_ANY_LOW);
  mpuSleep();
  displaySetPowerSave(true);
  Serial.flush();
  delay(DEEP_SLEEP_HOLD_MS);
  esp_deep_sleep_start();
}

constexpr unsigned long DISCONNECT_TIMEOUT_MS = 1000;
constexpr unsigned long SCROLL_PAUSE_MS = 50;

struct LedPulse {
  unsigned long onMs;
  unsigned long offMs;
  uint8_t brightness;
};

LedPulse ledPulseFor(ConnState s) {
  switch (s) {
  case ConnState::Connecting:   return {100, 1900, 30};   // dim heartbeat
  case ConnState::Discoverable: return {150,  150, 80};   // bright fast blink
  default:                      return {0,    0,   0};    // off
  }
}

void updateLed(ConnState s) {
  static unsigned long lastChange = 0;
  static bool isOn = false;
  LedPulse p = ledPulseFor(s);

  if (p.onMs == 0 && p.offMs == 0) {
    if (isOn) {
      analogWrite(R_PIN, 0);
      isOn = false;
    }
    return;
  }

  unsigned long now = millis();
  unsigned long target = isOn ? p.onMs : p.offMs;
  if (now - lastChange >= target) {
    isOn = !isOn;
    lastChange = now;
    analogWrite(R_PIN, isOn ? p.brightness : 0);
  }
}

ConnState connState = ConnState::Booting;

void transitionTo(ConnState newState) {
  if (connState == newState) return;
  Serial.print("[STATE] ");
  Serial.print(static_cast<int>(connState));
  Serial.print(" -> ");
  Serial.println(static_cast<int>(newState));
  connState = newState;
  if (newState == ConnState::Connecting || newState == ConnState::Discoverable) {
    auto *adv = NimBLEDevice::getAdvertising();
    if (adv && !adv->isAdvertising()) {
      Serial.println("[AUTO] BLE advertising start");
      adv->start();
    }
  }
}

void updateConnState() {
  bool connected = bleCombo.isConnected();

  switch (connState) {
  case ConnState::Booting:
    transitionTo(NimBLEDevice::getNumBonds() > 0 ? ConnState::Connecting
                                                 : ConnState::Discoverable);
    break;
  case ConnState::Connecting:
  case ConnState::Discoverable:
    if (connected) transitionTo(ConnState::Connected);
    break;
  case ConnState::Connected:
    if (!connected) transitionTo(ConnState::Connecting);
    break;
  default:
    break;
  }
}

// Spin-wait up to DISCONNECT_TIMEOUT_MS for the active peer (if any) to drop.
// Shared prologue between enterPairingMode() and forgetAllBonds() — anything
// that mutates bond state or restarts advertising needs the link torn down
// first, otherwise the host keeps its bond while the ESP32 loses its half
// and macOS falls into the "Forget Device + re-pair" loop.
static void disconnectActivePeer() {
  auto *server = NimBLEDevice::getServer();
  if (!server || server->getConnectedCount() == 0) return;
  auto info = server->getPeerInfo(0);
  server->disconnect(info.getConnHandle());
  unsigned long deadline = millis() + DISCONNECT_TIMEOUT_MS;
  while (server->getConnectedCount() > 0 && millis() < deadline) {
    delay(20);
  }
}

// Drop the active connection (if any) and re-advertise so a new host can pair.
// Existing bonds stay intact — wiping them here is what was forcing macOS into
// the "Forget Device + re-pair every time" loop, because the host kept its
// bond while the ESP32 lost its half. Use forgetAllBonds() for a true reset.
void enterPairingMode() {
  Serial.println("[INFO]: Entering BLE pairing mode");
  disconnectActivePeer();
  transitionTo(ConnState::Discoverable);
}

// Wipe all stored bonds — destructive, every previously-paired host has to
// "Forget Device" and pair again. Wired to BTN_A on the Settings page.
void forgetAllBonds() {
  Serial.println("[INFO]: Wiping all BLE bonds");
  disconnectActivePeer();
  NimBLEDevice::deleteAllBonds();
  transitionTo(ConnState::Discoverable);
}

void setup(void) {
  Serial.begin(115200);
  // The pause only lets the USB host enumerate the CDC port so early boot
  // logs are visible. Skip it on a deep-sleep wake so the keypad is usable
  // sooner.
  if (esp_sleep_get_wakeup_cause() != ESP_SLEEP_WAKEUP_EXT1) delay(2000);
  Serial.println("[INFO]: Serial initialized");

  // Set the RGB pins as outputs
  pinMode(B_PIN, OUTPUT);
  pinMode(R_PIN, OUTPUT);
  pinMode(G_PIN, OUTPUT);

  // Configure buttons as INPUT_PULLUP and attach interrupts
  for (int i = 0; i < NUM_BUTTONS; i++) {
    pinMode(buttonNames[i], INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(buttonNames[i]), buttonInterrupt,
                    FALLING);
  }
  Serial.println("[INFO]: Keypad initialized");

  bleCombo.begin();
  // BLECombo defaults to setSecurityAuth(bond=true, mitm=true, sc=true) and
  // never sets IO capability, so NimBLE falls back to DisplayOnly. macOS then
  // expects a passkey workflow this keypad can't satisfy, and pairing fails
  // intermittently. HID devices without a display want Just Works pairing.
  NimBLEDevice::setSecurityAuth(/*bond=*/true, /*mitm=*/false, /*sc=*/true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);
  // Distribute our identity key as well as asking for the host's. With the
  // NimBLE default (we send nothing, the host sends its identity) macOS sends
  // its key messages the instant the link encrypts, and NimBLE 1.4.1 rejects
  // them if they arrive before it has processed the encryption event: it
  // answers "pairing failed", drops the pairing and never stores the bond,
  // while the Mac believes pairing succeeded. When we have keys to send, the
  // host must wait for ours first, which removes the race.
  NimBLEDevice::setSecurityInitKey(BLE_SM_PAIR_KEY_DIST_ENC |
                                   BLE_SM_PAIR_KEY_DIST_ID);
  NimBLEDevice::setSecurityRespKey(BLE_SM_PAIR_KEY_DIST_ENC |
                                   BLE_SM_PAIR_KEY_DIST_ID);
  Serial.println("[INFO]: Starting BLE");
  Wire.begin(I2C_SDA, I2C_SCL);

  Serial.println("[INFO]: Starting AirMouse");
  mpuWake();

  wifiConfigsBegin();
  pagesConfigBegin();
  settingsBegin();
  wifiPageRefresh();
  displaySetup(I2C_SDA, I2C_SCL);

  // After a deep-sleep wake the page is restored, so name it on the OLED.
  if (esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_EXT1) pageBannerShow();
}

bool mouseEnabled = false;
bool scrollEnabled = false;
bool dragEnabled = false;
bool oledAsleep = false;

// Page-name banner. millis() deadline; 0 means inactive. The banner's
// rising-edge is set by pageBannerShow() (called from Pages.cpp nav arms
// and the OLED-wake path here); it expires implicitly by time.
constexpr unsigned long PAGE_BANNER_MS = 1400;
constexpr unsigned long MPU_RETRY_BACKOFF_MS = 100;
static unsigned long pageBannerUntilMs = 0;
void pageBannerShow() {
  if (!isUserPage(currentPage)) return;
  pageBannerUntilMs = millis() + PAGE_BANNER_MS;
}
bool pageBannerActive() {
  return pageBannerUntilMs != 0 && (long)(millis() - pageBannerUntilMs) < 0;
}

// Encodes everything that affects what's drawn on screen so the display only
// repaints on a real change (full-buffer streaming over I²C is ~10 ms).
struct DisplayState {
  ConnState conn;
  Page page;
  bool scroll;
  bool drag;
  int sensitivity;
  int moveDelay;
  uint16_t wifiPickerPage;
  int8_t   wifiHighlight;
  uint16_t wifiActiveIdx;
  uint16_t wifiCount;
  uint8_t  setupState;       // (uint8_t)WifiSetupState
  uint16_t setupPickerPage;  // valid only in PickingSsid
  int8_t   setupHighlight;   // valid only in PickingSsid
  uint8_t  setupShowQr;      // QR overlay toggle in WaitingForClient/Submit
  uint8_t  editorPhase;      // (uint8_t)EditorPhase
  uint16_t bindingsRevision; // bumped on every pagesConfigApply/Reset
  uint8_t  banner;           // 1 while the page-name banner is visible
  // Picker overlay (TypeStringPicker). When active, the icon grid is
  // replaced with the picker view; selection / page changes invalidate
  // the cache.
  bool     pickerActive;
  uint16_t pickerPageIdx;
  int8_t   pickerHighlightSlot;
  uint16_t pickerCount;

  bool operator!=(const DisplayState &o) const {
    return conn != o.conn || page != o.page || scroll != o.scroll ||
           drag != o.drag || sensitivity != o.sensitivity ||
           moveDelay != o.moveDelay ||
           wifiPickerPage != o.wifiPickerPage ||
           wifiHighlight  != o.wifiHighlight  ||
           wifiActiveIdx  != o.wifiActiveIdx  ||
           wifiCount      != o.wifiCount      ||
           setupState     != o.setupState     ||
           setupPickerPage!= o.setupPickerPage||
           setupHighlight != o.setupHighlight ||
           setupShowQr    != o.setupShowQr    ||
           editorPhase    != o.editorPhase    ||
           bindingsRevision != o.bindingsRevision ||
           banner         != o.banner         ||
           pickerActive        != o.pickerActive        ||
           pickerPageIdx       != o.pickerPageIdx       ||
           pickerHighlightSlot != o.pickerHighlightSlot ||
           pickerCount         != o.pickerCount;
  }
};

// Full-screen page-name banner. Picks the largest font that fits within
// the 64-pixel width; falls back to 5x7 with visual truncation when even
// that overflows. Centered horizontally and vertically.
static void renderPageBanner(const char* name) {
  u8g2.clearBuffer();
  // Try fonts from largest to smallest. Stop on the first one whose
  // rendered width fits the panel.
  static const uint8_t* const fonts[] = {
    u8g2_font_7x13_tr,
    u8g2_font_6x10_tr,
    u8g2_font_5x7_tr,
  };
  static const int baselines[] = {30, 28, 28};
  size_t pick = sizeof(fonts) / sizeof(fonts[0]) - 1;
  for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); ++i) {
    u8g2.setFont(fonts[i]);
    if ((int)u8g2.getStrWidth(name) <= SCREEN_WIDTH - 2) { pick = i; break; }
  }
  u8g2.setFont(fonts[pick]);
  // Even with 5x7 and a 15-char name, width can exceed 64. Truncate
  // visually to whatever fits.
  char buf[20];
  strncpy(buf, name, sizeof(buf) - 1);
  buf[sizeof(buf) - 1] = 0;
  while (buf[0] && (int)u8g2.getStrWidth(buf) > SCREEN_WIDTH - 2) {
    buf[strlen(buf) - 1] = 0;
  }
  int w = u8g2.getStrWidth(buf);
  int x = (SCREEN_WIDTH - w) / 2;
  if (x < 0) x = 0;
  u8g2.drawStr(x, baselines[pick], buf);
  u8g2.sendBuffer();
}

void renderStatusScreen(ConnState s) {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_5x7_tr);

  if (s == ConnState::Connecting) {
    u8g2.drawStr(0, 7, "Connecting...");
    u8g2.setFont(u8g2_font_open_iconic_all_2x_t);
    u8g2.drawGlyph(24, 28, ICON_BLUETOOTH);
    u8g2.setFont(u8g2_font_5x7_tr);
    u8g2.drawStr(0, 40, "OK = pair new");
    u8g2.drawStr(0, 47, "A  = forget");
  } else { // Discoverable
    u8g2.drawStr(14, 7, "Pair me");
    u8g2.setFont(u8g2_font_open_iconic_all_2x_t);
    u8g2.drawGlyph(24, 30, ICON_BLUETOOTH);
    u8g2.setFont(u8g2_font_4x6_tr);
    u8g2.drawStr(0, 41, "MomoCoderGGKP");
  }

  u8g2.sendBuffer();
}

void renderPage(const DisplayState &s) {
  // TypeStringPicker overlays any page when active — the icon grid is
  // replaced with the list-picker view.
  if (typeStringPickerActive()) {
    typeStringPickerRender();
    return;
  }
  // Transient page-name banner takes precedence on user pages — system
  // pages have stable identities (Editor/Wifi/Settings) and don't
  // need the visual reminder.
  if (s.banner && isUserPage(s.page)) {
    renderPageBanner(userPages[(int)s.page].name);
    return;
  }
  if (s.page == Page::Wifi) {
    wifiPageRender();
    return;
  }
  if (s.page == Page::Editor) {
    editorPageRender();
    return;
  }
  const PageDef &def = pageDefs[static_cast<int>(s.page)];
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_open_iconic_all_2x_t);

  // Page::Settings replaces the bottom row with a "S:NNN D:NN" overlay,
  // so suppress glyphs in slots 6..8.
  const uint8_t maxSlot = (s.page == Page::Settings) ? 5 : 8;

  for (uint8_t slot = 0; slot < def.count && slot <= maxSlot; ++slot) {
    const Binding &b = def.bindings[slot];
    if (b.label[0] == 0 && b.icon == 0) continue;
    int col = slot % 3;
    int row = slot / 3;
    int cellX = col * 21;
    int cellY = row * 16 + 16;
    if (b.label[0] != 0) {
      // Text label takes precedence over icon. Use a bold proportional font
      // sized to fit the ~18x16 cell with up to 3 chars centered.
      u8g2.setFont(u8g2_font_helvB12_tr);
      uint8_t tw = u8g2.getStrWidth(b.label);
      // cellY is the baseline (bottom of the 16-px cell) — same convention
      // U8g2 uses for drawGlyph on the icon font.
      int textX = cellX + (16 - (int)tw) / 2;
      int textY = cellY;
      u8g2.drawStr(textX, textY, b.label);
      // Restore the icon font so the next iteration's drawGlyph behaves.
      u8g2.setFont(u8g2_font_open_iconic_all_2x_t);
    } else {
      u8g2.drawGlyph(cellX, cellY, b.icon);
    }
  }

  if (s.page == Page::Settings) {
    u8g2.setFont(u8g2_font_5x7_tr);
    char buf[16];
    snprintf(buf, sizeof(buf), "S:%d D:%d", s.sensitivity, s.moveDelay);
    u8g2.drawStr(0, 46, buf);
  } else {
    // Show the scroll / drag overlay on any user page that has mouse
    // enabled — those toggles only meaningfully apply while the air mouse
    // is active.
    if (isUserPage(s.page) && userPages[(int)s.page].mouseEnabled &&
        (s.scroll || s.drag)) {
      u8g2.setFont(u8g2_font_5x7_tr);
      if (s.scroll) u8g2.drawStr(0, 6, "S");
      if (s.drag) u8g2.drawStr(8, 6, "D");
    }
  }

  u8g2.sendBuffer();
}

void printPage() {
  if (oledAsleep) return;
  static DisplayState last = {ConnState::Booting, Page::User0,
                              false, false, -1, -1,
                              0xFFFF, -2, 0xFFFF, 0xFFFF,
                              0xFF, 0xFFFF, -2, 0xFF,
                              0xFF, 0xFFFF, 0xFF,
                              false, 0xFFFF, -2, 0xFFFF};
  WifiPageDigest wd = wifiPageGetDigest();
  WifiSetupDigest sd = wifiSetupGetDigest();
  TypeStringPickerDigest pd = typeStringPickerGetDigest();
  DisplayState now = {connState, currentPage,
                      scrollEnabled, dragEnabled,
                      mouseSensitivity, mouseMoveDelay,
                      wd.pageIdx, wd.highlightSlot,
                      wd.activeIdx, wd.count,
                      sd.state, sd.pickerPage, sd.highlight,
                      sd.showQr,
                      (uint8_t)editorPageGetPhase(),
                      pagesConfigBindingsRevision(),
                      (uint8_t)pageBannerActive(),
                      pd.active, pd.pageIdx, pd.highlightSlot, pd.count};
  if (now != last) {
    last = now;
    if (wifiSetupIsActive()) {
      wifiSetupRender();
    } else if (connState == ConnState::Connected) {
      renderPage(now);
    } else if (connState == ConnState::Connecting ||
               connState == ConnState::Discoverable) {
      renderStatusScreen(connState);
    }
    // ConnState::Booting: leave the splash from displaySetup() in place.
  }
}

void loop(void) {
  updateConnState();
  wifiSetupTick();
  editorPageTick();
  typeStringPickerTick();

  // Defensive clamp: if a /pages.json apply just shrunk numUserPages and
  // currentPage now sits in the inactive user-page tail (User<n..MAX-1>),
  // hop to the last valid user page. In normal flow the user is always on
  // Page::Editor while applying, so this is belt-and-braces.
  if ((int)currentPage >= numUserPages && (int)currentPage < MAX_USER_PAGES) {
    currentPage = (Page)(numUserPages - 1);
  }

  // Settings always wakes the MPU (so sensitivity/delay tuning gives live
  // feedback). Otherwise air-mouse runs only when the active user page has
  // mouse_enabled set in /pages.json (default: first user page only).
  mouseEnabled = (currentPage == Page::Settings) ||
                 (isUserPage(currentPage) &&
                  userPages[(int)currentPage].mouseEnabled);

  static bool prevMouseEnabled = true;  // setup() already woke the MPU
  if (mouseEnabled != prevMouseEnabled) {
    if (mouseEnabled) {
      Serial.println("[AUTO] MPU6050 wake (mouse-enabled page)");
      mpuWake();
    } else {
      Serial.println("[AUTO] MPU6050 sleep (non-mouse page)");
      mpuSleep();
    }
    prevMouseEnabled = mouseEnabled;
  }

  if (pressedButton != -1 && oledAsleep) {
    // The first press after OLED sleep only wakes the screen, so the user
    // does not trigger an action they could not see.
    Serial.print("[AUTO] OLED wake (button GPIO ");
    Serial.print(pressedButton);
    Serial.println(")");
    displaySetPowerSave(false);
    oledAsleep = false;
    pageBannerShow();   // remind the user which page they're on
    delay(DEBOUNCE_MS);
    pressedButton = -1;
  } else if (pressedButton != -1) {
    if (wifiSetupIsActive()) {
      wifiSetupHandleButton(pressedButton);
    } else if (connState == ConnState::Connected) {
      handleButtonPress(currentPage, pressedButton);
    } else {
      handleButtonPressDisconnected(pressedButton);
    }
    delay(DEBOUNCE_MS);

    Serial.print("Page: ");
    Serial.println(static_cast<int>(currentPage));
    Serial.print("mouseEnabled: ");
    Serial.println(mouseEnabled);
    Serial.print("MRefreshDelay: ");
    Serial.println(mouseMoveDelay);
    Serial.print("MSensitivity: ");
    Serial.println(mouseSensitivity);

    // Reset the pressedButton value
    pressedButton = -1;
  }
  if (bleCombo.isConnected()) {
    // A failed MPU6050 read must not hold up loop(): the old unbounded retry
    // froze buttons, the OLED and connection handling for as long as the bus
    // misbehaved (17 s observed). Skip the sample and back off instead.
    static unsigned long mpuRetryAtMs = 0;
    if (mouseEnabled && (long)(millis() - mpuRetryAtMs) >= 0) {
      if (i2cRead(0x3B, i2cData, 14) != 0) {
        mpuRetryAtMs = millis() + MPU_RETRY_BACKOFF_MS;
        displayNoteBusFault();
      } else {
        gyroX = ((i2cData[8] << 8) | i2cData[9]);
        gyroZ = ((i2cData[12] << 8) | i2cData[13]);

        gyroX = (gyroX + 2.5 * mouseSensitivity) / mouseSensitivity;
        gyroZ = gyroZ / mouseSensitivity;

        if (scrollEnabled && (gyroX || gyroZ)) {
          bleCombo.mouseMove(0, 0, gyroX, gyroZ);
          delay(SCROLL_PAUSE_MS);
        } else if (gyroX || gyroZ) {
          bleCombo.mouseMove(gyroZ, gyroX);
        }
        delay(mouseMoveDelay);
      }
    }
  }
  updateLed(connState);

  const bool idleAllowed = connState != ConnState::Booting && !anyModeActive();
  const unsigned long idleMs = millis() - lastButtonPressTime;
  if (!oledAsleep && idleAllowed && idleMs >= OLED_IDLE_MS) {
    Serial.println("[AUTO] OLED power save (idle 30 s)");
    displaySetPowerSave(true);
    oledAsleep = true;
  }
  if (idleAllowed && idleMs >= IDLE_SLEEP_MS) {
    Serial.println("[AUTO] Deep sleep (idle 60 s), any button wakes");
    enterDeepSleep();
  }

  printPage();
  displayBusWatch();
}
