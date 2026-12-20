/*
  cmd_hvsp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP commands 0x30-0x3C. Split mechanically from the former command chain.
*/

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/package_db.h"
#include "../targets/hvsp.h"
#include "commands_internal.h"

void handleEnterProgmodeHvsp(Session& s) {
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  // Bare fixture supports HVPP only.
  s.STKError = s.msgBuffer[0];
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_FAILED;
  return;
#endif

  // If current MCU package is none, disable progmode and answer timeout
  if (!s.currentMCUpackage) {
    s.STKError = s.msgBuffer[0];
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_TOUT;
    return;
  }

  s.STKP_stabDelay    = s.msgBuffer[1];   // 100 ms used for pin stabilization
  s.STKP_cmdexeDelay  = s.msgBuffer[2];   // 0 ms Delay in connection with the EnterProgMode
  uint8_t synchCycles  = s.msgBuffer[3];   // 6 Number of synchronization clock cycles
  s.STKP_latchCycles  = s.msgBuffer[4];   // 1 Number of PulseXtal1_HVSP cycles
  s.STKP_toggleVtg    = s.msgBuffer[5];   // 1 Toggle Vtg when entering prog.mode (0=no, 1=yes).
                                      // For parts with RSTDSBL functionality
  s.STKP_powerOffDelay= s.msgBuffer[6];   // 25 ms Power-off delay. Additional delay after Vtg is turned off
  s.STKP_resetDelayMs = s.msgBuffer[7];   // 0 ms Additional delay between Vtg is turned on and reset goes high.
  s.STKP_resetDelayUs = s.msgBuffer[8];   // 70 x10us Additional delay between Vtg is turned on and
                        // reset goes high. Total delay is RSTDELAY #1 (ms) + RSTDELAY #2 (us x 10)

  // 0. Load pins
  setupHVxP(s, s.currentMCUpackage);

  // 1. Set the Prog_enable pins to “000” and wait at least 100ns.
  if (s.HVSP.PEN0) zifWrite(s.HVSP.PEN0, false);
  if (s.HVSP.PEN1) zifWrite(s.HVSP.PEN1, false);
  if (s.HVSP.PEN2) zifWrite(s.HVSP.PEN2, false);
  if (s.HVSP.PEN3) zifWrite(s.HVSP.PEN3, false);
  zifWrite(s.currentMCU.RESET, false);

  // 2. Apply 4.5 - 5.5V between VCC and GND. Ensure that VCC reaches at least 1.8V within the next 20 µs
  zifWrite(s.currentMCU.VCC1, true);          // Zapni VCC (5V)
  halDelayUs(100);                       // Stabilizácia

  // Note: some parts (e.g. tiny25 with SDO == PEN2) require toggling SCI at least six times.

  // 3. Apply HV to RESET
  frontendHvOn(s.currentMCU.HVPP);
  halDelayUs(10);
  if (frontendHvFault()) {
    frontendHvOff();
    setupHVxP(s, s.currentMCUpackage, false);
    frontendDisconnect();
    s.STKError = s.msgBuffer[0];
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_FAILED;
    return;
  }

  // 4. Release the Prog_enable[2]/SDO pin after tHVRST has elapsed.
  zifMode(s.HVSP.PEN2, HAL_INPUT);
  zifMode(s.HVSP.SDO, HAL_INPUT);

  // 5. Wait at least 50µs before giving any serial instructions on SDI/SII.
  halDelayUs(300);                        // Short pause after 12V apply

  s.progMode = STK_PROGMODE_HVSP;

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
}

void handleLeaveProgmodeHvsp(Session& s) {
  uiTraceLine(s, "EndSP");
  zifWrite(s.HVSP.SCI, false);
  zifWrite(s.currentMCU.RESET, false);
  frontendHvOff();
  setupHVxP(s, s.currentMCUpackage, false);
  frontendDisconnect();

  s.progMode = STK_PROGMODE_NONE;

  s.newClear = true;
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
}

