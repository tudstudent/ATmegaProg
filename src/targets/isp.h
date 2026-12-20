/*
  isp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ISP low-level helpers (reset control and 4-byte SPI transactions).
  targetISP (Session::targetISP) selects between the ZIF40 bit-banged SPI
  path (false) and the IDC06 hardware-SPI path (true).
*/

#pragma once

#include <stdint.h>

struct Session;

#define ZIF40 false
#define IDC06 true

void resetTarget(Session& s, bool val = true);
uint8_t spi_transaction(Session& s, uint8_t a, uint8_t b, uint8_t c, uint8_t d);
uint8_t spi_transaction(Session& s, uint8_t *cmd, uint16_t index);
