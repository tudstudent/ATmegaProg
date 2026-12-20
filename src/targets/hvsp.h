/*
  hvsp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP (high voltage serial programming) low-level helpers for both
  frontends (shield ZIF HVSP package or bare direct HVSP header).
*/

#pragma once

#include <stdint.h>

struct Session;

// One 11-clock HVSP transfer: leading 0, 8 instruction bits on SII and 8
// data bits on SDI (MSB first), two stop zero bits; returns the 8 SDO bits
// sampled on the first 8 clocks (MSB first). Pulse width 4 us.
uint8_t doubleTransfer(Session& s, uint8_t d, uint8_t i);

// One SCI synchronization pulse (high 10 us, low 10 us), ScratchMonkey HVSP
// Setup parity; used synchCycles times during ENTER.
void toggleSCI(Session& s);

/*
  Wait for the HVSP target SDO ready line after a programming operation.

  pollTimeoutMs == 0: polling disabled -> return true immediately (no delay).
  Otherwise poll SDO every 10 us (ready = SDO high) until SDO is high or the
  accumulated poll time reaches exactly pollTimeoutMs * 1000 us.
*/
bool hvspWaitReady(Session& s, uint8_t pollTimeoutMs);
