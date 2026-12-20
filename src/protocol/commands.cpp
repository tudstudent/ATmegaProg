/*
  commands.cpp - STK500v2 command dispatcher (general, ISP, HVPP, HVSP)

  Mechanical split of stk500v2_commands() / signatureReadISP() /
  signatureReadOLD() from the former stk500v2.h. Behavior unchanged.

  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)
  Copyright 2025-2026 Robert Kovac and TORO-Production s.r.o.
  This program is Free Software and has ABSOLUTELY NO WARRANTY
  See LICENSE for details.
*/
#include <string.h>

#include "../V2commands.h"
#include "../config.h"
#include "../app/version.h"
#include "../hal/hal.h"
#include "../hal/ui.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/package_db.h"
#include "../targets/isp.h"
#include "../targets/bitbang_spi.h"
#include "../targets/hvpp.h"
#include "../targets/hvsp.h"
#include "commands.h"

bool stk500v2Commands(Session& s) {
  uint8_t cmd = s.msgBuffer[0];
  uint8_t ins = s.msgBuffer[1];
  uint8_t val = 0;
  uiTraceCommand(s, cmd);
//*****************************************************  
//                  General commands 
//*****************************************************  
  if (cmd == CMD_SIGN_ON) {                     // 0x01
    s.STKError = 0;
    
    s.msgLength = 11;
    s.msgBuffer[1]  = STATUS_CMD_OK;

    // msgBuffer[2]  = 6;
    // msgBuffer[3]  = 'S';
    // msgBuffer[4]  = 'T';
    // msgBuffer[5]  = 'K';
    // msgBuffer[6]  = '6';
    // msgBuffer[7]  = '0';
    // msgBuffer[8]  = '0';
    // msgBuffer[9]  = ' ';
    // msgBuffer[10] = ' ';

    // msgBuffer[2]  = 8;
    // msgBuffer[3]  = 'A';
    // msgBuffer[4]  = 'V';
    // msgBuffer[5]  = 'R';
    // msgBuffer[6]  = 'I';
    // msgBuffer[7]  = 'S';
    // msgBuffer[8]  = 'P';
    // msgBuffer[9]  = '_';
    // msgBuffer[10] = '2';

    s.msgBuffer[2]  = 8;
    s.msgBuffer[3]  = 'S';
    s.msgBuffer[4]  = 'T';
    s.msgBuffer[5]  = 'K';
    s.msgBuffer[6]  = '5';
    s.msgBuffer[7]  = '0';
    s.msgBuffer[8]  = '0';
    s.msgBuffer[9]  = '_';
    s.msgBuffer[10] = '2';

    // msgLength = 13;
    // msgBuffer[2]  = 10;
    // msgBuffer[3]  = 'A';
    // msgBuffer[4]  = 'V';
    // msgBuffer[5]  = 'R';
    // msgBuffer[6]  = 'I';
    // msgBuffer[7]  = 'S';
    // msgBuffer[8]  = 'P';
    // msgBuffer[9]  = '_';
    // msgBuffer[10] = 'M';
    // msgBuffer[11] = 'K';
    // msgBuffer[12] = '2';
    
//*****************************************************  
  } else if (cmd == CMD_SET_PARAMETER) {        // 0x02
                                                          uiTraceParam(s, ins);
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);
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
        
//*****************************************************  
  } else if (cmd == CMD_GET_PARAMETER) {        // 0x03
                                                          uiTraceParam(s, ins);
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);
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
      // case PARAM_TOPCARD_DETECT:    // 0x9A
      //   val = PARAM_TOPCARD_DETECT_VAL;
      //   break;
      // case PARAM_STATUS:            // 0x9C
      //   val = _VAL;
      //   break;
      // case PARAM_DATA:              // 0x9D
      //   val = PARAM_DATA_VAL;
      //   break;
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
    //msgBuffer[3] = 0;

