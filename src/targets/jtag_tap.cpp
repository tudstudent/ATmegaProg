/*
  jtag_tap.cpp
  part of ATmegaProg

  Independent compact HAL bit-bang implementation of the IEEE 1149.1 TAP
  scan primitives, including multi-device scan chains (target offset from
  TDO with all other devices in BYPASS) and configurable TCK half-period.
  Pin mapping comes from the selected frontend
  (JTAG_PIN_TCK/TMS/TDI/TDO/GND/VCC).
*/

#include "../config.h"

#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "jtag_tap.h"

namespace {

struct TapCfg {
  uint8_t halfUs;
  uint8_t chainLen;
  uint8_t chainPos;
};

TapCfg tapCfg(const Session& s) {
  TapCfg c;
  c.halfUs = s.xprogJtagHalfUs;
  if (c.halfUs < 1 || c.halfUs > 50) c.halfUs = 2;
  c.chainLen = s.xprogJtagChainLen;
  if (c.chainLen < 1 || c.chainLen > 16) c.chainLen = 1;
  c.chainPos = s.xprogJtagChainPos;
  if (c.chainPos >= c.chainLen) c.chainPos = 0;
  return c;
}

// One TCK cycle with TCK idling low. TMS/TDI are set before the rising edge;
// TDO is sampled at the rising edge. On AVR/XMEGA TDO changes on the falling
// edge, so sampling at the rising edge observes the bit driven after the
// previous falling edge (correct for Capture/Shift-DR/IR streaming).
void jtagClock(uint8_t halfUs, bool tms, bool tdi, bool& tdo) {
  zifWrite(JTAG_PIN_TMS, tms);
  zifWrite(JTAG_PIN_TDI, tdi);
  halDelayUs(halfUs);
  zifWrite(JTAG_PIN_TCK, true);
  tdo = zifRead(JTAG_PIN_TDO);
  halDelayUs(halfUs);
  zifWrite(JTAG_PIN_TCK, false);
}

void jtagClockDummy(uint8_t halfUs, bool tms, bool tdi) {
  bool dummy = false;
  jtagClock(halfUs, tms, tdi, dummy);
}

void jtagDrBegin(uint8_t halfUs) {
  // Idle -> Select-DR-Scan -> Capture-DR -> Shift-DR.
  jtagClockDummy(halfUs, true, false);
  jtagClockDummy(halfUs, false, false);
  jtagClockDummy(halfUs, false, false);
}

void jtagDrEnd(uint8_t halfUs, bool endIdle) {
  // Last shift bit already moved Shift-DR -> Exit1-DR with TMS high.
  // Exit1-DR -> Update-DR, then optionally Run-Test/Idle.
  jtagClockDummy(halfUs, true, false);
  if (endIdle) jtagClockDummy(halfUs, false, false);
}

}  // namespace

void jtagPinsEnter() {
  // Never drive target VCC, and release any previous TPI VCC drive first.
  zifMode(JTAG_PIN_VCC, HAL_INPUT);
  zifWrite(JTAG_PIN_GND, false);
  zifMode(JTAG_PIN_GND, HAL_OUTPUT);

  // Set output latches before enabling drivers so no spurious edge occurs:
  // TCK idle low, TMS/TDI idle high, TDO high-Z input.
  zifWrite(JTAG_PIN_TCK, false);
  zifWrite(JTAG_PIN_TMS, true);
  zifWrite(JTAG_PIN_TDI, true);
  zifMode(JTAG_PIN_TCK, HAL_OUTPUT);
  zifMode(JTAG_PIN_TMS, HAL_OUTPUT);
  zifMode(JTAG_PIN_TDI, HAL_OUTPUT);
  zifMode(JTAG_PIN_TDO, HAL_INPUT);
}

void jtagPinsLeave() {
  zifWrite(JTAG_PIN_TCK, false);
  zifWrite(JTAG_PIN_TMS, false);
  zifWrite(JTAG_PIN_TDI, false);
  zifMode(JTAG_PIN_TCK, HAL_INPUT);
  zifMode(JTAG_PIN_TMS, HAL_INPUT);
  zifMode(JTAG_PIN_TDI, HAL_INPUT);
  zifMode(JTAG_PIN_TDO, HAL_INPUT);
  zifMode(JTAG_PIN_VCC, HAL_INPUT);
  // Shared ground reference stays driven low (same convention as PDI/UPDI).
  zifMode(JTAG_PIN_GND, HAL_OUTPUT);
  zifWrite(JTAG_PIN_GND, false);
}

void jtagTapReset(Session& s) {
  const uint8_t halfUs = tapCfg(s).halfUs;
  // Five TMS-high clocks guarantee Test-Logic-Reset from any state; one
  // additional clock with TMS low enters Run-Test/Idle. All devices in the
  // chain see the same TMS clocks.
  for (uint8_t i = 0; i < 5; i++) {
    jtagClockDummy(halfUs, true, true);
  }
  jtagClockDummy(halfUs, false, true);
}

