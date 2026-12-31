/*
  frontend_bare.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bare Mega 2560 direct-wired frontend: capability descriptor and frontend
  hooks (reset-low sink D40/PG1, 12 V switch D39/PG2, non-overlapping dead
  time, AVR068/STK500 clock output on D13/PB7 via Timer1 OC1C). All protocol
  engines (ISP, HVPP, HVSP, TPI, PDI/XPROG) are compiled and dispatched;
  target VCC is always external and never driven by the Mega. Uses HAL only.
*/

#include "../config.h"
#include "../hal/hal.h"
#include "frontend.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

const FrontendCaps g_frontendCaps = {
  true,   // hasIsp          direct D50-D53 header via IDC06 hardware SPI path
  true,   // hasHvsp         bare profile 12 (8-pin) or 13 (14-pin), external VCC
  true,   // hasHvpp         target-independent fixed-signal HVPP fixture D22-D40
  false,  // hasZif          no ZIF socket / no package power switching
  true,   // hasIdc06        direct D50-D53 ISP header uses IDC06 path
  false,  // drivesVcc       external supply provides target VDD; VCC logical 19 is no-op
  (ATMEGAPROG_BARE_VCC_SWITCH != 0),  // hasVccSwitch optional D3/PE5 load switch
  false,  // hasHvFaultSense no VPP_CSENSE divider on bare fixture
  false,  // hasUi
  true,   // hasClockOut    D13/PB7 OC1C hardware clock output via STK500 OSC params
  true,   // hasTpi          XPROG header D41/D42/D43, external VCC
  true,   // hasPdi          XPROG header D41/D42, external 3.3 V + level shift
  true,   // hasUpdi         XPROG header DATA D42 only, external target VCC
  true,   // hasJtag         direct header D4/D5/D6/D7 = TCK/TMS/TDI/TDO, external VCC
  true    // hasDebugWire    dedicated D2/PE4 pin, external pull-up/VCC
};

// Release all extended protocol pins (D41-D53 and A8/A9) to inputs low,
// preserving unrelated bits and the D39/D40 reset-driver state. PORTL bits
// 0..7 are all extended pins (D42..D49).
static void releaseExtendedPins() {
  const uint8_t pg0 = (uint8_t)(1u << BARE_BIT_PG0);
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) & ~pg0);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~pg0);

  halDdrSet(HAL_PORTL, 0x00);
  halPortSet(HAL_PORTL, 0x00);

  const uint8_t pkMask = (uint8_t)((1u << BARE_BIT_PK0) | (1u << BARE_BIT_PK1));
  halDdrSet(HAL_PORTK, halDdrGet(HAL_PORTK) & ~pkMask);
  halPortSet(HAL_PORTK, halPortGet(HAL_PORTK) & ~pkMask);

  const uint8_t pbMask = (uint8_t)((1u << BARE_BIT_PB0) | (1u << BARE_BIT_PB1) |
                                   (1u << BARE_BIT_PB2) | (1u << BARE_BIT_PB3));
  halDdrSet(HAL_PORTB, halDdrGet(HAL_PORTB) & ~pbMask);
  halPortSet(HAL_PORTB, halPortGet(HAL_PORTB) & ~pbMask);

  // Direct-wire JTAG header D4/D5/D6/D7: TCK=PG5, TMS=PE3, TDI=PH3, TDO=PH4.
  const uint8_t pgMask = (uint8_t)(1u << BARE_BIT_PG5);
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) & ~pgMask);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~pgMask);
  const uint8_t peMask = (uint8_t)((1u << BARE_BIT_PE3) | (1u << BARE_BIT_PE4));
  halDdrSet(HAL_PORTE, halDdrGet(HAL_PORTE) & ~peMask);
  halPortSet(HAL_PORTE, halPortGet(HAL_PORTE) & ~peMask);
  const uint8_t phMask = (uint8_t)((1u << BARE_BIT_PH3) | (1u << BARE_BIT_PH4));
  halDdrSet(HAL_PORTH, halDdrGet(HAL_PORTH) & ~phMask);
  halPortSet(HAL_PORTH, halPortGet(HAL_PORTH) & ~phMask);

  // Dedicated debugWIRE pin D2 = PE4 is included in the PE mask above (released to input low).
}

// --- frontend hooks ---------------------------------------------------------

#if ATMEGAPROG_BARE_VCC_SWITCH
// Drive the optional D3/PE5 external VCC-switch control pin. The logical
// request is board-independent; ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW selects
// whether a LOW or HIGH level turns the external switch on.
static void bareVccSwitchWrite(bool on) {
  const uint8_t bit = (uint8_t)(1u << BARE_BIT_PE5);
#if ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW
  const bool levelHigh = !on;
#else
  const bool levelHigh = on;
#endif
  if (levelHigh) halPortSet(HAL_PORTE, halPortGet(HAL_PORTE) | bit);
  else           halPortSet(HAL_PORTE, halPortGet(HAL_PORTE) & ~bit);
  halDdrSet(HAL_PORTE, halDdrGet(HAL_PORTE) | bit);
}
#endif

void frontendInit() {
  // Optional PARAM_DISCHARGEDELAY 510 ohm discharge sink control (D17/PH0)
  // starts input low -> external switch off. Do this before the other port
  // setup so PH0 is never driven.
  frontendDischarge(false);

  // Safe idle state first: 12 V OFF, low-side sink ON (target held in reset).
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(1 << BARE_BIT_PG2));   // D39 = 0, 12 V off
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | (1 << BARE_BIT_PG2));

  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | (1 << BARE_BIT_PG1));    // D40 = 1, RESET pulled low
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | (1 << BARE_BIT_PG1));

