/*
  updi.cpp
  part of ATmegaProg-fixture

  Bit-banged UPDI physical/Data Link layer on XPROG_PIN_DATA (single-wire,
  half-duplex, open-drain: drive low for 0 and release to input pull-up for
  1). 8E2 frames, SYNCH 0x55, ACK 0x40, BREAK >= 12 low bit times, bounded
  RX timeout, parity/stop validation. Protocol facts from Microchip UPDI
  documentation and avrdude serialupdi/updi_link.c; independent HAL code.
  VCC (logical XPROG_PIN_VCC) is never driven.
*/

#include "../config.h"

#include "../V2commands.h"
#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "../programmer/session.h"
#include "updi.h"

namespace {

// UPDI instruction opcodes / flags (Microchip UPDI instruction set).
const uint8_t kUpdiLds = 0x00;
const uint8_t kUpdiSts = 0x40;
const uint8_t kUpdiLd = 0x20;
const uint8_t kUpdiSt = 0x60;
const uint8_t kUpdiLdcs = 0x80;
const uint8_t kUpdiStcs = 0xC0;
const uint8_t kUpdiRepeat = 0xA0;
const uint8_t kUpdiKey = 0xE0;

const uint8_t kUpdiPtrInc = 0x04;
const uint8_t kUpdiAddr16 = 0x04;
const uint8_t kUpdiAddr24 = 0x08;
const uint8_t kUpdiData16 = 0x01;
const uint8_t kUpdiData24 = 0x02;

const uint8_t kUpdiKeyKey = 0x00;
const uint8_t kUpdiKeySib = 0x04;
const uint8_t kUpdiKey64 = 0x00;
const uint8_t kUpdiSib32 = 0x02;

const uint8_t kUpdiPhySync = 0x55;
const uint8_t kUpdiPhyAck = 0x40;

// CS / ASI registers (LDCS/STCS).
const uint8_t kRegStatusA = 0x00;
const uint8_t kRegCtrlA = 0x02;
const uint8_t kRegCtrlB = 0x03;
const uint8_t kCtrlAIbdly = (1u << 7);
const uint8_t kCtrlBCcdetDis = (1u << 3);
const uint8_t kCtrlARsdGt6 = 0x0E;  // RSD response disable + GTVAL=6 (2 idle)
const uint8_t kCtrlAGt6 = 0x06;     // RSD off + GTVAL=6

const uint8_t kPollUs = 2;
const uint16_t kRxTimeoutUs = 5000;  // bounded response start timeout
const uint8_t kBreakBitTimes = 16;

bool addr24(const Session& s) {
  return (s.xprogUpdiFlags & XPROG_UPDI_FLAG_ADDR24) != 0;
}

void sendAddrBytes(Session& s, uint32_t addr) {
  updiSendByte(s, (uint8_t)(addr & 0xFF));
  updiSendByte(s, (uint8_t)((addr >> 8) & 0xFF));
  if (addr24(s)) updiSendByte(s, (uint8_t)((addr >> 16) & 0xFF));
}

uint8_t expectAck(Session& s) {
  uint8_t value = 0;
  const uint8_t err = updiReceiveByte(s, value);
  if (err != XPRG_ERR_OK) return err;
  return value == kUpdiPhyAck ? XPRG_ERR_OK : XPRG_ERR_FAILED;
}

void driveLow() {
  // Turn the pull-up/PORT bit low before enabling output so the open-drain
  // line never drives high.
  zifWrite(XPROG_PIN_DATA, false);
  zifMode(XPROG_PIN_DATA, HAL_OUTPUT);
}

void releaseHigh() { zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP); }

}  // namespace

void updiSendByte(Session& s, uint8_t b) {
  const uint8_t bitUs = s.xprogUpdiBitUs;
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);  // idle/release high
  uint8_t parity = 0;
  // Start bit (low).
  driveLow();
  halDelayUs(bitUs);
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = ((b >> i) & 1) != 0;
    if (bit) releaseHigh();
    else driveLow();
    if (bit) parity ^= 1;
    halDelayUs(bitUs);
  }
  // Even parity.
  if (parity != 0) releaseHigh();
  else driveLow();
  halDelayUs(bitUs);
  // Two stop bits (high/released).
  releaseHigh();
  halDelayUs(bitUs);
  releaseHigh();
  halDelayUs(bitUs);
}

