/*
  jtag_tap.cpp
  part of ATmegaProg

  Independent compact HAL bit-bang implementation of the IEEE 1149.1 TAP
  scan primitives. Pin mapping comes from the selected frontend
  (JTAG_PIN_TCK/TMS/TDI/TDO/GND/VCC).
*/

#include "../config.h"

#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "jtag_tap.h"

namespace {

// 2 us half period -> 4 us TCK period (~250 kHz nominal). Conservative for
// classic AVR JTAG (datasheet requires TCK <= 1/4 target clock) and XMEGA.
const uint8_t kJtagHalfUs = 2;

// One TCK cycle with TCK idling low. TMS/TDI are set before the rising edge;
// TDO is sampled at the rising edge. On AVR/XMEGA TDO changes on the falling
// edge, so sampling at the rising edge observes the bit driven after the
// previous falling edge (correct for Capture/Shift-DR/IR streaming).
void jtagClock(bool tms, bool tdi, bool& tdo) {
  zifWrite(JTAG_PIN_TMS, tms);
  zifWrite(JTAG_PIN_TDI, tdi);
  halDelayUs(kJtagHalfUs);
  zifWrite(JTAG_PIN_TCK, true);
  tdo = zifRead(JTAG_PIN_TDO);
  halDelayUs(kJtagHalfUs);
  zifWrite(JTAG_PIN_TCK, false);
}

void jtagClockDummy(bool tms, bool tdi) {
  bool dummy = false;
  jtagClock(tms, tdi, dummy);
}

void jtagDrBegin() {
  // Idle -> Select-DR-Scan -> Capture-DR -> Shift-DR.
  jtagClockDummy(true, false);
  jtagClockDummy(false, false);
  jtagClockDummy(false, false);
}

void jtagDrEnd() {
  // Last shift bit already moved Shift-DR -> Exit1-DR with TMS high.
  // Exit1-DR -> Update-DR -> Run-Test/Idle.
  jtagClockDummy(true, false);
  jtagClockDummy(false, false);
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

void jtagTapReset() {
  // Five TMS-high clocks guarantee Test-Logic-Reset from any state; one
  // additional clock with TMS low enters Run-Test/Idle.
  for (uint8_t i = 0; i < 5; i++) jtagClockDummy(true, true);
  jtagClockDummy(false, true);
}

void jtagIrScan(uint8_t ir) {
  // Idle -> Select-DR -> Select-IR -> Capture-IR -> Shift-IR.
  jtagClockDummy(true, false);
  jtagClockDummy(true, false);
  jtagClockDummy(false, false);
  jtagClockDummy(false, false);
  for (uint8_t i = 0; i < 4; i++) {
    // Last bit is shifted with TMS high to enter Exit1-IR.
    jtagClockDummy(i == 3, ((ir >> i) & 1) != 0);
  }
  jtagClockDummy(true, false);   // Update-IR
  jtagClockDummy(false, false);  // Run-Test/Idle
}

void jtagDrScan(uint32_t in, uint8_t bits, uint32_t* out) {
  uint32_t result = 0;
  if (bits == 0) {
    if (out) *out = 0;
    return;
  }
  if (bits > 32) bits = 32;
  jtagDrBegin();
  for (uint8_t i = 0; i < bits; i++) {
    bool tdo = false;
    // The last bit is shifted with TMS high to enter Exit1-DR.
    jtagClock(i == (uint8_t)(bits - 1), ((in >> i) & 1) != 0, tdo);
    if (tdo) result |= ((uint32_t)1u << i);
  }
  jtagDrEnd();
  if (out) *out = result;
}

void jtagDrStream(const uint8_t* in, uint32_t totalBits,
                  uint8_t* out, uint32_t outSkipBits) {
  if (totalBits == 0) return;
  if (out && totalBits > outSkipBits) {
    const uint32_t outBytes = (totalBits - outSkipBits + 7u) >> 3;
    for (uint32_t b = 0; b < outBytes; b++) out[b] = 0;
  }
  jtagDrBegin();
  uint32_t outBit = 0;
  for (uint32_t i = 0; i < totalBits; i++) {
    bool tdi = false;
    if (in) tdi = ((in[i >> 3] >> (i & 7)) & 1) != 0;
    bool tdo = false;
    const bool last = (i == totalBits - 1);
    jtagClock(last, tdi, tdo);
    if (i >= outSkipBits && out) {
      const uint32_t ob = outBit++;
      if (tdo) out[ob >> 3] |= (uint8_t)(1u << (ob & 7));
    }
  }
  jtagDrEnd();
}

uint32_t jtagReadIdcode() {
  jtagTapReset();
  uint32_t idcode = 0;
  jtagDrScan(0, 32, &idcode);
  return idcode;
}

bool jtagIdcodeIsAtmel(uint32_t idcode) {
  // IEEE 1149.1: bit0=1, Atmel manufacturer ID 0x01F in bits [11:1].
  if ((idcode & 1u) == 0) return false;
  if (idcode == 0xFFFFFFFFu || idcode == 0x00000000u) return false;
  return ((idcode >> 1) & 0x7FFu) == 0x01Fu;
}
