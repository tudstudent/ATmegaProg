/*
  cmd_isp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP commands 0x10-0x1D (plus the UI helpers signatureReadISP/OLD).
  Split mechanically from the former command chain.
*/

#include <string.h>

#include "../V2commands.h"
#include "../config.h"
#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/package_db.h"
#include "../targets/isp.h"
#include "../targets/bitbang_spi.h"
#include "commands.h"
#include "commands_internal.h"

void handleEnterProgmodeIsp(Session& s) {
  uint8_t ins = s.msgBuffer[1];
  uint8_t val = 0;
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  // Bare fixture supports HVPP only.
  s.STKError = s.msgBuffer[0];
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_FAILED;
  return;
#endif

  // If MCU package not inserted to ZIF, change ISP target to IDC06 connector
  if (s.currentMCUpackage) {
    s.targetISP = ZIF40;
  } else {
    s.targetISP = IDC06;
  }

  s.STKP_timeout =      s.msgBuffer[1];   // 200 ms
  s.STKP_stabDelay =    s.msgBuffer[2];   // 100 ms used for pin stabilization
  s.STKP_cmdexeDelay =  s.msgBuffer[3];   // 25 ms
  s.STKP_synchLoops =   s.msgBuffer[4];   // 32
  s.STKP_byteDelay =    s.msgBuffer[5];   // 0 ms
  s.STKP_pollValue =    s.msgBuffer[6];   // 0x53 for AVR (0x69 for AT89xx)
  s.STKP_pollIndex =    s.msgBuffer[7];   // 3 (0 no polling, 3 AVR, 4 AT89xx)
  // msgBuffer[8] - cmd1 - eq 0xAC
  // msgBuffer[9] - cmd2 - eq 0x53
  // msgBuffer[10]- cmd3 - eq 0x00
  // msgBuffer[11]- cmd4 - eq 0x00

  setupISP(s, s.currentMCUpackage);

  resetTarget(s);

  if (s.targetISP == IDC06) {
    zifMode(IDC06_PIN_RESET, HAL_OUTPUT);
    halSpiBegin();
    halSpiBeginTransaction();
    zifWrite(IDC06_PIN_SCK, false);
  } else {
    zifMode(s.ZIF40_PIN_RESET, HAL_OUTPUT);
    virtualSpi().begin(s.ZIF40_PIN_MOSI, s.ZIF40_PIN_MISO, s.ZIF40_PIN_SCK); // ZIF40
    virtualSpi().beginTransaction(vSPISettings(SPI_CLOCK, BITBANG_MSBFIRST, BITBANG_SPI_MODE0));
    zifWrite(s.ZIF40_PIN_SCK, false);
  }

  halDelayMs(20);                          // Wait for at least 20ms and enable serial programming

  uint8_t loops = s.STKP_synchLoops;
  if (!loops) loops = 1;
  do {
    resetTarget(s, false);                 // Pulse RESET
    halDelayUs(100);
    resetTarget(s);
    halDelayUs(100);

    if (s.targetISP == IDC06) {
      halSpiTransfer(s.msgBuffer[8]);
      halSpiTransfer(s.msgBuffer[9]);
      val = halSpiTransfer(s.msgBuffer[10]);
      ins = halSpiTransfer(s.msgBuffer[11]);
    } else {
      virtualSpi().transfer(s.msgBuffer[8]);
      virtualSpi().transfer(s.msgBuffer[9]);
      val = virtualSpi().transfer(s.msgBuffer[10]);
      ins = virtualSpi().transfer(s.msgBuffer[11]);
    }
    if (s.STKP_pollIndex == 4) val = ins;
    else if (s.STKP_pollIndex != 3) break;
    loops--;
  } while (s.STKP_pollValue != val && loops > 0);

  s.progMode = STK_PROGMODE_ISP;
  uiTraceHex(s, loops, '#');
  // send answer
  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!loops) {
    s.msgBuffer[1] = STATUS_CMD_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleLeaveProgmodeIsp(Session& s) {
  uiTraceLine(s, "EndISP");
  // msgBuffer[1];   // preDelay  (in ms)
  // msgBuffer[2];   // postDelay (in ms)

  resetTarget(s, false);

  if (s.targetISP == IDC06) {
    halSpiEnd();
    zifMode(IDC06_PIN_MOSI, HAL_INPUT);
    zifMode(IDC06_PIN_SCK, HAL_INPUT);
    zifMode(IDC06_PIN_RESET, HAL_INPUT);
  } else {
    virtualSpi().end();
    zifMode(s.ZIF40_PIN_RESET, HAL_INPUT);
  }

  setupISP(s, s.currentMCUpackage, false);   // Disconnet MCU

  s.progMode = STK_PROGMODE_NONE;
  s.newClear = true;

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
}

void handleChipEraseIsp(Session& s) {
  uint8_t val = 0;
  uint8_t eDelay = s.msgBuffer[1];              // STKP_eraseDelay
  uint8_t method = s.msgBuffer[2];              // STKP_pollMethod, 0 = use delay, 1= use RDY/BSY

  spi_transaction(s, s.msgBuffer, 3);

  uint16_t timeout = 100 * eDelay;
  if (method == 1) {
    do {
      halDelayUs(10);
      val = spi_transaction(s, 0xF0, 0x00, 0x00, 0x00);
      timeout--;
    } while(val == 1 && timeout > 0);
  } else {
    halDelayMs(eDelay);
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleProgramFlashIsp(Session& s) {
  uint8_t val = 0;
  uint16_t size = ((uint16_t)s.msgBuffer[1]<<8) | s.msgBuffer[2];
  uint8_t  mode = s.msgBuffer[3];  // 0xC1
  /*  Bit Function in the mode byte
        0   0 = Word mode, 1 = Page mode
        1   Timed delay word mode
        2   Value polling word mode
        3   RDY/BSY polling word mode
        4   Timed delay page mode
        5   Value polling page mode
        6   RDY/BSY polling page mode
        7   0 = Don't write page, 1 = Write page
    */
  uint8_t pDelay = s.msgBuffer[4];  // 5 ms
  uint8_t cmd1   = s.msgBuffer[5];  // 0x40
  // msgBuffer[6] - cmd2 - eq 0x4C
  // msgBuffer[7] - cmd3 - eq 0x20
  // msgBuffer[8] - poll1 - 0xFF
  // msgBuffer[9] - poll2 - 0xFF
  // msgBuffer[10] - first data
  uint16_t p = 10;
  uint16_t timeout = 100 * pDelay;
  bool is_high = false;

  if (mode & 0x01) {              // PAGE MODE
    // Load FLASH memory page
    for (uint16_t i = 0; i < size; i++) {
      uint8_t cmdx = (i % 2 == 0) ? cmd1 : (cmd1 | 0x08);

      spi_transaction(s, cmdx, 0x00,
        (s.STKP_address + (i/2)) & 0xFF, s.msgBuffer[p++]);
    }

    if (mode & 0x80) {            // COMMIT (Write page)
      spi_transaction(s, s.msgBuffer[6],
        (s.STKP_address >> 8) & 0xFF,
        s.STKP_address & 0xFF, 0x00);

      if (mode & 0x40) {          // RDY/BSY polling
        do {
          halDelayUs(10);
          val = spi_transaction(s, 0xF0, 0x00, 0x00, 0x00);
          timeout--;
        } while((val & 0x01) && timeout > 0);
      } else {
        halDelayMs(pDelay);            // Timed delay
      }
    }

    s.STKP_address += (size / 2);

  } else {                        // WORD MODE
    for (uint16_t i = 0; i < size; i++) {
      spi_transaction(s, cmd1, (s.STKP_address >> 8) & 0xFF,
                      s.STKP_address & 0xFF,
                      s.msgBuffer[p++]);
      s.STKP_address++;

      timeout = 100 * pDelay;
      if (mode & 0x08) {          // RDY/BSY polling
        do {
          halDelayUs(10);
          val = spi_transaction(s, 0xF0, 0x00, 0x00, 0x00);
          timeout--;
        } while((val & 0x01) && timeout > 0);
      } else {
        halDelayMs(pDelay);            // Timed delay
      }

      if (!timeout) break;
    }
  }

  s.msgLength = 2;
  s.msgBuffer[1] = STATUS_CMD_OK;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadFlashIsp(Session& s) {
  uint8_t val = 0;
  uint16_t size = ((uint16_t)s.msgBuffer[1]<<8) | s.msgBuffer[2];
  val = s.msgBuffer[3]; // standard 0x20 for FLASH
  uint16_t p = 2;
  bool is_high = false;

  for (uint16_t i = 0; i < size; i++) {
    s.msgBuffer[p++] = spi_transaction(s, val | (is_high * 0x08),
                      (s.STKP_address >> 8) & 0xFF,
                      s.STKP_address & 0xFF, 0x00);
    if (is_high) s.STKP_address++;
    is_high = !is_high;
  }

  s.msgLength = size + 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p] = STATUS_CMD_OK;
}

void handleProgramEepromIsp(Session& s) {
  uint8_t val = 0;
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  uint8_t  mode = s.msgBuffer[3];  // 0xC1
  /*  Bit Function in the mode byte
        0   0 = Word mode, 1 = Page mode
        1   Timed delay word mode
        2   Value polling word mode
        3   RDY/BSY polling word mode
        4   Timed delay page mode
        5   Value polling page mode
        6   RDY/BSY polling page mode
        7   0 = Don't write page, 1 = Write page
    */
  uint8_t pDelay = s.msgBuffer[4];  // 20 ms Delay, used for different types
  uint8_t cmd1   = s.msgBuffer[5];  // 0xC1 standard 0xC0-word, 0xC1-page
  // msgBuffer[6] - cmd2 - eq 0xC2
  // msgBuffer[7] - cmd3 - eq 0xA0
  // msgBuffer[8] - poll1 - 0xFF
  // msgBuffer[9] - poll2 - 0xFF
  // msgBuffer[10] - first data
  uint16_t p = 10;
  uint16_t timeout = 100 * pDelay;

  if (mode & 0x01) {              // PAGE MODE
    // Load EEPROM memory page
    for (uint16_t i = 0; i < size; i++) {
      spi_transaction(s, cmd1, 0x00, i, s.msgBuffer[p++]);
    }
    if (mode & 0x80) {            // COMMIT (Write page)
      spi_transaction(s, s.msgBuffer[6],
        (s.STKP_address >> 8) & 0xFF,
        s.STKP_address & 0xFF, 0x00);

      if (mode & 0x40) {          // RDY/BSY polling
        do {
          halDelayUs(10);
          val = spi_transaction(s, 0xF0, 0x00, 0x00, 0x00);
          timeout--;
        } while((val & 0x01) && timeout > 0);
      } else {
        halDelayMs(pDelay);            // Timed delay
      }
    }

    s.STKP_address += size;

  } else {                        // WORD MODE
    for (uint16_t i = 0; i < size; i++) {
      spi_transaction(s, cmd1, (s.STKP_address >> 8) & 0xFF,
                      s.STKP_address & 0xFF,
                      s.msgBuffer[p++]);
      s.STKP_address++;

      timeout = 100 * pDelay;
      if (mode & 0x08) {          // RDY/BSY polling
        do {
          halDelayUs(10);
          val = spi_transaction(s, 0xF0, 0x00, 0x00, 0x00);
          timeout--;
        } while((val & 0x01) && timeout > 0);
      } else {
        halDelayMs(pDelay);            // Timed delay
      }

      if (!timeout) break;
    }
  }

  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgLength = 2;
  if (!timeout) {
    s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
    s.STKError = s.msgBuffer[0];
  }
}

void handleReadEepromIsp(Session& s) {
  uint8_t val = 0;
  uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
  val = s.msgBuffer[3]; // standard 0xA0 for EEPROM
  uint16_t p = 2;
  for (uint16_t i = 0; i < size; i++) {
      s.msgBuffer[p++] = spi_transaction(s, val,
                        (s.STKP_address >> 8) & 0xFF,
                        s.STKP_address & 0xFF, 0x00);
      s.STKP_address++;
  }

  s.msgLength = size + 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[p] = STATUS_CMD_OK;
}

void handleProgramFuseIsp(Session& s) {
  spi_transaction(s, s.msgBuffer, 1);
  halDelayMs(20);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = STATUS_CMD_OK;
}

void handleReadFuseIsp(Session& s) {
  uint8_t val = 0;
  val = spi_transaction(s, s.msgBuffer, 2);

  s.msgLength = 4;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
  s.msgBuffer[3] = STATUS_CMD_OK;
}

void handleProgramLockIsp(Session& s) {
  spi_transaction(s, s.msgBuffer, 1);
  halDelayMs(20);

  s.msgLength = 3;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = STATUS_CMD_OK;
}

void handleReadLockIsp(Session& s) {
  uint8_t val = 0;
  val = spi_transaction(s, s.msgBuffer, 2);

  s.msgLength = 4;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
  s.msgBuffer[3] = STATUS_CMD_OK;
}

void handleReadSignatureIsp(Session& s) {
  uint8_t val = 0;
  val = spi_transaction(s, s.msgBuffer, 2);
  // cmd3 = msgBuffer[4] // 0-high, 1-middle, 2-low
  if (s.msgBuffer[4] <= 2) {
    s.signature[s.msgBuffer[4]] = val;      // Store signature
  }

  s.msgLength = 4;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
  s.msgBuffer[3] = STATUS_CMD_OK;
}

void handleReadOsccalIsp(Session& s) {
  uint8_t val = 0;
  val = spi_transaction(s, s.msgBuffer, 2);

  s.msgLength  = 4;
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2] = val;
  s.msgBuffer[3] = STATUS_CMD_OK;
}

void handleSpiMulti(Session& s) {
  uint8_t val = 0;
  uint8_t numTX   = s.msgBuffer[1];
  uint8_t numRX   = s.msgBuffer[2];
  uint8_t rxStart = s.msgBuffer[3];             // Index
  uint8_t rxCount = 0;

  for (uint8_t i = 0; i < numTX; i++) {
    if (s.targetISP == IDC06) {
      val = halSpiTransfer(s.msgBuffer[4 + i]);
    } else {
      val = virtualSpi().transfer(s.msgBuffer[4 + i]);
    }
    if (i >= rxStart && rxCount < numRX) {
      s.msgBuffer[2 + rxCount] = val;
      rxCount++;
    }
  }

  // Answer
  s.msgBuffer[1] = STATUS_CMD_OK;
  s.msgBuffer[2 + rxCount] = STATUS_CMD_OK;
  s.msgLength = 3 + rxCount;
}

void signatureReadISP(Session& s) {
  uint8_t buffer[] = { 0x10, 200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0 };
  memcpy(&s.msgBuffer, &buffer, sizeof(buffer));
  stk500v2Commands(s);    // Enter Progmode
  s.msgBuffer[0] = 0x30;
  s.msgBuffer[1] = 0;
  s.msgBuffer[3] = 0;
  for (uint8_t i = 0; i < 3; i++) {
    s.msgBuffer[2] = i;
    s.signature[i] = spi_transaction(s, s.msgBuffer, 0);
  }
  s.msgBuffer[0] = 0x11;
  stk500v2Commands(s);    // Leave Progmode
}

void signatureReadOLD(Session& s) {
  uint8_t buffer[] = { 0x10, 200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0 };
  memcpy(&s.msgBuffer, &buffer, sizeof(buffer));
  stk500v2Commands(s);
  s.msgBuffer[0] = 0x1B;
  for (uint8_t i = 0; i < 3; i++) {
    s.msgBuffer[1] = 0;
    s.msgBuffer[2] = 0x30;
    s.msgBuffer[3] = 0;
    s.msgBuffer[4] = i;
    s.msgBuffer[5] = 0;
    stk500v2Commands(s);
  }
  s.msgBuffer[0] = 0x11;
  stk500v2Commands(s);
}
