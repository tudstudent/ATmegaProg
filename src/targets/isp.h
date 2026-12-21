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

/*
  ISP SCK duration mapping: full AVR068 section 5.7.10 (STK500) and AVR079
  section 11.6 (STK600 PARAM2_SCK_DURATION) algorithms.

  AVR068 1-byte PARAM_SCK_DURATION (0...254, STK500, sysclk 7.3728 MHz):
    0 -> 1,843,200 Hz (period 4/fsys)
    1 ->   460,800 Hz (period 16/fsys)
    2 ->   115,200 Hz (period 64/fsys)
    3 ->    57,600 Hz (period 128/fsys)
    4..254 -> 7,372,800 / (24*duration + 20) Hz
  STK600 2-byte PARAM2_SCK_DURATION (0...65535):
    period = (duration + 1) / 8 us -> 8,000,000 / (duration + 1) Hz
    (AVR079 CalcSckDur: duration = ceil(16e6/(2*freq)) - 1; 1953 Hz..8 MHz
    documented range, all 16-bit values accepted and monotonic/slower).

  ispSckClockHz() returns this requested nominal frequency (an upper bound).
  ispSckHardwareClockHz() returns the largest ATmega2560 hardware SPI divider
  clock <= requested (8/4/2/1 MHz, 500/250/125 kHz) or 0 when the request is
  below the 125 kHz hardware minimum (then the GPIO software path is used).
  Software paths round the quarter/half period UP so the actual SCK is always
  <= the requested frequency (never silently faster).
*/
uint32_t ispSckClockHz(const Session& s);
uint32_t ispSckHardwareClockHz(uint32_t requestedHz);
uint16_t ispSckSoftwareQuarterUs(uint32_t requestedHz);
// Reconfigure the active ISP session's SCK path after a live PARAM_SCK_DURATION
// / PARAM2_SCK_DURATION change (hardware divider, GPIO software delay,
// virtualSPI settings, or leave limp mode; reset state stays intact).
void ispApplySckLive(Session& s);

void resetTarget(Session& s, bool val = true);
// Send one byte over the active ISP SPI path: software-SPI limp mode when
// Session::ispLimpStep != 0, else IDC06 hardware SPI or ZIF40 bit-banged SPI.
uint8_t spi_transfer(Session& s, uint8_t b);

// Software-SPI limp mode (ScratchMonkey SMoHWIF_ISP):
// - ispEnterSoftwareSpi stops the normal SPI path, switches the active ISP
//   logical pins (IDC06 or ZIF40) to software SPI (MOSI/SCK output, MISO
//   input) and sets Session::ispLimpStep = 1.
// - ispSlowdownSoftwareSpi pre-increments the step and returns false once it
//   reaches 8; retries therefore run at steps 2..7. The first retry quarter
//   delay is max(4 us, normal SCK quarter delay) and doubles per retry
//   (hardware/high-rate SCK: 4, 8, 16, 32, 64, 128 us; slow SCK never runs
//   faster than requested; delays are saturated/bounded).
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
