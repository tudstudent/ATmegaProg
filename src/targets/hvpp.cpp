/*
  hvpp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVPP low-level bus helpers, moved from stk500v2.h / avr_setup.h.
  Hardened: readByte waits 1 us after OE low before sampling the data bus,
  and ppWaitReady() implements the exact-timeout RDY/BSY poll helper.
*/

#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "hvpp.h"

// A. PP Load Command
void loadCommand(Session& s, uint8_t command) {
  zifWrite(s.HVPP.BS1, false);
  zifWrite(s.HVPP.BS2, false);
  zifWrite(s.HVPP.XA1, true);
  zifWrite(s.HVPP.XA0, false);
  dataMode(s, HAL_OUTPUT);
  dataWrite(s, command);
  toggleXTAL(s);
}

// B/G. PP Load Address byte
void loadAddress(Session& s, uint8_t address, bool high) {
  zifWrite(s.HVPP.XA1, false);
  zifWrite(s.HVPP.XA0, false);
  zifWrite(s.HVPP.BS1, high);
  dataWrite(s, address);
  toggleXTAL(s);
}

// C/D. Load data
void loadData(Session& s, uint8_t data, bool high) {
  zifWrite(s.HVPP.XA1, false);
  zifWrite(s.HVPP.XA0, true);
  zifWrite(s.HVPP.BS1, high);
  dataWrite(s, data);
  toggleXTAL(s);
}

// E. Read byte
uint8_t readByte(Session& s, bool BS1) {
  dataMode(s, HAL_INPUT);
  zifWrite(s.HVPP.BS1, BS1);
  zifWrite(s.HVPP.OE,  false);
  halDelayUs(1);          // OE access time: let the target drive the data bus
  uint8_t val = dataRead(s);
  zifWrite(s.HVPP.OE,  true);
  return val;
}

// Fast setup of the whole 8-bit data bus
void dataMode(Session& s, uint8_t mode) {
  if (s.HVPP.DATA[0] == 0) return;
  for (int i = 0; i < 8; i++) zifMode(s.HVPP.DATA[i], mode);
}

void dataWrite(Session& s, uint8_t value) {
  for (int i = 0; i < 8; i++) {
    zifWrite(s.HVPP.DATA[i], (value >> i) & 0x01);
  }
}

uint8_t dataRead(const Session& s) {
  uint8_t value = 0;
  for (int i = 0; i < 8; i++) {
    if (zifRead(s.HVPP.DATA[i])) value |= (1 << i);
  }
  return value;
}

void toggleXTAL(Session& s) {
  zifWrite(s.currentMCU.XTAL, true);
  halDelayUs(1);
  zifWrite(s.currentMCU.XTAL, false);
  halDelayUs(1);
}

void commitWrite(Session& s, uint8_t pulseWidth) {
  zifWrite(s.HVPP.WR, false);
  if (pulseWidth) halDelayMs(pulseWidth);
  else halDelayUs(1);
  zifWrite(s.HVPP.WR, true);
}

bool ppWaitReady(Session& s, uint8_t pollTimeoutMs) {
  if (pollTimeoutMs == 0) return true;  // host asked not to poll
  const uint32_t timeoutUs = (uint32_t)pollTimeoutMs * 1000UL;
  uint32_t waitedUs = 0;
  for (;;) {
    if (zifRead(s.HVPP.RDY)) return true;
    if (waitedUs >= timeoutUs) return false;
    halDelayUs(10);
    waitedUs += 10;
  }
}
