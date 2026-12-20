/*
  fake_ui_shield.cpp
  Host fake of the shield UI sink declared in src/hal/ui.h (ui_u8g2.cpp is
  AVR-only and is not part of the host build). Records UI/trace calls into
  hosthal::uiEvents() and mirrors the state side effect of uiTraceCommand()
  (lcdClear clears newClear and resets viewMode), so STKdump trace paths can
  be characterized on the host.

  In the bare frontend build ui.h provides inline no-op stubs, so this file
  compiles to an empty translation unit.
*/

#include "config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include "hal/ui.h"
#include "programmer/session.h"
#include "host_hal.h"

void uiBegin() { hosthal::recordUi(hosthal::UiEvent::UiBegin); }
void uiPrintLogo() { hosthal::recordUi(hosthal::UiEvent::UiPrintLogo); }
void uiShowVTarget() { hosthal::recordUi(hosthal::UiEvent::UiShowVTarget); }
void uiAnalogInit() { hosthal::recordUi(hosthal::UiEvent::UiAnalogInit); }
void uiHeartbeat() { hosthal::recordUi(hosthal::UiEvent::UiHeartbeat); }

void uiViewMcu(const Session& s, uint8_t pinCount, uint8_t type, bool model,
               const char* name) {
  hosthal::recordUi(hosthal::UiEvent::UiViewMcu, pinCount, type,
                    ((uint32_t)s.STKError << 8) | (model ? 1u : 0u), name);
}

void uiPrintInfo(const Session& s, bool model, const char* name) {
  hosthal::recordUi(hosthal::UiEvent::UiPrintInfo,
                    ((uint32_t)s.STKError << 8) | (model ? 1u : 0u), 0, 0, name);
}

void uiStatusLeds(Session& s, uint8_t mask) {
  hosthal::recordUi(hosthal::UiEvent::UiStatusLeds, mask,
                    s.statusLedMask, 0);
}

void uiAutoLedProg(bool /*on*/) {}
void uiAutoLedErr(bool /*on*/) {}

void uiTraceCommand(Session& s, uint8_t cmd) {
  hosthal::recordUi(hosthal::UiEvent::UiTraceCommand, cmd,
                    s.STKdump ? 1u : 0u, s.newClear ? 1u : 0u);
  if (s.STKdump && s.newClear) {
    s.newClear = false;
    s.viewMode = VIEW_MODE_NONE;
  }
}

void uiTraceParam(Session& s, uint8_t param) {
  hosthal::recordUi(hosthal::UiEvent::UiTraceParam, param,
                    s.STKdump ? 1u : 0u);
}

void uiTraceHex(Session& s, uint32_t value, char suffix) {
  hosthal::recordUi(hosthal::UiEvent::UiTraceHex, value,
                    ((uint32_t)(uint8_t)suffix << 8) | (s.STKdump ? 1u : 0u));
}

void uiTraceLine(Session& s, const char* text) {
  hosthal::recordUi(hosthal::UiEvent::UiTraceLine, s.STKdump ? 1u : 0u, 0, 0,
                    text);
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
