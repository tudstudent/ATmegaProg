/*
  isp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP low-level helpers, moved from stk500v2.h and extended with
  ScratchMonkey-parity transaction selection, extended address load and
  bounded polling. Compiled on both frontends (shield ZIF40/IDC06 or bare
  direct D50-D53 IDC06-style header).
*/

#include "../config.h"


#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "bitbang_spi.h"
#include "isp.h"

uint32_t ispSckClockHz(const Session& s) {
  const uint16_t v = s.PARAM_SCK_DURATION_VAL;
  if (s.sckDurationStk600) {
    // AVR079 11.6 PARAM2_SCK_DURATION: SCK period = (v + 1) / 8 us.
    return 8000000UL / ((uint32_t)v + 1UL);
  }
  // AVR068 5.7.10 PARAM_SCK_DURATION (STK500, T_STK500 = 1/7.3728 MHz).
  switch (v) {
    case 0: return 1843200UL;
    case 1: return 460800UL;
    case 2: return 115200UL;
    case 3: return 57600UL;
    default: return 7372800UL / (24UL * (uint32_t)v + 20UL);
  }
}

uint32_t ispSckHardwareClockHz(uint32_t requestedHz) {
  // ATmega2560 SPI prescalers (SPI2X + SPR1:0): F_CPU/2, /4, /8, /16, /32,
  // /64, /128 = 8 MHz, 4 MHz, 2 MHz, 1 MHz, 500 kHz, 250 kHz, 125 kHz.
  static const uint32_t kHardwareClocks[] = {
      8000000UL, 4000000UL, 2000000UL, 1000000UL,
      500000UL, 250000UL, 125000UL};
  for (uint8_t i = 0; i < sizeof(kHardwareClocks) / sizeof(kHardwareClocks[0]);
       i++) {
    if (kHardwareClocks[i] <= requestedHz) return kHardwareClocks[i];
  }
  return 0;  // requested SCK below 125 kHz hardware minimum -> software SPI
}

uint16_t ispSckSoftwareQuarterUs(uint32_t requestedHz) {
  if (requestedHz == 0) return 1;
  // ceil(1e6 / (4 * requestedHz)) = ceil(250000 / requestedHz) us; a bit has
  // four quarter phases, so actual SCK <= requestedHz.
  uint32_t q = (250000UL + requestedHz - 1UL) / requestedHz;
  if (q == 0) q = 1;
  return (uint16_t)q;
}

void resetTarget(Session& s, bool val) {
  if (s.PARAM_RESET_POLARITY_VAL) val = !val;
  if (s.targetISP == IDC06)
    zifWrite(IDC06_PIN_RESET, val);
  else
    zifWrite(s.ZIF40_PIN_RESET, val);
}

namespace {

void ispSpiPins(const Session& s, uint8_t& mosi, uint8_t& miso, uint8_t& sck) {
  if (s.targetISP == IDC06) {
    mosi = IDC06_PIN_MOSI;
    miso = IDC06_PIN_MISO;
    sck = IDC06_PIN_SCK;
  } else {
    mosi = s.ZIF40_PIN_MOSI;
    miso = s.ZIF40_PIN_MISO;
    sck = s.ZIF40_PIN_SCK;
  }
}

// ScratchMonkey SMoHWIF_ISP::Transfer software path: SPI mode 0, MSB first,
// four quarter-cycle delays per bit (MOSI setup, SCK high, MISO sample,
// SCK low). Normal low-speed SCK uses Session::ispSckQuarterUs; limp retries
// use Session::ispLimpQuarterUs (starts >= normal, doubles per retry).
uint8_t ispSoftwareSpiTransfer(Session& s, uint8_t out) {
  uint8_t mosi, miso, sck;
  ispSpiPins(s, mosi, miso, sck);
  uint16_t quarter = s.ispLimpStep ? s.ispLimpQuarterUs : s.ispSckQuarterUs;
  if (quarter == 0) quarter = 1;
  uint8_t in = 0;
  for (uint8_t i = 0; i < 8; i++) {
    zifWrite(mosi, (out & 0x80) != 0);
    out = (uint8_t)(out << 1);
    halDelayUs(quarter);
    zifWrite(sck, true);
    halDelayUs(quarter);
    in = (uint8_t)((in << 1) | (zifRead(miso) ? 1 : 0));
    halDelayUs(quarter);
    zifWrite(sck, false);
    halDelayUs(quarter);
  }
  return in;
}

}  // namespace

void ispEnterSoftwareSpi(Session& s) {
  uint8_t mosi, miso, sck;
  ispSpiPins(s, mosi, miso, sck);
  if (s.targetISP == IDC06) {
    if (!s.ispSckSoft && s.ispLimpStep == 0) {
      halSpiEnd();        // release hardware SPI pins before GPIO bit-bang
    }
  } else {
    virtualSpi().end();   // release virtualSPI pin modes before GPIO bit-bang
  }
  s.ispLimpStep = 1;      // pre-slowdown step; first retry uses step 2
  s.ispSckSoft = false;   // active path is now the limp software path
  uint16_t base = s.ispSckQuarterUs;
  if (base < 4) base = 4; // hardware/high-rate limp starts at the legacy 4 us
  s.ispLimpQuarterUs = base;
  zifMode(miso, HAL_INPUT);
  zifMode(sck, HAL_OUTPUT);
  zifMode(mosi, HAL_OUTPUT);
  zifWrite(sck, false);
  zifWrite(mosi, false);
}

