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
    host uploaded one, else the built-in default stack). kInit is applied
    during entry before HV (data bus tri-stated around HV application) and
    kDone low is applied as the post-entry idle state.
  - ENTER_PP timing (normal AVR068 path): toggleVtg != 0 power-cycles target
    VCC (off -> powerOffDelay ms if nonzero -> on) on frontends that can
    switch VCC (g_frontendCaps.drivesVcc: shield ZIF VCC pins;
    g_frontendCaps.hasVccSwitch: optional bare D3/PE5 external load switch).
    toggleVtg == 0 leaves VCC on without an off pulse, as specified by AVR068.
    On bare without the optional switch target VCC is external and permanent
    (hardware constraint). 100 us + stabDelay ms stabilization, exactly
    latchCycles XTAL1 pulses, then resetDelayMs + resetDelayUs*10 us (AVR068
    Table 5-33 RSTDELAY: between VTG on and RESET high), then RESET high/+12 V
    (frontendHvOn), 10 us, fault check, kDone idle, RDY wait. progModeDelay ms
    is honored after successful RDY-ready entry (before OK).
  - ENTER_PP alternate entry (generic host selector PARAM_HVPP_ENTRY_ALT=0x2B):
    requires a frontend that can switch VCC (drivesVcc or hasVccSwitch);
    otherwise FAILED with no pin activity. DS8160 31.6.1 alternate sequence:
    Prog_enable=0000 controls (kInit), VCC and +12 V to RESET applied together,
    wait >=100 us, kDone idle. No XTAL1 entry pulses and resetDelay is not
    inserted between simultaneous VCC/RESET (documented).
  - Failed entry (HV fault or RDY timeout) returns STATUS_CMD_FAILED (AVR068
    5.3.1 allows only OK/FAILED for ENTER_PP), sets STKError, leaves
    progMode = NONE and releases target power/bus via the safe cleanup path.
  - LEAVE_PP honors stabDelay (byte 1) before shutdown when msgLength >= 2 and
    resetDelayMs (byte 2) after safe idle when msgLength >= 3; short frames
    (min length 1) treat absent fields as 0.
  - CMD_LOAD_ADDRESS bit31 marks an extended (memory >64 KiB) address: the
    extended address byte is bits 23..16 of the 31-bit address and is loaded
    through the kLoadAddr EXT stack entry (HVPP_BS_EXT) on demand and reloaded
    when it changes; <=64 KiB behaviour/page caching is unchanged.
  - Fuse program accepts address 0..3 (low, high, ext, ext2) where allowed
    by the part/device capability; program selectors map 0..3 to
    LOW/HIGH/EXT/EXT2 byte-select entries. Fuse read accepts address 0..2
    (low, high, ext) only: classic AVR HVPP has no documented fourth (ext2)
    fuse-read selector, and index 3 is rejected rather than aliased to the
    lock-bit selector (lock is read via CMD_READ_LOCK_PP).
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

// CMD_LOAD_ADDRESS bit31: following read/write is on memory >64 KiB and the
// programmer must load the extended address byte (AVR068 5.1.5 / AVR079 3.5).
const uint32_t kPpAddrExtFlag = 0x80000000UL;
const uint32_t kPpAddrMask = 0x7FFFFFFFUL;

uint32_t ppAddressValue(const Session& s) {
  return s.STKP_address & kPpAddrMask;
}
bool ppAddressHasExt(const Session& s) {
  return (s.STKP_address & kPpAddrExtFlag) != 0;
}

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

// Failed HVPP entry cleanup: HV off, package/bus pins released, RESET held
// low (shield ZIF reset pin must be actively driven low again after the
// package pins are released; bare frontendDisconnect also asserts D40),
// session not active, response FAILED (only OK/FAILED are valid ENTER_PP
// statuses).
void failPpEntry(Session& s, uint8_t profile) {
  frontendHvOff();
  setupHVxP(s, profile, false);
  frontendResetLow(s.currentMCU.RESET, true);
  frontendDisconnect();
  s.progMode = STK_PROGMODE_NONE;
  respondFailed(s);
}

