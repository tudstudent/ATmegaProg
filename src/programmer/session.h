/*
  session.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Single consolidated session/state object holding all mutable state that
  used to be scattered file-scope globals in ATmegaProg.ino, avr_setup.h and
  stk500v2.h. On AVR exactly one static instance exists (in app.cpp, .bss);
  it is never placed on the stack (msgBuffer alone is 285 bytes).
*/

#pragma once

#include <stdint.h>
#include "../config.h"
#include "../targets/types.h"

/* Programming modes (formerly in stk500v2.h) */
#define STK_PROGMODE_NONE   0
#define STK_PROGMODE_ISP    1
#define STK_PROGMODE_HVPP   2
#define STK_PROGMODE_HVSP   3
#define STK_PROGMODE_JTAG   4
#define STK_PROGMODE_UPDI   5
#define STK_PROGMODE_TPI    6

struct Session {
  /* ---- STK500v2 parser state ---- */
  uint8_t  seqNum;
  uint16_t msgLength;
  uint16_t msgCPoint;
  uint8_t  msgBuffer[285];
  uint8_t  msgState;
  uint8_t  msgChecksum;
  uint32_t msgLastByteMs;

  /* ---- EnterProgMode / session parameters (STKP_*) ---- */
  uint8_t STKP_timeout;           // Command time-out (in ms)
  uint8_t STKP_stabDelay;         // Delay (in ms) used for pin stabilization
  uint8_t STKP_cmdexeDelay;       // Delay (in ms) used for EnterProgMode command execution
  uint8_t STKP_synchLoops;        // Number of synchronization loops
  uint8_t STKP_byteDelay;         // Delay (in ms) between each byte in EnterProgMode
  uint8_t STKP_pollValue;         // Poll value: 0x53 for AVR, 0x69 for AT89xx
  uint8_t STKP_pollIndex;         // Start address, received byte: 0 = no polling, 3 = AVR, 4 = AT89xx
  uint8_t STKP_progModeDelay;     // Delay (in ms) in connection with EnterProgMode
  uint8_t STKP_latchCycles;       // Number of xtal cycles used to latch OSCCAL
  uint8_t STKP_toggleVtg;         // Toggle Vtg when entering prog.mode (0=no, 1=yes)
  uint8_t STKP_powerOffDelay;     // Power-off delay (in ms)
  uint8_t STKP_resetDelayMs;      // RSTDELAY #1 (in ms)
  uint8_t STKP_resetDelayUs;      // RSTDELAY #2 (in us x 10)

  uint32_t STKP_address;          // Flashing address

  /* ---- Writeable parameter values ---- */
  uint8_t PARAM_VTARGET_VAL;          // default 50
  uint8_t PARAM_VADJUST_VAL;          // default 50
  uint8_t PARAM_OSC_PSCALE_VAL;       // default 1
  uint8_t PARAM_OSC_CMATCH_VAL;       // default 80
  uint8_t PARAM_SCK_DURATION_VAL;     // default 4
  uint8_t PARAM_RESET_POLARITY_VAL;   // default 1
  uint8_t PARAM_CONTROLLER_INIT_VAL;  // default 0

  /* ---- Engine / target state ---- */
  uint8_t ZIF40_PIN_RESET;
  uint8_t ZIF40_PIN_MOSI;
  uint8_t ZIF40_PIN_MISO;
  uint8_t ZIF40_PIN_SCK;

  bool targetISP;                 // false = ZIF40, true = IDC06
  uint8_t STKError;
  uint8_t progMode;
  uint8_t signature[3];
  bool newClear;
  bool STKdump;
  uint8_t viewMode;

  AVRPackage currentMCU;
  uint8_t currentMCUpackage;
  HVPP_Pins HVPP;
  HVSP_Pins HVSP;
};

/* Restores the exact initial values the former globals had at startup. */
void sessionInitDefaults(Session& s);