//*****************************************************  
  } else if (cmd == CMD_SET_DEVICE_PARAMETERS) {  // 0x04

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

//*****************************************************  
  } else if (cmd == CMD_OSCCAL) {               // 0x05
    
    // Read documentation first !!! AVR053, AVR054, AVR055

    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_UNKNOWN;

//*****************************************************  
  } else if (cmd == CMD_LOAD_ADDRESS) {         // 0x06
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

//*****************************************************  
  } else if (cmd == CMD_FIRMWARE_UPGRADE) {     // 0x07

    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_UNKNOWN;

//*****************************************************  
//                     ISP commands 
//*****************************************************  
  } else if (cmd == CMD_ENTER_PROGMODE_ISP) {   // 0x10

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
    // Bare fixture supports HVPP only.
    s.STKError = s.msgBuffer[0];
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_FAILED;
    return true;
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

    //digitalWrite(PIN_RESET, LOW);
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
      
      // delay(50);
      // spi_transaction(msgBuffer, 8);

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

//*****************************************************  
  } else if (cmd == CMD_LEAVE_PROGMODE_ISP) {   // 0x11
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
      // zifMode(ZIF40_PIN_MOSI, INPUT); // Impleted in virtual_spi
      // zifMode(ZIF40_PIN_SCK, INPUT);
      zifMode(s.ZIF40_PIN_RESET, HAL_INPUT);
    }

    setupISP(s, s.currentMCUpackage, false);   // Disconnet MCU
    
    s.progMode = STK_PROGMODE_NONE;
    s.newClear = true;
    
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_CHIP_ERASE_ISP) {       // 0x12
    uint8_t eDelay = s.msgBuffer[1];              // STKP_eraseDelay
    uint8_t method = s.msgBuffer[2];              // STKP_pollMethod, 0 = use delay, 1= use RDY/BSY

    //val = spi_transaction(0xAC, 0x80, 0x00, 0x00);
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_FLASH_ISP) {    // 0x13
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

//*****************************************************  
  } else if (cmd == CMD_READ_FLASH_ISP) {       // 0x14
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
    
//*****************************************************  
  } else if (cmd == CMD_PROGRAM_EEPROM_ISP) {   // 0x15
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);
    uint16_t size = ((uint16_t)s.msgBuffer[1] << 8) | s.msgBuffer[2];
    uint8_t  mode = s.msgBuffer[3];  // 0xC1
//                                                          if (STKdump) lcdPrintHex(mode, 'm');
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
        //if (mode & 0x40 && false) {          // RDY/BSY polling - currently still disabled
          do {
            halDelayUs(10);
            val = spi_transaction(s, 0xF0, 0x00, 0x00, 0x00);
            timeout--;
          } while((val & 0x01) && timeout > 0);
        } else {
          halDelayMs(pDelay);            // Timed delay
        }
//                                                          if (STKdump) lcdPrintHex(val, 'v');
//                                                          if (STKdump) lcdPrintHex(pDelay, 'd');
//                                                          if (STKdump) lcdPrintHex(pDelay*100 - timeout, 't');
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
//                                                          if (STKdump) lcdPrintHex(timeout, 't');
    if (!timeout) {
      s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
      s.STKError = s.msgBuffer[0];
    }

//*****************************************************  
  } else if (cmd == CMD_READ_EEPROM_ISP) {      // 0x16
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_FUSE_ISP) {     // 0x17
    spi_transaction(s, s.msgBuffer, 1);
    halDelayMs(20);

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_READ_FUSE_ISP) {        // 0x18
    val = spi_transaction(s, s.msgBuffer, 2);

    s.msgLength = 4;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;
    s.msgBuffer[3] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_LOCK_ISP) {     // 0x19
    spi_transaction(s, s.msgBuffer, 1);
    halDelayMs(20);

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_READ_LOCK_ISP) {        // 0x1A
    val = spi_transaction(s, s.msgBuffer, 2);

    s.msgLength = 4;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;
    s.msgBuffer[3] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_READ_SIGNATURE_ISP) {   // 0x1B
    val = spi_transaction(s, s.msgBuffer, 2);
    // cmd3 = msgBuffer[4] // 0-high, 1-middle, 2-low
    if (s.msgBuffer[4] <= 2) {
      s.signature[s.msgBuffer[4]] = val;      // Store signature
    }

    s.msgLength = 4;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;
    s.msgBuffer[3] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_READ_OSCCAL_ISP) {      // 0x1C
    val = spi_transaction(s, s.msgBuffer, 2);

    s.msgLength  = 4;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;
    s.msgBuffer[3] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_SPI_MULTI) {            // 0x1D
    uint8_t numTX   = s.msgBuffer[1];
    uint8_t numRX   = s.msgBuffer[2];
    uint8_t rxStart = s.msgBuffer[3];             // Index
            // data = msgBuffer[4];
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

//***************************************************** 
//                    HVPP commands 
//*****************************************************  
  } else if (cmd == CMD_ENTER_PROGMODE_PP) {    // 0x20
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);

    // If current MCU package is none, disable progmode and answer timeout
    if (!s.currentMCUpackage) {
      s.STKError = s.msgBuffer[0];
      s.msgLength = 2;
      s.msgBuffer[1] = STATUS_CMD_TOUT;
      return true;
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
      return true;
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

//*****************************************************  
  } else if (cmd == CMD_LEAVE_PROGMODE_PP) {    // 0x21
                                                          uiTraceLine(s, "EndPP");
    frontendHvOff();
    setupHVxP(s, s.currentMCUpackage, false);
    frontendDisconnect();

    s.progMode = STK_PROGMODE_NONE;

    s.newClear = true;
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_CHIP_ERASE_PP) {        // 0x22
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_FLASH_PP) {     // 0x23
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);
//                                                          if (STKdump) if (msgBuffer[3] != 0xCF) lcdDump(msgBuffer, 5);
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
        //zifWrite(HVPP.BS1, HIGH);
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