#if ATMEGAPROG_BARE_VCC_SWITCH
  // Optional external high-side load switch on D3/PE5 defaults ON after init
  // so an installed switch is transparent for ISP/TPI/PDI/UPDI/JTAG and for
  // HVPP/HVSP entries with toggleVtg=0. HVPP/HVSP ENTER with toggleVtg!=0
  // pulses it off for powerOffDelay and back on. The active level follows
  // ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW.
  bareVccSwitchWrite(true);
#endif

  // Bus/control/XTAL and all extended protocol pins start as inputs, low
  // (no drive into any connected target).
  halDdrSet(HAL_PORTA, 0x00); halPortSet(HAL_PORTA, 0x00);
  halDdrSet(HAL_PORTC, 0x00); halPortSet(HAL_PORTC, 0x00);
  halDdrSet(HAL_PORTD, halDdrGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
  halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
  releaseExtendedPins();
}

void frontendResetLow(uint8_t /*resetPin*/, bool active) {
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | (1 << BARE_BIT_PG1));
  if (active) halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | (1 << BARE_BIT_PG1));   // sink ON  -> target RESET low
  else        halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(1 << BARE_BIT_PG1));  // sink OFF
}

void frontendHvOn(uint8_t /*hvppPin*/) {
  // Release RESET-low sink first, wait dead time, then apply 12 V.
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(1 << BARE_BIT_PG1));   // low-side sink off
  halDelayUs(2);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | (1 << BARE_BIT_PG2));    // 12 V high-side switch on
}

void frontendHvOff() {
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(1 << BARE_BIT_PG2));   // 12 V switch off
  halDelayUs(2);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | (1 << BARE_BIT_PG1));    // hold RESET low again
}

bool frontendHvFault() {
  // No 12 V current-sense divider is wired on the bare fixture.
  return false;
}

bool frontendUpdiHvPulse(uint16_t pulseUs) {
  // Reuse the shared all-MOSFET D39/D40 reset driver output as the 12 V
  // HV-UPDI pulse source. Sink off first, 2 us dead time, high-side on for
  // pulseUs, then 12 V off and leave both MOSFETs off so the driver output
  // is high-Z (pulled to target VDD by R5/external pull-up).
  const uint8_t d39 = (uint8_t)(1u << BARE_BIT_PG2);
  const uint8_t d40 = (uint8_t)(1u << BARE_BIT_PG1);
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | d39 | d40);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~d39);  // 12 V off
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~d40);  // sink off
  halDelayUs(2);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | d39);   // 12 V on
  halDelayUs(pulseUs);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~d39);  // 12 V off
  halDelayUs(2);
  // D40 remains off -> both Q1 and Q3 off -> driver output high-Z.
  return true;
}

void frontendUpdiHvRelease() {
  const uint8_t d39 = (uint8_t)(1u << BARE_BIT_PG2);
  const uint8_t d40 = (uint8_t)(1u << BARE_BIT_PG1);
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | d39 | d40);
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(d39 | d40));
  halDelayUs(2);
}

void frontendDisconnect() {
  frontendDischarge(false);
  // Keep 12 V off and RESET held low while external target VDD remains present.
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(1 << BARE_BIT_PG2));
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | (1 << BARE_BIT_PG1));
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | (1 << BARE_BIT_PG2) | (1 << BARE_BIT_PG1));

  // Release programming bus/control/XTAL and all extended protocol pins.
  halDdrSet(HAL_PORTA, 0x00); halPortSet(HAL_PORTA, 0x00);
  halDdrSet(HAL_PORTC, 0x00); halPortSet(HAL_PORTC, 0x00);
  halDdrSet(HAL_PORTD, halDdrGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
  halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
  releaseExtendedPins();
}

void frontendClockOutSet(uint8_t pscale, uint16_t cmatch) {
  const uint8_t eff = (uint8_t)(pscale & 0x07);
  if (eff == 0) {
    halClockOutStop();
    zifMode(BARE_LP_CLOCKOUT, HAL_INPUT);
    return;
  }
  zifWrite(BARE_LP_CLOCKOUT, false);  // start low before Timer1 takes over
  zifMode(BARE_LP_CLOCKOUT, HAL_OUTPUT);
  halClockOutStart(HAL_PORTB, 0x80, eff, cmatch);  // D13/PB7 = OC1C
}

void frontendDischarge(bool on) {
  const uint8_t port = DISCHARGE_PORT;
  const uint8_t mask = DISCHARGE_MASK;
  halPortSet(port, (uint8_t)(halPortGet(port) & ~mask));
  if (on) {
    halDdrSet(port, (uint8_t)(halDdrGet(port) | mask));
    halPortSet(port, (uint8_t)(halPortGet(port) | mask));
  } else {
    halDdrSet(port, (uint8_t)(halDdrGet(port) & ~mask));
  }
}

uint8_t frontendReadVTarget(uint8_t configuredX10) {
  // Bare fixture has no VTG_PIN ADC/divider: deterministic emulation returns
  // the host-configured PARAM_VTARGET value (volts x10); see board docs.
  return configuredX10;
}

void frontendVccSwitch(bool on) {
#if ATMEGAPROG_BARE_VCC_SWITCH
  bareVccSwitchWrite(on);
#else
  (void)on;
#endif
}

#endif /* ATMEGAPROG_FRONTEND_BARE_MEGA2560 */
