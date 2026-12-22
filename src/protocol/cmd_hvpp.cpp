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
    host uploaded one, else the built-in default stack). kInit is not applied
    on entry.
  - ENTER_PP timing: toggleVtg != 0 power-cycles target VCC (off ->
    powerOffDelay ms if nonzero -> on) on frontends that can switch VCC
    (g_frontendCaps.drivesVcc: shield ZIF VCC pins; g_frontendCaps.hasVccSwitch:
    optional bare D3/PE5 external load switch). toggleVtg == 0 leaves VCC on
    without an off pulse, as specified by AVR068. On bare without the optional
    switch target VCC is external and permanent (hardware constraint).
    stabDelay ms is added after the always-kept 100 us stabilization.
    progModeDelay ms is honored after successful RDY-ready entry (before OK).
  - LEAVE_PP honors stabDelay (byte 1) before shutdown when msgLength >= 2 and
    resetDelayMs (byte 2) after safe idle when msgLength >= 3; short frames
    (min length 1) treat absent fields as 0.
  - READ_FLASH_PP/READ_EEPROM_PP load their command once and reload the
    address high byte only when the 256-address page changes.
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

// HVPP profile used for the pin/setup tables. On the shield this is the ZIF
// package selected by the UI/host. On the bare frontend it is always the
// target-independent fixed-signal fixture (D22-D40); the target's package
// pins are mapped to those signals by the user's passive adapter.
uint8_t hvppProfile(const Session& s) {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  (void)s;
  return ATMEGAPROG_BARE_HVPP_PROFILE;
#else
  return s.currentMCUpackage;
#endif
}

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

// READ_FLASH/READ_EEPROM optimization: the command is loaded once; the
// address high byte only needs reloading when the 256-address page changes.
// prevPage starts at 0x100 (outside the 0..255 page range) so a first page
// 0xFF is loaded too.
void loadReadPageIfChanged(Session& s, uint16_t& prevPage) {
  const uint16_t page = (uint16_t)((s.STKP_address >> 8) & 0xFF);
  if (page != prevPage) {
    loadAddress(s, (uint8_t)page, HVPP_BS_HIGH);
    prevPage = page;
  }
}

}  // namespace

