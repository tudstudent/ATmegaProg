/*
  prog_device_apply.cpp
  part of ATmegaProg-fixture

  Applies a table-selected device profile to the Session. Host SET_PARAM
  overrides (tracked in Session::xprogParamOverrides by cmd_xprog.cpp) always
  win; fields the host did not set are populated from the built-in table.
  Unknown parts keep the legacy family-level defaults/host-supplied values.
*/

#include <stddef.h>
#include "../programmer/session.h"
#include "prog_device_apply.h"

void progDbClearSelection(Session& s) {
  s.xprogDevKind = PROG_DEV_KIND_NONE;
  s.xprogDevIndex = 0xFFFF;
}

bool progDbApplyXmega(Session& s, uint16_t idx) {
  ProgXmegaDevice d;
  if (!progDbGetXmega(idx, &d)) return false;
  if ((s.xprogParamOverrides & XPRG_OVR_NVMBASE) == 0) {
    s.xprogNvmBase = d.nvmBase;
  }
  if ((s.xprogParamOverrides & XPRG_OVR_EEPPAGESIZE) == 0) {
    s.xprogEepPageSize = d.eepPageSize;
  }
  if ((s.xprogParamOverrides & XPRG_OVR_FLPAGESIZE) == 0) {
    s.xprogFlashPageSize = d.flashPageSize;
  }
  s.xprogDevKind = PROG_DEV_KIND_XMEGA;
  s.xprogDevIndex = idx;
  return true;
}

bool progDbApplyUpdi(Session& s, uint16_t idx) {
  ProgUpdiDevice d;
  if (!progDbGetUpdi(idx, &d)) return false;
  const uint32_t ovr = s.xprogParamOverrides;
  if ((ovr & XPRG_OVR_UPDI_NVMBASE) == 0) s.xprogUpdiNvmBase = d.nvmBase;
  if ((ovr & XPRG_OVR_FLPAGESIZE) == 0) s.xprogFlashPageSize = d.flashPage;
  if ((ovr & XPRG_OVR_EEPPAGESIZE) == 0) s.xprogEepPageSize = d.eepPage;
  if ((ovr & XPRG_OVR_UPDI_APP_BASE) == 0) s.xprogUpdiAppBase = d.appBase;
  if ((ovr & XPRG_OVR_UPDI_APP_SIZE) == 0) s.xprogUpdiAppSize = d.appSize;
  if ((ovr & XPRG_OVR_UPDI_BOOT_BASE) == 0) s.xprogUpdiBootBase = d.bootBase;
  if ((ovr & XPRG_OVR_UPDI_BOOT_SIZE) == 0) s.xprogUpdiBootSize = d.bootSize;
  if ((ovr & XPRG_OVR_UPDI_FLASH_BASE) == 0) s.xprogUpdiFlashBase = d.flashBase;
  if ((ovr & XPRG_OVR_UPDI_FLASH_SIZE) == 0) s.xprogUpdiFlashSize = d.flashSize;
  s.xprogDevKind = PROG_DEV_KIND_UPDI;
  s.xprogDevIndex = idx;
  return true;
}

bool progDbApplyDebugWire(Session& s, uint16_t idx) {
  ProgDebugWireDevice d;
  if (!progDbGetDebugWire(idx, &d)) return false;
  const uint32_t ovr = s.xprogParamOverrides;
  if ((ovr & XPRG_OVR_FLPAGESIZE) == 0) s.xprogFlashPageSize = d.flashPage;
  if ((ovr & XPRG_OVR_DW_DWDR_ADDR) == 0) {
    s.dwDwdrAddr = d.dwdrAddr;
    s.dwDwdrAltAddr =
        (d.flags & PROG_DW_FLAG_DWDR_PROBE) ? d.dwdrAltAddr : 0;
  } else {
    s.dwDwdrAltAddr = 0;  // explicit host DWDR overrides any probe
  }
  if ((ovr & XPRG_OVR_DW_SPMCSR_ADDR) == 0) s.dwSpmcsrAddr = d.spmcsrAddr;
  if ((ovr & XPRG_OVR_DW_EEPROM_REGS) == 0) {
    s.dwEepRegs[0] = d.eearhAddr;
    s.dwEepRegs[1] = d.eearlAddr;
    s.dwEepRegs[2] = d.eecrAddr;
    s.dwEepRegs[3] = d.eedrAddr;
  }
  if ((ovr & XPRG_OVR_DW_SPM_PC) == 0) s.dwSpmPc = d.spmPc;
  if ((ovr & XPRG_OVR_DW_RAMPZ_ADDR) == 0) s.dwRampzAddr = d.rampzAddr;
  if ((ovr & XPRG_OVR_DW_EEPROM_PAGE_SIZE) == 0) s.dwEepPageSize = d.eepPage;
  if ((ovr & XPRG_OVR_DW_EEPROM_MODE) == 0) s.dwEepMode = d.eepMode;
  s.xprogDevKind = PROG_DEV_KIND_DEBUGWIRE;
  s.xprogDevIndex = idx;
  return true;
}

