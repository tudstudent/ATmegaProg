/*
  cmd_xprog.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Shared XPROG wrapper: CMD_XPROG_SETMODE (0x51), CMD_XPROG (0x50) framing,
  protocol-level SET_PARAM, and dispatch to the TPI engine (targets/tpi.cpp),
  PDI/XMEGA engine (targets/xmega_nvm.cpp + targets/pdi.cpp) and UPDI engine
  (targets/updi_nvm.cpp + targets/updi.cpp).
  Available on both frontends; both use the frontend XPROG_PIN_* logical
  mapping (shield ZIF adapter pins or bare D41/D42/D43 with external VCC).

  Responses use STK500v2 XPROG framing:
    [0x50, subcmd, xprog_status, data...]
  where xprog_status is XPRG_ERR_OK/FAILED/TIMEOUT (V2commands.h).
*/

#include "../config.h"


#include "../V2commands.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "../targets/tpi.h"
#include "../targets/updi_nvm.h"
#include "../targets/xmega_nvm.h"
#include "../targets/jtag.h"
#include "../targets/debugwire.h"
#include "../targets/prog_device_apply.h"
#include "../targets/prog_device_db.h"
#include "commands_internal.h"
#include "respond.h"

namespace {

void respondXprog(Session& s, uint8_t subcmd, uint8_t status,
                  uint16_t dataLen = 0) {
  s.msgBuffer[0] = CMD_XPROG;
  s.msgBuffer[1] = subcmd;
  s.msgBuffer[2] = status;
  s.msgLength = (uint16_t)(3 + dataLen);
}

uint32_t readBe32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

uint16_t readBe16(const uint8_t* p) {
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

// XPRG_CMD_SET_PARAM (shared protocol-level, any mode). Validates the full
// parameter length before storing anything; unknown/truncated -> FAILED.
uint8_t handleXprogSetParam(Session& s) {
  if (s.msgLength < 3) return XPRG_ERR_FAILED;
  const uint8_t param = s.msgBuffer[2];
  // Exact XPROG body length per parameter: cmd, subcmd, param, value bytes.
  switch (param) {
    case XPRG_PARAM_NVMBASE:
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      s.xprogNvmBase = readBe32(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_NVMBASE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_EEPPAGESIZE:
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      s.xprogEepPageSize = readBe16(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_EEPPAGESIZE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_NVMCMD_ADDR:
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      s.xprogNvmCmdReg = s.msgBuffer[3];
      s.xprogParamOverrides |= XPRG_OVR_NVMCMD_ADDR;
      return XPRG_ERR_OK;
    case XPRG_PARAM_NVMCSR_ADDR:
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      s.xprogNvmCsrReg = s.msgBuffer[3];
      s.xprogParamOverrides |= XPRG_OVR_NVMCSR_ADDR;
      return XPRG_ERR_OK;
    case XPRG_PARAM_FLPAGESIZE:
      // Legacy AVR Studio id 0x05 also sent 2 bytes; now stored for UPDI.
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      s.xprogFlashPageSize = readBe16(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_FLPAGESIZE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_NVMCMD_ADDRX:
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      s.xprogUpdiNvmBase = readBe16(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_UPDI_NVMBASE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_12V_UPDI_ACTIVATION: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 1) return XPRG_ERR_ILLEGAL_PARAM;
      if (value) s.xprogUpdiFlags |= XPROG_UPDI_FLAG_12V_ACTIVATION;
      else s.xprogUpdiFlags &= (uint8_t)~XPROG_UPDI_FLAG_12V_ACTIVATION;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_CHIP_ERASE_TO_ENTER: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 1) return XPRG_ERR_ILLEGAL_PARAM;
      if (value) s.xprogUpdiFlags |= XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER;
      else s.xprogUpdiFlags &= (uint8_t)~XPROG_UPDI_FLAG_CHIP_ERASE_TO_ENTER;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_VARIANT: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value != XPRG_JTAG_VARIANT_CLASSIC &&
          value != XPRG_JTAG_VARIANT_XMEGA) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      s.xprogJtagVariant = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_PAGESIZE: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      if (value == 0 || value > 256 || (value & (value - 1u)) != 0) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      s.xprogJtagPageSize = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_CHAIN_LEN: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value < 1 || value > 16) return XPRG_ERR_ILLEGAL_PARAM;
      // Keep 0 <= chainPos < chainLen: a new length that would leave the
      // configured target position outside the chain is rejected.
      if (value <= s.xprogJtagChainPos) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogJtagChainLen = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_CHAIN_POS: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value >= s.xprogJtagChainLen) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogJtagChainPos = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_PAGE_MODE: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value != XPRG_JTAG_PAGE_MODE_VIRTUAL &&
          value != XPRG_JTAG_PAGE_MODE_FDBR) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      s.xprogJtagPageMode = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_HALF_US: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value < 1 || value > 50) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogJtagHalfUs = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_PDI_USART: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 1) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogPdiUsart = (value != 0);
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_PDI_BIT_US: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value < 1 || value > 50) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogPdiBitUs = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_PDI_USART_BAUD_KHZ: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      if (value < 50 || value > 8000) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogPdiUsartBaudKhz = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_UPDI_BIT_US: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value < 4 || value > 100) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogUpdiBitUs = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_TPI_DELAY_US: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value < 1 || value > 20) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogTpiDelayUs = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_TPI_USART: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 1) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogTpiUsart = (value != 0);
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_TPI_USART_BAUD_KHZ: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      // ATtiny4/5/9/10 TPI AC characteristics (DS40002060A Table 17-9)
      // specify a maximum TPICLK of 2 MHz; 50 kHz is a practical lower bound.
      if (value < 50 || value > 2000) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogTpiUsartBaudKhz = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_DWDR_ADDR: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      s.dwDwdrAddr = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_DWDR_ADDR;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_SPMCSR_ADDR: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      s.dwSpmcsrAddr = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_SPMCSR_ADDR;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_EEPROM_REGS: {
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      for (uint8_t i = 0; i < 4; i++) {
        if (s.msgBuffer[3 + i] > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      }
      for (uint8_t i = 0; i < 4; i++) s.dwEepRegs[i] = s.msgBuffer[3 + i];
      s.xprogParamOverrides |= XPRG_OVR_DW_EEPROM_REGS;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_RAMPZ_ADDR: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      s.dwRampzAddr = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_RAMPZ_ADDR;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_SPM_PC: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      // debugWIRE D0 is a full 16-bit word PC (0..0xFFFF); flash page
      // programming still rejects 0 as an unconfigured SPM PC.
      s.dwSpmPc = readBe16(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_DW_SPM_PC;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_SPM_DELAY_MS: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 50) return XPRG_ERR_ILLEGAL_PARAM;
      s.dwSpmDelayMs = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_SPM_DELAY_MS;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_EEPROM_DELAY_MS: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 50) return XPRG_ERR_ILLEGAL_PARAM;
      s.dwEepromDelayMs = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_EEPROM_DELAY_MS;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_EEPROM_PAGE_SIZE: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      if (value > 256 || (value != 0 && (value & (value - 1u)) != 0)) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      s.dwEepPageSize = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_EEPROM_PAGE_SIZE;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_EEPROM_MODE: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > XPRG_DW_EEP_MODE_WRITE_ONLY) return XPRG_ERR_ILLEGAL_PARAM;
      s.dwEepMode = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_EEPROM_MODE;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      if (value > 60000) return XPRG_ERR_ILLEGAL_PARAM;
      s.dwEepReadyTimeoutMs = value;
      s.xprogParamOverrides |= XPRG_OVR_DW_EEPROM_READY_MS;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_UPDI_APP_BASE:
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      s.xprogUpdiAppBase = readBe32(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_UPDI_APP_BASE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_UPDI_APP_SIZE:
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      s.xprogUpdiAppSize = readBe32(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_UPDI_APP_SIZE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_UPDI_BOOT_BASE:
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      s.xprogUpdiBootBase = readBe32(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_UPDI_BOOT_BASE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_UPDI_BOOT_SIZE:
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      s.xprogUpdiBootSize = readBe32(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_UPDI_BOOT_SIZE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_UPDI_FLASH_BASE:
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      s.xprogUpdiFlashBase = readBe32(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_UPDI_FLASH_BASE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_UPDI_FLASH_SIZE:
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      s.xprogUpdiFlashSize = readBe32(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_UPDI_FLASH_SIZE;
      return XPRG_ERR_OK;
    case XPRG_PARAM_UPDI_HV_PULSE_US: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      // Microchip UPDI 12 V override recommendation: 100 us .. 1 ms.
      if (value < 100 || value > 1000) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogUpdiHvPulseUs = value;
      return XPRG_ERR_OK;
    }
    default:
      return XPRG_ERR_FAILED;
  }
}

// TPI subcommands. Fixed-length requests validate before any pin activity;
// ERASE/WRITE_MEM/READ_MEM additionally require an active TPI session.
uint8_t handleTpiSubcmd(Session& s, uint8_t subcmd) {
  switch (subcmd) {
    case XPRG_CMD_ENTER_PROGMODE:
      return tpiEnter(s);

    case XPRG_CMD_LEAVE_PROGMODE:
      tpiLeave(s);
      return XPRG_ERR_OK;

    case XPRG_CMD_CRC:
      return XPRG_ERR_FAILED;  // TPI has no CRC command

    case XPRG_CMD_ERASE: {
      if (s.msgLength < 7) return XPRG_ERR_FAILED;
      const uint8_t eraseType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      if (s.progMode != STK_PROGMODE_TPI) return XPRG_ERR_FAILED;
      return tpiErase(s, eraseType, address);
    }

    case XPRG_CMD_WRITE_MEM: {
      // [0x50, 0x04, memType, writeMode, addr4, len2, data[len]]
      if (s.msgLength < 10) return XPRG_ERR_FAILED;
      const uint32_t address = readBe32(&s.msgBuffer[4]);
      const uint16_t len = readBe16(&s.msgBuffer[8]);
      if (len > 256 || (len & 1) != 0) return XPRG_ERR_FAILED;
      if ((uint16_t)(10 + len) > s.msgLength) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_TPI) return XPRG_ERR_FAILED;
      return tpiWriteMemory(s, address, &s.msgBuffer[10], len);
    }

    case XPRG_CMD_READ_MEM: {
      // [0x50, 0x05, memType, addr4, len2]
      if (s.msgLength < 9) return XPRG_ERR_FAILED;
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      const uint16_t len = readBe16(&s.msgBuffer[7]);
      if (len > 256) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_TPI) return XPRG_ERR_FAILED;
      // Response data overwrites the request in place after all fields were
      // read; tpiReadMemory no longer touches msgBuffer.
      const uint8_t err = tpiReadMemory(s, address, &s.msgBuffer[3], len);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgLength = (uint16_t)(3 + len);
      return XPRG_ERR_OK;
    }

    default:
      return XPRG_ERR_FAILED;
  }
}

// PDI/XMEGA subcommands. Same validation-before-activity / active-session
// gating convention as TPI; XPROG errors never touch STKError.
uint8_t handlePdiSubcmd(Session& s, uint8_t subcmd) {
  switch (subcmd) {
    case XPRG_CMD_ENTER_PROGMODE:
      return xmegaEnter(s);

    case XPRG_CMD_LEAVE_PROGMODE:
      if (s.progMode != STK_PROGMODE_PDI) return XPRG_ERR_FAILED;
      return xmegaLeave(s);

    case XPRG_CMD_ERASE: {
      if (s.msgLength < 7) return XPRG_ERR_FAILED;
      const uint8_t eraseType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      if (eraseType < XPRG_ERASE_CHIP || eraseType > XPRG_ERASE_USERSIG) {
        return XPRG_ERR_FAILED;  // CONFIG is TPI only; unknown rejected
      }
      if (s.progMode != STK_PROGMODE_PDI) return XPRG_ERR_FAILED;
      return xmegaErase(s, eraseType, address);
    }

    case XPRG_CMD_WRITE_MEM: {
      // [0x50, 0x04, memType, writeMode, addr4, len2, data[len]]
      if (s.msgLength < 10) return XPRG_ERR_FAILED;
      const uint8_t memType = s.msgBuffer[2];
      const uint8_t writeMode = s.msgBuffer[3];
      const uint32_t address = readBe32(&s.msgBuffer[4]);
      const uint16_t len = readBe16(&s.msgBuffer[8]);
      if (len > 256) return XPRG_ERR_FAILED;
      if ((uint16_t)(10 + len) > s.msgLength) return XPRG_ERR_FAILED;
      if (memType < XPRG_MEM_TYPE_APPL || memType > XPRG_MEM_TYPE_USERSIG) {
        return XPRG_ERR_FAILED;  // FACTORY_CALIBRATION is read-only / unknown
      }
      if ((memType == XPRG_MEM_TYPE_FUSE ||
           memType == XPRG_MEM_TYPE_LOCKBITS) && len == 0) {
        return XPRG_ERR_FAILED;
      }
      if (s.progMode != STK_PROGMODE_PDI) return XPRG_ERR_FAILED;
      return xmegaWriteMemory(s, memType, writeMode, address,
                              &s.msgBuffer[10], len);
    }

    case XPRG_CMD_READ_MEM: {
      // [0x50, 0x05, memType, addr4, len2]
      if (s.msgLength < 9) return XPRG_ERR_FAILED;
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      const uint16_t len = readBe16(&s.msgBuffer[7]);
      if (len > 256) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_PDI) return XPRG_ERR_FAILED;
      const uint8_t err = xmegaReadMemory(s, address, &s.msgBuffer[3], len);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgLength = (uint16_t)(3 + len);
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_CRC: {
      // [0x50, 0x06, crcType]; response [0x50, 0x06, status, 3 CRC bytes]
      if (s.msgLength < 3) return XPRG_ERR_FAILED;
      const uint8_t crcType = s.msgBuffer[2];
      if (s.progMode != STK_PROGMODE_PDI) return XPRG_ERR_FAILED;
      uint8_t crc[3] = {0, 0, 0};
      const uint8_t err = xmegaCrc(s, crcType, crc);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgBuffer[3] = crc[0];
      s.msgBuffer[4] = crc[1];
      s.msgBuffer[5] = crc[2];
      s.msgLength = 6;
      return XPRG_ERR_OK;
    }

    default:
      return XPRG_ERR_FAILED;
  }
}

// UPDI subcommands. Same validation-before-activity / active-session gating
// convention as TPI/PDI. READ_MEM frames its own response on success.
uint8_t handleUpdiSubcmd(Session& s, uint8_t subcmd) {
  switch (subcmd) {
    case XPRG_CMD_ENTER_PROGMODE:
      return updiEnter(s);

    case XPRG_CMD_LEAVE_PROGMODE:
      updiLeave(s);  // idempotent; pin-silent when no session is active
      return XPRG_ERR_OK;

    case XPRG_CMD_CRC: {
      // [0x50, 0x06, crcType]; response [0x50, 0x06, status, 3 CRC bytes].
      // Firmware emulation over real UPDI data-space reads with host-supplied
      // section geometry; all validation precedes pin activity.
      if (s.msgLength < 3) return XPRG_ERR_FAILED;
      const uint8_t crcType = s.msgBuffer[2];
      uint8_t crc[3] = {0, 0, 0};
      const uint8_t err = updiCrc(s, crcType, crc);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgBuffer[3] = crc[0];
      s.msgBuffer[4] = crc[1];
      s.msgBuffer[5] = crc[2];
      s.msgLength = 6;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_ERASE: {
      if (s.msgLength < 7) return XPRG_ERR_FAILED;
      const uint8_t eraseType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      if (s.progMode != STK_PROGMODE_UPDI) return XPRG_ERR_FAILED;
      return updiErase(s, eraseType, address);
    }

    case XPRG_CMD_WRITE_MEM: {
      // [0x50, 0x04, memType, writeMode, addr4, len2, data[len]]
      if (s.msgLength < 10) return XPRG_ERR_FAILED;
      const uint8_t memType = s.msgBuffer[2];
      const uint8_t writeMode = s.msgBuffer[3];
      const uint32_t address = readBe32(&s.msgBuffer[4]);
      const uint16_t len = readBe16(&s.msgBuffer[8]);
      if (len == 0 || len > 256) return XPRG_ERR_FAILED;
      if ((uint16_t)(10 + len) > s.msgLength) return XPRG_ERR_FAILED;
      if (memType > XPRG_MEM_TYPE_USERSIG) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_UPDI) return XPRG_ERR_FAILED;
      return updiWriteMemory(s, memType, writeMode, address,
                             &s.msgBuffer[10], len);
    }

    case XPRG_CMD_READ_MEM: {
      // [0x50, 0x05, memType, addr4, len2]
      if (s.msgLength < 9) return XPRG_ERR_FAILED;
      const uint8_t memType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      const uint16_t len = readBe16(&s.msgBuffer[7]);
      if (len > 256) return XPRG_ERR_FAILED;
      if (memType > XPRG_MEM_TYPE_SIB) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_UPDI) return XPRG_ERR_FAILED;
      // Response data overwrites the request in place after all fields were
      // read; updiReadMemory no longer touches the request fields.
      const uint8_t err =
          updiReadMemory(s, memType, address, &s.msgBuffer[3], len);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgLength = (uint16_t)(3 + len);
      return XPRG_ERR_OK;
    }

    default:
      return XPRG_ERR_FAILED;
  }
}

