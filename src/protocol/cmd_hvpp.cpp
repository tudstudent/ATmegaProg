/*
  cmd_hvpp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVPP commands 0x20-0x2C.

  Hardened rules:
  - Every PP data/control command (0x22-0x2C) and LEAVE_PP require an active
    HVPP session (Session::progMode == STK_PROGMODE_HVPP, set by ENTER_PP);
    otherwise they fail with STATUS_CMD_FAILED and no pin activity. ENTER_PP
    itself only validates its body length (>= 8) before the package check.
  - Body lengths are validated before any field is read; malformed/truncated
    requests fail with STATUS_CMD_FAILED, STKError = cmd and no pin activity.
  - RDY/BSY polling goes through ppWaitReady() (pollTimeout 0 disables polling
    and succeeds; otherwise exact millisecond timeout -> STATUS_RDY_BSY_TOUT).
  - Bus cycles are driven by the ScratchMonkey/AVR068 control stack through
    the stack primitives in targets/hvpp.cpp (Session::controlStack when the
    host uploaded one, else the built-in default stack). ENTER_PP/LEAVE_PP
    pin sequencing is unchanged; kInit is not applied on entry.
*/

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/package_db.h"
#include "../targets/hvpp.h"
#include "commands_internal.h"
#include "parser.h"
#include "respond.h"

namespace {

// Maximum read payload: cmd + data + trailing status must fit the 275-byte
// STK500v2 response body limit -> 272 data bytes.
const uint16_t kPpMaxReadSize = STK_MAX_REQUEST_BODY - 3;

uint16_t readBe16(uint8_t hi, uint8_t lo) {
  return (uint16_t)(((uint16_t)hi << 8) | lo);
}

bool requireLength(Session& s, uint16_t minLength) {
  if (s.msgLength < minLength) {
    respondFailed(s);
    return false;
  }
  return true;
}

// PP data/control commands only run inside an entered HVPP session.
bool validatePp(Session& s, uint16_t minLength) {
  if (s.progMode != STK_PROGMODE_HVPP) {
    respondFailed(s);
    return false;
  }
  return requireLength(s, minLength);
}

}  // namespace