//*****************************************************  
  } else if (cmd == CMD_READ_FLASH_PP) {        // 0x24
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_EEPROM_PP) {    // 0x25
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);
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

//*****************************************************  
  } else if (cmd == CMD_READ_EEPROM_PP) {       // 0x26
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_FUSE_PP) {      // 0x27
    uint8_t fuse           = s.msgBuffer[1];
    // BS1=0, BS2=0 - low
    // BS1=1, BS2=0 - high
    // BS1=0, BS2=1 - extended
    // uint8_t data        = msgBuffer[2];
    uint8_t  pulseWidth    = s.msgBuffer[3]; // 0 ms
    uint16_t timeout = 100 * s.msgBuffer[4]; // 5 ms
    
    loadCommand(s, 0x40);
    loadData(s, s.msgBuffer[2]);
    zifWrite(s.HVPP.BS1, (fuse & 0x01) == 1);
    zifWrite(s.HVPP.BS2, (fuse & 0x02) == 2);
    // zifWrite(HVPP.BS1, bitRead(msgBuffer[1], 0));
    // zifWrite(HVPP.BS2, bitRead(msgBuffer[1], 1));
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

//*****************************************************  
  } else if (cmd == CMD_READ_FUSE_PP) {         // 0x28
    uint8_t fuse = s.msgBuffer[1];    // Address of fuse byte (low, high, ext, ext2)
    // bool bs1, bs2;
    // BS1=0, BS2=0 - low
    // BS1=1, BS2=1 - high
    // BS1=0, BS2=1 - extended
    // BS1=1, BS2=0 - lock
    // if (fuse == 0) {bs1 = 0; bs2 = 0;}
    // else
    // if (fuse == 1) {bs1 = 1; bs2 = 1;}
    // else           {bs1 = 0; bs2 = 1;}

    loadCommand(s, 0x04);
    zifWrite(s.HVPP.BS2, fuse >= 1);
    val = readByte(s, (fuse & 0x01) == 1);

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_LOCK_PP) {      // 0x29
    // uint8_t Address     = msgBuffer[1];
    // uint8_t data        = msgBuffer[2];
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

//*****************************************************  
  } else if (cmd == CMD_READ_LOCK_PP) {         // 0x2A
    uint8_t fuse = s.msgBuffer[1];    // Address of fuse byte (low, high, ext, ext2)

    loadCommand(s, 0x04);
    zifWrite(s.HVPP.BS2, false);    // requered if XA1/BS2 same pin
    val = readByte(s, true);

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;

//*****************************************************  
  } else if (cmd == CMD_READ_SIGNATURE_PP) {    // 0x2B
    loadCommand(s, 0x08);
    loadAddress(s, s.msgBuffer[1]);
    val = readByte(s, false);

    if (s.msgBuffer[1] <= 2) {
      s.signature[s.msgBuffer[1]] = val;      // Store signature
    }

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;

//*****************************************************  
  } else if (cmd == CMD_READ_OSCCAL_PP) {       // 0x2C
    loadCommand(s, 0x08);
    loadAddress(s, s.msgBuffer[1]);
    val = readByte(s, true);

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;

//*****************************************************  
  } else if (cmd == CMD_SET_CONTROL_STACK) {    // 0x2D
    // Data = msgBuffer[1] - msgBuffer[33] // Control stack Data 32 bytes
    // Dump avrdude m328
    // 0e 1e 0f 1f 2e 3e 2f 3f
    // 4e 5e 4f 5f 6e 7e 6f 7f
    // 66 76 67 77 6a 7a 6b 7b
    // be fd 00 01 00 00 00 00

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

//***************************************************** 
//                    HVSP commands 
//*****************************************************  
  } else if (cmd == CMD_ENTER_PROGMODE_HVSP) {  // 0x30
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
    // Bare fixture supports HVPP only.
    s.STKError = s.msgBuffer[0];
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_FAILED;
    return true;
#endif

    // If current MCU package is none, disable progmode and answer timeout
    if (!s.currentMCUpackage) {
      s.STKError = s.msgBuffer[0];
      s.msgLength = 2;
      s.msgBuffer[1] = STATUS_CMD_TOUT;
      return true;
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

    // if (HVSP.SDO == HVSP.PEN2)                    // Small tiny25 requered toggle SCI at least six times
    //   for (byte i = 0; i < synchCycles; i++) toggleSCI();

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
      return true;
    }

    // 4. Release the Prog_enable[2]/SDO pin after tHVRST has elapsed.
    zifMode(s.HVSP.PEN2, HAL_INPUT);
    zifMode(s.HVSP.SDO, HAL_INPUT);

    // 5. Wait at least 50µs before giving any serial instructions on SDI/SII.
    halDelayUs(300);                        // Short pause after 12V apply

    s.progMode = STK_PROGMODE_HVSP;

    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_OK;

//*****************************************************  
  } else if (cmd == CMD_LEAVE_PROGMODE_HVSP) {  // 0x31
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

//*****************************************************  
  } else if (cmd == CMD_CHIP_ERASE_HVSP) {      // 0x32
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_FLASH_HVSP) {   // 0x33
//                                                          if (STKdump) lcdDump(msgBuffer, 7);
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
    
    // } else {                          // BYTE MODE
    //   for (uint16_t i = 0; i < size; i++) {
    //     doubleTransfer( STKP_address       & 0xFF, 0x0C);
    //     doubleTransfer((STKP_address >> 8) & 0xFF, 0x1C);
    //     doubleTransfer(msgBuffer[p++]            , 0x2C);
    //     doubleTransfer(0x00, 0x6D);
    //     doubleTransfer(0x00, 0x6C);
    //     doubleTransfer(msgBuffer[p++]            , 0x3C);
    //     doubleTransfer(0x00, 0x7D);
    //     doubleTransfer(0x00, 0x7C);
    //     doubleTransfer(0x00, 0x64);
    //     doubleTransfer(0x00, 0x6C);
    //     STKP_address++;
    //   }
    }

    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_OK;
    if (!timeout) {
      s.msgBuffer[1] = STATUS_RDY_BSY_TOUT;
      s.STKError = s.msgBuffer[0];
    }

