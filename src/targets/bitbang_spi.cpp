/*
  bitbang_spi.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bit-banged SPI implementation, moved verbatim from zif_io.h.
*/

#include "../config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include "../hal/hal.h"
#include "../frontends/frontend.h"
#include "bitbang_spi.h"

void BitBangedSPI::begin(uint8_t mosi, uint8_t miso, uint8_t sck) {
  pin_mosi = mosi;
  pin_miso = miso;
  pin_sck  = sck;
  zifWrite(pin_sck, false);
  zifWrite(pin_mosi, false);
  zifMode(pin_sck, HAL_OUTPUT);
  zifMode(pin_mosi, HAL_OUTPUT);
  zifMode(pin_miso, HAL_INPUT);
}

void BitBangedSPI::beginTransaction(vSPISettings settings) {
  pulseWidth = (500000 + settings.getClockFreq() - 1) / settings.getClockFreq();
  if (pulseWidth == 0) {
    pulseWidth = 1;
  }
}

void BitBangedSPI::end() {
  zifMode(pin_sck, HAL_INPUT);
  zifMode(pin_mosi, HAL_INPUT);
}

uint8_t BitBangedSPI::transfer(uint8_t b) {
  for (uint8_t i = 0; i < 8; ++i) {
    zifWrite(pin_mosi, (b & 0x80) ? true : false);
    zifWrite(pin_sck, true);
    halDelayUs((uint16_t)pulseWidth);
    b = (b << 1) | (zifRead(pin_miso) ? 1 : 0);
    zifWrite(pin_sck, false); // slow pulse
    halDelayUs((uint16_t)pulseWidth);
  }
  return b;
}

static BitBangedSPI g_virtualSpi;

BitBangedSPI& virtualSpi() {
  return g_virtualSpi;
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