void handleEnterProgmodePp(Session& s) {
  if (!requireLength(s, 8)) return;

  // If current MCU package is none, disable progmode and answer timeout
  if (!s.currentMCUpackage) {
    respondError(s, STATUS_CMD_TOUT);
    return;
  }

  s.STKP_stabDelay =    s.msgBuffer[1];   // 100 ms used for pin stabilization
  s.STKP_progModeDelay= s.msgBuffer[2];   // 0 ms Delay in connection with the EnterProgMode
  s.STKP_latchCycles =  s.msgBuffer[3];   // 5 Number of xtal cycles used to latch OSCCAL
  s.STKP_toggleVtg =    s.msgBuffer[4];   // 1 Toggle Vtg when entering prog.mode (0=no, 1=yes).
                                      // For parts with RSTDSBL functionality
  s.STKP_powerOffDelay= s.msgBuffer[5];   // 15 ms Power-off delay. Additional delay after Vtg is turned off
  s.STKP_resetDelayMs = s.msgBuffer[6];   // 1 ms Additional delay between Vtg is turned on and reset goes high.
  s.STKP_resetDelayUs = s.msgBuffer[7];   // 0 x10us Additional delay between Vtg is turned on and
                        // reset goes high. Total delay is RSTDELAY #1 (ms) + RSTDELAY #2 (us x 10)

  // 1. Pin preparation / load fixture or ZIF package profile
  setupHVxP(s, s.currentMCUpackage);

  dataMode(s, HAL_OUTPUT);
  dataWrite(s, 0x00);

  // 2. Target power present, RESET held low.
  //    Stock shield: zifWrite drives the VCC ZIF pin high.
  //    Bare fixture: VCC logical pin write is a no-op (GPP CH2 supplies 5 V);
  //    frontendResetLow() drives D40 high to sink RESET.
  frontendResetLow(s.currentMCU.RESET, true);
  zifWrite(s.currentMCU.VCC1, true);          // Zapni VCC (5V)
  if (s.currentMCU.VCC2)
    zifWrite(s.currentMCU.VCC2, true);
  halDelayUs(100);                   // Stabilizácia

  // 2b. ATmega64A HVPP entry requires XTAL1 toggled at least 6 times
  //     while RESET is low and Prog_enable pins are 0000, before +12 V.
  uint8_t xtalCycles = s.STKP_latchCycles;
  if (xtalCycles < 6) xtalCycles = 6;
  for (uint8_t i = 0; i < xtalCycles; ++i)
    toggleXTAL(s);

  // 3. Apply 12 V to the RESET frontend (4053 on shield, D39/Q3/Q4 on bare)
  frontendHvOn(s.currentMCU.HVPP);
  halDelayUs(10);                    // Short delay on apply 12V
  if (frontendHvFault()) {                  // Shield: VPP_CSENSE; bare: always false
    frontendHvOff();
    setupHVxP(s, s.currentMCUpackage, false);
    frontendDisconnect();
    respondFailed(s);
    return;
  }

  // Honor avrdude's reset-delay parameters after +12 V is applied.
  // resetDelayMs is in ms; resetDelayUs is in 0.1 ms units (STK500v2).
  if (s.STKP_resetDelayMs) {
    halDelayMs(s.STKP_resetDelayMs);
  }
  if (s.STKP_resetDelayUs) {
    halDelayUs((uint16_t)s.STKP_resetDelayUs * 10U);
  }

  // 4. Dokončenie sekvencie vstupu
  // Niektoré čipy vyžadujú počas držania 12V krátky pulz na XTAL alebo WR
  zifWrite(s.HVPP.WR, true);
  zifWrite(s.HVPP.OE, true);

  // 5. Počkáme, kým čip potvrdí pripravenosť (ak RDY pin existuje)
  //    Entry keeps the legacy 50 ms (5000 x 10 us) wait unchanged.
  uint16_t timeout = 5000;  // 50 ms
  while (zifRead(s.HVPP.RDY) == false && timeout > 0) {
    halDelayUs(10);
    timeout--;
  }

  s.progMode = STK_PROGMODE_HVPP;

  // Answer
  if (!timeout) {
    respondError(s, STATUS_RDY_BSY_TOUT);
  } else {
    respondOk(s);
  }
}

void handleLeaveProgmodePp(Session& s) {
  if (!validatePp(s, 1)) return;
  uiTraceLine(s, "EndPP");
  frontendHvOff();
  setupHVxP(s, s.currentMCUpackage, false);
  frontendDisconnect();

  s.progMode = STK_PROGMODE_NONE;

  s.newClear = true;
  respondOk(s);
}

