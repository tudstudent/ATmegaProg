/*
  hvsp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP low-level helpers. Compiled on both frontends (shield ZIF HVSP or
  bare direct HVSP header wiring presets with external target VCC).
*/

#include "../config.h"


#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "hvsp.h"

bool hvspAttiny15Mode(const Session& s) {
  return s.STKP_latchCycles >= 16;
}

namespace {

// ATtiny15L 16-pulse-per-bit HVSP transfer (ATtiny15L datasheet 1187H,
// High-voltage Serial Programming, Table 25/Table 26/Figure 31):
// - same 11 logical bit slots as standard HVSP: P0 leading 0, P1..P8
//   data/instruction bits MSB-first on SDI/SII, P9/P10 stop zeros;
// - each logical bit is clocked by 16 SCI (PB3) pulses; SDI/SII are valid
//   before the 8th rising edge and held through the group, SDO (PB2) is
//   valid after the 9th rising edge.
uint8_t doubleTransferAttiny15(Session& s, uint8_t d, uint8_t i) {
  uint8_t o = 0;
  const uint8_t pulseWidth = 4;  // 4 us high/low; datasheet min 25 ns
  const uint8_t pulsesPerBit = 16;
  for (uint8_t bit = 0; bit < 11; bit++) {
    bool dBit = false;
    bool iBit = false;
    if (bit >= 1 && bit <= 8) {
      dBit = (d & 0x80) != 0;
      iBit = (i & 0x80) != 0;
      d = (uint8_t)(d << 1);
      i = (uint8_t)(i << 1);
    }
    zifWrite(s.HVSP.SCI, false);
    zifWrite(s.HVSP.SDI, dBit);
    zifWrite(s.HVSP.SII, iBit);
    halDelayUs(pulseWidth);
    for (uint8_t pulse = 1; pulse <= pulsesPerBit; pulse++) {
      zifWrite(s.HVSP.SCI, true);
      halDelayUs(pulseWidth);
      if (pulse == 9 && bit <= 7) {
        o = (uint8_t)((o << 1) | (zifRead(s.HVSP.SDO) ? 1 : 0));
      }
      zifWrite(s.HVSP.SCI, false);
      halDelayUs(pulseWidth);
    }
  }
  zifWrite(s.HVSP.SDI, false);
  zifWrite(s.HVSP.SII, false);
  return o;
}

}  // namespace

uint8_t doubleTransfer(Session& s, uint8_t d, uint8_t i) {
  if (hvspAttiny15Mode(s)) return doubleTransferAttiny15(s, d, i);
  uint8_t o = 0;  // initialized: first shift must not read indeterminate bits
  const uint8_t pulseWidth = 4;  // legacy 4 us pulse width
  // 11 clocks: leading 0 (P0, sampled as SDO bit7), 8 data/instruction bits
  // MSB-first on SDI/SII (P1..P8, sampled as SDO bits6..0 on P1..P7), two
  // stop zero bits P9/P10 (standard AVR HVSP serial timing).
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
  const uint8_t cycles = hvspAttiny15Mode(s) ? 16 : 1;
  for (uint8_t c = 0; c < cycles; c++) {
    zifWrite(s.HVSP.SCI, true);
    halDelayUs(10);
    zifWrite(s.HVSP.SCI, false);
    halDelayUs(10);
  }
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