//*****************************************************  
  } else if (cmd == CMD_READ_FLASH_HVSP) {      // 0x34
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_EEPROM_HVSP) {  // 0x35
//                                                          if (STKdump) lcdDump(msgBuffer, msgLength);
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

//*****************************************************  
  } else if (cmd == CMD_READ_EEPROM_HVSP) {     // 0x36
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_FUSE_HVSP) {    // 0x37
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

//*****************************************************  
  } else if (cmd == CMD_READ_FUSE_HVSP) {       // 0x38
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

//*****************************************************  
  } else if (cmd == CMD_PROGRAM_LOCK_HVSP) {    // 0x39
    // uint8_t addr = msgBuffer[1];            // Address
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

//*****************************************************  
  } else if (cmd == CMD_READ_LOCK_HVSP) {       // 0x3A
    // uint8_t addr = msgBuffer[1];            // Address

    doubleTransfer(s, 0x04, 0x4C);
    doubleTransfer(s, 0x00, 0x78);
    // doubleTransfer(0x00, 0x68);
    val = doubleTransfer(s, 0x00, 0x6C);

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;

//*****************************************************  
  } else if (cmd == CMD_READ_SIGNATURE_HVSP) {  // 0x3B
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

//*****************************************************  
  } else if (cmd == CMD_READ_OSCCAL_HVSP) {     // 0x3C
    // uint8_t addr = msgBuffer[1];            // Address

    doubleTransfer(s, 0x08, 0x4C);
    doubleTransfer(s, 0x00, 0x0C);
    doubleTransfer(s, 0x00, 0x78);
    val = doubleTransfer(s, 0x00, 0x7C);

    s.msgLength = 3;
    s.msgBuffer[1] = STATUS_CMD_OK;
    s.msgBuffer[2] = val;

//*****************************************************  
  } else {
                                                          uiTraceLine(s, "FAILED");
    s.STKError = s.msgBuffer[0];
    
    s.msgLength = 2;
    s.msgBuffer[1] = STATUS_CMD_FAILED;
  }
  return true;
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
