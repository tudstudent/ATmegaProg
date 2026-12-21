/*
  pdi.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bit-banged PDI physical layer (protocol facts from LUFA XPROGTarget.c,
  MIT (c) Dean Camera, and the XMEGA PDI/AN127 documentation; implementation
  is an independent HAL bit-bang):
    frame: start 0, 8 data bits LSB-first, even parity, two stop bits high;
    clock idle low, data changes on falling edge and is sampled on rising
    edge; half-bit delay defaults to 1 us (~500 kHz nominal, well above
    PDI's 10 kHz minimum) and is runtime-selectable via
    XPRG_PARAM_PDI_BIT_US. DATA is half-duplex; VCC logical pin 1 is never
    driven.
  Compiled on both frontends (shield XPROG adapter pins or bare
  D41/D42 with external 3.3 V XMEGA supply and level-safe adapter).
*/

#include "../config.h"


#include "../V2commands.h"
#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "pdi.h"

namespace {

const uint16_t kPdiStartScanSlots = 256;
const uint8_t kPdiEnableIdleClocks = 24;  // two 12-bit IDLE frames
const uint16_t kPdiEnableLowUs = 100;
const uint16_t kPdiEnableHighUs = 20;

// One transmitted bit: change DATA while CLK is low, half-bit setup delay,
// rising CLK edge, half-bit high time, falling CLK edge.
void pdiTxBit(Session& s, bool bit) {
  zifWrite(XPROG_PIN_DATA, bit);
  halDelayUs(s.xprogPdiBitUs);
  zifWrite(XPROG_PIN_CLK, true);
  halDelayUs(s.xprogPdiBitUs);
  zifWrite(XPROG_PIN_CLK, false);
}

// One received bit: rising CLK edge, half-bit delay, sample DATA, falling
// CLK edge, half-bit low time.
bool pdiRxBit(Session& s) {
  zifWrite(XPROG_PIN_CLK, true);
  halDelayUs(s.xprogPdiBitUs);
  const bool bit = zifRead(XPROG_PIN_DATA);
  zifWrite(XPROG_PIN_CLK, false);
  halDelayUs(s.xprogPdiBitUs);
  return bit;
}

}  // namespace

void pdiEnablePhysical(Session& s) {
  // Never drive the XMEGA VCC pin (5 V shield output would damage a 3.3 V
  // target); make sure it is high-impedance even after a TPI session.
  zifMode(XPROG_PIN_VCC, HAL_INPUT);
  if (s.xprogPdiUsart) {
    // Optional hardware-USART fast path: USART3 TXD3/RXD3/XCK3 pins carry
    // PDI_DATA/PDI_CLK; keep all XPROG header pins released to inputs.
    zifMode(XPROG_PIN_CLK, HAL_INPUT);
    zifMode(XPROG_PIN_DATA, HAL_INPUT);
    zifMode(XPROG_PIN_RESET, HAL_INPUT);
    zifMode(XPROG_PIN_GND, HAL_INPUT);
    halPdiUsartBegin((uint32_t)s.xprogPdiUsartBaudKhz * 1000UL);
    return;
  }

  // Shared ground; CLK idle high during the DATA-low /RESET-disable phase.
  zifMode(XPROG_PIN_GND, HAL_OUTPUT);
  zifWrite(XPROG_PIN_GND, false);
  zifMode(XPROG_PIN_DATA, HAL_OUTPUT);
  zifMode(XPROG_PIN_CLK, HAL_OUTPUT);
  // DATA high before raising CLK avoids a spurious clock edge with DATA low
  // (which would look like a start bit); then CLK high + DATA low 100 us.
  zifWrite(XPROG_PIN_DATA, true);
  zifWrite(XPROG_PIN_CLK, true);
  zifWrite(XPROG_PIN_DATA, false);
  halDelayUs(kPdiEnableLowUs);
  zifWrite(XPROG_PIN_DATA, true);
  halDelayUs(kPdiEnableHighUs);

  // Clock idle low, then two IDLE frames (24 clocks with DATA high) to
  // complete PDI physical enable (>= 16 clocks required).
  zifWrite(XPROG_PIN_CLK, false);
  for (uint8_t i = 0; i < kPdiEnableIdleClocks; i++) pdiTxBit(s, true);
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);  // RX mode
}

void pdiDisablePins(Session& s) {
  if (s.xprogPdiUsart) {
    halPdiUsartEnd();
    zifMode(XPROG_PIN_DATA, HAL_INPUT);
    zifMode(XPROG_PIN_CLK, HAL_INPUT);
    zifMode(XPROG_PIN_VCC, HAL_INPUT);
    zifMode(XPROG_PIN_RESET, HAL_INPUT);
    zifMode(XPROG_PIN_GND, HAL_INPUT);
    return;
  }
  zifMode(XPROG_PIN_DATA, HAL_INPUT);
  zifMode(XPROG_PIN_CLK, HAL_INPUT);
  zifMode(XPROG_PIN_VCC, HAL_INPUT);
  // GND (logical pin 40) is a shared reference and stays driven low.
}

void pdiSendByte(Session& s, uint8_t b) {
  if (s.xprogPdiUsart) {
    halPdiUsartSendByte(b);
    return;
  }
  zifMode(XPROG_PIN_DATA, HAL_OUTPUT);
  zifWrite(XPROG_PIN_DATA, true);
  // At least one IDLE high bit before every frame: guarantees the RX->TX
  // turnaround guard and is harmless between back-to-back TX frames.
  pdiTxBit(s, true);
  pdiTxBit(s, false);  // start bit
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = ((b >> i) & 1) != 0;
    pdiTxBit(s, bit);
    if (bit) parity ^= 1;
  }
  pdiTxBit(s, parity != 0);
  pdiTxBit(s, true);  // stop 1
  pdiTxBit(s, true);  // stop 2
  // DATA remains output high until pdiReceiveByte switches to RX.
}

uint8_t pdiReceiveByte(Session& s, uint8_t& out) {
  if (s.xprogPdiUsart) {
    const uint8_t st = halPdiUsartRecvByte(out);
    if (st == 0) return XPRG_ERR_OK;
    return st == 2 ? XPRG_ERR_FAILED : XPRG_ERR_TIMEOUT;
  }
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);
  halDelayUs(s.xprogPdiBitUs);
  uint16_t slot = 0;
  for (; slot < kPdiStartScanSlots; slot++) {
    if (!pdiRxBit(s)) break;  // low start bit after guard/idle high bits
  }
  if (slot >= kPdiStartScanSlots) return XPRG_ERR_TIMEOUT;

  uint8_t data = 0;
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = pdiRxBit(s);
    if (bit) {
      data |= (uint8_t)(1u << i);
      parity ^= 1;
    }
  }
  const bool parityBit = pdiRxBit(s);
  const bool stop1 = pdiRxBit(s);
  const bool stop2 = pdiRxBit(s);
  if (parityBit != (parity != 0) || !stop1 || !stop2) {
    return XPRG_ERR_FAILED;
  }
  out = data;
  return XPRG_ERR_OK;
}
