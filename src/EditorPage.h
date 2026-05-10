#ifndef EDITORPAGE_H
#define EDITORPAGE_H

#include <IPAddress.h>
#include <stdint.h>

enum class EditorPhase : uint8_t {
  Idle = 0,
  Starting,
  Running,
  Stopping,
  Failed,
};

// State machine + OLED render for Page::Editor. Lifecycle:
//   OK    -> editorPageToggle() -> Idle/Failed -> Starting -> Running
//                                  Running     -> Stopping -> Idle
//   long-press A or page-nav exit:
//                                  any non-Idle -> Stopping -> Idle
void editorPageToggle();
void editorPageStop();          // idempotent; called by long-press and page-leave
void editorPageOnLeave();       // alias for editorPageStop, called by NavPrev/NavNext

void editorPageTick();          // call every loop() iteration
void editorPageRender();        // call from main.cpp's renderPage when on Editor

EditorPhase editorPageGetPhase();
IPAddress   editorPageGetIp();           // valid only in Running
const char* editorPageGetFailReason();   // empty unless Failed

#endif // EDITORPAGE_H
