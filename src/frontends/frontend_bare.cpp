/*
  frontend_bare.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bare Mega 2560 ATmega64A fixture: capability descriptor and frontend hooks
  (reset-low sink D40/PG1, 12 V switch D39/PG2, non-overlapping dead time).
  Moved from frontend_bare.h; uses HAL only.
*/

#include "../config.h"
#include "../hal/hal.h"
#include "frontend.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560

const FrontendCaps g_frontendCaps = {
  false,  // hasIsp
  false,  // hasHvsp
  true,   // hasHvpp
  false,  // hasZif
  false,  // hasIdc06
  false,  // drivesVcc
  false,  // hasHvFaultSense
  false,  // hasUi
  false,  // hasClockOut
  false,  // hasTpi
  false   // hasPdi
};

// --- frontend hooks ---------------------------------------------------------

void frontendInit() {
  // Safe idle state first: 12 V OFF, low-side sink ON (target held in reset).
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(1 << BARE_BIT_PG2));   // D39 = 0, 12 V off
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | (1 << BARE_BIT_PG2));

  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | (1 << BARE_BIT_PG1));    // D40 = 1, RESET pulled low
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | (1 << BARE_BIT_PG1));

  // Bus/control/XTAL start as inputs, low (no drive into target).
  halDdrSet(HAL_PORTA, 0x00); halPortSet(HAL_PORTA, 0x00);
  halDdrSet(HAL_PORTC, 0x00); halPortSet(HAL_PORTC, 0x00);
  halDdrSet(HAL_PORTD, halDdrGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
  halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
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

void frontendDisconnect() {
  // Keep 12 V off and RESET held low while GPP target VDD remains present.
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) & ~(1 << BARE_BIT_PG2));
  halPortSet(HAL_PORTG, halPortGet(HAL_PORTG) | (1 << BARE_BIT_PG1));
  halDdrSet(HAL_PORTG, halDdrGet(HAL_PORTG) | (1 << BARE_BIT_PG2) | (1 << BARE_BIT_PG1));

  // Release programming bus/control/XTAL lines.
  halDdrSet(HAL_PORTA, 0x00); halPortSet(HAL_PORTA, 0x00);
  halDdrSet(HAL_PORTC, 0x00); halPortSet(HAL_PORTC, 0x00);
  halDdrSet(HAL_PORTD, halDdrGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
  halPortSet(HAL_PORTD, halPortGet(HAL_PORTD) & ~(1 << BARE_BIT_PD7));
}

#endif /* ATMEGAPROG_FRONTEND_BARE_MEGA2560 */
