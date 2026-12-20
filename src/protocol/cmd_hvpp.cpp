/*
  cmd_hvpp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVPP commands 0x20-0x2C. Split mechanically from the former command chain.
*/

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/package_db.h"
#include "../targets/hvpp.h"
#include "commands_internal.h"

void handleEnterProgmodePp(Session& s) {
  // If current MCU package is none, disable progmode and answer timeout
  if (!s.currentMCUpackage) {
    s.STKError = s.msgBuffer[0];
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_TOUT;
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
    s.STKError = s.msgBuffer[0];
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_FAILED;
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
  uint16_t timeout = 5000;  // 50 ms
  while(zifRead(s.HVPP.RDY) == false && timeout > 0) {
    halDelayUs(10);
    timeout--;
  }

  s.progMode = STK_PROGMODE_HVPP;

  // Answer
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleLeaveProgmodePp(Session& s) {
  uiTraceLine(s, "EndPP");
  frontendHvOff();
  setupHVxP(s, s.currentMCUpackage, false);
  frontendDisconnect();

  s.progMode = STK_PROGMODE_NONE;

  s.newClear = true;
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
}

void handleChipErasePp(Session& s) {
  uint8_t  pulseWidth    = s.msgBuffer[1]; //  0 ms
  uint16_t timeout = 100 * s.msgBuffer[2]; // 10 ms

  loadCommand(s, 0x80);
  zifWrite(s.HVPP.WR, false);
  if (pulseWidth) halDelayMs(pulseWidth);
  else halDelayUs(1);
  zifWrite(s.HVPP.WR, true);

  while(zifRead(s.HVPP.RDY) == false && timeout > 0) {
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

void handleProgramFlashPp(Session& s) {
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint8_t  mode = s.msgBuffer[3]; // 0xCF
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
  uint16_t timeout = 100 * s.msgBuffer[4]; // 20 ms
  uint16_t p = 5;

  if (mode & 0x01) {              // PAGE MODE
    loadCommand(s, 0x10);
    for (uint16_t i = 0; i < (size >> 1); i++) {
      loadAddress(s, (s.STKP_address + i) & 0xFF, false);
      loadData(s, s.msgBuffer[p++], false);
      loadData(s, s.msgBuffer[p++], true);
      zifWrite(s.HVPP.PAGEL, true); // LATCH Data
      halDelayUs(1);
      zifWrite(s.HVPP.PAGEL, false);
    }

    if (mode & 0x80) {           // WRITE PAGE
      loadAddress(s, (s.STKP_address >> 8) & 0xFF, true);
      commitWrite(s);                  // negative pulse WR starts programming

      while(zifRead(s.HVPP.RDY) == false && timeout > 0) {
        halDelayUs(10);
        timeout--;
      }
    }

    s.STKP_address += (size >> 1);

    if (mode & 0x40) {               // Last page programmed
      loadCommand(s, 0x00);
    }
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadFlashPp(Session& s) {
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint16_t p = 2;

  for (uint16_t i = 0; i < (size >> 1); i++) {
    loadCommand(s, 0x02);
    loadAddress(s, (s.STKP_address >> 8) & 0xFF, true);
    loadAddress(s,  s.STKP_address       & 0xFF, false);
    s.msgBuffer[p++] = readByte(s, false);
    s.msgBuffer[p++] = readByte(s, true);
    s.STKP_address++;
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

void handleProgramEepromPp(Session& s) {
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

  uint16_t timeout = 100 * s.msgBuffer[4]; // 20 ms
  uint16_t p = 5;

  if (mode & 0x01 || mode & 0x80) {              // PAGE MODE
    loadCommand(s, 0x11);
    loadAddress(s, (s.STKP_address >> 8) & 0xFF, true);
    for (uint16_t i = 0; i < size; i++) {
      loadAddress(s,  s.STKP_address & 0xFF, false);
      loadData(s, s.msgBuffer[p++]);
      zifWrite(s.HVPP.PAGEL, true); // LATCH Data
      halDelayUs(1);
      zifWrite(s.HVPP.PAGEL, false);
      s.STKP_address++;
    }
    if (mode & 0x80) {           // WRITE PAGE
      zifWrite(s.HVPP.BS1, false);
      commitWrite(s);                  // negative pulse WR starts programming

      while(zifRead(s.HVPP.RDY) == false && timeout > 0) {
        halDelayUs(10);
        timeout--;
      }
    }
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadEepromPp(Session& s) {
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint16_t p = 2;

  for (uint16_t i = 0; i < size; i++) {
    loadCommand(s, 0x03);
    loadAddress(s, (s.STKP_address >> 8) & 0xFF, true);
    loadAddress(s,  s.STKP_address       & 0xFF, false);
    s.msgBuffer[p++] = readByte(s, false);
    s.STKP_address++;
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p++] = STATUS_CMD_OK;
  s.msgLength = p;
}

void handleProgramFusePp(Session& s) {
  uint8_t fuse           = s.msgBuffer[1];
  // BS1=0, BS2=0 - low
  // BS1=1, BS2=0 - high
  // BS1=0, BS2=1 - extended
  uint8_t  pulseWidth    = s.msgBuffer[3]; // 0 ms
  uint16_t timeout = 100 * s.msgBuffer[4]; // 5 ms

  loadCommand(s, 0x40);
  loadData(s, s.msgBuffer[2]);
  zifWrite(s.HVPP.BS1, (fuse & 0x01) == 1);
  zifWrite(s.HVPP.BS2, (fuse & 0x02) == 2);
  commitWrite(s, pulseWidth);

  while(zifRead(s.HVPP.RDY) == false && timeout > 0) {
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

void handleReadFusePp(Session& s) {
  uint8_t val = 0;
  uint8_t fuse = s.msgBuffer[1];    // Address of fuse byte (low, high, ext, ext2)
  // BS1=0, BS2=0 - low
  // BS1=1, BS2=1 - high
  // BS1=0, BS2=1 - extended
  // BS1=1, BS2=0 - lock
  // else

  loadCommand(s, 0x04);
  zifWrite(s.HVPP.BS2, fuse >= 1);
  val = readByte(s, (fuse & 0x01) == 1);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleProgramLockPp(Session& s) {
  uint8_t  pulseWidth    = s.msgBuffer[3]; // 0 ms
  uint16_t timeout = 100 * s.msgBuffer[4]; // 5 ms

  loadCommand(s, 0x20);
  loadData(s, s.msgBuffer[2]);
  commitWrite(s, pulseWidth);

  while(zifRead(s.HVPP.RDY) == false && timeout > 0) {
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

void handleReadLockPp(Session& s) {
  uint8_t val = 0;
  uint8_t fuse = s.msgBuffer[1];    // Address of fuse byte (low, high, ext, ext2)

  loadCommand(s, 0x04);
  zifWrite(s.HVPP.BS2, false);    // requered if XA1/BS2 same pin
  val = readByte(s, true);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleReadSignaturePp(Session& s) {
  uint8_t val = 0;
  loadCommand(s, 0x08);
  loadAddress(s, s.msgBuffer[1]);
  val = readByte(s, false);

  if (s.msgBuffer[1] <= 2) {
    s.signature[s.msgBuffer[1]] = val;      // Store signature
  }

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}

void handleReadOsccalPp(Session& s) {
  uint8_t val = 0;
  loadCommand(s, 0x08);
  loadAddress(s, s.msgBuffer[1]);
  val = readByte(s, true);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
}
