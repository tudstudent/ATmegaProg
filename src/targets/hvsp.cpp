/*
  hvsp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP low-level helpers. Compiled for the shield frontend only; the bare
  ATmega64A fixture is HVPP-only and compiles this translation unit empty.
*/

#include "../config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "hvsp.h"

uint8_t doubleTransfer(Session& s, uint8_t d, uint8_t i) {
  uint8_t o = 0;  // initialized: first shift must not read indeterminate bits
  const uint8_t pulseWidth = 4;  // legacy 4 us pulse width
  // 11 clocks: leading 0 (P0, sampled as SDO bit7), 8 data/instruction bits
  // MSB-first on SDI/SII (P1..P8, sampled as SDO bits6..0 on P1..P7), two
  // stop zero bits P9/P10. This matches ScratchMonkey HVSPBit Transfer().
  zifWrite(s.HVSP.SCI, true);
  halDelayUs(pulseWidth);
  for (uint8_t j = 0; j < 8; j++) {
    o = (o << 1) | (zifRead(s.HVSP.SDO) ? 1 : 0);
    zifWrite(s.HVSP.SDI, (d & 0x80) ? true : false);
    d = (uint8_t)(d << 1);
    zifWrite(s.HVSP.SII, (i & 0x80) ? true : false);
    i = (uint8_t)(i << 1);
    zifWrite(s.HVSP.SCI, false);
    halDelayUs(pulseWidth);
    zifWrite(s.HVSP.SCI, true);
    halDelayUs(pulseWidth);
  }
  zifWrite(s.HVSP.SDI, false);
  zifWrite(s.HVSP.SII, false);

  // Two stop clocks (data/instruction lines held low).
  zifWrite(s.HVSP.SCI, false);
  halDelayUs(pulseWidth);
  zifWrite(s.HVSP.SCI, true);
  halDelayUs(pulseWidth);
  zifWrite(s.HVSP.SCI, false);
  halDelayUs(pulseWidth);
  zifWrite(s.HVSP.SCI, true);
  halDelayUs(pulseWidth);
  zifWrite(s.HVSP.SCI, false);
  halDelayUs(pulseWidth);
  return o;
}

void toggleSCI(Session& s) {
  zifWrite(s.HVSP.SCI, true);
  halDelayUs(10);
  zifWrite(s.HVSP.SCI, false);
  halDelayUs(10);
}

bool hvspWaitReady(Session& s, uint8_t pollTimeoutMs) {
  if (pollTimeoutMs == 0) return true;  // host asked not to poll
  const uint32_t timeoutUs = (uint32_t)pollTimeoutMs * 1000UL;
  uint32_t waitedUs = 0;
  for (;;) {
    if (zifRead(s.HVSP.SDO)) return true;
    if (waitedUs >= timeoutUs) return false;
    halDelayUs(10);
    waitedUs += 10;
  }
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
