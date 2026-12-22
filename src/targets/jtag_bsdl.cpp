/*
  jtag_bsdl.cpp
  part of ATmegaProg

  Classic AVR JTAG boundary-scan engine. Wire primitives are the standard
  IEEE 1149.1 IR/DR scans in jtag_tap.cpp; instruction opcodes and data
  register widths come from the built-in per-device table generated from
  primary sources (BSD L files / ATmel-Microchip datasheets, see
  tools/classic_jtag_bsdl.json and docs/supported-ics.md), with host-supplied
  XPRG_PARAM_JTAG_BSDL_* overrides for custom/unknown parts. No hardcoded
  single-part boundary register is used: the boundary register length is
  resolved from the classic JTAG table row selected by IDCODE or from an
  explicit host parameter, and generic DR scans shift exactly that many bits
  (with one BYPASS bit per non-target chain device).
*/

#include "../config.h"

#include "../V2commands.h"
#include "../programmer/session.h"
#include "jtag_tap.h"
#include "jtag_bsdl.h"
#include "prog_device_apply.h"
#include "prog_device_db.h"

namespace {

const uint16_t kMaxBsrBits = 1024;

uint32_t irMask(uint8_t irBits) {
  if (irBits >= 32) return 0xFFFFFFFFu;
  return (1u << irBits) - 1u;
}

bool configValid(const Session& s) {
  if (s.jtagBsIrBits < 1 || s.jtagBsIrBits > 32) return false;
  if (s.jtagBsPart > 2) return false;
  if (s.jtagBsBsrBits > kMaxBsrBits) return false;
  // Multi-device chains follow the 4-bit AVR IR/BYPASS convention.
  if (s.xprogJtagChainLen > 1 && s.jtagBsIrBits != 4) return false;
  // Every enabled instruction opcode must fit the configured IR length.
  for (uint8_t i = 0; i < 6; i++) {
    if ((s.jtagBsOpcodeValid & (uint8_t)(1u << i)) == 0) continue;
    if ((s.jtagBsOpcode[i] & ~irMask(s.jtagBsIrBits)) != 0) return false;
  }
  return true;
}

uint16_t expectedPartForId(uint8_t partId) {
  switch (partId) {
    case 1: return 0x9702u;  // ATmega128
    case 2: return 0x9403u;  // ATmega16
    default: return 0;
  }
}

}  // namespace

bool jtagBsdlLookup(uint16_t partNumber, uint16_t& bsrBits, uint8_t& irBits) {
  uint16_t idx = 0;
  ProgJtagDevice d;
  if (!progDbFindJtagByPart(partNumber, &idx) || !progDbGetJtag(idx, &d)) {
    return false;
  }
  if (d.bsBsrBits == 0) return false;
  bsrBits = d.bsBsrBits;
  irBits = d.bsIrBits;
  return true;
}

