/*
  cmd_hvsp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP commands 0x30-0x3C plus STK600 aliases 0x3D/0x3E (enter/leave).
  Available on both frontends: shield uses ZIF HVSP packages (e.g. package 4),
  bare uses its direct HVSP header profiles (ATMEGAPROG_BARE_HVSP_PACKAGE:
  12 = 8-pin ATtiny family wiring default, 13 = 14-pin ATtiny family wiring)
  with external target VCC and RESET via the D39/D40 reset-driver output.
  Any HVSP-capable part can be wired to the direct header through a passive
  adapter matching the chosen profile's fixture pin positions.

  Hardened rules:
  - ENTER (0x30/0x3D) is not session-gated; it validates length >= 9 before
    the no-package STATUS_CMD_TOUT check. All other HVSP commands and LEAVE
    (0x31/0x3E) require progMode == STK_PROGMODE_HVSP; otherwise
    STATUS_CMD_FAILED + STKError = cmd and no pin activity.
  - All body fields are validated before reading/pin activity; malformed or
    out-of-range requests fail with STATUS_CMD_FAILED + STKError = cmd and
    leave STKP_address/state unchanged.
  - Polling/commit waits use hvspWaitReady(s, pollTimeoutMs): pollTimeout 0
    means no polling/OK; otherwise SDO is polled every 10 us up to exactly
    pollTimeoutMs ms, then STATUS_RDY_BSY_TOUT + STKError = cmd.
  - ENTER timing: toggleVtg != 0 power-cycles target VCC (off -> powerOffDelay
    ms if nonzero -> on) on frontends that can switch VCC (shield ZIF VCC pins
    via drivesVcc, or optional bare D3/PE5 load switch via hasVccSwitch);
    toggleVtg == 0 leaves VCC on. Bare without the switch uses permanent
    external VCC (hardware constraint). Then 100 us stabilization, stabDelay ms
    when nonzero, synchCycles SCI sync pulses (high/low 10 us each), HV on via
    frontendHvOn, 10 us fault check (fault -> HvOff, setupHVxP(false),
    frontendDisconnect, FAILED), resetDelayMs + resetDelayUs*10 after HV,
    300 us (>= 50 us) wait, release PEN2/SDO to inputs, cmdexeDelay ms when
    nonzero, then set progMode HVSP. latchCycles selects the ATtiny15L
    16-pulse SCI clock mode when >= 16 (avrdude t15 latchcycles=16; ATtiny15L
    datasheet 1187H HVSP section); standard HVSP parts use latchCycles=1.

  Authoritative references: Microchip AVR068 (STK500v2 protocol), avrdude
  git src/avrdude.conf.in + src/stk500v2.c, and Microchip ATtiny datasheets
  (ATtiny15L DS1187H, ATtiny24/44/84 DS8006, ATtiny25/45/85 DS2586, etc.).
  - LEAVE body per AVR068: [cmd, stabDelay, resetDelay]; optional fields
    default to 0 for short frames (min length 1 kept). stabDelay ms is waited
    before HvOff and resetDelay ms after safe idle.
  - PROGRAM_FLASH/READ_FLASH: size even; PROGRAM_FLASH supports page mode
    (mode bit0=1; bit7 commits page) and word mode (bit0=0, commit per word,
    high address loaded once); READ_FLASH caches high address per 256-word
    page (0x1C) and reloads on page change. Data at body[5].
  - PROGRAM_EEPROM/READ_EEPROM: page mode (bit0=1; bit7 commits page) and
    byte mode (bit0=0, poll after each byte, low address only); READ_EEPROM
    reloads low+high address per byte. Read sizes <= 272 so response body
    3+size <= 275.
  - FUSE/LOCK: fuse addr 0..2 only (low/high/extended; ext2/index 3 is
    rejected), fuse data body[2], pollTimeout body[3]. Read fuse 0..2 only.
  - READ_SIGNATURE stores Session::signature[addr] only for addr <= 2.
  - READ_LOCK uses the ScratchMonkey sequence 0x4C/0x04, 0x78, 0x6C.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/package_db.h"
#include "../targets/hvsp.h"
#include "commands_internal.h"
#include "parser.h"
#include "respond.h"

namespace {

const uint16_t kHvspMaxReadSize = STK_MAX_REQUEST_BODY - 3;  // 272 data bytes
const uint16_t kHvspEnterMinLength = 9;  // cmd + 8 parameter bytes
const uint16_t kHvspFinalDelayUs = 300;  // >= 50 us after HV apply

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

// HVSP data/control commands (and LEAVE) only run in an active HVSP session.
bool validateHvsp(Session& s, uint16_t minLength) {
  if (s.progMode != STK_PROGMODE_HVSP) {
    respondFailed(s);
    return false;
  }
  return requireLength(s, minLength);
}

uint8_t readByteResponse(Session& s, uint8_t value) {
  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = value;
  return value;
}

}  // namespace

void handleEnterProgmodeHvsp(Session& s) {
  if (!requireLength(s, kHvspEnterMinLength)) return;
  // Legacy CMD_SET_DEVICE_PARAMETERS progType=1 = parallel-only device:
  // reject HVSP (serial) entry before any pin activity.
  if (!legacySerialAllowed(s)) {
    respondFailed(s);
    return;
  }

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  // Bare frontend uses its compile-time direct-header HVSP wiring preset
  // (12 = 8-pin positions, 13 = 14-pin positions); any HVSP part can be
  // wired to that header through a passive adapter.
  s.currentMCUpackage = ATMEGAPROG_BARE_HVSP_PACKAGE;
#endif

  // If current MCU package is none, disable progmode and answer timeout.
  if (!s.currentMCUpackage) {
    respondError(s, STATUS_CMD_TOUT);
    return;
  }

  s.STKP_stabDelay = s.msgBuffer[1];      // ms pin stabilization after 100 us
  s.STKP_cmdexeDelay = s.msgBuffer[2];    // ms after successful entry
  s.STKP_synchLoops = s.msgBuffer[3];     // syncCycles: SCI sync pulses
  s.STKP_latchCycles = s.msgBuffer[4];    // >=16 selects ATtiny15 16-pulse SCI mode
  s.STKP_toggleVtg = s.msgBuffer[5];      // nonzero = toggle/cycle VCC on entry
  s.STKP_powerOffDelay = s.msgBuffer[6];  // ms VCC off delay when toggling
  s.STKP_resetDelayMs = s.msgBuffer[7];   // ms after HV applied
  s.STKP_resetDelayUs = s.msgBuffer[8];   // x10 us after HV applied

  // 1. Load pins: all low, RESET low, HVSP pins outputs, SDO input. Also
  //    explicitly drive PEN0..PEN3 and serial inputs low here so a pin shared
  //    with SDO (ATtinyX5 PEN2/SDO) is held low until HV entry completes.
  setupHVxP(s, s.currentMCUpackage);
  if (s.HVSP.PEN0) {
    zifMode(s.HVSP.PEN0, HAL_OUTPUT);
    zifWrite(s.HVSP.PEN0, false);
  }
  if (s.HVSP.PEN1) {
    zifMode(s.HVSP.PEN1, HAL_OUTPUT);
    zifWrite(s.HVSP.PEN1, false);
  }
  if (s.HVSP.PEN2) {
    zifMode(s.HVSP.PEN2, HAL_OUTPUT);
    zifWrite(s.HVSP.PEN2, false);
  }
  if (s.HVSP.PEN3) {
    zifMode(s.HVSP.PEN3, HAL_OUTPUT);
    zifWrite(s.HVSP.PEN3, false);
  }
  if (s.HVSP.SCI) {
    zifMode(s.HVSP.SCI, HAL_OUTPUT);
    zifWrite(s.HVSP.SCI, false);
  }
  if (s.HVSP.SDI) {
    zifMode(s.HVSP.SDI, HAL_OUTPUT);
    zifWrite(s.HVSP.SDI, false);
  }
  if (s.HVSP.SII) {
    zifMode(s.HVSP.SII, HAL_OUTPUT);
    zifWrite(s.HVSP.SII, false);
  }
  zifMode(s.currentMCU.RESET, HAL_OUTPUT);
  frontendResetLow(s.currentMCU.RESET, true);

  // 2. Target power: toggleVtg != 0 cycles VCC off -> powerOffDelay ms ->
  //    on (shield ZIF VCC pins or optional bare D3/PE5 load switch);
  //    toggleVtg == 0 leaves VCC on. Bare without the switch keeps permanent
  //    external VCC (hardware constraint).
  if (s.STKP_toggleVtg) {
    if (g_frontendCaps.drivesVcc) {
      zifWrite(s.currentMCU.VCC1, false);
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, false);
      if (s.STKP_powerOffDelay) halDelayMs(s.STKP_powerOffDelay);
      zifWrite(s.currentMCU.VCC1, true);
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, true);
    } else if (g_frontendCaps.hasVccSwitch) {
      frontendVccSwitch(false);
      if (s.STKP_powerOffDelay) halDelayMs(s.STKP_powerOffDelay);
      frontendVccSwitch(true);
    }
  } else {
    // toggleVtg == 0: no off pulse; power target VCC on from the setup low
    // state on VCC-switching frontends.
    if (g_frontendCaps.drivesVcc) {
      zifWrite(s.currentMCU.VCC1, true);
      if (s.currentMCU.VCC2) zifWrite(s.currentMCU.VCC2, true);
    } else if (g_frontendCaps.hasVccSwitch) {
      frontendVccSwitch(true);
    }
  }
  halDelayUs(100);  // stabilization
  if (s.STKP_stabDelay) halDelayMs(s.STKP_stabDelay);

  // Some parts require SCI synchronization pulses while VCC is applied.
  for (uint8_t i = 0; i < s.STKP_synchLoops; i++) toggleSCI(s);

  // 3. Apply HV to RESET through the frontend (4053/12 V on shield).
  frontendHvOn(s.currentMCU.HVPP);
  halDelayUs(10);
  if (frontendHvFault()) {
    frontendHvOff();
    setupHVxP(s, s.currentMCUpackage, false);
    frontendDisconnect();
    s.progMode = STK_PROGMODE_NONE;
    respondFailed(s);
    return;
  }

  // Reset delays after HV is applied (ms + x10 us, like HVPP).
  if (s.STKP_resetDelayMs) halDelayMs(s.STKP_resetDelayMs);
  if (s.STKP_resetDelayUs) {
    halDelayUs((uint16_t)s.STKP_resetDelayUs * 10U);
  }

  // 4. Wait >= 50 us, then release PEN2/SDO to inputs for target SDO.
  halDelayUs(kHvspFinalDelayUs);
  if (s.HVSP.PEN2) zifMode(s.HVSP.PEN2, HAL_INPUT);
  if (s.HVSP.SDO) zifMode(s.HVSP.SDO, HAL_INPUT);

  // cmdexeDelay: AVR068 delay in connection with EnterProgMode execution,
  // applied after entry completes before OK/any following command.
  if (s.STKP_cmdexeDelay) halDelayMs(s.STKP_cmdexeDelay);

  s.progMode = STK_PROGMODE_HVSP;
  respondOk(s);
}

void handleLeaveProgmodeHvsp(Session& s) {
  if (!validateHvsp(s, 1)) return;
  // AVR068 LEAVE_HVSP body: [cmd, stabDelay, resetDelay]; optional fields
  // default to 0 for short frames (min length 1 kept).
  const uint8_t stabDelay = s.msgLength >= 2 ? s.msgBuffer[1] : 0;
  const uint8_t resetDelayMs = s.msgLength >= 3 ? s.msgBuffer[2] : 0;
  if (stabDelay) halDelayMs(stabDelay);
  uiTraceLine(s, "EndSP");
  frontendHvOff();
  zifWrite(s.HVSP.SCI, false);
  zifWrite(s.currentMCU.RESET, false);
  setupHVxP(s, s.currentMCUpackage, false);
  frontendDisconnect();

  s.progMode = STK_PROGMODE_NONE;
  s.newClear = true;
  if (resetDelayMs) halDelayMs(resetDelayMs);
  respondOk(s);
}

void handleChipEraseHvsp(Session& s) {
  if (!validateHvsp(s, 3)) return;
  const uint8_t pollTimeout = s.msgBuffer[1];
  const uint8_t eraseTime = s.msgBuffer[2];

  doubleTransfer(s, 0x80, 0x4C);  // load CHIP ERASE command
  doubleTransfer(s, 0x00, 0x64);
  doubleTransfer(s, 0x00, 0x6C);

  // ScratchMonkey parity: pollTimeout nonzero polls; pollTimeout 0 delays
  // eraseTime ms instead (no false timeout for timeout == 0).
  if (pollTimeout) {
    if (!hvspWaitReady(s, pollTimeout)) {
      respondError(s, STATUS_RDY_BSY_TOUT);
      return;
    }
  } else if (eraseTime) {
    halDelayMs(eraseTime);
  }
  respondOk(s);
}

void handleProgramFlashHvsp(Session& s) {
  if (!validateHvsp(s, 5)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  const uint8_t mode = s.msgBuffer[3];
  const uint8_t pollTimeout = s.msgBuffer[4];
  // Validation before any pins/fields: even size, data fully present.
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

  uint16_t p = 5;
  bool ready = true;
  const uint32_t startAddress = s.STKP_address;

  // Enter flash programming mode (Load Write Flash command).
  doubleTransfer(s, 0x10, 0x4C);

  if (mode & 0x01) {  // Page mode
    for (uint16_t i = 0; i < (size >> 1); i++) {
      doubleTransfer(s, (uint8_t)((startAddress + i) & 0xFF), 0x0C);
      doubleTransfer(s, s.msgBuffer[p++], 0x2C);  // low byte
      doubleTransfer(s, 0x00, 0x6D);
      doubleTransfer(s, 0x00, 0x6C);
      doubleTransfer(s, s.msgBuffer[p++], 0x3C);  // high byte
      doubleTransfer(s, 0x00, 0x7D);
      doubleTransfer(s, 0x00, 0x7C);
    }
    if (mode & 0x80) {  // write page (high address from page start)
      doubleTransfer(s, (uint8_t)((startAddress >> 8) & 0xFF), 0x1C);
      doubleTransfer(s, 0x00, 0x64);
      doubleTransfer(s, 0x00, 0x6C);
      ready = hvspWaitReady(s, pollTimeout);
    }
    s.STKP_address += (size >> 1);
  } else {  // Word mode (ATtiny11/12 style): high address once, commit/poll per word
    doubleTransfer(s, (uint8_t)((startAddress >> 8) & 0xFF), 0x1C);
    for (uint16_t i = 0; i < (size >> 1); i++) {
      doubleTransfer(s, (uint8_t)(s.STKP_address & 0xFF), 0x0C);
      doubleTransfer(s, s.msgBuffer[p++], 0x2C);
      doubleTransfer(s, 0x00, 0x64);
      doubleTransfer(s, 0x00, 0x6C);
      doubleTransfer(s, s.msgBuffer[p++], 0x3C);
      doubleTransfer(s, 0x00, 0x74);
      doubleTransfer(s, 0x00, 0x7C);
      s.STKP_address++;
      if (!hvspWaitReady(s, pollTimeout)) {
        ready = false;
        break;
      }
    }
  }

  // Always leave flash programming mode (No Operation command).
  doubleTransfer(s, 0x00, 0x4C);
  if (!ready) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadFlashHvsp(Session& s) {
  if (!validateHvsp(s, 3)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if ((size & 0x01) != 0 || size > kHvspMaxReadSize) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded && !legacyFlashRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }

  uint16_t p = 2;
  uint16_t prevPage = 0x100;  // sentinel: first page 0xFF is loaded too
  doubleTransfer(s, 0x02, 0x4C);  // load Read Flash command
  for (uint16_t i = 0; i < (size >> 1); i++) {
    doubleTransfer(s, (uint8_t)(s.STKP_address & 0xFF), 0x0C);
    const uint16_t page = (uint16_t)((s.STKP_address >> 8) & 0xFF);
    if (page != prevPage) {
      doubleTransfer(s, (uint8_t)page, 0x1C);
      prevPage = page;
    }
    doubleTransfer(s, 0x00, 0x68);
    s.msgBuffer[p++] = doubleTransfer(s, 0x00, 0x6C);  // low byte
    doubleTransfer(s, 0x00, 0x78);
    s.msgBuffer[p++] = doubleTransfer(s, 0x00, 0x7C);  // high byte
    s.STKP_address++;
  }
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

void handleProgramEepromHvsp(Session& s) {
  if (!validateHvsp(s, 5)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  const uint8_t mode = s.msgBuffer[3];
  const uint8_t pollTimeout = s.msgBuffer[4];
  if (size > (uint16_t)(s.msgLength - 5)) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded &&
      !legacyEepromRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }

  uint16_t p = 5;
  bool ready = true;
  doubleTransfer(s, 0x11, 0x4C);  // load Write EEPROM command

  if (mode & 0x01) {  // Page mode
    for (uint16_t i = 0; i < size; i++) {
      doubleTransfer(s, (uint8_t)(s.STKP_address & 0xFF), 0x0C);
      doubleTransfer(s, (uint8_t)((s.STKP_address >> 8) & 0xFF), 0x1C);
      doubleTransfer(s, s.msgBuffer[p++], 0x2C);
      doubleTransfer(s, 0x00, 0x6D);
      doubleTransfer(s, 0x00, 0x6C);
      s.STKP_address++;
    }
    if (mode & 0x80) {  // write page
      doubleTransfer(s, 0x00, 0x64);
      doubleTransfer(s, 0x00, 0x6C);
      ready = hvspWaitReady(s, pollTimeout);
    }
  } else {  // Byte mode (ATtiny12): low address, write+poll per byte
    for (uint16_t i = 0; i < size; i++) {
      doubleTransfer(s, (uint8_t)(s.STKP_address & 0xFF), 0x0C);
      doubleTransfer(s, s.msgBuffer[p++], 0x2C);
      doubleTransfer(s, 0x00, 0x64);
      doubleTransfer(s, 0x00, 0x6C);
      s.STKP_address++;
      if (!hvspWaitReady(s, pollTimeout)) {
        ready = false;
        break;
      }
    }
  }

  doubleTransfer(s, 0x00, 0x4C);  // leave EEPROM programming mode
  if (!ready) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadEepromHvsp(Session& s) {
  if (!validateHvsp(s, 3)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if (size > kHvspMaxReadSize) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded &&
      !legacyEepromRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }

  uint16_t p = 2;
  doubleTransfer(s, 0x03, 0x4C);  // load Read EEPROM command
  for (uint16_t i = 0; i < size; i++) {
    doubleTransfer(s, (uint8_t)(s.STKP_address & 0xFF), 0x0C);
    doubleTransfer(s, (uint8_t)((s.STKP_address >> 8) & 0xFF), 0x1C);
    doubleTransfer(s, 0x00, 0x68);
    s.msgBuffer[p++] = doubleTransfer(s, 0x00, 0x6C);
    s.STKP_address++;
  }
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

void handleProgramFuseHvsp(Session& s) {
  if (!validateHvsp(s, 4)) return;
  const uint8_t addr = s.msgBuffer[1];  // 0=low, 1=high, 2=extended
  if (addr > 2 || !legacyFuseAllowed(s, addr)) {
    respondFailed(s);
    return;
  }
  const uint8_t fuse = s.msgBuffer[2];
  const uint8_t pollTimeout = s.msgBuffer[3];

  uint8_t i2, i3;
  if (addr == 0) {
    i2 = 0x64;
    i3 = 0x6C;
  } else if (addr == 1) {
    i2 = 0x74;
    i3 = 0x7C;
  } else {
    i2 = 0x66;
    i3 = 0x6E;
  }
  doubleTransfer(s, 0x40, 0x4C);
  doubleTransfer(s, fuse, 0x2C);
  doubleTransfer(s, 0x00, i2);
  doubleTransfer(s, 0x00, i3);

  if (!hvspWaitReady(s, pollTimeout)) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadFuseHvsp(Session& s) {
  if (!validateHvsp(s, 2)) return;
  const uint8_t addr = s.msgBuffer[1];  // 0=low, 1=high, 2=extended
  if (addr > 2 || !legacyFuseAllowed(s, addr)) {
    respondFailed(s);
    return;
  }
  uint8_t i1, i2;
  if (addr == 0) {
    i1 = 0x68;
    i2 = 0x6C;
  } else if (addr == 1) {
    i1 = 0x7A;
    i2 = 0x7C;
  } else {
    i1 = 0x6A;
    i2 = 0x6E;
  }
  doubleTransfer(s, 0x04, 0x4C);
  doubleTransfer(s, 0x00, i1);
  const uint8_t val = doubleTransfer(s, 0x00, i2);
  readByteResponse(s, val);
}

void handleProgramLockHvsp(Session& s) {
  // Body: cmd, unused, lock data, pollTimeout (>= 4).
  if (!validateHvsp(s, 4)) return;
  if (s.deviceParamsLoaded && !legacyLockAllowed(s)) {
    respondFailed(s);
    return;
  }
  const uint8_t data = s.msgBuffer[2];
  const uint8_t pollTimeout = s.msgBuffer[3];

  doubleTransfer(s, 0x20, 0x4C);
  doubleTransfer(s, data, 0x2C);
  doubleTransfer(s, 0x00, 0x64);
  doubleTransfer(s, 0x00, 0x6C);

  if (!hvspWaitReady(s, pollTimeout)) {
    respondError(s, STATUS_RDY_BSY_TOUT);
    return;
  }
  respondOk(s);
}

void handleReadLockHvsp(Session& s) {
  if (!validateHvsp(s, 1)) return;
  if (s.deviceParamsLoaded && !legacyLockAllowed(s)) {
    respondFailed(s);
    return;
  }
  doubleTransfer(s, 0x04, 0x4C);
  doubleTransfer(s, 0x00, 0x78);
  const uint8_t val = doubleTransfer(s, 0x00, 0x6C);
  readByteResponse(s, val);
}

void handleReadSignatureHvsp(Session& s) {
  if (!validateHvsp(s, 2)) return;
  const uint8_t addr = s.msgBuffer[1];
  doubleTransfer(s, 0x08, 0x4C);
  doubleTransfer(s, addr, 0x0C);
  doubleTransfer(s, 0x00, 0x68);
  const uint8_t val = doubleTransfer(s, 0x00, 0x6C);
  if (addr <= 2) {
    s.signature[addr] = val;
  }
  readByteResponse(s, val);
}

void handleReadOsccalHvsp(Session& s) {
  if (!validateHvsp(s, 1)) return;
  doubleTransfer(s, 0x08, 0x4C);
  doubleTransfer(s, 0x00, 0x0C);
  doubleTransfer(s, 0x00, 0x78);
  const uint8_t val = doubleTransfer(s, 0x00, 0x7C);
  readByteResponse(s, val);
}
