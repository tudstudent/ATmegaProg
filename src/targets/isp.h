/*
  isp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP low-level helpers (reset control, 4-byte SPI transactions, extended
  address load, bounded ready/value polling). targetISP (Session::targetISP)
  selects between the ZIF40 bit-banged SPI path (false) and the IDC06
  hardware-SPI path (true). Compiled on both frontends (bare uses IDC06 true).
*/

#pragma once

#include <stdint.h>

struct Session;

#define ZIF40 false
#define IDC06 true

// ISP SCK rate mapping (ScratchMonkey SetupHardwareSPI semantics):
//   PARAM_SCK_DURATION_VAL == 0 -> 2,000,000 Hz (16 MHz / 8)
//   PARAM_SCK_DURATION_VAL == 1 ->   500,000 Hz (16 MHz / 32)
//   anything else (default 4)   ->   125,000 Hz (16 MHz / 128)
// Nominal target clock; AVR SPISettings may quantize to the nearest divider.
uint32_t ispSckClockHz(const Session& s);

void resetTarget(Session& s, bool val = true);
// Send one byte over the active ISP SPI path: software-SPI limp mode when
// Session::ispLimpStep != 0, else IDC06 hardware SPI or ZIF40 bit-banged SPI.
uint8_t spi_transfer(Session& s, uint8_t b);

// Software-SPI limp mode (ScratchMonkey SMoHWIF_ISP):
// - ispEnterSoftwareSpi stops the normal SPI path, switches the active ISP
//   logical pins (IDC06 or ZIF40) to software SPI (MOSI/SCK output, MISO
//   input) and sets Session::ispLimpStep = 1.
// - ispSlowdownSoftwareSpi pre-increments the step and returns false once it
//   reaches 8; retries therefore run at steps 2..7 with quarter-cycle delays
//   1<<step us = 4, 8, 16, 32, 64, 128 us (bounded).
// - ispLimpResetPulse performs the ScratchMonkey retry reset sequence:
//   RESET high (inactive), SCK low, 50 ms, RESET low (active), 50 ms.
void ispEnterSoftwareSpi(Session& s);
bool ispSlowdownSoftwareSpi(Session& s);
void ispLimpResetPulse(Session& s);

// ScratchMonkey SPITransaction(sendData, responseIndex): send four bytes
// (sendData[0..3] or a,b,c,d) and return the byte received during the
// transfer at relative index responseIndex (0..3; default 3 = fourth byte).
// Out-of-range responseIndex returns 0.
uint8_t spi_transaction(Session& s, const uint8_t* sendData,
                        uint8_t responseIndex = 3);
uint8_t spi_transaction(Session& s, uint8_t a, uint8_t b, uint8_t c, uint8_t d,
                        uint8_t responseIndex = 3);

// ScratchMonkey LoadExtendedAddress(): for addresses whose high 16 bits have
// differing bytes (e.g. >128 KiB parts, word address >= 0x10000), send
// [0x4D, 0x00, highBits & 0x7F, 0x00] and normalize STKP_address high bits
// to 0x80 | (highBits & 0x7F) mirrored into both bytes. No-op for <=64K
// word addresses (highBits == 0) and already-normalized mirrored values.
void ispLoadExtendedAddress(Session& s);

// Poll 0xF0 00 00 00 until a nonzero byte is read (ready) or timeoutMs
// elapses (wrap-safe halMillis; 10 us gap between polls).
bool ispPollReady(Session& s, uint16_t timeoutMs);

// Poll cmd3 at 16-bit low address (startAddress) until the response differs
// from pollVal. Timeout is STKP_timeout ms when nonzero, else 200 ms,
// bounded with wrap-safe halMillis and a 10 us gap between polls.
bool ispPollValue(Session& s, uint8_t cmd3, uint32_t address, uint8_t pollVal);
