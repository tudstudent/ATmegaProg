/*
  hvsp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP (high voltage serial programming) low-level helpers for both
  frontends (shield ZIF HVSP package or bare direct HVSP header).
*/

#pragma once

#include <stdint.h>

struct Session;

// ATtiny15L HVSP requires 16 external SCI (PB3) pulses per internal clock bit
// (ATtiny15L datasheet 1187H, "High-voltage Serial Programming" / Table 26 /
// Figure 31): SDI/SII are latched on the 8th rising edge and SDO is valid
// after the 9th rising edge of each 16-pulse group. avrdude's t15 part
// definition sets latchcycles = 16 (src/avrdude.conf.in), passed in
// ENTER_PROGMODE_HVSP body byte 4; all other HVSP parts use 1. A latchCycles
// value >= 16 therefore enables the ATtiny15 16-pulse SCI clock mode.
bool hvspAttiny15Mode(const Session& s);

// One 11-bit HVSP transfer: leading 0, 8 instruction bits on SII and 8
// data bits on SDI (MSB first), two stop zero bits; returns the 8 SDO bits
// sampled on the first 8 clocks (MSB first). Pulse width 4 us. In ATtiny15
// mode each of the 11 logical bits is clocked by a 16-pulse SCI burst.
uint8_t doubleTransfer(Session& s, uint8_t d, uint8_t i);

// One SCI synchronization clock (high 10 us, low 10 us); used synchCycles
// times during ENTER. In ATtiny15 mode one logical clock is 16 SCI pulses.
void toggleSCI(Session& s);

/*
  Wait for the HVSP target SDO ready line after a programming operation.

  pollTimeoutMs == 0: polling disabled -> return true immediately (no delay).
  Otherwise poll SDO every 10 us (ready = SDO high) until SDO is high or the
  accumulated poll time reaches exactly pollTimeoutMs * 1000 us.
*/
bool hvspWaitReady(Session& s, uint8_t pollTimeoutMs);