// JTAG subcommands (XPRG_MODE_JTAG). Validation and active-session gating
// precede any pin activity; XMEGA uses the standard XPROG command set, while
// classic AVR maps the same commands through the vendor variant parameter.
uint8_t handleJtagSubcmd(Session& s, uint8_t subcmd) {
  switch (subcmd) {
    case XPRG_CMD_ENTER_PROGMODE:
      return jtagEnter(s);

    case XPRG_CMD_LEAVE_PROGMODE:
      return jtagLeave(s);

    case XPRG_CMD_ERASE: {
      if (s.msgLength < 7) return XPRG_ERR_FAILED;
      const uint8_t eraseType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      if (s.progMode != STK_PROGMODE_JTAG) return XPRG_ERR_FAILED;
      if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC) {
        if (eraseType != XPRG_ERASE_CHIP) return XPRG_ERR_FAILED;
      } else if (eraseType < XPRG_ERASE_CHIP ||
                 eraseType > XPRG_ERASE_USERSIG) {
        return XPRG_ERR_FAILED;
      }
      return jtagErase(s, eraseType, address);
    }

    case XPRG_CMD_WRITE_MEM: {
      // [0x50, 0x04, memType, writeMode, addr4, len2, data[len]]
      if (s.msgLength < 10) return XPRG_ERR_FAILED;
      const uint8_t memType = s.msgBuffer[2];
      const uint8_t writeMode = s.msgBuffer[3];
      const uint32_t address = readBe32(&s.msgBuffer[4]);
      const uint16_t len = readBe16(&s.msgBuffer[8]);
      if (len > 256) return XPRG_ERR_FAILED;
      if ((uint16_t)(10 + len) > s.msgLength) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_JTAG) return XPRG_ERR_FAILED;
      if (len == 0) return XPRG_ERR_FAILED;
      if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC) {
        if (memType != XPRG_MEM_TYPE_APPL &&
            memType != XPRG_MEM_TYPE_EEPROM &&
            memType != XPRG_MEM_TYPE_FUSE &&
            memType != XPRG_MEM_TYPE_LOCKBITS) {
          return XPRG_ERR_FAILED;
        }
      } else if (memType < XPRG_MEM_TYPE_APPL ||
                 memType > XPRG_MEM_TYPE_USERSIG) {
        return XPRG_ERR_FAILED;  // FACTORY_CALIBRATION read-only / unknown
      }
      return jtagWriteMemory(s, memType, writeMode, address,
                             &s.msgBuffer[10], len);
    }

    case XPRG_CMD_READ_MEM: {
      // [0x50, 0x05, memType, addr4, len2]
      if (s.msgLength < 9) return XPRG_ERR_FAILED;
      const uint8_t memType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      const uint16_t len = readBe16(&s.msgBuffer[7]);
      if (len > 256) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_JTAG) return XPRG_ERR_FAILED;
      if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC) {
        if (memType != XPRG_MEM_TYPE_APPL &&
            memType != XPRG_MEM_TYPE_EEPROM &&
            memType != XPRG_MEM_TYPE_FUSE &&
            memType != XPRG_MEM_TYPE_LOCKBITS &&
            memType != XPRG_MEM_TYPE_FACTORY_CALIBRATION) {
          return XPRG_ERR_FAILED;
        }
      }
      const uint8_t err = jtagReadMemory(s, memType, address,
                                         &s.msgBuffer[3], len);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgLength = (uint16_t)(3 + len);
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_CRC: {
      // [0x50, 0x06, crcType]; response [0x50, 0x06, status, 3 CRC bytes]
      if (s.msgLength < 3) return XPRG_ERR_FAILED;
      const uint8_t crcType = s.msgBuffer[2];
      if (s.progMode != STK_PROGMODE_JTAG) return XPRG_ERR_FAILED;
      uint8_t crc[3] = {0, 0, 0};
      const uint8_t err = jtagCrc(s, crcType, crc);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgBuffer[3] = crc[0];
      s.msgBuffer[4] = crc[1];
      s.msgBuffer[5] = crc[2];
      s.msgLength = 6;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_GET_IDCODE: {
      // Vendor extension: [0x50, 0x10] -> idcode big-endian.
      if (s.progMode != STK_PROGMODE_JTAG) return XPRG_ERR_FAILED;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgBuffer[3] = (uint8_t)(s.jtagIdcode >> 24);
      s.msgBuffer[4] = (uint8_t)(s.jtagIdcode >> 16);
      s.msgBuffer[5] = (uint8_t)(s.jtagIdcode >> 8);
      s.msgBuffer[6] = (uint8_t)(s.jtagIdcode);
      s.msgLength = 7;
      return XPRG_ERR_OK;
    }

    default:
      return XPRG_ERR_FAILED;
  }
}

