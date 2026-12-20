/*
  isp.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP low-level helpers, moved verbatim from stk500v2.h.
*/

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

uint8_t spi_transaction(Session& s, uint8_t a, uint8_t b, uint8_t c, uint8_t d) {
  if (s.targetISP == IDC06) {
    halSpiTransfer(a);
    halSpiTransfer(b);
    halSpiTransfer(c);
    return halSpiTransfer(d);
  } else {
    virtualSpi().transfer(a);
    virtualSpi().transfer(b);
    virtualSpi().transfer(c);
    return virtualSpi().transfer(d);
  }
}

uint8_t spi_transaction(Session& s, uint8_t *cmd, uint16_t index) {
  if (s.targetISP == IDC06) {
    halSpiTransfer(cmd[index++]);
    halSpiTransfer(cmd[index++]);
    halSpiTransfer(cmd[index++]);
    return halSpiTransfer(cmd[index]);
  } else {
    virtualSpi().transfer(cmd[index++]);
    virtualSpi().transfer(cmd[index++]);
    virtualSpi().transfer(cmd[index++]);
    return virtualSpi().transfer(cmd[index]);
  }
}