bool ispSlowdownSoftwareSpi(Session& s) {
  s.ispLimpStep++;
  if (s.ispLimpStep >= 8) return false;
  if (s.ispLimpStep > 2) {
    const uint32_t doubled = (uint32_t)s.ispLimpQuarterUs * 2UL;
    s.ispLimpQuarterUs = doubled > 65535UL ? 65535U : (uint16_t)doubled;
  }
  return true;
}

void ispApplySckLive(Session& s) {
  if (s.progMode != STK_PROGMODE_ISP) return;
  uint8_t mosi, miso, sck;
  ispSpiPins(s, mosi, miso, sck);
  const uint32_t requested = ispSckClockHz(s);
  const uint32_t hw = ispSckHardwareClockHz(requested);
  const uint16_t quarter = ispSckSoftwareQuarterUs(requested);
  s.ispSckQuarterUs = quarter;
  s.ispLimpQuarterUs = 0;

  if (s.targetISP == IDC06) {
    if (hw != 0) {
      // Hardware-capable rate: use the ATmega2560 divider <= requested.
      if (s.ispSckSoft || s.ispLimpStep != 0) {
        halSpiBegin();
        halSpiBeginTransaction(hw);
      } else {
        halSpiBeginTransaction(hw);
      }
      s.ispSckSoft = false;
      s.ispLimpStep = 0;
      zifMode(sck, HAL_OUTPUT);
      zifWrite(sck, false);
    } else {
      // Below 125 kHz: switch to/keep the GPIO software-SPI path.
      if (!s.ispSckSoft || s.ispLimpStep != 0) {
        if (!s.ispSckSoft && s.ispLimpStep == 0) halSpiEnd();
        zifMode(miso, HAL_INPUT);
        zifMode(sck, HAL_OUTPUT);
        zifMode(mosi, HAL_OUTPUT);
        zifWrite(sck, false);
        zifWrite(mosi, false);
        s.ispSckSoft = true;
      }
      s.ispLimpStep = 0;
    }
  } else {
    // ZIF40 virtual bit-banged SPI: update BitBangedSPI pulse width live.
    virtualSpi().begin(mosi, miso, sck);
    virtualSpi().beginTransaction(
        vSPISettings(requested, BITBANG_MSBFIRST, BITBANG_SPI_MODE0));
    zifWrite(sck, false);
    s.ispLimpStep = 0;
    s.ispSckSoft = false;
  }
}

void ispLimpResetPulse(Session& s) {
  uint8_t mosi, miso, sck;
  ispSpiPins(s, mosi, miso, sck);
  (void)mosi;
  (void)miso;
  resetTarget(s, false);   // RESET high/inactive
  zifWrite(sck, false);    // SCK low
  halDelayMs(50);
  resetTarget(s);          // RESET low/active (programming)
  halDelayMs(50);
}

uint8_t spi_transfer(Session& s, uint8_t b) {
  if (s.ispLimpStep != 0) return ispSoftwareSpiTransfer(s, b);
  if (s.targetISP == IDC06) {
    if (s.ispSckSoft) return ispSoftwareSpiTransfer(s, b);
    return halSpiTransfer(b);
  }
  return virtualSpi().transfer(b);
}

uint8_t spi_transaction(Session& s, const uint8_t* sendData,
                        uint8_t responseIndex) {
  uint8_t result = 0;
  for (uint8_t i = 0; i < 4; i++) {
    const uint8_t r = spi_transfer(s, sendData[i]);
    if (i == responseIndex) result = r;
  }
  return result;
}

uint8_t spi_transaction(Session& s, uint8_t a, uint8_t b, uint8_t c, uint8_t d,
                        uint8_t responseIndex) {
  const uint8_t data[4] = {a, b, c, d};
  return spi_transaction(s, data, responseIndex);
}

void ispLoadExtendedAddress(Session& s) {
  uint16_t highBits = (uint16_t)(s.STKP_address >> 16);
  if ((highBits >> 8) != (highBits & 0xFF)) {
    spi_transaction(s, 0x4D, 0x00, (uint8_t)(highBits & 0x7F), 0x00);
    highBits = (uint16_t)(0x80 | (highBits & 0x7F));
    highBits |= (uint16_t)(highBits << 8);
    s.STKP_address = (s.STKP_address & 0xFFFF) | ((uint32_t)highBits << 16);
  }
}

bool ispPollReady(Session& s, uint16_t timeoutMs) {
  const uint32_t start = halMillis();
  for (;;) {
    if (spi_transaction(s, 0xF0, 0x00, 0x00, 0x00) != 0) return true;
    if ((uint32_t)(halMillis() - start) >= timeoutMs) return false;
    halDelayUs(10);
  }
}

bool ispPollValue(Session& s, uint8_t cmd3, uint32_t address, uint8_t pollVal) {
  const uint16_t timeoutMs = s.STKP_timeout ? s.STKP_timeout : 200;
  const uint32_t start = halMillis();
  for (;;) {
    const uint8_t v = spi_transaction(
        s, cmd3, (uint8_t)((address >> 8) & 0xFF),
        (uint8_t)(address & 0xFF), 0x00);
    if (v != pollVal) return true;
    if ((uint32_t)(halMillis() - start) >= timeoutMs) return false;
    halDelayUs(10);
  }
}
