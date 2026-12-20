/*
  isp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP low-level helpers (reset control, 4-byte SPI transactions, extended
  address load, bounded ready/value polling). targetISP (Session::targetISP)
  selects between the ZIF40 bit-banged SPI path (false) and the IDC06
  hardware-SPI path (true). Compiled for the shield frontend only.
*/

#pragma once

#include <stdint.h>

struct Session;

#define ZIF40 false
#define IDC06 true

void resetTarget(Session& s, bool val = true);
// Send one byte over the selected ISP SPI path.
uint8_t spi_transfer(Session& s, uint8_t b);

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