uint32_t jtagIrScanBitsEnd(Session& s, uint32_t ir, uint8_t irBits,
                           bool endIdle) {
  const TapCfg cfg = tapCfg(s);
  const bool chain4 = cfg.chainLen > 1;
  if (irBits == 0 || irBits > 32) irBits = 4;
  if (chain4 && irBits != 4) irBits = 4;
  const uint32_t totalBits =
      chain4 ? (uint32_t)cfg.chainLen * 4u : (uint32_t)irBits;
  const uint32_t targetOff = chain4 ? (uint32_t)cfg.chainPos * 4u : 0u;
  uint32_t tdo = 0;
  // Idle -> Select-DR -> Select-IR -> Capture-IR -> Shift-IR.
  jtagClockDummy(cfg.halfUs, true, false);
  jtagClockDummy(cfg.halfUs, true, false);
  jtagClockDummy(cfg.halfUs, false, false);
  jtagClockDummy(cfg.halfUs, false, false);
  for (uint32_t i = 0; i < totalBits; i++) {
    // Stream bit index i belongs to the device at TDO order; the target's
    // slice is at targetOff, other chain devices get 4-bit BYPASS (0xF).
    bool tdi;
    if (chain4) {
      if ((i >> 2) == cfg.chainPos) {
        tdi = ((ir >> (i & 3u)) & 1u) != 0;
      } else {
        tdi = true;  // BYPASS = 0xF, all four bits set
      }
    } else {
      tdi = ((ir >> i) & 1u) != 0;
    }
    bool tdoBit = false;
    // Last bit is shifted with TMS high to enter Exit1-IR.
    jtagClock(cfg.halfUs, i == (totalBits - 1), tdi, tdoBit);
    if (i >= targetOff && (i - targetOff) < irBits && tdoBit) {
      tdo |= ((uint32_t)1u << (i - targetOff));
    }
  }
  jtagClockDummy(cfg.halfUs, true, false);   // Update-IR
  if (endIdle) jtagClockDummy(cfg.halfUs, false, false);  // Run-Test/Idle
  return tdo;
}

uint32_t jtagIrScanBits(Session& s, uint32_t ir, uint8_t irBits) {
  return jtagIrScanBitsEnd(s, ir, irBits, true);
}

void jtagIrScan(Session& s, uint8_t ir) {
  (void)jtagIrScanBits(s, ir, 4);
}

void jtagDrScanEnd(Session& s, uint32_t in, uint8_t bits, uint32_t* out,
                   bool endIdle) {
  uint32_t result = 0;
  if (bits == 0) {
    if (out) *out = 0;
    return;
  }
  if (bits > 32) bits = 32;
  const TapCfg cfg = tapCfg(s);
  const uint32_t totalBits = (uint32_t)bits + (uint32_t)(cfg.chainLen - 1);
  jtagDrBegin(cfg.halfUs);
  for (uint32_t i = 0; i < totalBits; i++) {
    bool tdi = false;
    bool tdo = false;
    const bool inTargetWindow = (i >= cfg.chainPos) &&
                                ((i - cfg.chainPos) < bits);
    const uint32_t targetBit = inTargetWindow ? (i - cfg.chainPos) : 0;
    if (inTargetWindow) tdi = ((in >> targetBit) & 1u) != 0;
    // The last bit is shifted with TMS high to enter Exit1-DR.
    jtagClock(cfg.halfUs, i == (totalBits - 1), tdi, tdo);
    if (inTargetWindow && tdo) result |= ((uint32_t)1u << targetBit);
  }
  jtagDrEnd(cfg.halfUs, endIdle);
  if (out) *out = result;
}

void jtagDrScan(Session& s, uint32_t in, uint8_t bits, uint32_t* out) {
  jtagDrScanEnd(s, in, bits, out, true);
}

void jtagDrScan64End(Session& s, uint64_t in, uint8_t bits, uint64_t* out,
                     bool endIdle) {
  uint64_t result = 0;
  if (bits == 0) {
    if (out) *out = 0;
    return;
  }
  if (bits > 64) bits = 64;
  const TapCfg cfg = tapCfg(s);
  const uint32_t totalBits = (uint32_t)bits + (uint32_t)(cfg.chainLen - 1);
  jtagDrBegin(cfg.halfUs);
  for (uint32_t i = 0; i < totalBits; i++) {
    bool tdi = false;
    bool tdo = false;
    const bool inTargetWindow = (i >= cfg.chainPos) &&
                                ((i - cfg.chainPos) < bits);
    const uint32_t targetBit = inTargetWindow ? (i - cfg.chainPos) : 0;
    if (inTargetWindow) tdi = ((in >> targetBit) & 1ULL) != 0;
    jtagClock(cfg.halfUs, i == (totalBits - 1), tdi, tdo);
    if (inTargetWindow && tdo) result |= (1ULL << targetBit);
  }
  jtagDrEnd(cfg.halfUs, endIdle);
  if (out) *out = result;
}

