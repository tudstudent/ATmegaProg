/*
  frontend.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Frontend dispatcher and common frontend API. The protocol/target code
  talks to a frontend for all pin-level access; the frontend is selected at
  compile time in config.h (or via -DATMEGAPROG_FRONTEND=...).
*/

#pragma once

#include "../config.h"
#include "../hal/hal.h"

/* Capability description of the selected frontend (compile-time constant). */
struct FrontendCaps {
  bool hasIsp;
  bool hasHvsp;
  bool hasHvpp;
  bool hasZif;
  bool hasIdc06;
  bool drivesVcc;
  bool hasHvFaultSense;
  bool hasUi;
  bool hasClockOut;
};
extern const FrontendCaps g_frontendCaps;

/* Logical-pin access (mapping provided by the selected frontend). */
void zifMode(uint8_t pinIdx, uint8_t mode);
void zifWrite(uint8_t pinIdx, bool state);
bool zifRead(uint8_t pinIdx);

/* Frontend hooks (reset / high-voltage sequencing). */
void frontendInit();
void frontendResetLow(uint8_t resetPin, bool active);
void frontendHvOn(uint8_t hvppPin);
void frontendHvOff();
bool frontendHvFault();
void frontendDisconnect();

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "frontend_shield.h"
#elif ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
#include "frontend_bare.h"
#else
#error "No frontend selected"
#endif
