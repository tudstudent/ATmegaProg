/*
  cmd_general.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  General STK500v2 commands: SIGN_ON, SET/GET_PARAMETER,
  SET_DEVICE_PARAMETERS, OSCCAL, LOAD_ADDRESS, FIRMWARE_UPGRADE and
  SET_CONTROL_STACK. Split mechanically from the former command chain.
*/

#include "../V2commands.h"
#include "../app/version.h"
#include "../hal/ui.h"
#include "../programmer/session.h"
#include "commands_internal.h"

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
  uint8_t ins = s.msgBuffer[1];
  uint8_t val = 0;
  uiTraceParam(s, ins);
  uint8_t result = STATUS_CMD_OK;
  val = s.msgBuffer[2];
  switch (ins) {
    case PARAM_VTARGET:
      s.PARAM_VTARGET_VAL = val;
      break;
    case PARAM_VADJUST:
      s.PARAM_VADJUST_VAL = val;
      break;
    case PARAM_OSC_PSCALE:
      s.PARAM_OSC_PSCALE_VAL = val;
      break;
    case PARAM_OSC_CMATCH:
      s.PARAM_OSC_CMATCH_VAL = val;
      break;
    case PARAM_SCK_DURATION:
      s.PARAM_SCK_DURATION_VAL = val;
      break;
    case PARAM_RESET_POLARITY:
      s.PARAM_RESET_POLARITY_VAL = val;
      break;
    case PARAM_CONTROLLER_INIT:
      s.PARAM_CONTROLLER_INIT_VAL = val;
      break;
    default:
      result = STATUS_SET_PARAM_MISSING;
      s.STKError = s.msgBuffer[0];
  }

   s.msgLength = 2;
   s.msgBuffer[1] = result;
}

void handleGetParameter(Session& s) {
  uint8_t ins = s.msgBuffer[1];
  uint8_t val = 0;
  uiTraceParam(s, ins);
  switch (ins) {
    case PARAM_BUILD_NUMBER_LOW:  // 0x80
      val = PARAM_BUILD_NUMBER_LOW_VAL;
      break;
    case PARAM_BUILD_NUMBER_HIGH: // 0x81
      val = PARAM_BUILD_NUMBER_HIGH_VAL;
      break;
    case PARAM_HW_VER:            // 0x90
      val = HWVERSION;
      break;
    case PARAM_SW_MAJOR:          // 0x91
      val = SWMAJOR;
      break;
    case PARAM_SW_MINOR:          // 0x92
      val = SWMINOR;
      break;
    case PARAM_VTARGET:           // 0x94
      val = s.PARAM_VTARGET_VAL;    // target VCC voltage x100 mV
      break;
    case PARAM_VADJUST:           // 0x95
      val = s.PARAM_VADJUST_VAL;    // target AREF voltage x100 mV
      break;
    case PARAM_OSC_PSCALE:        // 0x96
      val = s.PARAM_OSC_PSCALE_VAL;
      break;
    case PARAM_OSC_CMATCH:        // 0x97
      val = s.PARAM_OSC_CMATCH_VAL;
      break;
    case PARAM_SCK_DURATION:      // 0x98
      val = s.PARAM_SCK_DURATION_VAL;
      break;
    case PARAM_RESET_POLARITY:    // 0x9E
      val = s.PARAM_RESET_POLARITY_VAL;
      break;
    case PARAM_CONTROLLER_INIT:   // 0x9F
      val = s.PARAM_CONTROLLER_INIT_VAL;
      break;
    default:
      val = 0;
  }

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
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
  s.STKP_address = ((uint32_t)s.msgBuffer[1] << 24) | \
                 ((uint32_t)s.msgBuffer[2] << 16) | \
                 ((uint32_t)s.msgBuffer[3]  << 8) | \
                  (uint32_t)s.msgBuffer[4];

  // answer
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (s.msgLength != 5) {
    s.msgBuffer[1] = STATUS_CMD_FAILED;
    s.STKError = s.msgBuffer[0];
  }
  s.msgLength = 2;
}

void handleFirmwareUpgrade(Session& s) {
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_UNKNOWN;
}

void handleSetControlStack(Session& s) {
  // Data = msgBuffer[1] - msgBuffer[33] // Control stack Data 32 bytes

  /*
    Bit	Signál	  Význam (pre ATmega328P)

    Bit 0	PAGEL	  Program Memory Page Load
    Bit 1	XA1	    Action Bit 1 (určuje typ operácie)
    Bit 2	XA0	    Action Bit 0 (určuje typ operácie)
    Bit 3	BS1	    Byte Select 1 (výber horného/dolného bajtu)

    Bit 4	WR	    Write Pulse (aktívny v log. 0)
    Bit 5	OE	    Output Enable (aktívny v log. 0)
    Bit 6	RDY/BSY	Sledovanie stavu Ready/Busy
    Bit 7	BS2	    Byte Select 2 (len pre čipy s >8KB Flash)
    */

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
}