void handleChipErasePp(Session& s) {
  if (!validatePp(s, 3)) return;
  const uint8_t pulseWidth = s.msgBuffer[1];
  const uint8_t pollTimeout = s.msgBuffer[2];  // ms

  loadCommand(s, 0x80);
  commitWrite(s, pulseWidth, HVPP_BS_LOW);

  if (!ppWaitReady(s, pollTimeout)) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleProgramFlashPp(Session& s) {
  if (!validatePp(s, 5)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  const uint8_t mode = s.msgBuffer[3];
  /*
    Mode bits (STK500v2 / AVR068):
      0    0 = word mode (unsupported, rejected), 1 = page mode
      1-3  page size (informational)
      4-5  no function
      6    last-page hint (accepted; loadCommand(0x00) is now always sent)
      7    0 = don't write page, 1 = commit page with WR pulse
  */
  const uint8_t pollTimeout = s.msgBuffer[4];  // ms

  // Validation before any pin activity: even size, data present, page mode.
  if ((size & 0x01) != 0 || size > (uint16_t)(s.msgLength - 5)) {
    respondFailed(s);
    return;
  }
  if ((mode & 0x01) == 0) {
    respondFailed(s);  // word mode is not supported
    return;
  }

  const uint32_t startAddress = s.STKP_address;
  bool ready = true;
  uint16_t p = 5;

  loadCommand(s, 0x10);
  for (uint16_t i = 0; i < (size >> 1); i++) {
    loadAddress(s, (uint8_t)((startAddress + i) & 0xFF), HVPP_BS_LOW);
    loadData(s, s.msgBuffer[p++], HVPP_BS_LOW);
    loadData(s, s.msgBuffer[p++], HVPP_BS_HIGH);
    pageLoad(s, HVPP_BS_HIGH);     // PAGEL latch pulse (kPageLoad/kDone high)
  }

  if (mode & 0x80) {               // WRITE PAGE
    // Commit high address comes from the page's START address, not from the
    // post-incremented STKP_address (kLoadAddr high sets BS1=1, BS2=0).
    loadAddress(s, (uint8_t)((startAddress >> 8) & 0xFF), HVPP_BS_HIGH);
    // kCommitData low pattern drives WR low with XA idle, BS1=BS2=0.
    commitWrite(s, 0, HVPP_BS_LOW);
    ready = ppWaitReady(s, pollTimeout);
  }

  s.STKP_address += (size >> 1);

  // Always leave flash programming mode (ScratchMonkey behavior; the mode
  // bit 0x40 last-page hint is accepted for compatibility but no longer
  // gates this command).
  loadCommand(s, 0x00);

  if (!ready) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadFlashPp(Session& s) {
  if (!validatePp(s, 3)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if ((size & 0x01) != 0 || size > kPpMaxReadSize) {
    respondFailed(s);
    return;
  }

  uint16_t p = 2;
  for (uint16_t i = 0; i < (size >> 1); i++) {
    loadCommand(s, 0x02);
    loadAddress(s, (uint8_t)((s.STKP_address >> 8) & 0xFF), HVPP_BS_HIGH);
    loadAddress(s, (uint8_t)(s.STKP_address & 0xFF), HVPP_BS_LOW);
    s.msgBuffer[p++] = readByte(s, HVPP_BS_LOW);
    s.msgBuffer[p++] = readByte(s, HVPP_BS_HIGH);
    s.STKP_address++;
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

void handleProgramEepromPp(Session& s) {
  if (!validatePp(s, 5)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  // Mode bits as for flash, but hosts (buggy t26) may send 0xC0: commit bit
  // set with page-load bit clear. Requiring (page | commit) accepts 0xC0.
  const uint8_t mode = s.msgBuffer[3];
  const uint8_t pollTimeout = s.msgBuffer[4];  // ms

  if (size > (uint16_t)(s.msgLength - 5)) {
    respondFailed(s);
    return;
  }
  if ((mode & (0x01 | 0x80)) == 0) {
    respondFailed(s);  // neither page-load nor commit: word mode unsupported
    return;
  }

  bool ready = true;
  uint16_t p = 5;

  loadCommand(s, 0x11);
  loadAddress(s, (uint8_t)((s.STKP_address >> 8) & 0xFF), HVPP_BS_HIGH);
  for (uint16_t i = 0; i < size; i++) {
    loadAddress(s, (uint8_t)(s.STKP_address & 0xFF), HVPP_BS_LOW);
    loadData(s, s.msgBuffer[p++], HVPP_BS_LOW);
    pageLoad(s, HVPP_BS_LOW);      // PAGEL latch pulse (kPageLoad/kDone low)
    s.STKP_address++;
  }

  if (mode & 0x80) {               // WRITE PAGE
    // kCommitData low pattern drives WR low with BS1=BS2=0, XA idle.
    commitWrite(s, 0, HVPP_BS_LOW);
    ready = ppWaitReady(s, pollTimeout);
  }

  // Always leave EEPROM programming mode.
  loadCommand(s, 0x00);

  if (!ready) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadEepromPp(Session& s) {
  if (!validatePp(s, 3)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if (size > kPpMaxReadSize) {
    respondFailed(s);
    return;
  }

  uint16_t p = 2;
  for (uint16_t i = 0; i < size; i++) {
    loadCommand(s, 0x03);
    loadAddress(s, (uint8_t)((s.STKP_address >> 8) & 0xFF), HVPP_BS_HIGH);
    loadAddress(s, (uint8_t)(s.STKP_address & 0xFF), HVPP_BS_LOW);
    s.msgBuffer[p++] = readByte(s, HVPP_BS_LOW);
    s.STKP_address++;
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

void handleProgramFusePp(Session& s) {
  if (!validatePp(s, 5)) return;
  const uint8_t fuse = s.msgBuffer[1];  // 0 = low, 1 = high, 2 = extended
  if (fuse > 2) {
    respondFailed(s);
    return;
  }
  const uint8_t data = s.msgBuffer[2];
  const uint8_t pulseWidth = s.msgBuffer[3];
  const uint8_t pollTimeout = s.msgBuffer[4];  // ms

  /*
    Write Fuse byte-select (ATmega64A datasheet BS2/BS1; stack byteSel):
      index 0, Fuse Low  : byteSel 0 (low, 0x66)  BS2=0, BS1=0
      index 1, Fuse High : byteSel 1 (high, 0x76) BS2=0, BS1=1
      index 2, Fuse Ext  : byteSel 2 (ext, 0x67)  BS2=1, BS1=0
    (The read fuse/lock table is different, see handleReadFusePp.)
  */
  const uint8_t byteSel =
      (fuse == 0) ? HVPP_BS_LOW : (fuse == 1) ? HVPP_BS_HIGH : HVPP_BS_EXT;
  loadCommand(s, 0x40);
  loadData(s, data, HVPP_BS_LOW);
  commitWrite(s, pulseWidth, byteSel);

  // Datasheet: after a fuse write restore BS1=0 and BS2=0. Applying the stack
  // kDone low pattern (default 0x6e: BS1=BS2=0, XA idle, OE/WR high) returns
  // to the idle state regardless of the commit byte-select.
  applyHvppControls(s, HVPP_OP_DONE, HVPP_BS_LOW);

  if (!ppWaitReady(s, pollTimeout)) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadFusePp(Session& s) {
  if (!validatePp(s, 2)) return;
  const uint8_t fuse = s.msgBuffer[1];  // 0 = low, 1 = high, 2 = extended
  if (fuse > 2) {
    respondFailed(s);
    return;
  }

  /*
    Read Fuse / Lock byte-select (ATmega64A datasheet BS2/BS1; stack byteSel):
      index 0, Fuse Low  : byteSel 0 (low, 0x6a)   BS2=0, BS1=0
      index 1, Fuse High : byteSel 3 (ext2, 0x7b)  BS2=1, BS1=1
      index 2, Fuse Ext  : byteSel 2 (ext, 0x6b)   BS2=1, BS1=0
      Lock bits          : byteSel 1 (high, 0x7a)  BS2=0, BS1=1
      (values are the default stack kEnableRead patterns, OE=0)
  */
  const uint8_t byteSel = (fuse == 0) ? HVPP_BS_LOW
                        : (fuse == 1) ? HVPP_BS_EXT2
                                      : HVPP_BS_EXT;
  loadCommand(s, 0x04);
  const uint8_t val = readByte(s, byteSel);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleProgramLockPp(Session& s) {
  if (!validatePp(s, 5)) return;
  const uint8_t data = s.msgBuffer[2];
  const uint8_t pulseWidth = s.msgBuffer[3];
  const uint8_t pollTimeout = s.msgBuffer[4];  // ms

  loadCommand(s, 0x20);
  loadData(s, data, HVPP_BS_LOW);
  // kCommitData low pattern drives WR low with BS1=BS2=0, XA idle.
  commitWrite(s, pulseWidth, HVPP_BS_LOW);

  if (!ppWaitReady(s, pollTimeout)) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadLockPp(Session& s) {
  if (!validatePp(s, 2)) return;

  loadCommand(s, 0x04);
  // byteSel high selects the lock bits: BS2=0, BS1=1 (0x7a with OE low).
  const uint8_t val = readByte(s, HVPP_BS_HIGH);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleReadSignaturePp(Session& s) {
  if (!validatePp(s, 2)) return;
  const uint8_t addr = s.msgBuffer[1];

  loadCommand(s, 0x08);
  loadAddress(s, addr, HVPP_BS_LOW);
  const uint8_t val = readByte(s, HVPP_BS_LOW);

  if (addr <= 2) {
    s.signature[addr] = val;      // Store signature
  }

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleReadOsccalPp(Session& s) {
  if (!validatePp(s, 2)) return;
  const uint8_t addr = s.msgBuffer[1];

  loadCommand(s, 0x08);
  loadAddress(s, addr, HVPP_BS_LOW);
  // byteSel high selects the OSCCAL/calibration byte (0x7a with OE low).
  const uint8_t val = readByte(s, HVPP_BS_HIGH);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}
