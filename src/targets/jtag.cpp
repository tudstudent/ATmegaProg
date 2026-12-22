/*
  jtag.cpp
  part of ATmegaProg

  XPROG JTAG dispatch and XMEGA JTAG PDICOM transport. See jtag.h for the
  supported modes and primary-source citations.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../programmer/session.h"
#include "jtag_tap.h"
#include "classic_jtag.h"
#include "jtag_ocd.h"
#include "xmega_nvm.h"
#include "jtag.h"
#include "prog_device_apply.h"
#include "prog_device_db.h"

namespace {

const uint8_t kXmegaIrPdicomm = 0x7;
const uint16_t kXmegaBreakFrame = 0x1BB;  // 0xBB data, inverted parity bit
const uint16_t kXmegaEmptyFrame = 0x1EB;  // PDI in RX mode, no response
const uint16_t kXmegaDelayFrame = 0x1DB;  // PDI TX response not ready yet
const uint32_t kXmegaRxTimeoutMs = 50;
const uint16_t kXmegaRxAttempts = 256;

uint16_t pdiFrame9(uint8_t data) {
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    parity ^= (uint8_t)((data >> i) & 1u);
  }
  return (uint16_t)(data | ((uint16_t)parity << 8));
}

bool evenParity(uint8_t data) {
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    parity ^= (uint8_t)((data >> i) & 1u);
  }
  return parity == 0;
}

uint16_t pdicomScan(Session& s, uint16_t outFrame) {
  uint32_t rx = 0;
  jtagDrScan(s, outFrame, 9, &rx);
  return (uint16_t)(rx & 0x1FFu);
}

// Two successive BREAK frames always resynchronize a PDI controller that was
// left in TX, DELAY, or error state (XMEGA manual 29.5.4 / 29.5.5). Used only
// on receive timeout/framing failure so the next command (e.g. LEAVE) works.
void pdiSyncBreaks(Session& s) {
  (void)pdicomScan(s, kXmegaBreakFrame);
  (void)pdicomScan(s, kXmegaBreakFrame);
}

}  // namespace

void jtagXmegaSendByte(Session& s, uint8_t b) {
  // Full-duplex PDICOM: TDI carries the command/operand frame, TDO status
  // (EMPTY while RX) is ignored for write-only transfers.
  (void)pdicomScan(s, pdiFrame9(b));
}

uint8_t jtagXmegaRecvByte(Session& s, uint8_t& out) {
  const uint32_t start = halMillis();
  for (uint16_t i = 0; i < kXmegaRxAttempts; i++) {
    if ((uint32_t)(halMillis() - start) >= kXmegaRxTimeoutMs) {
      pdiSyncBreaks(s);
      return XPRG_ERR_TIMEOUT;
    }
    const uint16_t frame = pdicomScan(s, 0x000);  // dummy 0x00 + even parity
    const uint8_t data = (uint8_t)(frame & 0xFFu);
    const bool parityGood = (((frame >> 8) & 1u) != 0) == !evenParity(data);
    if (parityGood) {
      out = data;
      return XPRG_ERR_OK;
    }
    if (frame == kXmegaDelayFrame) continue;  // repeat scan, do not retry LD
    if (frame == kXmegaEmptyFrame) {
      pdiSyncBreaks(s);
      return XPRG_ERR_FAILED;
    }
    pdiSyncBreaks(s);
    return XPRG_ERR_FAILED;  // parity error / BREAK / malformed frame
  }
  pdiSyncBreaks(s);
  return XPRG_ERR_TIMEOUT;
}

uint8_t jtagEnter(Session& s) {
  if (s.jtagOcdActive || s.jtagBsActive) return XPRG_ERR_FAILED;
  s.jtagActiveVariant = 0;
  progDbClearSelection(s);
  jtagPinsEnter();

  uint32_t idcode = jtagReadIdcode(s);
  if (!jtagIdcodeIsAtmel(idcode)) {
    jtagPinsLeave();
    s.progMode = STK_PROGMODE_NONE;
    return XPRG_ERR_FAILED;
  }
  s.jtagIdcode = idcode;

  if (s.xprogJtagVariant == XPRG_JTAG_VARIANT_CLASSIC) {
    const uint8_t err = classicJtagEnter(s);
    if (err != XPRG_ERR_OK) {
      jtagPinsLeave();
      s.progMode = STK_PROGMODE_NONE;
      return err;
    }
    s.jtagActiveVariant = XPRG_JTAG_VARIANT_CLASSIC;
    s.progMode = STK_PROGMODE_JTAG;
    const uint16_t part = (uint16_t)((idcode >> 12) & 0xFFFFu);
    uint16_t idx = 0;
    if (progDbFindJtagByPart(part, &idx)) {
      progDbApplyJtag(s, idx);
    }
    return XPRG_ERR_OK;
  }

  if (s.xprogJtagVariant != XPRG_JTAG_VARIANT_XMEGA) {
    jtagPinsLeave();
    s.progMode = STK_PROGMODE_NONE;
    return XPRG_ERR_FAILED;
  }

  // XMEGA JTAG: select PDICOM (IR 4-bit 0x7), send two BREAK frames to
  // synchronize the PDI controller in RX mode, then run the normal PDI NVM
  // programming sequence through the 9-bit PDICOM frame channel.
  jtagIrScan(s, kXmegaIrPdicomm);
  (void)pdicomScan(s, kXmegaBreakFrame);
  (void)pdicomScan(s, kXmegaBreakFrame);

  s.jtagActiveVariant = XPRG_JTAG_VARIANT_XMEGA;
  const uint8_t err = xmegaEnter(s);
  if (err != XPRG_ERR_OK) {
    s.jtagActiveVariant = 0;
    s.progMode = STK_PROGMODE_NONE;
    jtagPinsLeave();
    return err;
  }
  // Map the validated JTAG IDCODE part number (bits 27:12, ignoring the
  // 4-bit silicon revision in bits 31:28) to the shared XMEGA table.
  const uint16_t part = (uint16_t)((idcode >> 12) & 0xFFFFu);
  uint16_t idx = 0;
  if (progDbFindXmegaByJtagPart(part, &idx)) {
    progDbApplyXmega(s, idx);
  }
  return XPRG_ERR_OK;
}

uint8_t jtagLeave(Session& s) {
  if (s.jtagOcdActive) return jtagOcdLeave(s);
  if (s.progMode != STK_PROGMODE_JTAG || s.jtagActiveVariant == 0) {
    return XPRG_ERR_FAILED;
  }
  if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC) {
    classicJtagLeave(s);
    jtagPinsLeave();
    s.progMode = STK_PROGMODE_NONE;
    s.jtagActiveVariant = 0;
    progDbClearSelection(s);
    return XPRG_ERR_OK;
  }
  const uint8_t err = xmegaLeave(s);
  s.jtagActiveVariant = 0;
  progDbClearSelection(s);
  return err;
}

uint8_t jtagErase(Session& s, uint8_t eraseType, uint32_t address) {
  if (s.progMode != STK_PROGMODE_JTAG || s.jtagOcdActive) {
    return XPRG_ERR_FAILED;
  }
  if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC) {
    if (eraseType != XPRG_ERASE_CHIP) return XPRG_ERR_FAILED;
    return classicJtagChipErase(s);
  }
  if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_XMEGA) {
    return xmegaErase(s, eraseType, address);
  }
  return XPRG_ERR_FAILED;
}

uint8_t jtagWriteMemory(Session& s, uint8_t memType, uint8_t writeMode,
                        uint32_t address, const uint8_t* data, uint16_t len) {
  if (s.progMode != STK_PROGMODE_JTAG || s.jtagOcdActive) {
    return XPRG_ERR_FAILED;
  }
  if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC) {
    return classicJtagWriteMemory(s, memType, writeMode, address, data, len);
  }
  if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_XMEGA) {
    return xmegaWriteMemory(s, memType, writeMode, address, data, len);
  }
  return XPRG_ERR_FAILED;
}

uint8_t jtagReadMemory(Session& s, uint8_t memType, uint32_t address,
                       uint8_t* out, uint16_t len) {
  if (s.progMode != STK_PROGMODE_JTAG || s.jtagOcdActive) {
    return XPRG_ERR_FAILED;
  }
  if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_CLASSIC) {
    return classicJtagReadMemory(s, memType, address, out, len);
  }
  if (s.jtagActiveVariant == XPRG_JTAG_VARIANT_XMEGA) {
    return xmegaReadMemory(s, address, out, len);
  }
  return XPRG_ERR_FAILED;
}

uint8_t jtagCrc(Session& s, uint8_t crcType, uint8_t out[3]) {
  if (s.progMode != STK_PROGMODE_JTAG || s.jtagOcdActive ||
      s.jtagActiveVariant != XPRG_JTAG_VARIANT_XMEGA) {
    return XPRG_ERR_FAILED;
  }
  return xmegaCrc(s, crcType, out);
}
