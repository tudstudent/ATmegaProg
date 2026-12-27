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
#include "../targets/jtag_bsdl.h"
#include "../targets/jtag_ocd.h"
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
      s.xprogParamOverrides |= XPRG_OVR_JTAG_PAGESIZE;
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
      s.xprogParamOverrides |= XPRG_OVR_JTAG_PAGE_MODE;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_HALF_US: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value < 1 || value > 50) return XPRG_ERR_ILLEGAL_PARAM;
      s.xprogJtagHalfUs = value;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_OCDR_ADDR: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      s.jtagOcdOcdrAddr = value;
      s.xprogParamOverrides |= XPRG_OVR_JTAG_OCDR_ADDR;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_SREG_ADDR:
    case XPRG_PARAM_JTAG_SPL_ADDR:
    case XPRG_PARAM_JTAG_SPMCSR_ADDR:
    case XPRG_PARAM_JTAG_RAMPZ_ADDR: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      if (param == XPRG_PARAM_JTAG_SREG_ADDR) {
        if (value == 0) return XPRG_ERR_ILLEGAL_PARAM;
        s.jtagOcdSregAddr = value;
        s.xprogParamOverrides |= XPRG_OVR_JTAG_SREG_ADDR;
      } else if (param == XPRG_PARAM_JTAG_SPL_ADDR) {
        if (value == 0) return XPRG_ERR_ILLEGAL_PARAM;
        s.jtagOcdSplAddr = value;
        s.xprogParamOverrides |= XPRG_OVR_JTAG_SPL_ADDR;
      } else if (param == XPRG_PARAM_JTAG_SPMCSR_ADDR) {
        s.jtagOcdSpmcsrAddr = value;
        s.jtagOcdSpmcsrData = 0;
        s.xprogParamOverrides |= XPRG_OVR_JTAG_SPMCSR_ADDR;
      } else {
        s.jtagOcdRampzAddr = value;
        s.xprogParamOverrides |= XPRG_OVR_JTAG_RAMPZ_ADDR;
      }
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_SPH_ADDR: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      // 0 disables SPH (parts with an 8-bit SP); 1..0x3F selects its I/O addr.
      if (value > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      s.jtagOcdSphAddr = value;
      s.xprogParamOverrides |= XPRG_OVR_JTAG_SPH_ADDR;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_EEPROM_REGS: {
      if (s.msgLength != 7) return XPRG_ERR_FAILED;
      for (uint8_t i = 0; i < 4; i++) {
        if (s.msgBuffer[3 + i] > 0x3F) return XPRG_ERR_ILLEGAL_PARAM;
      }
      for (uint8_t i = 0; i < 4; i++) {
        s.jtagOcdEepRegs[i] = s.msgBuffer[3 + i];
      }
      s.xprogParamOverrides |= XPRG_OVR_JTAG_EEPROM_REGS;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_SPM_PC: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      s.jtagOcdSpmPc = readBe16(&s.msgBuffer[3]);
      s.xprogParamOverrides |= XPRG_OVR_JTAG_SPM_PC;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_SPM_DELAY_MS:
    case XPRG_PARAM_JTAG_EEPROM_DELAY_MS: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 50) return XPRG_ERR_ILLEGAL_PARAM;
      if (param == XPRG_PARAM_JTAG_SPM_DELAY_MS) {
        s.jtagOcdSpmDelayMs = value;
        s.xprogParamOverrides |= XPRG_OVR_JTAG_SPM_DELAY_MS;
      } else {
        s.jtagOcdEepDelayMs = value;
        s.xprogParamOverrides |= XPRG_OVR_JTAG_EEPROM_DELAY_MS;
      }
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      if (value > 256 || (value != 0 && (value & (value - 1u)) != 0)) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      s.jtagOcdEepPageSize = value;
      s.xprogParamOverrides |= XPRG_OVR_JTAG_EEPROM_PAGE_SIZE;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_EEPROM_MODE: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 2) return XPRG_ERR_ILLEGAL_PARAM;
      s.jtagOcdEepMode = value;
      s.xprogParamOverrides |= XPRG_OVR_JTAG_EEPROM_MODE;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      if (value > 60000) return XPRG_ERR_ILLEGAL_PARAM;
      s.jtagOcdEepTimeoutMs = value;
      s.xprogParamOverrides |= XPRG_OVR_JTAG_EEPROM_READY_MS;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_OCD_REVISION: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 4) return XPRG_ERR_ILLEGAL_PARAM;
      s.jtagOcdRevision = value;
      if (value == 0) {
        s.xprogParamOverrides &= ~XPRG_OVR_JTAG_OCD_REVISION;
      } else {
        s.xprogParamOverrides |= XPRG_OVR_JTAG_OCD_REVISION;
      }
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_BSDL_IR_LEN: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value < 1 || value > 32) return XPRG_ERR_ILLEGAL_PARAM;
      if (value != 4 && s.xprogJtagChainLen > 1) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      s.jtagBsIrBits = value;
      s.xprogParamOverrides |= XPRG_OVR_JTAG_BSDL_IR_LEN;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_BSDL_BSR_LEN: {
      if (s.msgLength != 5) return XPRG_ERR_FAILED;
      const uint16_t value = readBe16(&s.msgBuffer[3]);
      if (value > 1024) return XPRG_ERR_ILLEGAL_PARAM;
      s.jtagBsBsrBits = value;
      s.xprogParamOverrides |= XPRG_OVR_JTAG_BSDL_BSR_LEN;
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_BSDL_OPCODE: {
      if (s.msgLength != 8) return XPRG_ERR_FAILED;
      const uint8_t cls = s.msgBuffer[3];
      if (cls >= 6) return XPRG_ERR_ILLEGAL_PARAM;
      const uint32_t opcode = readBe32(&s.msgBuffer[4]);
      if (s.jtagBsIrBits < 32 && (opcode >> s.jtagBsIrBits) != 0) {
        return XPRG_ERR_ILLEGAL_PARAM;
      }
      s.jtagBsOpcode[cls] = opcode;
      s.jtagBsOpcodeValid |= (uint8_t)(1u << cls);
      s.xprogParamOverrides |= XPRG_OVR_JTAG_BSDL_OPCODE(cls);
      return XPRG_ERR_OK;
    }
    case XPRG_PARAM_JTAG_BSDL_PART: {
      if (s.msgLength != 4) return XPRG_ERR_FAILED;
      const uint8_t value = s.msgBuffer[3];
      if (value > 2) return XPRG_ERR_ILLEGAL_PARAM;
      s.jtagBsPart = value;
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

void frameJtagVendor(Session& s, uint8_t subcmd, uint8_t status,
                     const uint8_t* data, uint8_t dataLen) {
  s.msgBuffer[0] = CMD_XPROG;
  s.msgBuffer[1] = subcmd;
  s.msgBuffer[2] = status;
  if (status == XPRG_ERR_OK && data != 0) {
    for (uint8_t i = 0; i < dataLen; i++) s.msgBuffer[3 + i] = data[i];
    s.msgLength = (uint16_t)(3 + dataLen);
  } else {
    s.msgLength = 3;
  }
}

// JTAG subcommands (XPRG_MODE_JTAG). Validation and active-session gating
// precede any pin activity; XMEGA uses the standard XPROG command set, while
// classic AVR maps the same commands through the vendor variant parameter.
// New vendor extensions (boundary scan 0x30..0x34, classic OCD 0x40..0x4F)
// frame their own responses and set `framed`.
uint8_t handleJtagSubcmd(Session& s, uint8_t subcmd, bool& framed) {
  framed = false;
  switch (subcmd) {
    case XPRG_CMD_ENTER_PROGMODE:
      if (s.jtagBsActive) return XPRG_ERR_FAILED;
      return jtagEnter(s);

    case XPRG_CMD_LEAVE_PROGMODE:
      return jtagLeave(s);

    case XPRG_CMD_ERASE: {
      if (s.msgLength < 7) return XPRG_ERR_FAILED;
      const uint8_t eraseType = s.msgBuffer[2];
      const uint32_t address = readBe32(&s.msgBuffer[3]);
      if (s.progMode != STK_PROGMODE_JTAG || s.jtagOcdActive) {
        return XPRG_ERR_FAILED;
      }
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
      if (s.jtagOcdActive) {
        if (memType != XPRG_MEM_TYPE_DATA &&
            memType != XPRG_MEM_TYPE_APPL &&
            memType != XPRG_MEM_TYPE_BOOT &&
            memType != XPRG_MEM_TYPE_EEPROM &&
            memType != XPRG_MEM_TYPE_JTAG_REGS) {
          return XPRG_ERR_FAILED;
        }
        return jtagOcdWriteMemory(s, memType, writeMode, address,
                                  &s.msgBuffer[10], len);
      }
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
      if (s.jtagOcdActive) {
        if (memType != XPRG_MEM_TYPE_DATA &&
            memType != XPRG_MEM_TYPE_APPL &&
            memType != XPRG_MEM_TYPE_BOOT &&
            memType != XPRG_MEM_TYPE_EEPROM &&
            memType != XPRG_MEM_TYPE_JTAG_REGS) {
          return XPRG_ERR_FAILED;
        }
        const uint8_t derr = jtagOcdReadMemory(s, memType, address,
                                               &s.msgBuffer[3], len);
        if (derr != XPRG_ERR_OK) return derr;
        s.msgBuffer[0] = CMD_XPROG;
        s.msgBuffer[1] = subcmd;
        s.msgBuffer[2] = XPRG_ERR_OK;
        s.msgLength = (uint16_t)(3 + len);
        framed = true;
        return XPRG_ERR_OK;
      }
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
      framed = true;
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
      framed = true;
      return XPRG_ERR_OK;
    }

    case XPRG_CMD_JTAG_GET_IDCODE: {
      // Vendor extension: [0x50, 0x10] -> idcode big-endian.
      if (s.progMode != STK_PROGMODE_JTAG) return XPRG_ERR_FAILED;
      uint8_t id[4] = {(uint8_t)(s.jtagIdcode >> 24),
                       (uint8_t)(s.jtagIdcode >> 16),
                       (uint8_t)(s.jtagIdcode >> 8),
                       (uint8_t)(s.jtagIdcode)};
      frameJtagVendor(s, subcmd, XPRG_ERR_OK, id, 4);
      framed = true;
      return XPRG_ERR_OK;
    }

    default:
      break;
  }

  // ---- Classic AVR JTAG boundary-scan vendor extension (0x30..0x34) ----
  if (subcmd >= XPRG_CMD_JTAG_BS_ENTER && subcmd <= XPRG_CMD_JTAG_BS_LEAVE) {
    uint8_t err = XPRG_ERR_FAILED;
    switch (subcmd) {
      case XPRG_CMD_JTAG_BS_ENTER:
        if (s.msgLength == 2) {
          if (s.jtagOcdActive) {
            err = XPRG_ERR_FAILED;
          } else {
            err = jtagBsEnter(s);
          }
        }
        break;
      case XPRG_CMD_JTAG_BS_LEAVE:
        if (s.msgLength == 2) err = jtagBsLeave(s);
        break;
      case XPRG_CMD_JTAG_BS_LOAD_IR:
        if (s.msgLength == 3) {
          err = jtagBsLoadIr(s, s.msgBuffer[2]);
        }
        break;
      case XPRG_CMD_JTAG_BS_SCAN_DR: {
        if (s.msgLength < 4) {
          err = XPRG_ERR_FAILED;
          break;
        }
        const uint16_t bits = readBe16(&s.msgBuffer[2]);
        if (bits == 0 || bits > 1024) {
          err = XPRG_ERR_ILLEGAL_PARAM;
          break;
        }
        const uint8_t nbytes = (uint8_t)((bits + 7u) / 8u);
        if (s.msgLength != (uint16_t)(4 + nbytes)) {
          err = XPRG_ERR_FAILED;
          break;
        }
        uint8_t tdo[128];
        err = jtagBsScanDr(s, &s.msgBuffer[4], bits, tdo);
        if (err == XPRG_ERR_OK) {
          frameJtagVendor(s, subcmd, err, tdo, nbytes);
          framed = true;
          return err;
        }
        break;
      }
      case XPRG_CMD_JTAG_BS_SCAN_IR: {
        if (s.jtagBsIrBits < 1 || s.jtagBsIrBits > 32) {
          err = XPRG_ERR_ILLEGAL_PARAM;
          break;
        }
        const uint8_t nbytes = (uint8_t)((s.jtagBsIrBits + 7u) / 8u);
        if (s.msgLength != (uint16_t)(2 + nbytes)) {
          err = XPRG_ERR_FAILED;
          break;
        }
        uint8_t tdo[4];
        err = jtagBsScanIr(s, &s.msgBuffer[2], tdo);
        if (err == XPRG_ERR_OK) {
          frameJtagVendor(s, subcmd, err, tdo, nbytes);
          framed = true;
          return err;
        }
        break;
      }
      default:
        break;
    }
    frameJtagVendor(s, subcmd, err, 0, 0);
    framed = true;
    return err;
  }

  // ---- Classic AVR JTAG OCD debugger vendor extension (0x40..0x4F) ----
  if (subcmd >= XPRG_CMD_JTAG_OCD_GET_STATUS &&
      subcmd <= XPRG_CMD_JTAG_OCD_LEAVE) {
    uint8_t out[8];
    uint8_t outLen = 0;
    const uint16_t reqLen =
        s.msgLength >= 2 ? (uint16_t)(s.msgLength - 2) : 0;
    const uint8_t* req = s.msgLength >= 2 ? &s.msgBuffer[2] : 0;
    const uint8_t err =
        jtagOcdDebugCommand(s, subcmd, req, reqLen, out, outLen);
    if (outLen > 8) outLen = 8;
    frameJtagVendor(s, subcmd, err, err == XPRG_ERR_OK ? out : 0, outLen);
    framed = true;
    return err;
  }

  return XPRG_ERR_FAILED;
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
    ProgJtagDevice jd;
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
    } else if (s.xprogDevKind == PROG_DEV_KIND_JTAG &&
               progDbGetJtag(s.xprogDevIndex, &jd)) {
      kind = s.xprogDevKind;
      name = (const uint8_t*)jd.name;
    }
    if (kind == 0 || name == 0 ||
        (s.progMode == STK_PROGMODE_NONE && !s.jtagBsActive)) {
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
    bool framed = false;
    const uint8_t status = handleJtagSubcmd(s, subcmd, framed);
    if (framed) return;  // handler already framed the response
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