// debugWIRE subcommands. Same validation-before-activity / active-session
// gating convention as TPI/PDI/UPDI. READ_MEM frames its own response.
uint8_t handleDebugWireSubcmd(Session& s, uint8_t subcmd, bool& framed) {
  framed = false;
  switch (subcmd) {
    case XPRG_CMD_ENTER_PROGMODE:
      return dwEnter(s);

    case XPRG_CMD_LEAVE_PROGMODE:
      return dwLeave(s);

    case XPRG_CMD_CRC:
      return XPRG_ERR_FAILED;  // debugWIRE has no CRC command

    case XPRG_CMD_ERASE: {
      if (s.msgLength < 7) return XPRG_ERR_FAILED;
      const uint8_t eraseType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      return dwErase(s, eraseType, address);
    }

    case XPRG_CMD_WRITE_MEM: {
      // [0x50, 0x04, memType, writeMode, addr4, len2, data[len]]
      if (s.msgLength < 10) return XPRG_ERR_FAILED;
      const uint8_t memType = s.msgBuffer[2];
      const uint8_t writeMode = s.msgBuffer[3];
      const uint32_t address = readBe32(&s.msgBuffer[4]);
      const uint16_t len = readBe16(&s.msgBuffer[8]);
      if (len == 0 || len > 256) return XPRG_ERR_FAILED;
      if ((uint16_t)(10 + len) > s.msgLength) return XPRG_ERR_FAILED;
      if (memType > XPRG_MEM_TYPE_DEBUGWIRE_REGS) return XPRG_ERR_FAILED;
      if (s.progMode != STK_PROGMODE_DEBUGWIRE) return XPRG_ERR_FAILED;
      return dwWriteMemory(s, memType, writeMode, address, &s.msgBuffer[10],
                           len);
    }

    case XPRG_CMD_READ_MEM: {
      // [0x50, 0x05, memType, addr4, len2]
      if (s.msgLength < 9) return XPRG_ERR_FAILED;
      const uint8_t memType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      const uint16_t len = readBe16(&s.msgBuffer[7]);
      if (len > 256) return XPRG_ERR_FAILED;
      if (memType != XPRG_MEM_TYPE_DATA && memType != XPRG_MEM_TYPE_APPL &&
          memType != XPRG_MEM_TYPE_BOOT && memType != XPRG_MEM_TYPE_EEPROM &&
          memType != XPRG_MEM_TYPE_DEBUGWIRE_ID &&
          memType != XPRG_MEM_TYPE_DEBUGWIRE_REGS) {
        return XPRG_ERR_FAILED;
      }
      if (s.progMode != STK_PROGMODE_DEBUGWIRE) return XPRG_ERR_FAILED;
      const uint8_t err =
          dwReadMemory(s, memType, address, &s.msgBuffer[3], len);
      if (err != XPRG_ERR_OK) return err;
      s.msgBuffer[0] = CMD_XPROG;
      s.msgBuffer[1] = subcmd;
      s.msgBuffer[2] = XPRG_ERR_OK;
      s.msgLength = (uint16_t)(3 + len);
      framed = true;
      return XPRG_ERR_OK;
    }

    default: {
      if (subcmd >= XPRG_CMD_DW_GET_STATUS &&
          subcmd <= XPRG_CMD_DW_WAIT_STOP) {
        uint8_t out[4];
        uint8_t outLen = 0;
        uint16_t reqLen = s.msgLength >= 2 ? (uint16_t)(s.msgLength - 2) : 0;
        const uint8_t* req = s.msgLength >= 2 ? &s.msgBuffer[2] : 0;
        const uint8_t err =
            dwDebugCommand(s, subcmd, req, reqLen, out, outLen);
        s.msgBuffer[0] = CMD_XPROG;
        s.msgBuffer[1] = subcmd;
        s.msgBuffer[2] = err;
        uint16_t n = 0;
        if (err == XPRG_ERR_OK && outLen <= 4) {
          for (uint8_t i = 0; i < outLen; i++) s.msgBuffer[3 + i] = out[i];
          n = outLen;
        }
        s.msgLength = (uint16_t)(3 + n);
        framed = true;
        return err;
      }
      return XPRG_ERR_FAILED;
    }
  }
}


}  // namespace
void handleXprogSetMode(Session& s) {
  // Body: [0x51, mode, ...]. Accepts PDI (0), JTAG (1), TPI (2), UPDI (3) and
  // DEBUGWIRE (4); unknown modes are rejected with STATUS_CMD_FAILED + STKError.
  if (s.msgLength < 2) {
    respondFailed(s);
    return;
  }
  const uint8_t mode = s.msgBuffer[1];
  if (mode != XPRG_MODE_PDI && mode != XPRG_MODE_JTAG &&
      mode != XPRG_MODE_TPI && mode != XPRG_MODE_UPDI &&
      mode != XPRG_MODE_DEBUGWIRE) {
    respondFailed(s);
    return;
  }
  s.xprogMode = mode;
  respondStatus(s, STATUS_CMD_OK);
}

