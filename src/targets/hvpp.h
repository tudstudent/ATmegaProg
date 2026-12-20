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