bool progDbApplyJtag(Session& s, uint16_t idx) {
  ProgJtagDevice d;
  if (!progDbGetJtag(idx, &d)) return false;
  const uint64_t ovr = s.xprogParamOverrides;
  if ((ovr & XPRG_OVR_JTAG_PAGESIZE) == 0) s.xprogJtagPageSize = d.flashPage;
  if ((ovr & XPRG_OVR_JTAG_PAGE_MODE) == 0) s.xprogJtagPageMode = d.pageMode;
  if ((ovr & XPRG_OVR_JTAG_OCD_REVISION) == 0) s.jtagOcdRevision = d.ocdRev;
  s.jtagOcdFlashSize = d.flashSize;
  if ((ovr & XPRG_OVR_EEPPAGESIZE) == 0) s.xprogEepPageSize = d.eepPage;
  if ((ovr & XPRG_OVR_JTAG_OCDR_ADDR) == 0) s.jtagOcdOcdrAddr = d.ocdrAddr;
  if ((ovr & XPRG_OVR_JTAG_SREG_ADDR) == 0) s.jtagOcdSregAddr = d.sregAddr;
  if ((ovr & XPRG_OVR_JTAG_SPL_ADDR) == 0) s.jtagOcdSplAddr = d.splAddr;
  if ((ovr & XPRG_OVR_JTAG_SPH_ADDR) == 0) s.jtagOcdSphAddr = d.sphAddr;
  if ((ovr & XPRG_OVR_JTAG_SPMCSR_ADDR) == 0) {
    s.jtagOcdSpmcsrAddr = d.spmcsrAddr;
    s.jtagOcdSpmcsrData = d.spmcsrData;
  }
  if ((ovr & XPRG_OVR_JTAG_RAMPZ_ADDR) == 0) s.jtagOcdRampzAddr = d.rampzAddr;
  if ((ovr & XPRG_OVR_JTAG_EEPROM_REGS) == 0) {
    s.jtagOcdEepRegs[0] = d.eearhAddr;
    s.jtagOcdEepRegs[1] = d.eearlAddr;
    s.jtagOcdEepRegs[2] = d.eecrAddr;
    s.jtagOcdEepRegs[3] = d.eedrAddr;
  }
  if ((ovr & XPRG_OVR_JTAG_SPM_PC) == 0) s.jtagOcdSpmPc = d.spmPc;
  if ((ovr & XPRG_OVR_JTAG_EEPROM_PAGE_SIZE) == 0) {
    s.jtagOcdEepPageSize = d.eepPage;
  }
  if ((ovr & XPRG_OVR_JTAG_EEPROM_MODE) == 0) s.jtagOcdEepMode = d.eepMode;
  if ((ovr & XPRG_OVR_JTAG_BSDL_IR_LEN) == 0) s.jtagBsIrBits = d.bsIrBits;
  if ((ovr & XPRG_OVR_JTAG_BSDL_BSR_LEN) == 0) s.jtagBsBsrBits = d.bsBsrBits;
  for (uint8_t cls = 0; cls < 6; cls++) {
    if (ovr & XPRG_OVR_JTAG_BSDL_OPCODE(cls)) continue;
    if (d.bsOpcodeValid & (uint8_t)(1u << cls)) {
      s.jtagBsOpcode[cls] = d.bsOpcode[cls];
      s.jtagBsOpcodeValid |= (uint8_t)(1u << cls);
    } else {
      s.jtagBsOpcodeValid &= (uint8_t)~(1u << cls);
    }
  }
  s.xprogDevKind = PROG_DEV_KIND_JTAG;
  s.xprogDevIndex = idx;
  return true;
}
