/*
  isp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP low-level helpers, moved from stk500v2.h and extended with
  ScratchMonkey-parity transaction selection, extended address load and
  bounded polling. Compiled for the shield frontend only.
*/

#include "../config.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

#include "../hal/hal.h"
#include "../programmer/session.h"
#include "../frontends/frontend.h"
#include "bitbang_spi.h"
#include "isp.h"

void resetTarget(Session& s, bool val) {
  if (s.PARAM_RESET_POLARITY_VAL) val = !val;
  if (s.targetISP == IDC06)
    zifWrite(IDC06_PIN_RESET, val);
  else
    zifWrite(s.ZIF40_PIN_RESET, val);
}

uint8_t spi_transfer(Session& s, uint8_t b) {
  if (s.targetISP == IDC06) return halSpiTransfer(b);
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

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
