#include "EditorPage.h"
#include "Display.h"
#include <Arduino.h>

static EditorPhase phase = EditorPhase::Idle;
static IPAddress   editorIp;
static char        failReason[32] = "";

EditorPhase editorPageGetPhase()      { return phase; }
IPAddress   editorPageGetIp()         { return editorIp; }
const char* editorPageGetFailReason() { return failReason; }

void editorPageToggle() {
  // Filled in Task 6.
  Serial.println("[EDITOR] toggle (stub)");
}

void editorPageStop() {
  // Filled in Task 6.
}

void editorPageOnLeave() { editorPageStop(); }

void editorPageTick() {
  // Filled in Task 6.
}

void editorPageRender() {
  u8g2.clearBuffer();
  u8g2.setFont(u8g2_font_5x7_tr);
  u8g2.drawStr(14, 8, "EDITOR");

  switch (phase) {
    case EditorPhase::Idle:
      u8g2.drawStr(0, 24, "OK to start");
      break;
    case EditorPhase::Starting:
      u8g2.drawStr(0, 24, "Connecting...");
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
      u8g2.drawStr(0, 24, "Stopping...");
      break;
    case EditorPhase::Failed:
      u8g2.drawStr(0, 24, failReason[0] ? failReason : "Failed");
      break;
  }
  u8g2.sendBuffer();
}
