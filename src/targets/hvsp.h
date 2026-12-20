/*
  hvsp.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  HVSP (high voltage serial programming) low-level helpers.
*/

#pragma once

#include <stdint.h>

struct Session;

uint8_t doubleTransfer(Session& s, uint8_t d, uint8_t i);
void toggleSCI(Session& s);
