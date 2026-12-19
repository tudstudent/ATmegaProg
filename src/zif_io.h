/*
  zif_io.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Shared bit-banged SPI helper. The actual zifMode()/zifWrite()/zifRead()
  pin mapping lives in the selected frontend:
    frontend_shield.h  - stock ZIF40 mapping on ports F/K/L/C/A/B
    frontend_bare.h    - direct Mega 2560 D22-D39 fixture mapping
*/

#pragma once

#include "Arduino.h"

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
    void begin(uint8_t mosi, uint8_t miso, uint8_t sck) {
      pin_mosi = mosi;
      pin_miso = miso;
      pin_sck  = sck;
      zifWrite(pin_sck, LOW);
      zifWrite(pin_mosi, LOW);
      zifMode(pin_sck, OUTPUT);
      zifMode(pin_mosi, OUTPUT);
      zifMode(pin_miso, INPUT);
    }

    void beginTransaction(vSPISettings settings) {
      pulseWidth = (500000 + settings.getClockFreq() - 1) / settings.getClockFreq();
      if (pulseWidth == 0) {
        pulseWidth = 1;
      }
    }

    void end() {
      zifMode(pin_sck, INPUT);
      zifMode(pin_mosi, INPUT);
    }

    uint8_t transfer(uint8_t b) {
      for (byte i = 0; i < 8; ++i) {
        zifWrite(pin_mosi, (b & 0x80) ? HIGH : LOW);
        zifWrite(pin_sck, HIGH);
        delayMicroseconds(pulseWidth);
        b = (b << 1) | zifRead(pin_miso);
        zifWrite(pin_sck, LOW); // slow pulse
        delayMicroseconds(pulseWidth);
      }
      return b;
    }
};
