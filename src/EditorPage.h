#ifndef EDITORPAGE_H
#define EDITORPAGE_H

#include <stdint.h>

enum class EditorPhase : uint8_t {
  Idle = 0,
  Starting,
  Running,
  Stopping,
  Failed,
};

// State machine + OLED render for Page::Editor. Lifecycle:
//   OK toggle:   Idle/Failed -> Starting -> Running -> Stopping -> Idle
//   Long-press A: deferred stop via Stopping (one extra tick)
//   Page nav:    synchronous stop, no Stopping phase — caller is leaving
//                this tick, so teardown must complete before nav.
void editorPageToggle();
void editorPageStop();          // long-press A: deferred via Stopping phase
void editorPageOnLeave();       // page nav: synchronous teardown, no Stopping

void editorPageTick();          // call every loop() iteration
void editorPageRender();        // call from main.cpp's renderPage when on Editor

EditorPhase editorPageGetPhase();

#endif // EDITORPAGE_H
