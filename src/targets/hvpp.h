/*
  hvpp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVPP (high voltage parallel programming) low-level bus helpers, moved from
  stk500v2.h and avr_setup.h. They operate on the session pin profiles
  (Session::HVPP / Session::currentMCU) and the selected frontend.
*/

#pragma once

#include <stdint.h>

struct Session;

// A. PP Load Command
void loadCommand(Session& s, uint8_t command);
// B/G. PP Load Address byte
void loadAddress(Session& s, uint8_t address, bool high = false);
// C/D. Load data
void loadData(Session& s, uint8_t data, bool high = false);
// E. Read byte
uint8_t readByte(Session& s, bool BS1);

// 8-bit data bus helpers (also used by setupHVxP / EnterProgMode_PP)
void dataMode(Session& s, uint8_t mode);
void dataWrite(Session& s, uint8_t value);
uint8_t dataRead(const Session& s);

void toggleXTAL(Session& s);
void commitWrite(Session& s, uint8_t pulseWidth = 0);

/*
  Wait for the target RDY/BSY pin after a programming operation.

  pollTimeoutMs == 0: polling disabled -> return true immediately (no delay,
  STATUS_CMD_OK response).
  Otherwise poll every 10 us until RDY reads high (return true) or the
  accumulated poll time reaches pollTimeoutMs * 1000 us (return false).

  The timeout is accumulated in microseconds from the fixed 10 us poll step,
  so virtual-time tests time out after exactly pollTimeoutMs, real hardware
  never times out early because loop overhead only adds to the wait, and the
  maximum (255 ms) is far below 32-bit millisecond rollover.
*/
bool ppWaitReady(Session& s, uint8_t pollTimeoutMs);
