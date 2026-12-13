#include "Display.h"
#include "Settings.h"
#include <Arduino.h>
#include <Wire.h>

U8G2_SSD1306_64X48_ER_F_HW_I2C u8g2(U8G2_R0, U8X8_PIN_NONE);

static const uint8_t BRIGHTNESS_LOW  = 20;
static const uint8_t BRIGHTNESS_MID  = 80;
static const uint8_t BRIGHTNESS_HIGH = 200;
static uint8_t currentBrightness = BRIGHTNESS_MID;

void displaySetup(int sda, int scl) {
  u8g2.setBusClock(400000);
  u8g2.begin();
  Wire.setPins(sda, scl);
  currentBrightness = settingsGetBrightness();
  u8g2.setContrast(currentBrightness);

  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_6x10_tf);
  u8g2.drawStr(0, 10, "Momocoder");
  u8g2.drawStr(0, 22, "GGKP");
  u8g2.sendBuffer();
}

static bool powerSaved = false;

void displaySetPowerSave(bool save) {
  powerSaved = save;
  u8g2.setPowerSave(save ? 1 : 0);
}

// --- I2C fault recovery -----------------------------------------------------
// The shared I2C bus used to drop out (MPU6050 reads failed in bursts, and
// the SSD1306 came back blank: it had lost its configuration). The cause was
// a loose OLED contact; soldering the display fixed it (2026-12-13). This
// stays as a safety net.
// Nothing used to turn the panel on again, so it stayed dark until the next
// reboot. Watch for trouble with a write-only address probe (no status reads),
// and once the bus has been healthy again for a moment, re-initialise the
// panel and resend the frame still held in RAM.
static const unsigned long BUS_PROBE_MS = 250;
static const uint8_t BUS_OK_STREAK_TO_RECOVER = 4;   // ~1 s of clean probes
static bool busFaultSeen = false;
static uint8_t busOkStreak = 0;

void displayNoteBusFault() {
  busFaultSeen = true;
  busOkStreak = 0;
}

void displayBusWatch() {
  static unsigned long lastProbeMs = 0;
  if (millis() - lastProbeMs < BUS_PROBE_MS) return;
  lastProbeMs = millis();

  Wire.beginTransmission((uint8_t)0x3C);
  if (Wire.endTransmission() != 0) {
    displayNoteBusFault();
    return;
  }
  if (!busFaultSeen) return;
  if (++busOkStreak < BUS_OK_STREAK_TO_RECOVER) return;

  busFaultSeen = false;
  busOkStreak = 0;
  Serial.println("[OLED] I2C bus recovered after a fault, re-initialising panel");
  u8g2.initDisplay();
  u8g2.setPowerSave(powerSaved ? 1 : 0);   // stay dark if the OLED is asleep
  u8g2.setContrast(currentBrightness);
  u8g2.sendBuffer();
}

void displaySetBrightness(uint8_t v) {
  currentBrightness = v;
  u8g2.setContrast(v);
}

void displayCycleBrightness() {
  uint8_t next;
  if (currentBrightness <= BRIGHTNESS_LOW + 5)        next = BRIGHTNESS_MID;
  else if (currentBrightness <= BRIGHTNESS_MID + 5)   next = BRIGHTNESS_HIGH;
  else                                                next = BRIGHTNESS_LOW;
  displaySetBrightness(next);
  settingsSetBrightness(next);
  settingsSave();
  Serial.printf("[OLED] brightness -> %u\n", (unsigned)next);
}