void handleEnterProgmodePp(Session& s) {
  if (!requireLength(s, 8)) return;
  // Legacy CMD_SET_DEVICE_PARAMETERS parMode=0 means pseudo-parallel/serial
  // only; the HVPP engine implements full parallel entry (parMode=1).
  if (!legacyParallelAllowed(s)) {
    respondFailed(s);
    return;
  }

  const uint8_t profile = hvppProfile(s);
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  // The bare fixed-signal HVPP fixture is package profile 10; select it as
  // the active session package so virtual card/status queries deterministically
  // report the fixture profile (0x05/0xF1) and never carry over stale HVSP
  // preset 12/13 state from a previous session.
  s.currentMCUpackage = profile;
#endif
  // On the shield, no ZIF package selected -> timeout. On the bare frontend
  // the fixed-signal fixture is always available for any HVPP target.
  if (!profile) {
    respondError(s, STATUS_CMD_TOUT);
    return;
  }

  s.STKP_stabDelay =    s.msgBuffer[1];   // ms used for pin stabilization (after 100 us)
  s.STKP_progModeDelay= s.msgBuffer[2];   // ms delay after successful mode entry
  s.STKP_latchCycles =  s.msgBuffer[3];   // 5 Number of xtal cycles used to latch OSCCAL
  s.STKP_toggleVtg =    s.msgBuffer[4];   // nonzero = toggle/cycle VCC on entry
  s.STKP_powerOffDelay= s.msgBuffer[5];   // ms off-delay after VCC off when toggling
  s.STKP_resetDelayMs = s.msgBuffer[6];   // ms delay between +12V applied and reset going high
  s.STKP_resetDelayUs = s.msgBuffer[7];   // x10us delay after resetDelayMs (total ms + us*10)

  // 1. Pin preparation / load fixture or ZIF package profile
  setupHVxP(s, profile);

  dataMode(s, HAL_OUTPUT);
  dataWrite(s, 0x00);

  // 2. Target power sequencing with RESET held low first.
  //    toggleVtg != 0 (AVR068): switch target VCC off, wait powerOffDelay ms
  //    if nonzero, then switch VCC on. Shield: ZIF VCC pins (drivesVcc).
  //    Bare with optional D3/PE5 load switch: frontendVccSwitch().
  //    toggleVtg == 0: VCC stays on (set up by package setup / frontendInit);
  //    no off pulse and powerOffDelay is not applicable.
  //    Bare without the optional switch: VCC is supplied permanently by the
  //    external target supply and cannot be switched (hardware constraint).
  frontendResetLow(s.currentMCU.RESET, true);
  if (s.STKP_toggleVtg) {
    if (g_frontendCaps.drivesVcc) {
      zifWrite(s.currentMCU.VCC1, false);
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, false);
      if (s.STKP_powerOffDelay) halDelayMs(s.STKP_powerOffDelay);
      zifWrite(s.currentMCU.VCC1, true);          // Zapni VCC (5V)
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, true);
    } else if (g_frontendCaps.hasVccSwitch) {
      frontendVccSwitch(false);
      if (s.STKP_powerOffDelay) halDelayMs(s.STKP_powerOffDelay);
      frontendVccSwitch(true);
    }
  } else {
    // toggleVtg == 0: no off pulse; bring target VCC up from the setup
    // low state on VCC-switching frontends.
    if (g_frontendCaps.drivesVcc) {
      zifWrite(s.currentMCU.VCC1, true);
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, true);
    } else if (g_frontendCaps.hasVccSwitch) {
      frontendVccSwitch(true);
    }
  }
  // Stabilization: keep the original 100 us power-up delay, then honor the
  // protocol stabDelay (ms) when nonzero (valid wait on both frontends).
  halDelayUs(100);                   // Stabilizácia
  if (s.STKP_stabDelay) halDelayMs(s.STKP_stabDelay);

  // 2b. HVPP entry requires XTAL1 toggled at least 6 times while RESET is
  //     low and Prog_enable pins are 0000, before +12 V (ATmega64A datasheet
  //     HVPP entry; the same 6-pulse entry sequence applies to classic
  //     ATmega/ATtiny HVPP parts). The target-specific control stack is
  //     supplied by the host (default stack or CMD_SET_CONTROL_STACK).
  uint8_t xtalCycles = s.STKP_latchCycles;
  if (xtalCycles < 6) xtalCycles = 6;
  for (uint8_t i = 0; i < xtalCycles; ++i)
    toggleXTAL(s);

  // 3. Apply 12 V to the RESET frontend (4053 on shield, D39/D40 reset driver on bare)
  frontendHvOn(s.currentMCU.HVPP);
  halDelayUs(10);                    // Short delay on apply 12V
  if (frontendHvFault()) {                  // Shield: VPP_CSENSE; bare: always false
    frontendHvOff();
    setupHVxP(s, profile, false);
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
    // progModeDelay: AVR068 delay in connection with EnterProgMode command
    // execution, applied after successful entry before any following command.
    if (s.STKP_progModeDelay) halDelayMs(s.STKP_progModeDelay);
    respondOk(s);
  }
}