void handleXprog(Session& s) {
  // Body: [0x50, subcmd, ...]. Missing subcommand echoes 0 with FAILED.
  if (s.msgLength < 2) {
    respondXprog(s, 0, XPRG_ERR_FAILED);
    return;
  }
  const uint8_t subcmd = s.msgBuffer[1];
  if (subcmd == XPRG_CMD_SET_PARAM) {
    respondXprog(s, subcmd, handleXprogSetParam(s));
    return;
  }
  if (subcmd == XPRG_CMD_GET_DEVICE) {
    // Vendor extension: report the table-selected device
    // [0x50, 0x11, status, kind, index_be16, name[20] NUL-padded].
    if (s.msgLength != 2) {
      respondXprog(s, subcmd, XPRG_ERR_FAILED);
      return;
    }
    uint8_t kind = 0;
    const uint8_t* name = 0;
    ProgXmegaDevice xd;
    ProgUpdiDevice ud;
    ProgDebugWireDevice dd;
    if (s.xprogDevKind == PROG_DEV_KIND_XMEGA &&
        progDbGetXmega(s.xprogDevIndex, &xd)) {
      kind = s.xprogDevKind;
      name = (const uint8_t*)xd.name;
    } else if (s.xprogDevKind == PROG_DEV_KIND_UPDI &&
               progDbGetUpdi(s.xprogDevIndex, &ud)) {
      kind = s.xprogDevKind;
      name = (const uint8_t*)ud.name;
    } else if (s.xprogDevKind == PROG_DEV_KIND_DEBUGWIRE &&
               progDbGetDebugWire(s.xprogDevIndex, &dd)) {
      kind = s.xprogDevKind;
      name = (const uint8_t*)dd.name;
    }
    if (kind == 0 || name == 0 ||
        s.progMode == STK_PROGMODE_NONE) {
      respondXprog(s, subcmd, XPRG_ERR_FAILED);
      return;
    }
    s.msgBuffer[0] = CMD_XPROG;
    s.msgBuffer[1] = subcmd;
    s.msgBuffer[2] = XPRG_ERR_OK;
    s.msgBuffer[3] = kind;
    s.msgBuffer[4] = (uint8_t)(s.xprogDevIndex >> 8);
    s.msgBuffer[5] = (uint8_t)(s.xprogDevIndex & 0xFF);
    for (uint8_t i = 0; i < 20; i++) s.msgBuffer[6 + i] = name[i];
    s.msgLength = 26;
    return;
  }
  if (s.xprogMode == XPRG_MODE_TPI) {
    const uint8_t status = handleTpiSubcmd(s, subcmd);
    if (subcmd == XPRG_CMD_READ_MEM && status == XPRG_ERR_OK) return;
    respondXprog(s, subcmd, status);
    return;
  }
  if (s.xprogMode == XPRG_MODE_PDI) {
    const uint8_t status = handlePdiSubcmd(s, subcmd);
    if ((subcmd == XPRG_CMD_READ_MEM || subcmd == XPRG_CMD_CRC) &&
        status == XPRG_ERR_OK) {
      return;  // handler already framed the response
    }
    respondXprog(s, subcmd, status);
    return;
  }
  if (s.xprogMode == XPRG_MODE_UPDI) {
    const uint8_t status = handleUpdiSubcmd(s, subcmd);
    if ((subcmd == XPRG_CMD_READ_MEM || subcmd == XPRG_CMD_CRC) &&
        status == XPRG_ERR_OK) {
      return;  // handler already framed the response
    }
    respondXprog(s, subcmd, status);
    return;
  }
  if (s.xprogMode == XPRG_MODE_JTAG) {
    const uint8_t status = handleJtagSubcmd(s, subcmd);
    if ((subcmd == XPRG_CMD_READ_MEM || subcmd == XPRG_CMD_CRC ||
         subcmd == XPRG_CMD_JTAG_GET_IDCODE) &&
        status == XPRG_ERR_OK) {
      return;  // handler already framed the response
    }
    respondXprog(s, subcmd, status);
    return;
  }
  if (s.xprogMode == XPRG_MODE_DEBUGWIRE) {
    bool framed = false;
    const uint8_t status = handleDebugWireSubcmd(s, subcmd, framed);
    if (framed) {
      return;  // handler already framed the response
    }
    respondXprog(s, subcmd, status);
    return;
  }
  respondXprog(s, subcmd, XPRG_ERR_FAILED);
}
