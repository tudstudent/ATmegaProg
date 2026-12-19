/*
  ATmegaProg-fixture frontend dispatcher

  The protocol/engine code talks to a frontend for all pin-level access.
  Select the frontend at compile time in config.h (or via -DATMEGAPROG_FRONTEND=...).
*/

#pragma once

#include "config.h"
#include <Arduino.h>
#include <SPI.h>

#define BAUDRATE   ATMEGAPROG_BAUDRATE
#define SPI_CLOCK  ATMEGAPROG_SPI_CLOCK

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "frontend_shield.h"
#elif ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
#include "frontend_bare.h"
#else
#error "No frontend selected"
#endif

#include "zif_io.h"
