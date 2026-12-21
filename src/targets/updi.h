/*
  updi.h
  part of ATmegaProg-fixture

  Bit-banged single-wire half-duplex UPDI physical/Data Link layer on the
  frontend XPROG DATA logical pin (shield ZIF adapter pin 3; bare D42). VCC
  is never driven: the target must be powered externally (5 V or 3.3 V).
  Framing is UPDI 8E2 (start 0, 8 data LSB-first, even parity, 2 stop bits),
  open-drain host signalling (drive low for 0, release/pull-up for 1), SYNCH
  0x55 before each instruction, ACK 0x40, BREAK >= 12 low bit times.
  Protocol facts: Microchip UPDI documentation (tinyAVR 2 family DS section
  31.3) and avrdude serialupdi/updi_link.c; independent HAL implementation.
*/

#pragma once

#include <stdint.h>

struct Session;

// Default nominal bit time: 10 us (~100 kbaud), comfortably inside the UPDI
// auto-baud range; each byte is 12 bit times (120 us). Runtime-selectable via
// Session::xprogUpdiBitUs (XPRG_PARAM_UPDI_BIT_US, 4..100 us). Shared as the
// default with fake UPDI tests.
const uint8_t kUpdiBitUs = 10;

// Safe pin setup/release for UPDI sessions: GND low, VCC/CLK/RESET inputs
// (never driven), DATA released high with pull-up.
void updiPinsEnter();
void updiPinsLeave();

// BREAK pulse(s): single initial BREAK (16 low bit times at the configured
// bit time) and the fixed 300-baud style double BREAK with a 100 ms gap used
// for link recovery.
void updiSendBreak(Session& s);
void updiSendDoubleBreak();

// Session init: STCS CTRLB=CCDETDIS, STCS CTRLA=IBDLY, LDCS STATUSA != 0;
// on error/zero falls back to double BREAK + re-init once.
uint8_t updiLinkInit(Session& s);
// Release the HV-UPDI frontend path if a 12 V activation pulse was used this
// session (called on LEAVE and failure cleanup; no pin activity otherwise).
void updiReleaseHv(Session& s);

// Raw 8E2 UART byte TX/RX on the single-wire DATA line (open-drain TX) at
// Session::xprogUpdiBitUs.
void updiSendByte(Session& s, uint8_t b);
uint8_t updiReceiveByte(Session& s, uint8_t& out);

uint8_t updiLdcs(Session& s, uint8_t reg, uint8_t& value);
void updiStcs(Session& s, uint8_t reg, uint8_t value);

// Write an 8-byte key ("NVMProg ", "NVMErase" or "NVMUs&te"), LSB-first.
uint8_t updiWriteKey(Session& s, const uint8_t key[8]);
// Read the 32-byte System Information Block (KEY|SIB|32 bytes).
uint8_t updiReadSib(Session& s, uint8_t out[32]);

// UPDI Data Link instructions (16-bit datalink for NVM v0, 24-bit otherwise).
uint8_t updiLd(Session& s, uint32_t address, uint8_t& value);
uint8_t updiSt(Session& s, uint32_t address, uint8_t value);
uint8_t updiStPtr(Session& s, uint32_t address);
void updiRepeat(Session& s, uint16_t count);

uint8_t updiReadData(Session& s, uint32_t address, uint8_t* out,
                     uint16_t len);
uint8_t updiWriteData(Session& s, uint32_t address, const uint8_t* data,
                      uint16_t len);
uint8_t updiWriteDataWords(Session& s, uint32_t address,
                           const uint8_t* data, uint16_t len);