uint8_t updiReceiveByte(Session& s, uint8_t& out) {
  const uint8_t bitUs = s.xprogUpdiBitUs;
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);
  uint16_t waited = 0;
  while (zifRead(XPROG_PIN_DATA)) {
    halDelayUs(kPollUs);
    waited += kPollUs;
    if (waited >= kRxTimeoutUs) return XPRG_ERR_TIMEOUT;
  }
  // Detect the low start edge within one poll step, then sample data bit 0 at
  // its centre and every following bit one bit time apart.
  halDelayUs((uint16_t)(bitUs + bitUs / 2 - kPollUs / 2));
  uint8_t data = 0;
  uint8_t parity = 0;
  for (uint8_t i = 0; i < 8; i++) {
    const bool bit = zifRead(XPROG_PIN_DATA);
    if (bit) {
      data |= (uint8_t)(1u << i);
      parity ^= 1;
    }
    if (i < 7) halDelayUs(bitUs);
  }
  halDelayUs(bitUs);
  const bool parityBit = zifRead(XPROG_PIN_DATA);
  halDelayUs(bitUs);
  const bool stop1 = zifRead(XPROG_PIN_DATA);
  halDelayUs(bitUs);
  const bool stop2 = zifRead(XPROG_PIN_DATA);
  // Leave a half-bit guard after the second stop bit before the next host TX.
  halDelayUs((uint16_t)(bitUs / 2 + 1));
  if (parityBit != (parity != 0) || !stop1 || !stop2) {
    return XPRG_ERR_FAILED;
  }
  out = data;
  return XPRG_ERR_OK;
}

void updiPinsEnter() {
  // GND is a shared reference; VCC must never be driven by the Mega.
  zifMode(XPROG_PIN_GND, HAL_OUTPUT);
  zifWrite(XPROG_PIN_GND, false);
  zifMode(XPROG_PIN_VCC, HAL_INPUT);
  zifMode(XPROG_PIN_CLK, HAL_INPUT);
  zifMode(XPROG_PIN_RESET, HAL_INPUT);
  zifWrite(XPROG_PIN_DATA, true);
  zifMode(XPROG_PIN_DATA, HAL_INPUT_PULLUP);
}

void updiPinsLeave() {
  zifMode(XPROG_PIN_DATA, HAL_INPUT);
  zifMode(XPROG_PIN_CLK, HAL_INPUT);
  zifMode(XPROG_PIN_RESET, HAL_INPUT);
  zifMode(XPROG_PIN_VCC, HAL_INPUT);
  zifMode(XPROG_PIN_GND, HAL_OUTPUT);
  zifWrite(XPROG_PIN_GND, false);
}

void updiReleaseHv(Session& s) {
  if ((s.xprogUpdiFlags & XPROG_UPDI_FLAG_12V_USED) != 0) {
    frontendUpdiHvRelease();
    s.xprogUpdiFlags &= (uint8_t)~XPROG_UPDI_FLAG_12V_USED;
  }
}

void updiSendBreak(Session& s) {
  const uint8_t bitUs = s.xprogUpdiBitUs;
  driveLow();
  halDelayUs((uint16_t)(kBreakBitTimes * bitUs));
  releaseHigh();
  halDelayUs((uint16_t)(2 * bitUs));
}

void updiSendDoubleBreak() {
  // 300-baud style BREAK frames (~40 ms low = 12 bit times at 300 baud) with
  // a 100 ms gap between them, matching avrdude's double-BREAK recovery.
  driveLow();
  halDelayMs(40);
  releaseHigh();
  halDelayMs(4);
  halDelayMs(100);
  driveLow();
  halDelayMs(40);
  releaseHigh();
  halDelayMs(4);
}

uint8_t updiLdcs(Session& s, uint8_t reg, uint8_t& value) {
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiLdcs | (reg & 0x0F)));
  return updiReceiveByte(s, value);
}

void updiStcs(Session& s, uint8_t reg, uint8_t value) {
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiStcs | (reg & 0x0F)));
  updiSendByte(s, value);
}

uint8_t updiLinkInit(Session& s) {
  updiStcs(s, kRegCtrlB, kCtrlBCcdetDis);
  updiStcs(s, kRegCtrlA, kCtrlAIbdly);
  uint8_t statA = 0;
  uint8_t err = updiLdcs(s, kRegStatusA, statA);
  if (err != XPRG_ERR_OK || statA == 0) {
    updiSendDoubleBreak();
    updiStcs(s, kRegCtrlB, kCtrlBCcdetDis);
    updiStcs(s, kRegCtrlA, kCtrlAIbdly);
    err = updiLdcs(s, kRegStatusA, statA);
    if (err != XPRG_ERR_OK) return err;
    if (statA == 0) return XPRG_ERR_FAILED;
  }
  return XPRG_ERR_OK;
}

uint8_t updiWriteKey(Session& s, const uint8_t key[8]) {
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiKey | kUpdiKeyKey | kUpdiKey64));
  // Key is shifted in LSB-first: send the 8 key bytes in reverse order.
  for (uint8_t i = 0; i < 8; i++) updiSendByte(s, key[7 - i]);
  return XPRG_ERR_OK;
}