// Extended address byte (bits 23..16 of the 31-bit address) loaded through
// the stack kLoadAddr EXT entry when bit31 was set by CMD_LOAD_ADDRESS.
// Cached per command so it is only transmitted when it changes.
void loadExtAddressIfChanged(Session& s, uint32_t address, bool useExt,
                             uint8_t& loadedExt, bool& extValid) {
  if (!useExt) return;
  const uint8_t ext = (uint8_t)((address >> 16) & 0xFF);
  if (!extValid || ext != loadedExt) {
    loadAddress(s, ext, HVPP_BS_EXT);
    loadedExt = ext;
    extValid = true;
  }
}

// READ_FLASH/READ_EEPROM optimization: the command is loaded once; the
// extended address byte is reloaded when the >64 KiB window changes and the
// address high byte only when the 256-address page changes. prevPage starts
// at 0x100 (outside the 0..255 page range) so a first page 0xFF is loaded.
void loadReadPageIfChanged(Session& s, uint16_t& prevPage, bool useExt,
                           uint8_t& loadedExt, bool& extValid) {
  loadExtAddressIfChanged(s, s.STKP_address, useExt, loadedExt, extValid);
  const uint16_t page = (uint16_t)((s.STKP_address >> 8) & 0xFF);
  if (page != prevPage) {
    loadAddress(s, (uint8_t)page, HVPP_BS_HIGH);
    prevPage = page;
  }
}

// Fuse program byte-select: AVR068 Table 5-47 / AVR079 Table 5-15 address
// 0..3 = low, high, ext, ext2 -> byte-select LOW(00), HIGH(01), EXT(10),
// EXT2(11).
uint8_t programFuseByteSel(uint8_t fuse) {
  return (uint8_t)(HVPP_BS_LOW + fuse);
}

