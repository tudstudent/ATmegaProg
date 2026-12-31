/*
  cmd_isp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP commands 0x10-0x1D imported from ScratchMonkey parity (SMoISP.cpp) with
  hardened validation and bounded polling, plus the UI helpers
  signatureReadISP/signatureReadOLD. Available on both frontends: the shield
  uses ZIF40 bit-banged SPI or the IDC06 hardware-SPI connector; the bare
  frontend always uses the IDC06 hardware-SPI path on its direct D50-D53
  header (logical pins 24-27, reset D53/PB0) with external target VCC.
*/

#include <string.h>

#include "../config.h"


#include "../V2commands.h"
#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/package_db.h"
#include "../targets/isp.h"
#include "../targets/bitbang_spi.h"
#include "commands.h"
#include "commands_internal.h"
#include "parser.h"
#include "respond.h"

namespace {

// Maximum read payload: cmd + data + trailing status must fit the 275-byte
// STK500v2 response body limit -> 272 data bytes.
const uint16_t kIspMaxReadSize = STK_MAX_REQUEST_BODY - 3;

uint16_t readBe16(uint8_t hi, uint8_t lo) {
  return (uint16_t)(((uint16_t)hi << 8) | lo);
}

// All ISP data/control commands require an active ISP session; gate first,
// then validate the minimum body length before reading any field.
bool validateIsp(Session& s, uint16_t minLength) {
  if (s.progMode != STK_PROGMODE_ISP) {
    respondFailed(s);
    return false;
  }
  if (s.msgLength < minLength) {
    respondFailed(s);
    return false;
  }
  return true;
}

// READ_FUSE/LOCK/SIGNATURE/OSCCAL: len >= 6 and pollIndex 1..4.
bool validateIspPollRead(Session& s) {
  if (!validateIsp(s, 6)) return false;
  const uint8_t pollIndex = s.msgBuffer[1];
  if (pollIndex < 1 || pollIndex > 4) {
    respondFailed(s);
    return false;
  }
  return true;
}

// One read transaction from body[2..5]; ScratchMonkey captures the response
// at relative index pollIndex-1 (0..3).
uint8_t ispReadPollByte(Session& s) {
  return spi_transaction(s, &s.msgBuffer[2],
                         (uint8_t)(s.msgBuffer[1] - 1));
}

void respondIspReadValue(Session& s, uint8_t val) {
  s.msgLength = 4;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
  s.msgBuffer[3] = STATUS_CMD_OK;
}

// Apply the AVR068 PROGRAM_*_ISP termination bits (timed delay, value
// polling, RDY/BSY) once. Returns false after responding with
// STATUS_RDY_BSY_TOUT on a polling timeout.
bool applyProgramTermination(Session& s, uint8_t termMode, bool wordBased,
                             uint8_t cmdDelay, uint8_t cmd3,
                             uint8_t pollVal1, uint8_t pollVal2,
                             uint32_t pollAddress, bool haveData,
                             uint8_t dataByte) {
  if (termMode & 0x02) halDelayMs(cmdDelay);
  if (termMode & 0x04) {
    const uint8_t pollVal = wordBased ? pollVal1 : pollVal2;
    if (pollVal == 0 && s.deviceParamsLoaded &&
        !legacyPollingSupported(s)) {
      // Legacy device declares polling unsupported: degrade to timed delay.
      halDelayMs(cmdDelay);
    } else if (haveData && pollVal == dataByte) {
      // Values are identical - don't poll (ScratchMonkey special case).
      halDelayMs(cmdDelay);
    } else if (!ispPollValue(s, cmd3, pollAddress, pollVal)) {
      respondError(s, STATUS_RDY_BSY_TOUT);
      return false;
    }
  }
  if (termMode & 0x08) {
    const uint16_t timeoutMs = s.STKP_timeout ? s.STKP_timeout : 100;
    if (!ispPollReady(s, timeoutMs)) {
      respondError(s, STATUS_RDY_BSY_TOUT);
      return false;
    }
  }
  return true;
}

// ScratchMonkey ProgramMemory parity for flash (wordBased=true) and EEPROM
// (wordBased=false):
// - flash: word pairs cmd1 (low) / cmd1|0x08 (high) at the same address;
// - EEPROM: one cmd1 transfer per byte; non-paged byte writes are each a
//   complete EEPROM programming operation, so termination runs per byte
//   (the target ignores writes while EEPE is busy);
// - page mode commit when (mode & 0x81) == 0x81 sends cmd2 at the captured
//   start address, then termMode = mode >> 3 maps page bits 4..6 to 1..3;
//   page load without write bit has no termination;
// - word mode uses mode bits 1..3 directly;
// - term bit1: timed delay cmdDelay ms; bit2: value poll via cmd3 with
//   pollVal1 (flash, unless equal to first data byte) / pollVal2 (EEPROM,
//   unless equal to the byte just written), then delay cmdDelay; bit3:
//   RDY/BSY poll. All polls are bounded and time out with
//   STATUS_RDY_BSY_TOUT + STKError = cmd.
void programMemory(Session& s, bool wordBased) {
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  const uint8_t mode = s.msgBuffer[3];
  const uint8_t cmdDelay = s.msgBuffer[4];
  const uint8_t cmd1 = s.msgBuffer[5];
  const uint8_t cmd2 = s.msgBuffer[6];
  const uint8_t cmd3 = s.msgBuffer[7];
  uint8_t pollVal1 = s.msgBuffer[8];
  uint8_t pollVal2 = s.msgBuffer[9];

  // Legacy CMD_SET_DEVICE_PARAMETERS poll-value fallbacks: used only when
  // the STK500v2 per-command poll byte is zero and legacy params are loaded.
  // AVR061 provides flashPollVal1/2 and eepromPollVal1/2; AVR068 v2 uses
  // poll1 for flash and poll2 for EEPROM. Polling capability (devicePolling
  // == 0) suppresses legacy fallback polling (per-command supplied poll
  // values stay authoritative).
  if (s.deviceParamsLoaded) {
    if (wordBased) {
      if (pollVal1 == 0 && legacyPollingSupported(s)) {
        pollVal1 = s.deviceFlashPollVal1 ? s.deviceFlashPollVal1
                                         : s.deviceFlashPollVal2;
      }
      if (pollVal2 == 0) {
        pollVal2 = s.deviceFlashPollVal2 ? s.deviceFlashPollVal2
                                         : s.deviceFlashPollVal1;
      }
    } else {
      if (pollVal2 == 0 && legacyPollingSupported(s)) {
        pollVal2 = s.deviceEepromPollVal1 ? s.deviceEepromPollVal1
                                          : s.deviceEepromPollVal2;
      }
      if (pollVal1 == 0) {
        pollVal1 = s.deviceEepromPollVal1 ? s.deviceEepromPollVal1
                                          : s.deviceEepromPollVal2;
      }
    }
  }

  ispLoadExtendedAddress(s);
  const uint32_t startAddress = s.STKP_address;
  uint16_t p = 10;
  bool wrote = false;

  // Non-paged EEPROM byte writes: every cmd1 transfer starts a complete
  // EEPROM programming cycle. Wait for completion (timed delay, value poll,
  // or RDY/BSY) after EACH byte; otherwise bytes written while EEPE is busy
  // are ignored by the target (observed on ATmega64A with avrdude mode 0x84).
  if (!wordBased && !(mode & 0x01) && size != 0) {
    uint8_t termMode = mode;
    if (s.deviceParamsLoaded && s.deviceSelfTimed != 0 &&
        (termMode & 0x0E) == 0) {
      if (legacyPollingSupported(s) && pollVal2 != 0 && cmd3 != 0) {
        termMode = (uint8_t)(termMode | 0x04);
      } else {
        termMode = (uint8_t)(termMode | 0x02);
      }
    }
    for (uint16_t i = 0; i < size; i++) {
      const uint8_t data = s.msgBuffer[p++];
      const uint32_t byteAddress = s.STKP_address;
      spi_transaction(s, cmd1, (uint8_t)((byteAddress >> 8) & 0xFF),
                      (uint8_t)(byteAddress & 0xFF), data);
      s.STKP_address++;
      if (!applyProgramTermination(s, termMode, false, cmdDelay, cmd3,
                                   pollVal1, pollVal2, byteAddress, true,
                                   data)) {
        return;
      }
    }
    respondOk(s);
    return;
  }

  if (wordBased) {
    for (uint16_t w = 0; w < (size >> 1); w++) {
      const uint8_t ahi = (uint8_t)((s.STKP_address >> 8) & 0xFF);
      const uint8_t alo = (uint8_t)(s.STKP_address & 0xFF);
      spi_transaction(s, cmd1, ahi, alo, s.msgBuffer[p++]);
      spi_transaction(s, (uint8_t)(cmd1 | 0x08), ahi, alo, s.msgBuffer[p++]);
      s.STKP_address++;
      wrote = true;
    }
  } else {
    for (uint16_t i = 0; i < size; i++) {
      spi_transaction(s, cmd1, (uint8_t)((s.STKP_address >> 8) & 0xFF),
                      (uint8_t)(s.STKP_address & 0xFF), s.msgBuffer[p++]);
      s.STKP_address++;
      wrote = true;
    }
  }

  uint8_t termMode = mode;
  if (mode & 0x01) {  // page mode
    if ((mode & 0x81) == 0x81) {
      // Commit page at captured start address; map bits 4..6 -> 1..3.
      spi_transaction(s, cmd2, (uint8_t)((startAddress >> 8) & 0xFF),
                      (uint8_t)(startAddress & 0xFF), 0x00);
      termMode = (uint8_t)(mode >> 3);
      wrote = true;
    } else {
      termMode = 0;  // page load only: no commit/termination
    }
  }

  // Legacy selfTimed fallback: when the STK500v2 mode byte omits all
  // termination bits after a real write and the legacy device parameters
  // declare self-timed programming, auto-select value polling (if legacy
  // polling is supported and a poll value is available) or a timed delay.
  if (wrote && s.deviceParamsLoaded && s.deviceSelfTimed != 0 &&
      (termMode & 0x0E) == 0) {
    const uint8_t legacyPoll = wordBased ? pollVal1 : pollVal2;
    if (legacyPollingSupported(s) && legacyPoll != 0 && cmd3 != 0) {
      termMode = (uint8_t)(termMode | 0x04);
    } else {
      termMode = (uint8_t)(termMode | 0x02);
    }
  }

  if (!applyProgramTermination(s, termMode, wordBased, cmdDelay, cmd3,
                               pollVal1, pollVal2, startAddress, size != 0,
                               size != 0 ? s.msgBuffer[10] : 0)) {
    return;
  }
  respondOk(s);
}

// Restore safe idle after LEAVE or a failed limp-mode ENTER: release reset
// (inactive), stop the active SPI path, drive ISP pins as inputs and
// disconnect the package. ispLimpStep == 0 means hardware SPI is still active
// on IDC06; limp mode already called halSpiEnd() when switching to software.
void releaseIspPins(Session& s) {
  resetTarget(s, false);
  if (s.targetISP == IDC06) {
    // Only end Arduino hardware SPI if it was actually begun: normal
    // low-speed mode (ispSckSoft) and limp mode never called halSpiBegin().
    if (s.ispLimpStep == 0 && !s.ispSckSoft) halSpiEnd();
    zifMode(IDC06_PIN_MOSI, HAL_INPUT);
    zifMode(IDC06_PIN_SCK, HAL_INPUT);
    zifMode(IDC06_PIN_RESET, HAL_INPUT);
    zifMode(IDC06_PIN_MISO, HAL_INPUT);
  } else {
    virtualSpi().end();
    zifMode(s.ZIF40_PIN_RESET, HAL_INPUT);
  }
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  setupISP(s, s.currentMCUpackage, false);   // Disconnect MCU
#else
  // Bare frontend uses direct header pins (external target VCC), so only
  // the IDC06 logical
  // pins 24-27 were released above and external target VCC stays untouched.
#endif
  s.ispLimpStep = 0;
  s.ispSckSoft = false;
  s.ispSckQuarterUs = 0;
  s.ispLimpQuarterUs = 0;
}

}  // namespace

