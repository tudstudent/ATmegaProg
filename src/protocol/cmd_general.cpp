/*
  cmd_general.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  General STK500v2 commands: SIGN_ON, SET/GET_PARAMETER,
  SET_DEVICE_PARAMETERS, OSCCAL, LOAD_ADDRESS, FIRMWARE_UPGRADE,
  SET_CONTROL_STACK and XPROG_SETMODE.

  Parameter compatibility notes:
  - SCRATCHMONKEY_STATUS_LEDS (0x2A), DISCHARGEDELAY (0xA4) and
    STATUS_TGT_CONN (0xA1) are STK600/ScratchMonkey vendor extensions.
  - Parameters >= 0xC0 are 2-byte parameters (big-endian hi, lo). Only
    PARAM2_SCK_DURATION is implemented here; other 2-byte IDs fail.
  - Unknown parameters now return STATUS_CMD_FAILED (0xC0), not the old
    STATUS_SET_PARAM_MISSING (0x82) / silent OK-0 behavior.
*/

#include <string.h>

#include "../V2commands.h"
#include "../app/version.h"
#include "../hal/ui.h"
#include "../programmer/session.h"
#include "commands_internal.h"

namespace {

// Reply [cmd, status] for the current command, keeping msgBuffer[0] as-is.
void respondStatus(Session& s, uint8_t status) {
  s.msgLength = 2;
  s.msgBuffer[1] = status;
}

// Command failed: latch STKError to the command byte and reply STATUS_CMD_FAILED.
void respondFailed(Session& s) {
  s.STKError = s.msgBuffer[0];
  respondStatus(s, STATUS_CMD_FAILED);
}

}  // namespace

void handleSignOn(Session& s) {
  s.STKError = 0;

  s.msgLength = 11;
  s.msgBuffer[1]  = STATUS_CMD_OK;

  s.msgBuffer[2]  = 8;
  s.msgBuffer[3]  = 'S';
  s.msgBuffer[4]  = 'T';
  s.msgBuffer[5]  = 'K';
  s.msgBuffer[6]  = '5';
  s.msgBuffer[7]  = '0';
  s.msgBuffer[8]  = '0';
  s.msgBuffer[9]  = '_';
  s.msgBuffer[10] = '2';
}

void handleSetParameter(Session& s) {
  // Body: cmd, param [, value] or [, value_hi, value_lo] for param >= 0xC0.
  if (s.msgLength < 2) {
    respondFailed(s);
    return;
  }
  const uint8_t param = s.msgBuffer[1];
  uiTraceParam(s, param);

  const bool twoByteParam = (param >= 0xC0);
  const uint16_t valueLength = twoByteParam ? 4 : 3;
  if (s.msgLength < valueLength) {
    // Truncated value: validate before reading msgBuffer[2..3].
    respondFailed(s);
    return;
  }

  const uint16_t value = twoByteParam
      ? (uint16_t)(((uint16_t)s.msgBuffer[2] << 8) | s.msgBuffer[3])
      : (uint16_t)s.msgBuffer[2];

  switch (param) {
    case PARAM_VTARGET:
      s.PARAM_VTARGET_VAL = (uint8_t)value;   // permissive; bare VCC is external
      break;
    case PARAM_VADJUST:
      s.PARAM_VADJUST_VAL = (uint8_t)value;
      break;
    case PARAM_OSC_PSCALE:
      s.PARAM_OSC_PSCALE_VAL = (uint8_t)value;
      break;
    case PARAM_OSC_CMATCH:
      s.PARAM_OSC_CMATCH_VAL = (uint8_t)value;
      break;
    case PARAM_SCK_DURATION:
      // 1-byte form: replace the value (zero-extended into the uint16 storage).
      s.PARAM_SCK_DURATION_VAL = value;
      break;
    case PARAM2_SCK_DURATION:
      // STK600 2-byte form: full 16-bit SCK duration.
      s.PARAM_SCK_DURATION_VAL = value;
      break;
    case PARAM_RESET_POLARITY:
      s.PARAM_RESET_POLARITY_VAL = (uint8_t)value;
      break;
    case PARAM_CONTROLLER_INIT:
      s.PARAM_CONTROLLER_INIT_VAL = (uint8_t)value;
      break;
    case PARAM_DISCHARGEDELAY:
      // STK600/ScratchMonkey TPI parameter: stored only (no TPI engine yet).
      s.PARAM_DISCHARGEDELAY_VAL = (uint8_t)value;
      break;
    case PARAM_SCRATCHMONKEY_STATUS_LEDS:
      // Vendor status LED mask; UI maps PGM/ERR/RDY/VFY onto the shield LEDs.
      s.statusLedMask = (uint8_t)value;
      uiStatusLeds(s, (uint8_t)value);
      break;
    default:
      respondFailed(s);
      return;
  }

  respondStatus(s, STATUS_CMD_OK);
}

