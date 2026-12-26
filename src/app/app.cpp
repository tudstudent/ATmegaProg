/*
  app.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Application glue: owns the single static Session (never on the stack),
  initializes serial/frontend and pumps the STK500v2 parser.
  setup()/loop() bodies from ATmegaProg.ino, split by frontend.
*/

#include "../config.h"
#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../protocol/parser.h"
#include "app.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "app_shield.h"
#endif

/* Consolidated mutable state (was scattered globals). Static => .bss, never on the stack. */
static Session g_session;

void appInit() {
  sessionInitDefaults(g_session);
  halSerialBegin(BAUDRATE);

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  appShieldInit(g_session);
#else
  frontendInit();
  // No target package is assumed: HVPP uses the target-independent fixed
  // signal fixture, HVSP selects its profile on ENTER, and ISP/XPROG use
  // their dedicated direct headers.
  g_session.progMode = STK_PROGMODE_NONE;
  g_session.STKError = 0;
#endif
}

void appPoll() {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  appShieldPoll(g_session);
#else
  // Drain all pending UART bytes per poll so 1 Mbaud custom-16U2 frames
  // (up to 266-byte PROGRAM_FLASH pages) do not overrun the RX buffer.
  while (halSerialAvailable()) {
    stk500v2Process(g_session, halSerialRead());
  }
#endif
}
