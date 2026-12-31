/*
  hvpp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVPP bus helpers driven by the 32-byte ScratchMonkey/AVR068 control stack
  (Session::controlStack when uploaded via CMD_SET_CONTROL_STACK, otherwise
  the built-in standard ATmega8/64/ATmega328 default stack). The 8-bit data
  bus uses the frontend's atomic port fast path when available (bare fixture)
  and falls back to per-pin zif calls otherwise (shield / nonstandard pins).
  The 7 control pins use an atomic port fast path on the bare fixed-signal
  fixture (all on PORTC) and a strobe-ordered per-pin fallback elsewhere.
  Control transitions are phase-sequenced so byte-select/address fields are
  stable before any strobe edge and held after strobe release, with real
  >=1 us settle/access delays (DS8160 Table 32-7). ppWaitReady() keeps the
  exact-timeout RDY/BSY poll semantics.
*/

#include "../hal/hal.h"
#include "../hal/pgm_compat.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "hvpp.h"

// Standard avrdude/ScratchMonkey pp_controlstack for ATmega8/64/ATmega328:
// 8 operation groups x 4 byte-select entries (low, high, ext, ext2).
// PROGMEM keeps it out of RAM. kInit (all-zero) is applied during HVPP entry
// before HV is switched on, and kDone is applied as the post-entry idle state.
static const uint8_t kDefaultControlStack[32] PROGMEM = {
    0x0e, 0x1e, 0x0f, 0x1f,  // kLoadAddr    low, high, ext, ext2
    0x2e, 0x3e, 0x2f, 0x3f,  // kLoadData
    0x4e, 0x5e, 0x4f, 0x5f,  // kLoadCommand
    0x6e, 0x7e, 0x6f, 0x7f,  // kDone
    0x66, 0x76, 0x67, 0x77,  // kCommitData
    0x6a, 0x7a, 0x6b, 0x7b,  // kEnableRead
    0xbe, 0xfd, 0x00, 0x01,  // kPageLoad
    0x00, 0x00, 0x00, 0x00   // kInit
};

namespace {

// Control-stack bit masks (levels not inverted):
//   bit0 BS2, bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1, bit7 PAGEL.
const uint8_t kCtrlStrobeMask = 0x8C;  // PAGEL (bit7), WR (bit3), OE (bit2)

// True when a pattern has any active strobe: OE or WR low, or PAGEL high.
bool strobeActive(uint8_t p) {
  return (p & 0x04) == 0 || (p & 0x08) == 0 || (p & 0x80) != 0;
}

// Same non-strobe (BS/XA) fields with every strobe inactive:
// OE=1, WR=1, PAGEL=0.
uint8_t strobesInactive(uint8_t p) {
  return (uint8_t)((p & (uint8_t)~kCtrlStrobeMask) | 0x0C);
}

// Write one complete control pattern. Fast atomic hook when the frontend's
// control pins share a port (bare PORTC); otherwise the ordered per-pin
// fallback writes byte-select/address lines first, then strobes.
void writeControlsRaw(Session& s, uint8_t p) {
  const uint8_t pins[7] = {s.HVPP.BS2,  s.HVPP.BS1,  s.HVPP.XA0, s.HVPP.XA1,
                           s.HVPP.PAGEL, s.HVPP.OE,  s.HVPP.WR};
  if (frontendFastControlWrite(pins, p)) {
    s.hvppCtrlState = p;
    s.hvppCtrlValid = true;
    return;
  }
  // Non-strobe fields first so byte selects/address are stable before any
  // strobe edge; strobes (PAGEL, OE, WR) follow.
  zifWrite(s.HVPP.BS2, (p & 0x01) != 0);
  zifWrite(s.HVPP.BS1, (p & 0x10) != 0);
  zifWrite(s.HVPP.XA0, (p & 0x20) != 0);
  zifWrite(s.HVPP.XA1, (p & 0x40) != 0);
  zifWrite(s.HVPP.PAGEL, (p & 0x80) != 0);
  zifWrite(s.HVPP.OE, (p & 0x04) != 0);
  zifWrite(s.HVPP.WR, (p & 0x08) != 0);
  s.hvppCtrlState = p;
  s.hvppCtrlValid = true;
}

}  // namespace

uint8_t hvppControlStackByte(const Session& s, uint8_t index) {
  if (s.controlStackLoaded) return s.controlStack[index];
  return pgm_read_byte(&kDefaultControlStack[index]);
}

