/*
  hvpp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVPP (high voltage parallel programming) low-level bus helpers. They operate
  on the session pin profiles (Session::HVPP / Session::currentMCU) and the
  selected frontend.

  Bus cycles are driven by the 32-byte control stack (AVR068 / ScratchMonkey
  pp_controlstack): 8 operation groups x 4 byte-select entries, indexed as
  group + byteSel. Session::controlStack is used when the host uploaded it
  (controlStackLoaded == true); otherwise the built-in standard ATmega8/64/
  ATmega328 default stack is used.
*/

#pragma once

#include <stdint.h>

struct Session;

// Operation group base indices (byteSel is added).
enum HvppStackOp : uint8_t {
  HVPP_OP_LOAD_ADDR = 0,
  HVPP_OP_LOAD_DATA = 4,
  HVPP_OP_LOAD_CMD = 8,
  HVPP_OP_DONE = 12,
  HVPP_OP_COMMIT_DATA = 16,
  HVPP_OP_ENABLE_READ = 20,
  HVPP_OP_PAGE_LOAD = 24,
  HVPP_OP_INIT = 28
};

// Byte-select offsets: low, high, extended, extended2.
enum HvppByteSel : uint8_t {
  HVPP_BS_LOW = 0,
  HVPP_BS_HIGH = 1,
  HVPP_BS_EXT = 2,
  HVPP_BS_EXT2 = 3
};

// Active control-stack byte (uploaded Session::controlStack when loaded,
// otherwise the built-in default stack), index 0..31.
uint8_t hvppControlStackByte(const Session& s, uint8_t index);

// Drive all 7 HVPP control pins from activeStack[opIndex + byteSel] (bit0 BS2,
// bit1 unused, bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1, bit7 PAGEL;
// levels not inverted) with strobe-safe sequencing: active strobes from the
// previous pattern are released first (holding BS/XA), non-strobe fields are
// updated with all strobes inactive, then new strobes are asserted; each phase
// settles >=1 us. Uses the frontend atomic control hook when available.
void applyHvppControls(Session& s, uint8_t opIndex, uint8_t byteSel);

// Stack-driven bus primitives.
// A. PP Load Command: data output, kLoadCommand low, XTAL pulse.
void loadCommand(Session& s, uint8_t command);
// B/G. PP Load Address byte: data output, kLoadAddr byteSel, XTAL pulse.
void loadAddress(Session& s, uint8_t address, uint8_t byteSel = HVPP_BS_LOW);
// C/D. Load data: data output, kLoadData byteSel, XTAL pulse.
void loadData(Session& s, uint8_t data, uint8_t byteSel = HVPP_BS_LOW);
// Page latch pulse: kPageLoad byteSel then kDone byteSel (PAGEL pulse).
void pageLoad(Session& s, uint8_t byteSel);
// E. Read byte: data input, kLoadData byteSel, kEnableRead byteSel (OE low),
// >=1 us access wait, sample bus, kDone low (OE high), then restore the data
// bus to output/idle (0x00).
uint8_t readByte(Session& s, uint8_t byteSel);

// 8-bit data bus helpers (also used by setupHVxP / EnterProgMode_PP)
void dataMode(Session& s, uint8_t mode);
void dataWrite(Session& s, uint8_t value);
uint8_t dataRead(const Session& s);

// XTAL1 pulse with setup/high/low/hold delays (>=1 us each phase).
void toggleXTAL(Session& s);

// WR commit pulse: kDone byteSel, kCommitData byteSel, pulse delay (ms or
// 1 us), kDone byteSel.
void commitWrite(Session& s, uint8_t pulseWidth = 0,
                 uint8_t byteSel = HVPP_BS_LOW);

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
