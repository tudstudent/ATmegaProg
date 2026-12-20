/*
  ui.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  UI sink used by the application and (for STKdump traces) by the protocol
  dispatcher. Shield builds link ui_u8g2.cpp (U8g2 OLED/keys/LEDs/heartbeat);
  bare and host builds use the inline no-op stubs below.
*/

#pragma once

#include <stdint.h>
#include "../config.h"

#define VIEW_MODE_NONE      0
#define VIEW_MODE_PACKAGE   1
#define VIEW_MODE_MCUINFO   2

struct Session;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

void uiBegin();          // display.begin()
void uiPrintLogo();      // lcdPrintLogo()
void uiShowVTarget();    // show measured ISP VTARGET on the OLED
void uiAnalogInit();     // analogReference(VTG_REF)
void uiHeartbeat();      // heartbeat LED on LED_RUN
void uiViewMcu(const Session& s, uint8_t pinCount, uint8_t type, bool model, const char* name);
void uiPrintInfo(const Session& s, bool model, const char* name);

/*
  Vendor status LED parameter (PARAM_SCRATCHMONKEY_STATUS_LEDS, 0x2A).
  Bits: RDY=0x01, PGM=0x02, VFY=0x04, ERR=0x08 (ScratchMonkey stk_proto.h).
  Shield mapping: PGM -> LED_PROG, ERR -> LED_ERR, RDY or VFY -> LED_RUN
  (steady on/off; the heartbeat PWM is suppressed while the vendor mask is
  active). Once the host has set this parameter, the vendor mask owns those
  LEDs; last SET wins. Auto LED updates in app_shield go through
  uiAutoLedProg()/uiAutoLedErr() and are ignored while the mask is active.
  Bare frontend: inline no-ops (parameter still stored/read back).
*/
void uiStatusLeds(Session& s, uint8_t mask);
void uiAutoLedProg(bool on);
void uiAutoLedErr(bool on);

/* STKdump trace hooks (no-ops unless s.STKdump is set) */
void uiTraceCommand(Session& s, uint8_t cmd);
void uiTraceParam(Session& s, uint8_t param);
void uiTraceHex(Session& s, uint32_t value, char suffix);
void uiTraceLine(Session& s, const char* text);

#else

inline void uiBegin() {}
inline void uiPrintLogo() {}
inline void uiShowVTarget() {}
inline void uiAnalogInit() {}
inline void uiHeartbeat() {}
inline void uiViewMcu(const Session&, uint8_t, uint8_t, bool, const char*) {}
inline void uiPrintInfo(const Session&, bool, const char*) {}
inline void uiStatusLeds(Session&, uint8_t) {}
inline void uiAutoLedProg(bool) {}
inline void uiAutoLedErr(bool) {}
inline void uiTraceCommand(Session&, uint8_t) {}
inline void uiTraceParam(Session&, uint8_t) {}
inline void uiTraceHex(Session&, uint32_t, char) {}
inline void uiTraceLine(Session&, const char*) {}

#endif
