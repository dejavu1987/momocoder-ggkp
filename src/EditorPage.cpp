#include "EditorPage.h"
#include "EditorServer.h"
#include "Display.h"
#include "HwUtil.h"
#include "Keypad.h"
#include "WifiConfigs.h"
#include <Arduino.h>
#include <ESPmDNS.h>
#include <WiFi.h>

static EditorPhase phase = EditorPhase::Idle;
static unsigned long phaseEnteredMs = 0;
static IPAddress     editorIp;
static char          failReason[32] = "";
static bool          mdnsUp = false;
static bool          cpuBumped = false;

// Long-press A polling state — see editorPageTick.
static unsigned long btnAPressStartMs = 0;
static bool          btnAWasDown = false;

static const unsigned long ASSOC_TIMEOUT_MS = 8000;

EditorPhase editorPageGetPhase()      { return phase; }
IPAddress   editorPageGetIp()         { return editorIp; }
const char* editorPageGetFailReason() { return failReason; }

static void enterPhase(EditorPhase p) {
  Serial.printf("[EDITOR] %u -> %u\n", (unsigned)phase, (unsigned)p);
  phase = p;
  phaseEnteredMs = millis();
}

static void teardownNetwork() {
  if (mdnsUp) {
    MDNS.end();
    mdnsUp = false;
  }
  editorServerStop();
  wifiPowerOff();
  if (cpuBumped) {
    cpuRestore("EDITOR");
    cpuBumped = false;
  }
  editorIp = IPAddress();
}

void editorPageToggle() {
  switch (phase) {
    case EditorPhase::Idle:
    case EditorPhase::Failed:
      // Transition into Starting. Tick will do the work.
      failReason[0] = 0;
      enterPhase(EditorPhase::Starting);
      break;
    case EditorPhase::Running:
      enterPhase(EditorPhase::Stopping);
      break;
    default:
      break;  // Starting/Stopping ignore further toggles
  }
}

void editorPageStop() {
  if (phase == EditorPhase::Idle || phase == EditorPhase::Failed) return;
  enterPhase(EditorPhase::Stopping);
}

void editorPageOnLeave() {
  // Synchronous teardown: caller is about to navigate away, so we can't
  // rely on the next tick to finish stopping.
  if (phase == EditorPhase::Idle || phase == EditorPhase::Failed) return;
  Serial.println("[EDITOR] leave: synchronous teardown");
  teardownNetwork();
  enterPhase(EditorPhase::Idle);
}

void editorPageTick() {
  // Long-press A (>= 1 s) cancels any non-Idle state. Polled rather than
  // ISR-wired so we don't fight the existing keypad ISR for the button.
  if (phase != EditorPhase::Idle) {
    bool down = (digitalRead(BTN_A) == LOW);
    if (down && !btnAWasDown) {
      btnAWasDown = true;
      btnAPressStartMs = millis();
    } else if (!down && btnAWasDown) {
      btnAWasDown = false;
    } else if (down && btnAWasDown &&
               (millis() - btnAPressStartMs) >= 1000) {
      Serial.println("[EDITOR] long-press A: stop");
      btnAWasDown = false;
      editorPageStop();
    }
  } else {
    btnAWasDown = false;
  }

  switch (phase) {
    case EditorPhase::Starting: {
      static unsigned long startedMs = 0;
      if (startedMs != phaseEnteredMs) {
        startedMs = phaseEnteredMs;
        const WifiConfig* cfg = wifiConfigsGetActive();
        if (!cfg) {
          strncpy(failReason, "No Wi-Fi cfg", sizeof(failReason) - 1);
          enterPhase(EditorPhase::Failed);
          break;
        }
        cpuBumpTo(240, "EDITOR");
        cpuBumped = true;
        WiFi.mode(WIFI_STA);
        WiFi.begin(cfg->ssid, cfg->password, (int32_t)cfg->channel,
                   const_cast<uint8_t*>(cfg->bssid));
        Serial.printf("[EDITOR] associating with \"%s\"\n", cfg->ssid);
        break;
      }
      if (WiFi.status() == WL_CONNECTED) {
        editorIp = WiFi.localIP();
        if (MDNS.begin("ggkp")) {
          MDNS.addService("http", "tcp", 80);
          mdnsUp = true;
          Serial.printf("[EDITOR] mDNS up as ggkp.local, IP=%s\n",
                        editorIp.toString().c_str());
        } else {
          Serial.println("[EDITOR] mDNS begin failed; IP-only access");
        }
        editorServerStart();
        enterPhase(EditorPhase::Running);
        break;
      }
      if (millis() - phaseEnteredMs > ASSOC_TIMEOUT_MS) {
        Serial.println("[EDITOR] associate timeout");
        teardownNetwork();
        strncpy(failReason, "Wi-Fi failed", sizeof(failReason) - 1);
        enterPhase(EditorPhase::Failed);
      }
      break;
    }
    case EditorPhase::Running:
      editorServerTick();
      break;
    case EditorPhase::Stopping: {
      teardownNetwork();
      enterPhase(EditorPhase::Idle);
      break;
    }
    case EditorPhase::Failed:
    case EditorPhase::Idle:
    default:
      break;
  }
}

void editorPageRender() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_5x7_tr);
  u8g2.drawStr(14, 8, "EDITOR");

  switch (phase) {
    case EditorPhase::Idle:
      u8g2.drawStr(0, 26, "OK to start");
      break;
    case EditorPhase::Starting:
      u8g2.drawStr(0, 26, "Connecting...");
      break;
    case EditorPhase::Running: {
      u8g2.drawStr(0, 18, "ggkp.local");
      char buf[20];
      snprintf(buf, sizeof(buf), "%u.%u.%u.%u",
               editorIp[0], editorIp[1], editorIp[2], editorIp[3]);
      u8g2.drawStr(0, 32, buf);
      u8g2.drawStr(0, 46, "Long A: stop");
      break;
    }
    case EditorPhase::Stopping:
      u8g2.drawStr(0, 26, "Stopping...");
      break;
    case EditorPhase::Failed:
      u8g2.drawStr(0, 26, failReason[0] ? failReason : "Failed");
      break;
  }
  u8g2.sendBuffer();
}