bool jtagChainTargetIsFirst(const Session& s) {
  const TapCfg cfg = tapCfg(s);
  return cfg.chainPos == (uint8_t)(cfg.chainLen - 1);
}

void jtagDrStreamFirst(Session& s, const uint8_t* in, uint32_t totalBits,
                       uint8_t* out, uint32_t outSkipBits) {
  if (totalBits == 0) return;
  if (out && totalBits > outSkipBits) {
    const uint32_t outBytes = (totalBits - outSkipBits + 7u) >> 3;
    for (uint32_t b = 0; b < outBytes; b++) out[b] = 0;
  }
  const TapCfg cfg = tapCfg(s);
  const uint32_t scanBits = totalBits + (uint32_t)(cfg.chainLen - 1);
  const uint32_t outOffset = (uint32_t)cfg.chainPos;
  jtagDrBegin(cfg.halfUs);
  for (uint32_t i = 0; i < scanBits; i++) {
    // First device in chain (closest to TDI): host TDI reaches it directly
    // from the first Shift-DR clock, so target input stream starts at 0.
    bool tdi = false;
    if (in && i < totalBits) {
      tdi = ((in[i >> 3] >> (i & 7u)) & 1u) != 0;
    }
    bool tdo = false;
    const bool last = (i == (scanBits - 1));
    jtagClock(cfg.halfUs, last, tdi, tdo);
    if (out && i >= outOffset) {
      const uint32_t targetBit = i - outOffset;
      if (targetBit < totalBits && targetBit >= outSkipBits) {
        const uint32_t ob = targetBit - outSkipBits;
        if (tdo) out[ob >> 3] |= (uint8_t)(1u << (ob & 7u));
      }
    }
  }
  jtagDrEnd(cfg.halfUs, true);
}

void jtagDrStream(Session& s, const uint8_t* in, uint32_t totalBits,
                  uint8_t* out, uint32_t outSkipBits) {
  if (totalBits == 0) return;
  if (out && totalBits > outSkipBits) {
    const uint32_t outBytes = (totalBits - outSkipBits + 7u) >> 3;
    for (uint32_t b = 0; b < outBytes; b++) out[b] = 0;
  }
  const TapCfg cfg = tapCfg(s);
  const uint32_t scanBits =
      totalBits + (uint32_t)(cfg.chainLen - 1);
  jtagDrBegin(cfg.halfUs);
  for (uint32_t i = 0; i < scanBits; i++) {
    const bool inTargetWindow = (i >= cfg.chainPos) &&
                                ((i - cfg.chainPos) < totalBits);
    const uint32_t targetBit = inTargetWindow ? (i - cfg.chainPos) : 0;
    bool tdi = false;
    if (in && inTargetWindow) {
      tdi = ((in[targetBit >> 3] >> (targetBit & 7u)) & 1u) != 0;
    }
    bool tdo = false;
    const bool last = (i == (scanBits - 1));
    jtagClock(cfg.halfUs, last, tdi, tdo);
    if (out && inTargetWindow && targetBit >= outSkipBits) {
      const uint32_t ob = targetBit - outSkipBits;
      if (tdo) out[ob >> 3] |= (uint8_t)(1u << (ob & 7u));
    }
  }
  jtagDrEnd(cfg.halfUs, true);
}

uint32_t jtagReadIdcode(Session& s) {
  jtagTapReset(s);
  const TapCfg cfg = tapCfg(s);
  const uint32_t totalBits = (uint32_t)cfg.chainLen * 32u;
  const uint32_t targetOffset = (uint32_t)cfg.chainPos * 32u;
  uint32_t idcode = 0;
  jtagDrBegin(cfg.halfUs);
  for (uint32_t i = 0; i < totalBits; i++) {
    bool tdo = false;
    jtagClock(cfg.halfUs, i == (totalBits - 1), false, tdo);
    if (i >= targetOffset) {
      const uint32_t rel = i - targetOffset;
      if (rel < 32u && tdo) idcode |= ((uint32_t)1u << rel);
    }
  }
  jtagDrEnd(cfg.halfUs, true);
  return idcode;
}

bool jtagIdcodeIsAtmel(uint32_t idcode) {
  // IEEE 1149.1: bit0=1, Atmel manufacturer ID 0x01F in bits [11:1].
  if ((idcode & 1u) == 0) return false;
  if (idcode == 0xFFFFFFFFu || idcode == 0x00000000u) return false;
  return ((idcode >> 1) & 0x7FFu) == 0x01Fu;
}