uint8_t jtagBsEnter(Session& s) {
  // Validation before any pin activity (including built-in table selection
  // by explicit part id and chain/IR/BSR/opcode consistency).
  if (!configValid(s)) return XPRG_ERR_ILLEGAL_PARAM;
  if (s.jtagBsActive) return XPRG_ERR_FAILED;
  if (s.progMode != STK_PROGMODE_NONE) return XPRG_ERR_FAILED;
  progDbClearSelection(s);

  uint16_t expectedPart = 0;
  if (s.jtagBsPart != 0) {
    expectedPart = expectedPartForId(s.jtagBsPart);
    if (expectedPart == 0) return XPRG_ERR_ILLEGAL_PARAM;
  }

  jtagPinsEnter();
  const uint32_t idcode = jtagReadIdcode(s);
  if (!jtagIdcodeIsAtmel(idcode)) {
    jtagPinsLeave();
    return XPRG_ERR_FAILED;
  }
  s.jtagIdcode = idcode;
  const uint16_t partNumber = (uint16_t)((idcode >> 12) & 0xFFFFu);
  if (expectedPart != 0 && partNumber != expectedPart) {
    jtagPinsLeave();
    return XPRG_ERR_FAILED;
  }
  // Auto-populate device-specific BSDL geometry/opcodes when the IDCODE is
  // tabulated; explicit host SET_PARAM fields win via override bits.
  uint16_t tableIdx = 0;
  if (progDbFindJtagByPart(partNumber, &tableIdx)) {
    (void)progDbApplyJtag(s, tableIdx);
  }
  uint16_t resolvedBsr = s.jtagBsBsrBits;
  uint8_t resolvedIr = s.jtagBsIrBits;
  if (resolvedBsr == 0) {
    uint16_t tableBsr = 0;
    uint8_t tableIr = 4;
    if (!jtagBsdlLookup(partNumber, tableBsr, tableIr)) {
      progDbClearSelection(s);
      jtagPinsLeave();  // no built-in entry and host supplied no BSR length
      return XPRG_ERR_ILLEGAL_PARAM;
    }
    resolvedBsr = tableBsr;
    if ((s.xprogParamOverrides & XPRG_OVR_JTAG_BSDL_IR_LEN) == 0) {
      resolvedIr = tableIr;
    }
  }
  if (resolvedBsr == 0 || resolvedBsr > kMaxBsrBits ||
      resolvedIr < 1 || resolvedIr > 32) {
    progDbClearSelection(s);
    jtagPinsLeave();
    return XPRG_ERR_ILLEGAL_PARAM;
  }
  s.jtagBsBsrBits = resolvedBsr;
  s.jtagBsIrBits = resolvedIr;
  s.jtagBsActive = 1;
  return XPRG_ERR_OK;
}

uint8_t jtagBsLeave(Session& s) {
  if (!s.jtagBsActive) return XPRG_ERR_OK;  // idempotent, pin-silent
  jtagTapReset(s);
  jtagPinsLeave();
  s.jtagBsActive = 0;
  progDbClearSelection(s);
  return XPRG_ERR_OK;
}

uint8_t jtagBsLoadIr(Session& s, uint8_t instrClass) {
  if (!s.jtagBsActive) return XPRG_ERR_FAILED;
  if (instrClass >= 6) return XPRG_ERR_ILLEGAL_PARAM;
  if ((s.jtagBsOpcodeValid & (uint8_t)(1u << instrClass)) == 0) {
    return XPRG_ERR_ILLEGAL_PARAM;
  }
  const uint32_t op = s.jtagBsOpcode[instrClass] & irMask(s.jtagBsIrBits);
  (void)jtagIrScanBits(s, op, s.jtagBsIrBits);
  return XPRG_ERR_OK;
}

uint8_t jtagBsScanDr(Session& s, const uint8_t* tdi, uint16_t bits,
                     uint8_t* tdo) {
  if (!s.jtagBsActive) return XPRG_ERR_FAILED;
  if (bits == 0 || bits > kMaxBsrBits) return XPRG_ERR_ILLEGAL_PARAM;
  jtagDrStream(s, tdi, (uint32_t)bits, tdo, 0);
  return XPRG_ERR_OK;
}

uint8_t jtagBsScanIr(Session& s, const uint8_t* tdi, uint8_t* tdo) {
  if (!s.jtagBsActive) return XPRG_ERR_FAILED;
  if (s.jtagBsIrBits < 1 || s.jtagBsIrBits > 32) {
    return XPRG_ERR_ILLEGAL_PARAM;
  }
  const uint8_t nbytes = (uint8_t)((s.jtagBsIrBits + 7u) / 8u);
  uint32_t in = 0;
  for (uint8_t i = 0; i < nbytes; i++) in |= ((uint32_t)tdi[i] << (8u * i));
  const uint32_t out = jtagIrScanBits(s, in, s.jtagBsIrBits);
  for (uint8_t i = 0; i < nbytes; i++) {
    tdo[i] = (uint8_t)(out >> (8u * i));
  }
  if (nbytes > 0) {
    const uint8_t used = (uint8_t)(s.jtagBsIrBits & 7u);
    if (used != 0) tdo[nbytes - 1] &= (uint8_t)((1u << used) - 1u);
  }
  return XPRG_ERR_OK;
}