void applyHvppControls(Session& s, uint8_t opIndex, uint8_t byteSel) {
  const uint8_t p = hvppControlStackByte(s, (uint8_t)(opIndex + byteSel));
  if (s.hvppCtrlValid && s.hvppCtrlState == p) {
    halDelayUs(1);
    return;
  }

  // Phase 1: release any active strobe from the previous pattern while
  // holding the previous BS/XA levels, then settle >=1 us. This provides
  // minimum strobe high/low width and BS hold after PAGEL/WR release
  // (DS8160 Table 32-7: tPHPL/tWLWH >=150 ns, tPLBX/tWLBX >=67 ns).
  if (s.hvppCtrlValid && strobeActive(s.hvppCtrlState)) {
    writeControlsRaw(s, strobesInactive(s.hvppCtrlState));
    halDelayUs(1);
  }

  // Phase 2: change byte-select/address fields with all strobes inactive,
  // then settle >=1 us before any new strobe edge (tBVPH/tBVWL/tPLWL/
  // tDVXH >=67 ns). When p has no active strobe this is the final state.
  const uint8_t setup = strobesInactive(p);
  if (!s.hvppCtrlValid || s.hvppCtrlState != setup) {
    writeControlsRaw(s, setup);
    halDelayUs(1);
  }

  // Phase 3: assert the requested strobes (full pattern write) and settle
  // >=1 us for minimum strobe width, read access and control/data setup.
  if (strobeActive(p)) {
    writeControlsRaw(s, p);
    halDelayUs(1);
  }
}

// A. PP Load Command
void loadCommand(Session& s, uint8_t command) {
  dataMode(s, HAL_OUTPUT);
  applyHvppControls(s, HVPP_OP_LOAD_CMD, HVPP_BS_LOW);
  dataWrite(s, command);
  toggleXTAL(s);
}

// B/G. PP Load Address byte
void loadAddress(Session& s, uint8_t address, uint8_t byteSel) {
  dataMode(s, HAL_OUTPUT);
  applyHvppControls(s, HVPP_OP_LOAD_ADDR, byteSel);
  dataWrite(s, address);
  toggleXTAL(s);
}

// C/D. Load data
void loadData(Session& s, uint8_t data, uint8_t byteSel) {
  dataMode(s, HAL_OUTPUT);
  applyHvppControls(s, HVPP_OP_LOAD_DATA, byteSel);
  dataWrite(s, data);
  toggleXTAL(s);
}

// Page latch pulse using the stack kPageLoad / kDone patterns. The phase
// sequencer releases PAGEL while holding the kPageLoad BS/XA levels for
// >=1 us before applying kDone, satisfying tPLBX (BS hold after PAGEL low).
void pageLoad(Session& s, uint8_t byteSel) {
  applyHvppControls(s, HVPP_OP_PAGE_LOAD, byteSel);
  applyHvppControls(s, HVPP_OP_DONE, byteSel);
}

// E. Read byte: data input, kLoadData byteSel, kEnableRead byteSel (OE low),
// >=1 us OE access wait (covers tOLDV <=250 ns), sample bus, kDone low
// (OE high, covers tOHDZ <=250 ns via the release settle), then restore the
// data bus to output/idle (ScratchMonkey parity).
uint8_t readByte(Session& s, uint8_t byteSel) {
  dataMode(s, HAL_INPUT);
  applyHvppControls(s, HVPP_OP_LOAD_DATA, byteSel);
  applyHvppControls(s, HVPP_OP_ENABLE_READ, byteSel);
  halDelayUs(1);          // OE access time: let the target drive the data bus
  uint8_t val = dataRead(s);
  applyHvppControls(s, HVPP_OP_DONE, HVPP_BS_LOW);
  dataMode(s, HAL_OUTPUT);
  dataWrite(s, 0x00);
  return val;
}

// Fast setup of the whole 8-bit data bus: atomic frontend fast path when the
// session's data pins match the frontend's fixed bus, else per-pin fallback.
void dataMode(Session& s, uint8_t mode) {
  if (s.HVPP.DATA[0] == 0) return;
  if (frontendFastDataMode(s.HVPP.DATA, mode)) return;
  for (int i = 0; i < 8; i++) zifMode(s.HVPP.DATA[i], mode);
}

void dataWrite(Session& s, uint8_t value) {
  if (frontendFastDataWrite(s.HVPP.DATA, value)) return;
  for (int i = 0; i < 8; i++) {
    zifWrite(s.HVPP.DATA[i], (value >> i) & 0x01);
  }
}

uint8_t dataRead(const Session& s) {
  uint8_t value = 0;
  if (frontendFastDataRead(s.HVPP.DATA, value)) return value;
  for (int i = 0; i < 8; i++) {
    if (zifRead(s.HVPP.DATA[i])) value |= (1 << i);
  }
  return value;
}

// XTAL1 load cycle with DS8160 Table 32-7 timing: data/control valid
// >=67 ns before XTAL1 high (tDVXH), XTAL1 high width >=150 ns (tXHXL),
// XTAL1 low time >=200 ns (tXLXH) and data hold >=67 ns (tXLDX). Each
// halDelayUs(1) is a real >=1 us wait in firmware (hal_avr.h).
void toggleXTAL(Session& s) {
  halDelayUs(1);
  zifWrite(s.currentMCU.XTAL, true);
  halDelayUs(1);
  zifWrite(s.currentMCU.XTAL, false);
  halDelayUs(1);
}

void commitWrite(Session& s, uint8_t pulseWidth, uint8_t byteSel) {
  applyHvppControls(s, HVPP_OP_DONE, byteSel);
  applyHvppControls(s, HVPP_OP_COMMIT_DATA, byteSel);
  if (pulseWidth) halDelayMs(pulseWidth);
  else halDelayUs(1);
  applyHvppControls(s, HVPP_OP_DONE, byteSel);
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