void handleChipEraseHvsp(Session& s) {
  uint16_t timeout = 100 * s.msgBuffer[1];  // 0x28 eq 40 ms - Poll timeout
  uint8_t eraseTime = s.msgBuffer[2];       // 0x00 Delay (in ms) to ensure that the erase of the
                                          // device is finished. If 0, polling will be used.

  doubleTransfer(s, 0x80, 0x4C);
  doubleTransfer(s, 0x00, 0x64);
  doubleTransfer(s, 0x00, 0x6C);

  if (eraseTime) halDelayMs(eraseTime);
  else while(zifRead(s.HVSP.SDO) == false && timeout > 0) {
    halDelayUs(10);
    timeout--;
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleProgramFlashHvsp(Session& s) {
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint8_t  mode = s.msgBuffer[3]; // 0xCD
                                                                // bug t26 sends 0xC0
  /*  Bit Function
        0   0 = Word mode, 1 = Page mode
        1-3 Page size Bit 3 2 1
                          0 0 0   256
                          0 0 1   2
                          0 1 0   4
                          0 1 1   8
                          1 0 0   16
                          1 0 1   32
                          1 1 0   64
                          1 1 1   128
        4-5 no function
        6   1 = Last page sent
        7   0 = Don't write page, 1 = Write page
    */

  uint16_t timeout = 100 * s.msgBuffer[4]; // 6 ms
  uint16_t p = 5;

  doubleTransfer(s, 0x10, 0x4C);     // Load “Write FLASH Command

  if (mode & 0x01) {                // PAGE MODE
    for (uint16_t i = 0; i < (size >> 1); i++) {
      doubleTransfer(s, (s.STKP_address + i) & 0xFF, 0x0C);
      doubleTransfer(s, s.msgBuffer[p++]     , 0x2C);  // LOW byte
      doubleTransfer(s, 0x00, 0x6D);
      doubleTransfer(s, 0x00, 0x6C);
      doubleTransfer(s, s.msgBuffer[p++]     , 0x3C);  // HIGH byte
      doubleTransfer(s, 0x00, 0x7D);
      doubleTransfer(s, 0x00, 0x7C);
    }
    if (mode & 0x80) {              // WRITE PAGE
      doubleTransfer(s, (s.STKP_address >> 8) & 0xFF, 0x1C);
      doubleTransfer(s, 0x00, 0x64);
      doubleTransfer(s, 0x00, 0x6C);

      while(zifRead(s.HVSP.SDO) == false && timeout > 0) {
        halDelayUs(10);
        timeout--;
      }
    }
    s.STKP_address += (size >> 1);

  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadFlashHvsp(Session& s) {
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint8_t p = 2;

  doubleTransfer(s, 0x02, 0x4C);     // Load “Read FLASH" Command

  for (uint16_t i = 0; i < (size >> 1); i++) {
    doubleTransfer(s,  s.STKP_address       & 0xFF, 0x0C);
    doubleTransfer(s, (s.STKP_address >> 8) & 0xFF, 0x1C);
    doubleTransfer(s, 0x00, 0x68);
    s.msgBuffer[p++] = doubleTransfer(s, 0x00, 0x6C);  // LOW byte
    doubleTransfer(s, 0x00, 0x78);
    s.msgBuffer[p++] = doubleTransfer(s, 0x00, 0x7C);  // HIGH byte
    s.STKP_address++;
  }

  s.msgLength = 3 + size;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p] = STATUS_CMD_OK;
}

void handleProgramEepromHvsp(Session& s) {
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint8_t  mode = s.msgBuffer[3]; // 0xC5
                                                                // bug t26 sends 0xC0
  /*  Bit Function
        0   0 = Word mode, 1 = Page mode
        1-3 Page size Bit 3 2 1
                          0 0 0   256
                          0 0 1   2
                          0 1 0   4
                          0 1 1   8
                          1 0 0   16
                          1 0 1   32
                          1 1 0   64
                          1 1 1   128
        4-5 no function
        6   1 = Last page sent
        7   0 = Don't write page, 1 = Write page
    */

  uint16_t timeout = 100 * s.msgBuffer[4];     // 20 ms
  uint16_t p = 5;

  doubleTransfer(s, 0x11, 0x4C);             // Load “Write EEPROM” Command

  if (mode & 0x01) {                // PAGE MODE
    for (uint16_t i = 0; i < size; i++) {
      doubleTransfer(s,  s.STKP_address       & 0xFF, 0x0C);
      doubleTransfer(s, (s.STKP_address >> 8) & 0xFF, 0x1C);
      doubleTransfer(s, s.msgBuffer[p++]            , 0x2C);
      doubleTransfer(s, 0x00, 0x6D);
      doubleTransfer(s, 0x00, 0x6C);
      s.STKP_address++;
    }
    if (mode & 0x80) {              // WRITE PAGE
      doubleTransfer(s, 0x00, 0x64);
      doubleTransfer(s, 0x00, 0x6C);

      while(zifRead(s.HVSP.SDO) == false && timeout > 0) {
        halDelayUs(10);
        timeout--;
      }
    }

  } else {                          // BYTE MODE
    for (uint16_t i = 0; i < size; i++) {
      doubleTransfer(s,  s.STKP_address       & 0xFF, 0x0C);
      doubleTransfer(s, (s.STKP_address >> 8) & 0xFF, 0x1C);
      doubleTransfer(s, s.msgBuffer[p++]            , 0x2C);
      doubleTransfer(s, 0x00, 0x6D);
      doubleTransfer(s, 0x00, 0x64);
      doubleTransfer(s, 0x00, 0x6C);
      s.STKP_address++;
    }
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadEepromHvsp(Session& s) {
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint8_t p = 2;

  doubleTransfer(s, 0x03, 0x4C);             // Load “Read EEPROM” Command

  for (uint16_t i = 0; i < size; i++) {
    doubleTransfer(s,  s.STKP_address       & 0xFF, 0x0C);
    doubleTransfer(s, (s.STKP_address >> 8) & 0xFF, 0x1C);
    doubleTransfer(s, 0x00, 0x68);
    s.msgBuffer[p++] = doubleTransfer(s, 0x00, 0x6C);
    s.STKP_address++;
  }

  s.msgLength = 3 + size;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p] = STATUS_CMD_OK;
}

void handleProgramFuseHvsp(Session& s) {
  uint8_t addr = s.msgBuffer[1];            // Address of fuse byte (low, high, ext, ext2)
  uint8_t fuse = s.msgBuffer[2];            // Fuse data
  uint16_t timeout = 100 * s.msgBuffer[3];  // 0x19 eq 25 ms - Poll timeout

  doubleTransfer(s, 0x40, 0x4C);
  doubleTransfer(s, fuse, 0x2C);

  if (addr == 0) {
    doubleTransfer(s, 0x00, 0x64);
    doubleTransfer(s, 0x00, 0x6C);
  } else
  if (addr == 1) {
    doubleTransfer(s, 0x00, 0x74);
    doubleTransfer(s, 0x00, 0x7C);
  } else
  if (addr == 2) {
    doubleTransfer(s, 0x00, 0x66);
    doubleTransfer(s, 0x00, 0x6E);
  }

  while(zifRead(s.HVSP.SDO) == false && timeout > 0) {
    halDelayUs(10);
    timeout--;
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadFuseHvsp(Session& s) {
  uint8_t val = 0;
  uint8_t addr = s.msgBuffer[1];            // Address of fuse byte (low, high, ext, ext2)

  doubleTransfer(s, 0x04, 0x4C);

  if (addr == 0) {
    doubleTransfer(s, 0x00, 0x68);
    val = doubleTransfer(s, 0x00, 0x6C);
  } else
  if (addr == 1) {
    doubleTransfer(s, 0x00, 0x7A);
    val = doubleTransfer(s, 0x00, 0x7C);
  } else
  if (addr == 2) {
    doubleTransfer(s, 0x00, 0x6A);
    val = doubleTransfer(s, 0x00, 0x6E);
  }

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleProgramLockHvsp(Session& s) {
  uint8_t fuse = s.msgBuffer[2];           // Fuse data
  uint16_t timeout = 100 * s.msgBuffer[3];  // 0x19 eq 25 ms - Poll timeout

  doubleTransfer(s, 0x20, 0x4C);
  doubleTransfer(s, fuse, 0x2C);
  doubleTransfer(s, 0x00, 0x64);
  doubleTransfer(s, 0x00, 0x6C);

  while(zifRead(s.HVSP.SDO) == false && timeout > 0) {
    halDelayUs(10);
    timeout--;
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadLockHvsp(Session& s) {
  uint8_t val = 0;
  doubleTransfer(s, 0x04, 0x4C);
  doubleTransfer(s, 0x00, 0x78);
  // doubleTransfer(0x00, 0x68);
  val = doubleTransfer(s, 0x00, 0x6C);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleReadSignatureHvsp(Session& s) {
  uint8_t val = 0;
  uint8_t addr = s.msgBuffer[1];            // Address of signature byte

  doubleTransfer(s, 0x08, 0x4C);
  doubleTransfer(s, addr, 0x0C);
  doubleTransfer(s, 0x00, 0x68);
  val = doubleTransfer(s, 0x00, 0x6C);

  if (s.msgBuffer[1] <= 2) {
    s.signature[s.msgBuffer[1]] = val;        // Store signature
  }

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleReadOsccalHvsp(Session& s) {
  uint8_t val = 0;
  doubleTransfer(s, 0x08, 0x4C);
  doubleTransfer(s, 0x00, 0x0C);
  doubleTransfer(s, 0x00, 0x78);
  val = doubleTransfer(s, 0x00, 0x7C);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}
