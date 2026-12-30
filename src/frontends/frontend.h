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

/*
  Optional atomic HVPP control fast path. ctrlPins[7] is ordered
  {BS2, BS1, XA0, XA1, PAGEL, OE, WR}; pattern is the control-stack byte
  (bit0 BS2, bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1, bit7 PAGEL,
  levels not inverted). Returns true when the frontend applied all seven
  control pins in one port write; false -> caller uses the ordered per-pin
  fallback (non-strobe fields first, then strobes).
*/
bool frontendFastControlWrite(const uint8_t ctrlPins[7], uint8_t pattern);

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

/*
  STK600 PARAM_DISCHARGEDELAY (0xA4, ms) switched 510 ohm reset line
  discharge sink. on=true turns on the external NPN/MOSFET switch that
  connects the target RESET/TPI RESET line to GND through 510 ohm;
  on=false releases it (control pin input low -> switch off). The shield
  uses D17/PH0 and bare uses D17/PH0 (both otherwise free; see wiring doc).
  frontendInit() leaves the control pin input/low at reset.
*/
#define DISCHARGE_PIN 17
#define DISCHARGE_PORT HAL_PORTH
#define DISCHARGE_MASK 0x01
void frontendDischarge(bool on);

/*
  Target VCC sense in volts x10. Shield: VTG_PIN (A0) ADC, raw/20 exactly
  like uiShowVTarget(). Bare has no analog sensing circuit: returns the
  host-configured PARAM_VTARGET value (documented firmware emulation).
*/
uint8_t frontendReadVTarget(uint8_t configuredX10);

/*
  AVR068/STK500 programmable oscillator (PARAM_OSC_PSCALE 0x96 /
  PARAM_OSC_CMATCH 0x97). pscale is masked & 0x07; effective 0 stops and
  releases the clock-out pin, nonzero enables/updates the square wave on the
  frontend clock-out pin (D13/PB7: shield logical ZIF47, bare logical 47) for
  user wiring to the target XTAL1/CLKI. With fsys = 16 MHz:
      f_out = F_CPU / (effective_prescaler * (cmatch + 1) * 2)
  The clock stays off at boot until a host SET or the shield UI manual
  xtalSetup() toggle. PB7 uses the Timer1 OC1C hardware toggle on both
  frontends; arbitrary shield ZIF pins requested through xtalSetup() use the
  Timer2 CTC ISR fallback.
*/
void frontendClockOutSet(uint8_t pscale, uint16_t cmatch);

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "frontend_shield.h"
#elif ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
#include "frontend_bare.h"
#else
#error "No frontend selected"
#endif