void handleEnterProgmodeIsp(Session& s) {
  if (s.msgLength < 12) {
    respondFailed(s);
    return;
  }
  // Legacy CMD_SET_DEVICE_PARAMETERS progType=1 declares a parallel-only
  // device; reject ISP entry before any pin activity when active.
  if (!legacySerialAllowed(s)) {
    respondFailed(s);
    return;
  }
  uint8_t ins = 0;
  uint8_t val = 0;

  s.ispLimpStep = 0;  // every ENTER starts in the normal SPI path
  s.ispSckSoft = false;
  s.ispLimpQuarterUs = 0;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // If MCU package not inserted to ZIF, change ISP target to IDC06 connector
  if (s.currentMCUpackage) {
    s.targetISP = ZIF40;
  } else {
    s.targetISP = IDC06;
  }
#else
  // Bare frontend uses its direct D50-D53 IDC06-style header for ISP:
  // style header and never touch package power pins.
  s.targetISP = IDC06;
#endif

  s.STKP_timeout =      s.msgBuffer[1];   // 200 ms
  s.STKP_stabDelay =    s.msgBuffer[2];   // 100 ms used for pin stabilization
  s.STKP_cmdexeDelay =  s.msgBuffer[3];   // 25 ms
  s.STKP_synchLoops =   s.msgBuffer[4];   // 32
  s.STKP_byteDelay =    s.msgBuffer[5];   // 0 ms
  s.STKP_pollValue =    s.msgBuffer[6];   // 0x53 for AVR (0x69 was the legacy MCS-51 convention)
  s.STKP_pollIndex =    s.msgBuffer[7];   // 3 (0 no polling, 3 AVR, 4 legacy MCS-51 poll index)
  // msgBuffer[8] - cmd1 - eq 0xAC
  // msgBuffer[9] - cmd2 - eq 0x53
  // msgBuffer[10]- cmd3 - eq 0x00
  // msgBuffer[11]- cmd4 - eq 0x00

  // Legacy CMD_SET_DEVICE_PARAMETERS poll fallback: if the STK500v2 ENTER
  // poll fields are zero and legacy params are loaded, use the AVR ISP ENTER
  // sync poll value from AVR068/AVR061 (0x53, the echo of command byte 2 in
  // the AC 53 00 00 programming-enable sequence) and enable AVR polling
  // (pollIndex 3) only if the legacy device declares polling support.
  // deviceFlashPollVal1/2 are memory-readback poll values (AVR061 Table 5)
  // used only by PROGRAM_FLASH/EEPROM termination, NOT by ENTER.
  if (s.deviceParamsLoaded) {
    if (s.STKP_pollValue == 0) {
      s.STKP_pollValue = 0x53;
    }
    if (s.STKP_pollIndex == 0 && s.STKP_pollValue != 0 &&
        s.devicePolling != 0) {
      s.STKP_pollIndex = 3;
    }
  }

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
  // Shield: load the ZIF package/VCC pins (or baseline package-0 state for
  // IDC06).
  setupISP(s, s.currentMCUpackage);
#else
  // Bare: no ZIF/package table setup; D50-D53 are fixed direct pins and
  // target VDD is supplied externally.
#endif

  resetTarget(s);

  // Clock output note: the programmable AVR068/STK500 oscillator
  // (PARAM_OSC_PSCALE/CMATCH) is not auto-enabled on ISP ENTER. Hosts start
  // it explicitly on the dedicated D13/PB7 clock-out pin (logical 47) for
  // wiring to target XTAL1/CLKI; the shield UI manual xtalSetup() helper
  // remains available. D11/KEY_DOWN is no longer used for clock output.
  const uint32_t sckRequested = ispSckClockHz(s);
  s.ispSckQuarterUs = ispSckSoftwareQuarterUs(sckRequested);
  if (s.targetISP == IDC06) {
    zifMode(IDC06_PIN_RESET, HAL_OUTPUT);
    const uint32_t sckHardware = ispSckHardwareClockHz(sckRequested);
    if (sckHardware != 0) {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
      // Bare direct header: explicit pin directions matching hardware SPI on
      // D50(MISO)/D51(MOSI)/D52(SCK)/D53(RESET) = PB3/PB2/PB1/PB0.
      zifMode(IDC06_PIN_MOSI, HAL_OUTPUT);
      zifMode(IDC06_PIN_MISO, HAL_INPUT);
      zifMode(IDC06_PIN_SCK, HAL_OUTPUT);
#endif
      halSpiBegin();
      // ATmega2560 divider clock <= requested SCK (never faster).
      halSpiBeginTransaction(sckHardware);
      zifWrite(IDC06_PIN_SCK, false);
    } else {
      // Requested SCK below the 125 kHz hardware minimum: use the GPIO
      // software-SPI path (same pins) with quarter delay rounded up.
      zifWrite(IDC06_PIN_SCK, false);
      zifWrite(IDC06_PIN_MOSI, false);
      zifMode(IDC06_PIN_SCK, HAL_OUTPUT);
      zifMode(IDC06_PIN_MOSI, HAL_OUTPUT);
      zifMode(IDC06_PIN_MISO, HAL_INPUT);
      s.ispSckSoft = true;
    }
  } else {
    zifMode(s.ZIF40_PIN_RESET, HAL_OUTPUT);
    virtualSpi().begin(s.ZIF40_PIN_MOSI, s.ZIF40_PIN_MISO, s.ZIF40_PIN_SCK); // ZIF40
    virtualSpi().beginTransaction(vSPISettings(sckRequested, BITBANG_MSBFIRST, BITBANG_SPI_MODE0));
    zifWrite(s.ZIF40_PIN_SCK, false);
  }

  halDelayMs(20);                          // Wait for at least 20ms and enable serial programming
  if (s.STKP_stabDelay) halDelayMs(s.STKP_stabDelay);  // pin stabilization delay

  uint8_t loops = s.STKP_synchLoops;
  if (!loops) loops = 1;
  do {
    resetTarget(s, false);                 // Pulse RESET
    halDelayUs(100);
    resetTarget(s);
    halDelayUs(100);

    // AVR068 byteDelay: delay (ms) between each of the 4 command bytes.
    spi_transfer(s, s.msgBuffer[8]);
    if (s.STKP_byteDelay) halDelayMs(s.STKP_byteDelay);
    spi_transfer(s, s.msgBuffer[9]);
    if (s.STKP_byteDelay) halDelayMs(s.STKP_byteDelay);
    val = spi_transfer(s, s.msgBuffer[10]);
    if (s.STKP_byteDelay) halDelayMs(s.STKP_byteDelay);
    ins = spi_transfer(s, s.msgBuffer[11]);
    if (s.STKP_pollIndex == 4) val = ins;
    else if (s.STKP_pollIndex != 3) break;
    loops--;
  } while (s.STKP_pollValue != val && loops > 0);

  uiTraceHex(s, loops, '#');

  const bool pollActive =
      (s.STKP_pollIndex == 3 || s.STKP_pollIndex == 4);
  if (!pollActive) {
    // Legacy no-pollIndex path unchanged: break leaves loops nonzero -> OK.
    s.progMode = STK_PROGMODE_ISP;
    if (!loops) {
      respondError(s, STATUS_CMD_TOUT);
    } else {
      if (s.STKP_cmdexeDelay) halDelayMs(s.STKP_cmdexeDelay);
      respondOk(s);
    }
    return;
  }
  if (s.STKP_pollValue == val) {
    // Normal poll succeeded (including on the last synch loop).
    s.progMode = STK_PROGMODE_ISP;
    if (s.STKP_cmdexeDelay) halDelayMs(s.STKP_cmdexeDelay);
    respondOk(s);
    return;
  }

  // Normal polling failed: bounded ScratchMonkey limp-mode fallback.
  // Software SPI steps 2..7, reset pulse 50 ms high + 50 ms low per retry,
  // pollIndex 3 captures byte 3, pollIndex 4 captures byte 4.
  ispEnterSoftwareSpi(s);
  bool limpOk = false;
  while (!limpOk && ispSlowdownSoftwareSpi(s)) {
    ispLimpResetPulse(s);
    spi_transfer(s, s.msgBuffer[8]);
    if (s.STKP_byteDelay) halDelayMs(s.STKP_byteDelay);
    spi_transfer(s, s.msgBuffer[9]);
    if (s.STKP_byteDelay) halDelayMs(s.STKP_byteDelay);
    const uint8_t b3 = spi_transfer(s, s.msgBuffer[10]);
    if (s.STKP_byteDelay) halDelayMs(s.STKP_byteDelay);
    const uint8_t b4 = spi_transfer(s, s.msgBuffer[11]);
    const uint8_t resp = (s.STKP_pollIndex == 4) ? b4 : b3;
    limpOk = (resp == s.STKP_pollValue);
  }
  if (limpOk) {
    s.progMode = STK_PROGMODE_ISP;
    if (s.STKP_cmdexeDelay) halDelayMs(s.STKP_cmdexeDelay);
    respondOk(s);
    return;
  }

  // All limp retries exhausted: restore sane idle pins and report
  // ScratchMonkey-parity STATUS_CMD_FAILED (STKError = cmd).
  releaseIspPins(s);
  s.progMode = STK_PROGMODE_NONE;
  respondFailed(s);
}