uint8_t updiReadSib(Session& s, uint8_t out[32]) {
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiKey | kUpdiKeySib | kUpdiSib32));
  for (uint8_t i = 0; i < 32; i++) {
    uint8_t v = 0;
    const uint8_t err = updiReceiveByte(s, v);
    if (err != XPRG_ERR_OK) return err;
    out[i] = v;
  }
  return XPRG_ERR_OK;
}

uint8_t updiLd(Session& s, uint32_t address, uint8_t& value) {
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiLds | (addr24(s) ? kUpdiAddr24 : kUpdiAddr16)));
  sendAddrBytes(s, address);
  return updiReceiveByte(s, value);
}

uint8_t updiSt(Session& s, uint32_t address, uint8_t value) {
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiSts | (addr24(s) ? kUpdiAddr24 : kUpdiAddr16)));
  sendAddrBytes(s, address);
  uint8_t err = expectAck(s);
  if (err != XPRG_ERR_OK) return err;
  updiSendByte(s, value);
  return expectAck(s);
}

uint8_t updiStPtr(Session& s, uint32_t address) {
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiSt | 0x08 |
                            (addr24(s) ? kUpdiData24 : kUpdiData16)));
  sendAddrBytes(s, address);
  return expectAck(s);
}

void updiRepeat(Session& s, uint16_t count) {
  if (count == 0) return;
  if (count > 256) count = 256;
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiRepeat | 0x00));  // repeat byte counter
  updiSendByte(s, (uint8_t)(count - 1));
}

uint8_t updiReadData(Session& s, uint32_t address, uint8_t* out,
                     uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  if (len > 256) return XPRG_ERR_FAILED;
  if (len == 1) return updiLd(s, address, out[0]);
  uint8_t err = updiStPtr(s, address);
  if (err != XPRG_ERR_OK) return err;
  updiRepeat(s, len);
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiLd | kUpdiPtrInc | 0x00));  // data 8-bit
  for (uint16_t i = 0; i < len; i++) {
    err = updiReceiveByte(s, out[i]);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

uint8_t updiWriteData(Session& s, uint32_t address, const uint8_t* data,
                      uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  if (len > 256) return XPRG_ERR_FAILED;
  if (len == 1) return updiSt(s, address, data[0]);
  if (len == 2) {
    uint8_t err = updiSt(s, address, data[0]);
    if (err != XPRG_ERR_OK) return err;
    return updiSt(s, address + 1, data[1]);
  }
  uint8_t err = updiStPtr(s, address);
  if (err != XPRG_ERR_OK) return err;
  updiRepeat(s, len);
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiSt | kUpdiPtrInc | 0x00));  // data 8-bit
  updiSendByte(s, data[0]);
  err = expectAck(s);
  if (err != XPRG_ERR_OK) return err;
  for (uint16_t i = 1; i < len; i++) {
    updiSendByte(s, data[i]);
    err = expectAck(s);
    if (err != XPRG_ERR_OK) return err;
  }
  return XPRG_ERR_OK;
}

uint8_t updiWriteDataWords(Session& s, uint32_t address,
                           const uint8_t* data, uint16_t len) {
  if (len == 0) return XPRG_ERR_OK;
  if (len > 256 || (len & 1) != 0) return XPRG_ERR_FAILED;
  if (len == 2) {
    updiSendByte(s, kUpdiPhySync);
    updiSendByte(s, (uint8_t)(kUpdiSts | (addr24(s) ? kUpdiAddr24 : kUpdiAddr16) |
                              kUpdiData16));
    sendAddrBytes(s, address);
    uint8_t err = expectAck(s);
    if (err != XPRG_ERR_OK) return err;
    updiSendByte(s, data[0]);
    updiSendByte(s, data[1]);
    return expectAck(s);
  }
  uint8_t err = updiStPtr(s, address);
  if (err != XPRG_ERR_OK) return err;
  // avrdude-compatible RSD streaming: CTRLA RSD=1 (suppresses ACKs), REPEAT
  // words, ST PTR++ DATA_16 + data stream, restore CTRLA RSD=0/GTVAL=6.
  updiStcs(s, kRegCtrlA, kCtrlARsdGt6);
  updiRepeat(s, (uint16_t)(len >> 1));
  updiSendByte(s, kUpdiPhySync);
  updiSendByte(s, (uint8_t)(kUpdiSt | kUpdiPtrInc | kUpdiData16));
  for (uint16_t i = 0; i < len; i++) updiSendByte(s, data[i]);
  updiStcs(s, kRegCtrlA, kCtrlAGt6);
  return XPRG_ERR_OK;
}