void handleLeaveProgmodePp(Session& s) {
  if (!validatePp(s, 1)) return;
  // AVR068 LEAVE_PP body: [cmd, stabDelay, resetDelayMs]. Optional fields
  // default to 0 for short frames (min length 1 kept).
  const uint8_t stabDelay = s.msgLength >= 2 ? s.msgBuffer[1] : 0;
  const uint8_t resetDelayMs = s.msgLength >= 3 ? s.msgBuffer[2] : 0;
  if (stabDelay) halDelayMs(stabDelay);
  uiTraceLine(s, "EndPP");
  frontendHvOff();
  setupHVxP(s, hvppProfile(s), false);
  frontendDisconnect();

  s.progMode = STK_PROGMODE_NONE;

  s.newClear = true;
  if (resetDelayMs) halDelayMs(resetDelayMs);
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
    Mode bits (STK500v2 / AVR068 5.3.4.1):
      0    0 = byte/word mode (ATtiny28-style direct byte writes), 1 = page mode
      1-3  page size (informational)
      4-5  no function
      6    last-page hint (accepted; loadCommand(0x00) is now always sent)
      7    0 = load only, 1 = write (per byte in word mode / commit page via WR)
  */
  const uint8_t pollTimeout = s.msgBuffer[4];  // ms

  // Validation before any pin activity: even size, data present.
  if ((size & 0x01) != 0 || size > (uint16_t)(s.msgLength - 5)) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded) {
    if (!legacyFlashRangeOk(s, s.STKP_address, size)) {
      respondFailed(s);
      return;
    }
    if ((mode & 0x01) != 0 && !legacyFlashPageSizeOk(s, size)) {
      respondFailed(s);
      return;
    }
  }

  const uint32_t startAddress = s.STKP_address;
  bool ready = true;
  uint16_t p = 5;

  loadCommand(s, 0x10);
  if ((mode & 0x01) == 0) {
    // Byte/word mode (ATtiny28 datasheet "Programming the Flash"): load the
    // address high byte initially and at each 256-word boundary, load the
    // address low byte, latch each data byte and pulse WR with BS=0 then BS=1.
    bool highLoaded = false;
    uint8_t lastHigh = 0;
    const uint16_t words = (uint16_t)(size >> 1);
    for (uint16_t i = 0; i < words && ready; i++) {
      const uint32_t wordAddr = startAddress + i;
      const uint8_t hi = (uint8_t)((wordAddr >> 8) & 0xFF);
      if (!highLoaded || hi != lastHigh) {
        loadAddress(s, hi, HVPP_BS_HIGH);
        lastHigh = hi;
        highLoaded = true;
      }
      loadAddress(s, (uint8_t)(wordAddr & 0xFF), HVPP_BS_LOW);
      loadData(s, s.msgBuffer[p++], HVPP_BS_LOW);
      if (mode & 0x80) {
        commitWrite(s, 0, HVPP_BS_LOW);
        ready = ppWaitReady(s, pollTimeout);
      }
      if (!ready) break;
      loadData(s, s.msgBuffer[p++], HVPP_BS_HIGH);
      if (mode & 0x80) {
        commitWrite(s, 0, HVPP_BS_HIGH);
        ready = ppWaitReady(s, pollTimeout);
      }
    }
    s.STKP_address += words;
    loadCommand(s, 0x00);
    if (!ready) {
      respondError(s, STATUS_RDY_BSY_TOUT);
      return;
    }
    respondOk(s);
    return;
  }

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
  if (s.deviceParamsLoaded && !legacyFlashRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }

  uint16_t p = 2;
  uint16_t prevPage = 0x100;
  if (size) loadCommand(s, 0x02);  // zero-size read stays a bus no-op
  for (uint16_t i = 0; i < (size >> 1); i++) {
    loadReadPageIfChanged(s, prevPage);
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
  if (s.deviceParamsLoaded &&
      !legacyEepromRangeOk(s, s.STKP_address, size)) {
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
  if (s.deviceParamsLoaded &&
      !legacyEepromRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }

  uint16_t p = 2;
  uint16_t prevPage = 0x100;
  if (size) loadCommand(s, 0x03);  // zero-size read stays a bus no-op
  for (uint16_t i = 0; i < size; i++) {
    loadReadPageIfChanged(s, prevPage);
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
  if (fuse > 2 || !legacyFuseAllowed(s, fuse)) {
    respondFailed(s);
    return;
  }
  const uint8_t data = s.msgBuffer[2];
  const uint8_t pulseWidth = s.msgBuffer[3];
  const uint8_t pollTimeout = s.msgBuffer[4];  // ms

  /*
    Write Fuse byte-select (HVPP BS2/BS1 mapping verified with ATmega64A datasheet; stack byteSel):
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
  if (fuse > 2 || !legacyFuseAllowed(s, fuse)) {
    respondFailed(s);
    return;
  }

  /*
    Read Fuse / Lock byte-select (HVPP BS2/BS1 mapping verified with ATmega64A datasheet; stack byteSel):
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
  if (s.deviceParamsLoaded && !legacyLockAllowed(s)) {
    respondFailed(s);
    return;
  }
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
  if (s.deviceParamsLoaded && !legacyLockAllowed(s)) {
    respondFailed(s);
    return;
  }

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
