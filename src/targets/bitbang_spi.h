/*
  bitbang_spi.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bit-banged SPI helper (formerly zif_io.h). Pin mapping is provided by the
  selected frontend (zifMode/zifWrite/zifRead) on both frontends.
*/

#pragma once

#include <stdint.h>
#include "../config.h"

/* vSPISettings ignores bit order / data mode; kept for call-site parity. */
enum {
  BITBANG_MSBFIRST = 1,
  BITBANG_SPI_MODE0 = 0
};

class vSPISettings {
  public:
    // clock is in Hz
    vSPISettings(uint32_t clock, uint8_t bitOrder, uint8_t dataMode) : clockFreq(clock) {
      (void) bitOrder;
      (void) dataMode;
    };

    uint32_t getClockFreq() const {
      return clockFreq;
    }

  private:
    uint32_t clockFreq;
};

class BitBangedSPI {
  private:
    uint8_t pin_sck;
    uint8_t pin_mosi;
    uint8_t pin_miso;
    unsigned long pulseWidth; // in microseconds

  public:
    void begin(uint8_t mosi, uint8_t miso, uint8_t sck);
    void beginTransaction(vSPISettings settings);
    void end();
    uint8_t transfer(uint8_t b);
};

/* Single static instance that used to be "static BitBangedSPI VirtualSPI". */
BitBangedSPI& virtualSpi();
