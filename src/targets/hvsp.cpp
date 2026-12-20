/*
  hvsp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP low-level helpers, moved verbatim from stk500v2.h / avr_setup.h.
*/

#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "hvsp.h"

uint8_t doubleTransfer(Session& s, uint8_t d, uint8_t i) {
  uint8_t o;
  uint8_t pulseWidth = 4;
  zifWrite(s.HVSP.SCI, true);
  halDelayUs(pulseWidth);
  for (uint8_t j = 0; j < 8; j++) {
    o = (o << 1) | zifRead(s.HVSP.SDO);
    zifWrite(s.HVSP.SDI, (d & 0x80) ? true : false);
    d = d << 1;
    zifWrite(s.HVSP.SII, (i & 0x80) ? true : false);
    i = i << 1;
    zifWrite(s.HVSP.SCI, false);
    halDelayUs(pulseWidth);
    zifWrite(s.HVSP.SCI, true);
    halDelayUs(pulseWidth);
  }
  zifWrite(s.HVSP.SDI, false);
  zifWrite(s.HVSP.SII, false);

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
  halDelayUs(1);
  zifWrite(s.HVSP.SCI, false);
  halDelayUs(1);
}
