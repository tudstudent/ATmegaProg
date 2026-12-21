/*
  jtag_bsdl.cpp
  part of ATmegaProg

  Classic AVR JTAG boundary-scan engine.  Wire primitives are the standard
  IEEE 1149.1 IR/DR scans in jtag_tap.cpp; instruction opcodes and data
  register widths come from the AVR datasheets (ATmega128 doc2467 section
  "IEEE 1149.1 (JTAG) Boundary-scan": EXTEST=0x0, IDCODE=0x1, SAMPLE_PRELOAD
  =0x2, AVR_RESET=0xC, BYPASS=0xF, 4-bit IR; HIGHZ is not implemented and
  AVR_RESET tri-states pins) and from host-supplied BSDL metadata for other
  parts.  No hardcoded single-part boundary register is used: the boundary
  register length is either the built-in table entry selected by IDCODE or
  an explicit host parameter, and generic DR scans shift exactly that many
  bits (with one BYPASS bit per non-target chain device).
*/

#include "../config.h"

#include "../V2commands.h"
#include "../programmer/session.h"
#include "jtag_tap.h"
#include "jtag_bsdl.h"

namespace {

struct JtagBsdlEntry {
  uint8_t partId;        // XPRG_PARAM_JTAG_BSDL_PART value
  uint16_t partNumber;   // JTAG IDCODE bits 27..12
  uint16_t bsrBits;
  uint8_t irBits;
};

// ATmega128: Table 106 boundary-scan order bits 204..0 = 205 cells
// (ATmega128 datasheet 2467X-AVR-06/11 page 265-271).
// ATmega16: 141 cells (FreeICE JAM test `scanlen = 141`).
const JtagBsdlEntry kBuiltinParts[] = {
    {1, 0x9702u, 205u, 4u},
    {2, 0x9403u, 141u, 4u},
};
const uint8_t kBuiltinCount =
    (uint8_t)(sizeof(kBuiltinParts) / sizeof(kBuiltinParts[0]));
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

const JtagBsdlEntry* findById(uint8_t partId) {
  for (uint8_t i = 0; i < kBuiltinCount; i++) {
    if (kBuiltinParts[i].partId == partId) return &kBuiltinParts[i];
  }
  return 0;
}

const JtagBsdlEntry* findByPartNumber(uint16_t partNumber) {
  for (uint8_t i = 0; i < kBuiltinCount; i++) {
    if (kBuiltinParts[i].partNumber == partNumber) return &kBuiltinParts[i];
  }
  return 0;
}

}  // namespace

bool jtagBsdlLookup(uint16_t partNumber, uint16_t& bsrBits, uint8_t& irBits) {
  const JtagBsdlEntry* e = findByPartNumber(partNumber);
  if (!e) return false;
  bsrBits = e->bsrBits;
  irBits = e->irBits;
  return true;
}

uint8_t jtagBsEnter(Session& s) {
  // Validation before any pin activity (including built-in table selection
  // by explicit part id and chain/IR/BSR/opcode consistency).
  if (!configValid(s)) return XPRG_ERR_ILLEGAL_PARAM;
  if (s.jtagBsActive) return XPRG_ERR_FAILED;
  if (s.progMode != STK_PROGMODE_NONE) return XPRG_ERR_FAILED;

  uint16_t resolvedBsr = s.jtagBsBsrBits;
  uint8_t resolvedIr = s.jtagBsIrBits;
  uint16_t expectedPart = 0;
  if (s.jtagBsPart != 0) {
    const JtagBsdlEntry* e = findById(s.jtagBsPart);
    if (!e) return XPRG_ERR_ILLEGAL_PARAM;
    expectedPart = e->partNumber;
    if (resolvedBsr == 0) resolvedBsr = e->bsrBits;
    if (s.jtagBsIrBits == 4) resolvedIr = e->irBits;
  }
  if (resolvedBsr == 0 && s.jtagBsBsrBits == 0 && s.jtagBsPart == 0) {
    // Resolved from IDCODE after the read; still require that the table can
    // possibly satisfy it (checked after IDCODE below).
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
  if (s.jtagBsBsrBits == 0) {
    uint16_t tableBsr = 0;
    uint8_t tableIr = 4;
    if (!jtagBsdlLookup(partNumber, tableBsr, tableIr)) {
      jtagPinsLeave();  // no built-in entry and host supplied no BSR length
      return XPRG_ERR_ILLEGAL_PARAM;
    }
    resolvedBsr = tableBsr;
    if (s.jtagBsIrBits == 4) resolvedIr = tableIr;
  }
  if (resolvedBsr == 0 || resolvedBsr > kMaxBsrBits) {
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