void handleGetParameter(Session& s) {
  if (s.msgLength < 2) {
    respondFailed(s);
    return;
  }
  const uint8_t param = s.msgBuffer[1];
  uiTraceParam(s, param);

  // 2-byte parameter: 4-byte response body [cmd, OK, hi, lo].
  if (param == PARAM2_SCK_DURATION) {
    s.msgLength = 4;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = (uint8_t)(s.PARAM_SCK_DURATION_VAL >> 8);
    s.msgBuffer[3] = (uint8_t)(s.PARAM_SCK_DURATION_VAL & 0xFF);
    return;
  }

  uint8_t value = 0;
  switch (param) {
    case PARAM_BUILD_NUMBER_LOW:  // 0x80
      value = PARAM_BUILD_NUMBER_LOW_VAL;
      break;
    case PARAM_BUILD_NUMBER_HIGH: // 0x81
      value = PARAM_BUILD_NUMBER_HIGH_VAL;
      break;
    case PARAM_HW_VER:            // 0x90
      value = HWVERSION;
      break;
    case PARAM_SW_MAJOR:          // 0x91
      value = SWMAJOR;
      break;
    case PARAM_SW_MINOR:          // 0x92
      value = SWMINOR;
      break;
    case PARAM_VTARGET:           // 0x94
      value = s.PARAM_VTARGET_VAL;    // target VCC voltage x100 mV
      break;
    case PARAM_VADJUST:           // 0x95
      value = s.PARAM_VADJUST_VAL;    // target AREF voltage x100 mV
      break;
    case PARAM_OSC_PSCALE:        // 0x96
      value = s.PARAM_OSC_PSCALE_VAL;
      break;
    case PARAM_OSC_CMATCH:        // 0x97
      value = s.PARAM_OSC_CMATCH_VAL;
      break;
    case PARAM_SCK_DURATION:      // 0x98: low byte of the 16-bit duration
      value = (uint8_t)(s.PARAM_SCK_DURATION_VAL & 0xFF);
      break;
    case PARAM_TOPCARD_DETECT:    // 0x9A: read-only stub
      value = 0;
      break;
    case PARAM_STATUS:            // 0x9C: read-only stub
      value = 0;
      break;
    case PARAM_DATA:              // 0x9D: read-only stub
      value = 0;
      break;
    case PARAM_RESET_POLARITY:    // 0x9E
      value = s.PARAM_RESET_POLARITY_VAL;
      break;
    case PARAM_CONTROLLER_INIT:   // 0x9F
      value = s.PARAM_CONTROLLER_INIT_VAL;
      break;
    case PARAM_STATUS_TGT_CONN:   // 0xA1: STK600 stub
      value = 0;
      break;
    case PARAM_DISCHARGEDELAY:    // 0xA4: STK600 TPI parameter (stored only)
      value = s.PARAM_DISCHARGEDELAY_VAL;
      break;
    case PARAM_SCRATCHMONKEY_STATUS_LEDS:  // 0x2A: vendor write-only, read back latch
      value = s.statusLedMask;
      break;
    default:
      // Unknown 1-byte or 2-byte parameter ID.
      respondFailed(s);
      return;
  }

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = value;
}

void handleSetDeviceParameters(Session& s) {
/* 5.1.4. Device Parameter Setting Command (CMD_SET_DEVICE_PARAMETERS) [$04]
(Translator's Note) Although not described in the original text, it is defined in the
command.h file. It is not actually used and is treated as an undefined command.

 *  Štruktúra dát pre CMD_SET_DEVICE_PARAMETERS (20 bajtov)
Index  Názov param. Dĺžka Popis
0     deviceCode      1B  ID čipu (napr. 0x41 pre ATmega2560).
1     revision        1B  Revízia hardvéru (zvyčajne 0x00).
2     progType        1B  0 = Parallel, 1 = Serial (ISP).
3     parMode         1B  Príznak pre paralelný režim (zvyčajne 0x01).
4     polling         1B  Čakanie na koniec zápisu (0 = nie, 1 = áno).
5     selfTimed       1B  Použitie interného časovača pre zápis.
6     lockDie         1B  Počet bajtov Lock bits (zvyčajne 1).
7     fuseDie         1B  Počet bajtov Fuse bits (zvyčajne 3).
8     flashPollVal1   1B  Hodnota 1 pre polling Flash pamäte.
9     flashPollVal2   1B  Hodnota 2 pre polling Flash pamäte.
10    eepromPollVal1  1B  Hodnota 1 pre polling EEPROM.
11    eepromPollVal2  1B  Hodnota 2 pre polling EEPROM.
12-13 pageSize        2B  Veľkosť stránky vo Flash (napr. 0x0100 = 256B).
14-15 eepromSize      2B  Celková veľkosť EEPROM v bajtoch.
16-19 flashSize       4B  Celková veľkosť Flash pamäte v bajtoch (napr. 0x00040000 pre 256KB).
*/
  // Currently nothing work

  // answer unknown
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_UNKNOWN;
}

void handleOsccal(Session& s) {
  // Read documentation first !!! AVR053, AVR054, AVR055

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_UNKNOWN;
}

void handleLoadAddress(Session& s) {
  // Validate the exact length BEFORE reading address bytes. Unlike the old
  // implementation, malformed frames leave STKP_address untouched.
  if (s.msgLength != 5) {
    respondFailed(s);
    return;
  }
  s.STKP_address = ((uint32_t)s.msgBuffer[1] << 24) |
                   ((uint32_t)s.msgBuffer[2] << 16) |
                   ((uint32_t)s.msgBuffer[3] << 8) |
                    (uint32_t)s.msgBuffer[4];
  respondStatus(s, STATUS_CMD_OK);
}

void handleFirmwareUpgrade(Session& s) {
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_UNKNOWN;
}

void handleSetControlStack(Session& s) {
  // Body: cmd + 32 control-stack bytes. The fixed-pin HVPP engine does not
  // use the stack yet; it is stored for the upcoming control-stack engine.
  if (s.msgLength != 33) {
    respondFailed(s);
    return;
  }
  memcpy(s.controlStack, &s.msgBuffer[1], sizeof(s.controlStack));
  s.controlStackLoaded = true;
  respondStatus(s, STATUS_CMD_OK);
}

void handleXprogSetMode(Session& s) {
  // Body: cmd, xprog mode. CMD_XPROG (0x50) itself is still unknown.
  if (s.msgLength < 2) {
    respondFailed(s);
    return;
  }
  s.xprogMode = s.msgBuffer[1];
  respondStatus(s, STATUS_CMD_OK);
}
