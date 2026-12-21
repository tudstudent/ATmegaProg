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
  bool hasVccSwitch;   // optional dedicated external target-VCC load switch
  bool hasHvFaultSense;
  bool hasUi;
  bool hasClockOut;
  bool hasTpi;
  bool hasPdi;
  bool hasUpdi;
  bool hasJtag;
  bool hasDebugWire;
};
extern const FrontendCaps g_frontendCaps;

/* Logical-pin access (mapping provided by the selected frontend). */
void zifMode(uint8_t pinIdx, uint8_t mode);
void zifWrite(uint8_t pinIdx, bool state);
bool zifRead(uint8_t pinIdx);

/*
  Optional atomic 8-bit data-bus fast path (frontend-specific). dataPins is
  Session::HVPP.DATA[0..7]. Hooks return true when the frontend handled the
  whole bus in one port operation; false -> caller falls back to per-pin
  zifMode/zifWrite/zifRead loops.
*/
bool frontendFastDataMode(const uint8_t dataPins[8], uint8_t mode);
bool frontendFastDataWrite(const uint8_t dataPins[8], uint8_t value);
bool frontendFastDataRead(const uint8_t dataPins[8], uint8_t& value);

/* Frontend hooks (reset / high-voltage sequencing). */
void frontendInit();
void frontendResetLow(uint8_t resetPin, bool active);
void frontendHvOn(uint8_t hvppPin);
void frontendHvOff();
bool frontendHvFault();
/*
  UPDI 12 V high-voltage activation pulse (Microchip UPDI 12 V override):
  pulse the 12 V switch/reset-driver path wired to the target UPDI/RESET line
  for pulseUs (100..1000 us), then release/tri-state the HV output. Returns
  false if the shield VPP_CSENSE fault input trips; bare always returns true.
  Requires the external HV-UPDI protection adapter documented in
  docs/hardware/xprog_adapter.md / bare_all_protocols_wiring.md.
*/
bool frontendUpdiHvPulse(uint16_t pulseUs);
/* Release the shared HV-UPDI pulse path to high-Z/safe state (HV off). */
void frontendUpdiHvRelease();
void frontendDisconnect();
// Optional dedicated target-VCC switch (bare ATMEGAPROG_BARE_VCC_SWITCH=1).
// No-op when the frontend has no such switch.
void frontendVccSwitch(bool on);

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "frontend_shield.h"
#elif ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
#include "frontend_bare.h"
#else
#error "No frontend selected"
#endif