void handleLeaveProgmodeIsp(Session& s) {
  if (!validateIsp(s, 1)) return;
  // AVR068 LEAVE_ISP body: [cmd, preDelay ms, postDelay ms]; optional fields
  // default to 0 for short frames (min length 1 kept).
  const uint8_t preDelay = s.msgLength >= 2 ? s.msgBuffer[1] : 0;
  const uint8_t postDelay = s.msgLength >= 3 ? s.msgBuffer[2] : 0;
  uiTraceLine(s, "EndISP");
  if (preDelay) halDelayMs(preDelay);

  releaseIspPins(s);

  s.progMode = STK_PROGMODE_NONE;
  s.newClear = true;
  if (postDelay) halDelayMs(postDelay);
  respondOk(s);
}

void handleChipEraseIsp(Session& s) {
  if (!validateIsp(s, 7)) return;
  const uint8_t eDelay = s.msgBuffer[1];              // STKP_eraseDelay
  const uint8_t method = s.msgBuffer[2];              // 0 = delay, 1 = RDY/BSY
  if (method > 1) {
    respondFailed(s);  // AVR068 defines only 0 (delay) and 1 (RDY/BSY)
    return;
  }

  spi_transaction(s, &s.msgBuffer[3], 3);

  if (method == 1) {
    // ScratchMonkey ISPPollReady uses a fixed 100 ms timeout; bounded.
    if (!ispPollReady(s, 100)) {
      respondError(s, STATUS_RDY_BSY_TOUT);
      return;
    }
  } else if (eDelay) {
    halDelayMs(eDelay);
  }
  respondOk(s);
}