// Fuse read byte-select (ATmega64A datasheet read fuse/lock table verified
// mapping): low=00 (LOW), high=11 (EXT2 selector slot), ext=10 (EXT).
// Callers accept only fuse addresses 0..2: HVPP has no documented separate
// fourth (ext2) fuse-read selector, so address 3 is rejected instead of
// aliasing the lock-bit selector (BS2=0, BS1=1 used by CMD_READ_LOCK_PP).
uint8_t readFuseByteSel(uint8_t fuse) {
  if (fuse == 0) return HVPP_BS_LOW;
  if (fuse == 1) return HVPP_BS_EXT2;
  return HVPP_BS_EXT;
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
  // On the shield, no ZIF package selected -> FAILED (AVR068 5.3.1 / AVR079
  // 5.1 allow only OK/FAILED for ENTER_PROGMODE_PP). On the bare frontend the
  // fixed-signal fixture is always available for any HVPP target.
  if (!profile) {
    respondFailed(s);
    return;
  }

  // Alternate HVPP entry (DS8160 31.6.1) needs switched target VCC. Reject
  // before any pin activity when the frontend cannot switch VCC (bare default
  // has permanent external VCC; use the optional D3 switch or set CKSEL=0000
  // via ISP/JTAG as the documented host workaround).
  const bool altEntry = s.hvppAltEntry != 0;
  const bool canSwitchVcc =
      g_frontendCaps.drivesVcc || g_frontendCaps.hasVccSwitch;
  if (altEntry && !canSwitchVcc) {
    respondFailed(s);
    return;
  }

  s.STKP_stabDelay =    s.msgBuffer[1];   // ms used for pin stabilization (after 100 us)
  s.STKP_progModeDelay= s.msgBuffer[2];   // ms delay after successful mode entry
  s.STKP_latchCycles =  s.msgBuffer[3];   // Number of xtal cycles used to latch OSCCAL
  s.STKP_toggleVtg =    s.msgBuffer[4];   // nonzero = toggle/cycle VCC on entry
  s.STKP_powerOffDelay= s.msgBuffer[5];   // ms off-delay after VCC off when toggling
  s.STKP_resetDelayMs = s.msgBuffer[6];   // ms delay between VCC on and RESET high
  s.STKP_resetDelayUs = s.msgBuffer[7];   // x10us delay after resetDelayMs (total ms + us*10)

  // 1. Pin preparation / load fixture or ZIF package profile.
  setupHVxP(s, profile);

  // Entry pin state: controls follow the control stack kInit pattern
  // (default 0x00, Prog_enable=0000); DATA is tri-stated during VCC/HV entry
  // so an asserted OE (kInit OE low) cannot contend with the target data bus.
  dataMode(s, HAL_INPUT);
  applyHvppControls(s, HVPP_OP_INIT, HVPP_BS_LOW);

  // 2. Target power sequencing with RESET held low first.
  frontendResetLow(s.currentMCU.RESET, true);

  bool fault = false;
  if (altEntry) {
    // DS8160 31.6.1 alternate entry: with Prog_enable=0000 controls, turn
    // target VCC off, then apply VCC and +12 V to RESET together (no XTAL1
    // entry pulses, no delay between VCC-on and RESET-high), check for HV
    // fault and wait >=100 us.
    if (g_frontendCaps.drivesVcc) {
      zifWrite(s.currentMCU.VCC1, false);
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, false);
    } else {
      frontendVccSwitch(false);
    }
    // Alternate entry requires a real VCC power cycle (OFF -> settle -> ON).
    // A host such as stock avrdude may supply powerOffDelay=0 (its normal
    // STK500 toggleVtg=0 fields); enforce a generic minimum off/discharge
    // time so the target VCC rail actually drops before re-applying VCC
    // together with +12 V. No chip-specific behavior.
    halDelayMs(s.STKP_powerOffDelay ? s.STKP_powerOffDelay : 10);
    if (g_frontendCaps.drivesVcc) {
      zifWrite(s.currentMCU.VCC1, true);
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, true);
    } else {
      frontendVccSwitch(true);
    }
    frontendHvOn(s.currentMCU.HVPP);
    halDelayUs(10);
    fault = frontendHvFault();
    if (!fault) {
      halDelayUs(100);             // DS8160: >=100 us with HV/VCC applied
      // Target-voltage gate runs after VCC is applied (shield VTG_PIN ADC
      // senses the switched rail; bare returns the host PARAM_VTARGET value).
      // HVPP requires 4.5..5.5 V (DS8160 / STK600 HV minimum >=4.5 V).
      if (frontendReadVTarget(s.PARAM_VTARGET_VAL) < 45) {
        failPpEntry(s, profile);
        return;
      }
      // Stabilization delay requested by the host (ms) after the 100 us wait;
      // alternate entry has no XTAL entry pulses.
      if (s.STKP_stabDelay) halDelayMs(s.STKP_stabDelay);
    }
  } else {
    // Normal AVR068/AVR079 entry.
    //    toggleVtg != 0 (AVR068): switch target VCC off, wait powerOffDelay ms
    //    if nonzero, then switch VCC on. Shield: ZIF VCC pins (drivesVcc).
    //    Bare with optional D3/PE5 load switch: frontendVccSwitch().
    //    toggleVtg == 0: VCC stays on (set up by package setup / frontendInit);
    //    no off pulse and powerOffDelay is not applicable.
    //    Bare without the optional switch: VCC is supplied permanently by the
    //    external target supply and cannot be switched (hardware constraint).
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

    // Target-voltage gate runs only after VCC is switched on and allowed to
    // settle, so the shield VTG_PIN ADC senses the actual target rail (not the
    // unpowered pin-release state). Reject low/unpowered targets with safe
    // cleanup before entry pulses/HV. Bare returns PARAM_VTARGET emulation.
    if (frontendReadVTarget(s.PARAM_VTARGET_VAL) < 45) {
      failPpEntry(s, profile);
      return;
    }

    // 2b. HVPP entry XTAL1 pulses while RESET is low and Prog_enable pins are
    //     0000, before +12 V. Honor the host-supplied latchCycles exactly
    //     (AVR068 Table 5-33; no clamp - hosts supply the part's minimum,
    //     e.g. 6 for ATmega64A, 5 for ATmega8 family).
    for (uint8_t i = 0; i < s.STKP_latchCycles; ++i)
      toggleXTAL(s);

    // RSTDELAY (AVR068 Table 5-33 / AVR079 Table 5-1): resetDelayMs +
    // resetDelayUs*10 us additional delay between VTG on and RESET going
    // high (+12 V applied through the reset driver/frontend).
    if (s.STKP_resetDelayMs) halDelayMs(s.STKP_resetDelayMs);
    if (s.STKP_resetDelayUs) {
      halDelayUs((uint16_t)s.STKP_resetDelayUs * 10U);
    }

    // 3. Apply 12 V to the RESET frontend (4053 on shield, D39/D40 reset
    //    driver on bare) and check the HV fault input.
    frontendHvOn(s.currentMCU.HVPP);
    halDelayUs(10);                    // Short delay on apply 12V
    fault = frontendHvFault();
  }

  if (fault) {
    failPpEntry(s, profile);
    return;
  }

  // 4. Post-entry idle pattern: control stack kDone low byte (default XA=11,
  //    BS=00, OE/WR high) instead of a fixed WR/OE-only state, then restore
  //    the DATA bus to output 0.
  applyHvppControls(s, HVPP_OP_DONE, HVPP_BS_LOW);
  dataMode(s, HAL_OUTPUT);
  dataWrite(s, 0x00);

  // 5. Wait for RDY/BSY high (entry keeps the 50 ms = 5000 x 10 us wait).
  uint16_t timeout = 5000;  // 50 ms
  while (zifRead(s.HVPP.RDY) == false && timeout > 0) {
    halDelayUs(10);
    timeout--;
  }
  if (!timeout) {
    // AVR068 5.3.1 / AVR079 5.1: failed entry must return STATUS_CMD_FAILED
    // (not RDY/BSY timeout) and must not leave an active HVPP session.
    failPpEntry(s, profile);
    return;
  }

  s.progMode = STK_PROGMODE_HVPP;

  // progModeDelay: AVR068 delay in connection with EnterProgMode command
  // execution, applied after successful entry before any following command.
  if (s.STKP_progModeDelay) halDelayMs(s.STKP_progModeDelay);
  respondOk(s);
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
  s.hvppCtrlValid = false;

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
    if (!legacyFlashRangeOk(s, ppAddressValue(s), size)) {
      respondFailed(s);
      return;
    }
    if ((mode & 0x01) != 0 && !legacyFlashPageSizeOk(s, size)) {
      respondFailed(s);
      return;
    }
  }

  const uint32_t startAddress = s.STKP_address;
  const bool useExt = ppAddressHasExt(s);
  uint8_t loadedExt = 0;
  bool extValid = false;
  bool ready = true;
  uint16_t p = 5;

  loadCommand(s, 0x10);
  if ((mode & 0x01) == 0) {
    // Byte/word mode (ATtiny28 datasheet "Programming the Flash"): load the
    // address high byte initially and at each 256-word boundary (and the
    // extended address byte when >64 KiB), load the address low byte, latch
    // each data byte and pulse WR with BS=0 then BS=1.
    bool highLoaded = false;
    uint8_t lastHigh = 0;
    const uint16_t words = (uint16_t)(size >> 1);
    for (uint16_t i = 0; i < words && ready; i++) {
      const uint32_t wordAddr = startAddress + i;
      const uint8_t hi = (uint8_t)((wordAddr >> 8) & 0xFF);
      loadExtAddressIfChanged(s, wordAddr, useExt, loadedExt, extValid);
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
    const uint32_t wordAddr = startAddress + i;
    loadExtAddressIfChanged(s, wordAddr, useExt, loadedExt, extValid);
    loadAddress(s, (uint8_t)(wordAddr & 0xFF), HVPP_BS_LOW);
    loadData(s, s.msgBuffer[p++], HVPP_BS_LOW);
    loadData(s, s.msgBuffer[p++], HVPP_BS_HIGH);
    pageLoad(s, HVPP_BS_HIGH);     // PAGEL latch pulse (kPageLoad/kDone high)
  }

  if (mode & 0x80) {               // WRITE PAGE
    // Commit high address comes from the page's START address, not from the
    // post-incremented STKP_address; reload the extended byte for the page
    // start if the page crossed an extended-address window.
    loadExtAddressIfChanged(s, startAddress, useExt, loadedExt, extValid);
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
  if (s.deviceParamsLoaded &&
      !legacyFlashRangeOk(s, ppAddressValue(s), size)) {
    respondFailed(s);
    return;
  }

  const bool useExt = ppAddressHasExt(s);
  uint8_t loadedExt = 0;
  bool extValid = false;
  uint16_t p = 2;
  uint16_t prevPage = 0x100;
  if (size) loadCommand(s, 0x02);  // zero-size read stays a bus no-op
  for (uint16_t i = 0; i < (size >> 1); i++) {
    loadReadPageIfChanged(s, prevPage, useExt, loadedExt, extValid);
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
      !legacyEepromRangeOk(s, ppAddressValue(s), size)) {
    respondFailed(s);
    return;
  }
  if ((mode & (0x01 | 0x80)) == 0) {
    respondFailed(s);  // neither page-load nor commit: word mode unsupported
    return;
  }

  const bool useExt = ppAddressHasExt(s);
  uint8_t loadedExt = 0;
  bool extValid = false;
  uint8_t lastHigh = 0;
  bool highLoaded = false;
  bool ready = true;
  uint16_t p = 5;

  loadCommand(s, 0x11);
  for (uint16_t i = 0; i < size; i++) {
    loadExtAddressIfChanged(s, s.STKP_address, useExt, loadedExt, extValid);
    const uint8_t hi = (uint8_t)((s.STKP_address >> 8) & 0xFF);
    if (!highLoaded || hi != lastHigh) {
      loadAddress(s, hi, HVPP_BS_HIGH);
      lastHigh = hi;
      highLoaded = true;
    }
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
      !legacyEepromRangeOk(s, ppAddressValue(s), size)) {
    respondFailed(s);
    return;
  }

  const bool useExt = ppAddressHasExt(s);
  uint8_t loadedExt = 0;
  bool extValid = false;
  uint16_t p = 2;
  uint16_t prevPage = 0x100;
  if (size) loadCommand(s, 0x03);  // zero-size read stays a bus no-op
  for (uint16_t i = 0; i < size; i++) {
    loadReadPageIfChanged(s, prevPage, useExt, loadedExt, extValid);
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
  const uint8_t fuse = s.msgBuffer[1];  // 0 low, 1 high, 2 ext, 3 ext2
  if (fuse > 3 || !legacyFuseAllowed(s, fuse)) {
    respondFailed(s);
    return;
  }
  const uint8_t data = s.msgBuffer[2];
  const uint8_t pulseWidth = s.msgBuffer[3];
  const uint8_t pollTimeout = s.msgBuffer[4];  // ms

  /*
    Write Fuse byte-select (HVPP BS2/BS1 mapping verified with ATmega64A datasheet; stack byteSel):
      index 0, Fuse Low  : byteSel 0 (low, 0x66)   BS2=0, BS1=0
      index 1, Fuse High : byteSel 1 (high, 0x76)  BS2=0, BS1=1
      index 2, Fuse Ext  : byteSel 2 (ext, 0x67)   BS2=1, BS1=0
      index 3, Fuse Ext2 : byteSel 3 (ext2, 0x77)  BS2=1, BS1=1
  */
  const uint8_t byteSel = programFuseByteSel(fuse);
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
  const uint8_t fuse = s.msgBuffer[1];  // 0 low, 1 high, 2 ext
  // Classic AVR HVPP has no documented separate fourth (ext2) fuse-read
  // selector; reject index >2 rather than aliasing the lock-bit selector.
  if (fuse > 2 || !legacyFuseAllowed(s, fuse)) {
    respondFailed(s);
    return;
  }

  /*
    Read Fuse byte-select (HVPP BS2/BS1 mapping verified with ATmega64A
    datasheet; stack byteSel):
      index 0, Fuse Low  : byteSel 0 (low, 0x6a)   BS2=0, BS1=0
      index 1, Fuse High : byteSel 3 (ext2, 0x7b)  BS2=1, BS1=1
      index 2, Fuse Ext  : byteSel 2 (ext, 0x6b)   BS2=1, BS1=0
      Lock bits          : byteSel 1 (high, 0x7a)  BS2=0, BS1=1
      (values are the default stack kEnableRead patterns, OE=0)
  */
  const uint8_t byteSel = readFuseByteSel(fuse);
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