void handleProgramFlashIsp(Session& s) {
  if (!validateIsp(s, 10)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if ((size & 0x01) != 0 || (uint32_t)10 + size > (uint32_t)s.msgLength) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded) {
    const uint8_t mode = s.msgBuffer[3];
    if (!legacyFlashRangeOk(s, s.STKP_address, size)) {
      respondFailed(s);
      return;
    }
    if ((mode & 0x01) != 0 && !legacyFlashPageSizeOk(s, size)) {
      respondFailed(s);
      return;
    }
  }
  programMemory(s, true);
}

void handleReadFlashIsp(Session& s) {
  if (!validateIsp(s, 4)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if ((size & 0x01) != 0 || size > kIspMaxReadSize) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded && !legacyFlashRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }
  const uint8_t cmd = s.msgBuffer[3];

  ispLoadExtendedAddress(s);
  uint16_t p = 2;
  for (uint16_t w = 0; w < (size >> 1); w++) {
    const uint8_t ahi = (uint8_t)((s.STKP_address >> 8) & 0xFF);
    const uint8_t alo = (uint8_t)(s.STKP_address & 0xFF);
    s.msgBuffer[p++] = spi_transaction(s, cmd, ahi, alo, 0x00);
    s.msgBuffer[p++] =
        spi_transaction(s, (uint8_t)(cmd | 0x08), ahi, alo, 0x00);
    s.STKP_address++;
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

void handleProgramEepromIsp(Session& s) {
  if (!validateIsp(s, 10)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if ((uint32_t)10 + size > (uint32_t)s.msgLength) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded &&
      !legacyEepromRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }
  programMemory(s, false);
}

void handleReadEepromIsp(Session& s) {
  if (!validateIsp(s, 4)) return;
  const uint16_t size = readBe16(s.msgBuffer[1], s.msgBuffer[2]);
  if (size > kIspMaxReadSize) {
    respondFailed(s);
    return;
  }
  if (s.deviceParamsLoaded &&
      !legacyEepromRangeOk(s, s.STKP_address, size)) {
    respondFailed(s);
    return;
  }
  const uint8_t cmd = s.msgBuffer[3];

  ispLoadExtendedAddress(s);
  uint16_t p = 2;
  for (uint16_t i = 0; i < size; i++) {
    s.msgBuffer[p++] =
        spi_transaction(s, cmd, (uint8_t)((s.STKP_address >> 8) & 0xFF),
                        (uint8_t)(s.STKP_address & 0xFF), 0x00);
    s.STKP_address++;
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

// Decode the fuse byte index (0 low, 1 high, 2 extended) from the 4-byte
// AVR ISP fuse instruction bytes. Write commands: 0xAC 0xA0 / 0xAC 0xA8 /
// 0xAC 0xA4 (ATmega128 datasheet doc2467 Table 129; avrdude.conf lfuse/
// hfuse/efuse write formats). Read commands: 0x50 0x00 (low), 0x58 0x08
// (high), 0x50 0x08 (extended) (same table, avrdude.conf read formats).
// Note 0xAC 0x80 is Chip Erase, not a fuse write.
bool ispFuseCommandIndex(const uint8_t cmd[4], uint8_t& index) {
  if (cmd[0] == 0xAC) {
    if (cmd[1] == 0xA0) { index = 0; return true; }
    if (cmd[1] == 0xA8) { index = 1; return true; }
    if (cmd[1] == 0xA4) { index = 2; return true; }
    return false;
  }
  if (cmd[0] == 0x50 && cmd[1] == 0x00) { index = 0; return true; }
  if (cmd[0] == 0x58 && cmd[1] == 0x08) { index = 1; return true; }
  if (cmd[0] == 0x50 && cmd[1] == 0x08) { index = 2; return true; }
  return false;
}

void handleProgramFuseIsp(Session& s) {
  if (!validateIsp(s, 5)) return;
  if (s.deviceParamsLoaded) {
    uint8_t fuseIndex = 0;
    if (!ispFuseCommandIndex(&s.msgBuffer[1], fuseIndex) ||
        !legacyFuseAllowed(s, fuseIndex)) {
      respondFailed(s);
      return;
    }
  }
  spi_transaction(s, &s.msgBuffer[1], 3);
  halDelayMs(20);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = STATUS_CMD_OK;
}

void handleReadFuseIsp(Session& s) {
  if (!validateIspPollRead(s)) return;
  if (s.deviceParamsLoaded) {
    uint8_t fuseIndex = 0;
    if (!ispFuseCommandIndex(&s.msgBuffer[2], fuseIndex) ||
        !legacyFuseAllowed(s, fuseIndex)) {
      respondFailed(s);
      return;
    }
  }
  respondIspReadValue(s, ispReadPollByte(s));
}

void handleProgramLockIsp(Session& s) {
  if (!validateIsp(s, 5)) return;
  if (s.deviceParamsLoaded && !legacyLockAllowed(s)) {
    respondFailed(s);
    return;
  }
  spi_transaction(s, &s.msgBuffer[1], 3);
  halDelayMs(20);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = STATUS_CMD_OK;
}

void handleReadLockIsp(Session& s) {
  if (!validateIspPollRead(s)) return;
  if (s.deviceParamsLoaded && !legacyLockAllowed(s)) {
    respondFailed(s);
    return;
  }
  respondIspReadValue(s, ispReadPollByte(s));
}

void handleReadSignatureIsp(Session& s) {
  if (!validateIspPollRead(s)) return;
  const uint8_t val = ispReadPollByte(s);
  // cmd3 = msgBuffer[4] // 0-high, 1-middle, 2-low
  if (s.msgBuffer[4] <= 2) {
    s.signature[s.msgBuffer[4]] = val;      // Store signature
  }
  respondIspReadValue(s, val);
}

void handleReadOsccalIsp(Session& s) {
  if (!validateIspPollRead(s)) return;
  respondIspReadValue(s, ispReadPollByte(s));
}

void handleSpiMulti(Session& s) {
  if (!validateIsp(s, 4)) return;
  const uint8_t numTX = s.msgBuffer[1];
  const uint8_t numRX = s.msgBuffer[2];
  const uint8_t rxStart = s.msgBuffer[3];
  if ((uint32_t)4 + numTX > (uint32_t)s.msgLength) {
    respondFailed(s);
    return;
  }
  // Response body is 3+numRX <= 275 bytes (defensive bound; numRX is a byte).
  if ((uint16_t)3 + (uint16_t)numRX > STK_MAX_REQUEST_BODY) {
    respondFailed(s);
    return;
  }
  if (rxStart > numTX) {
    respondFailed(s);
    return;
  }

  uint8_t rxCount = 0;
  for (uint8_t i = 0; i < numTX; i++) {
    const uint8_t val = spi_transfer(s, s.msgBuffer[4 + i]);
    if (i >= rxStart && rxCount < numRX) {
      s.msgBuffer[2 + rxCount] = val;
      rxCount++;
    }
  }
  // Extra zero clocks until numRX bytes are captured (or skipped rxStart).
  while (rxCount < numRX) {
    const uint8_t val = spi_transfer(s, 0x00);
    s.msgBuffer[2 + rxCount] = val;
    rxCount++;
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2 + rxCount] = STATUS_CMD_OK;
  s.msgLength = (uint16_t)(3 + rxCount);
}

void signatureReadISP(Session& s) {
  uint8_t buffer[] = { 0x10, 200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0 };
  memcpy(&s.msgBuffer, &buffer, sizeof(buffer));
  s.msgLength = sizeof(buffer);
  stk500v2Commands(s);    // Enter Progmode
  s.msgBuffer[0] = 0x30;
  s.msgBuffer[1] = 0;
  s.msgBuffer[3] = 0;
  for (uint8_t i = 0; i < 3; i++) {
    s.msgBuffer[2] = i;
    s.signature[i] = spi_transaction(s, s.msgBuffer, 3);
  }
  s.msgBuffer[0] = 0x11;
  s.msgLength = 1;
  stk500v2Commands(s);    // Leave Progmode
}

void signatureReadOLD(Session& s) {
  uint8_t buffer[] = { 0x10, 200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0 };
  memcpy(&s.msgBuffer, &buffer, sizeof(buffer));
  s.msgLength = sizeof(buffer);
  stk500v2Commands(s);
  s.msgBuffer[0] = 0x1B;
  for (uint8_t i = 0; i < 3; i++) {
    s.msgBuffer[1] = 4;     // pollIndex valid (1..4): capture 4th byte
    s.msgBuffer[2] = 0x30;
    s.msgBuffer[3] = 0;
    s.msgBuffer[4] = i;
    s.msgBuffer[5] = 0;
    s.msgLength = 6;
    stk500v2Commands(s);
  }
  s.msgBuffer[0] = 0x11;
  s.msgLength = 1;
  stk500v2Commands(s);
}
