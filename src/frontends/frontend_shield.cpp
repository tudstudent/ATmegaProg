/*
  frontend_shield.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Stock ATmegaProg shield frontend: 4053 HV routing, programmable
  AVR068/STK500 clock-out setup and reset/HV hooks (moved from
  frontend_shield.h). Uses HAL only.
*/

#include "../config.h"
#include "../hal/hal.h"
#include "frontend.h"

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

volatile uint8_t xtalPin = 0;
// Last configured AVR068 oscillator pscale/cmatch (effective pscale & 7).
static uint8_t xtalPscale = 1;
static uint16_t xtalCmatch = 80;

const FrontendCaps g_frontendCaps = {
  true,   // hasIsp
  true,   // hasHvsp
  true,   // hasHvpp
  true,   // hasZif
  true,   // hasIdc06
  true,   // drivesVcc
  false,  // hasVccSwitch (shield switches VCC through ZIF VCC pins)
  true,   // hasHvFaultSense
  true,   // hasUi
  true,   // hasClockOut
  true,   // hasTpi
  true,   // hasPdi
  true,   // hasUpdi (single-wire DATA pin 3, external target VCC)
  true,   // hasJtag (ZIF pins 5/6/7/8 = TCK/TMS/TDI/TDO, GND=40; VCC input-only)
  true    // hasDebugWire (IDC06 RESET/dW pin 5 = logical 44/PB4, external pull-up/VCC)
};

// Route the 4053 to the requested ZIF socket pin while HV is disabled.
// Preserved from upstream avr_setup.h.
void HV_apply(uint8_t p) {
  halDigitalWrite(HVxP_ON_12V, HAL_HIGH);  // disable HV output

  if (p == 9) {
    halDigitalWrite(SELA, HAL_LOW);
    halDigitalWrite(SELB, HAL_LOW);
    halDigitalWrite(SELC, HAL_LOW);
  } else if (p == 31) {
    halDigitalWrite(SELA, HAL_HIGH);
    halDigitalWrite(SELB, HAL_LOW);
    halDigitalWrite(SELC, HAL_LOW);
  } else if (p == 10) {
    halDigitalWrite(SELA, HAL_LOW);
    halDigitalWrite(SELB, HAL_HIGH);
    halDigitalWrite(SELC, HAL_LOW);
  } else if (p == 1) {
    halDigitalWrite(SELA, HAL_HIGH);
    halDigitalWrite(SELB, HAL_HIGH);
    halDigitalWrite(SELC, HAL_LOW);
  } else if (p == 41) {       // used for IDC06 Connector
    halDigitalWrite(SELA, HAL_LOW);
    halDigitalWrite(SELB, HAL_LOW);
    halDigitalWrite(SELC, HAL_HIGH);
  } else if (p == 4) {
    halDigitalWrite(SELA, HAL_HIGH);
    halDigitalWrite(SELB, HAL_LOW);
    halDigitalWrite(SELC, HAL_HIGH);
  } else {
    halDigitalWrite(SELA, HAL_HIGH);
    halDigitalWrite(SELB, HAL_HIGH);
    halDigitalWrite(SELC, HAL_HIGH);
  }
}

/*
  Manual/UI clock output enable/disable on ZIF logical pin p.
  Pin 47 (D13/PB7) uses the Timer1 OC1C hardware square wave; other logical
  pins use the Timer2 CTC ISR fallback. Uses the last configured AVR068
  oscillator pscale/cmatch; if the host stopped the clock (effective pscale
  0), a manual UI start overrides the local prescaler to 1.
*/
void xtalSetup(uint8_t p) {
  if (!p || p > 48) { // ZERO disable timer
    halClockOutStop();
    if (xtalPin) zifMode(xtalPin, HAL_INPUT);
    xtalPin = 0;
    return;
  }
  if (xtalPin && xtalPin != p) {
    // Switching logical pins: release the previous pin to input.
    halClockOutStop();
    zifMode(xtalPin, HAL_INPUT);
    xtalPin = 0;
  }
  uint8_t eff = (uint8_t)(xtalPscale & 0x07);
  if (eff == 0) eff = 1;        // manual UI start override
  zifMode(p, HAL_OUTPUT);       // Enable output clock
  xtalPin = p;
  halClockOutStart(shieldPort(p), (uint8_t)(1 << (p & 7)), eff, xtalCmatch);
}

void frontendClockOutSet(uint8_t pscale, uint16_t cmatch) {
  const uint8_t eff = (uint8_t)(pscale & 0x07);
  xtalPscale = eff;
  xtalCmatch = cmatch;
  if (eff == 0) {
    halClockOutStop();
    if (xtalPin) {
      zifMode(xtalPin, HAL_INPUT);
      xtalPin = 0;
    }
    return;
  }
  if (!xtalPin) {
    xtalPin = 47;               // dedicated D13/PB7 clock-out pin (ZIF logical 47)
    zifMode(xtalPin, HAL_OUTPUT);
  }
  halClockOutStart(shieldPort(xtalPin), (uint8_t)(1 << (xtalPin & 7)), eff,
                   xtalCmatch);
}

// --- frontend hooks ---------------------------------------------------------

void frontendInit() {
  // Shield pin setup is done in the main setup() UI block, as upstream.
  // Safe reset of the optional PARAM_DISCHARGEDELAY 510 ohm discharge sink
  // control (D17/PH0): input low -> external NPN/MOSFET switch off.
  frontendDischarge(false);
}

void frontendDischarge(bool on) {
  const uint8_t port = DISCHARGE_PORT;
  const uint8_t mask = DISCHARGE_MASK;
  // Latch low before changing direction so the external switch cannot
  // glitch on. on=true: output high (switch on); on=false: output low then
  // input low (released, external base/gate pulldown keeps the switch off).
  halPortSet(port, (uint8_t)(halPortGet(port) & ~mask));
  if (on) {
    halDdrSet(port, (uint8_t)(halDdrGet(port) | mask));
    halPortSet(port, (uint8_t)(halPortGet(port) | mask));
  } else {
    halDdrSet(port, (uint8_t)(halDdrGet(port) & ~mask));
  }
}

uint8_t frontendReadVTarget(uint8_t /*configuredX10*/) {
  // Same conversion as the stock uiShowVTarget()/voltageSense(): 10-bit
  // VTG_PIN (A0) ADC raw / 20 = target voltage in volts x10. Since appShieldInit()
  // configures VTG_PIN as INPUT (and AVR pins default to input), this read is
  // side-effect free (read-only GET_PARAMETER status causes no pin writes).
  return (uint8_t)(halAnalogRead(VTG_PIN) / 20);
}

// active=true => pull target RESET low through the selected ZIF pin (4053 default path)
void frontendResetLow(uint8_t resetPin, bool active) {
  zifMode(resetPin, HAL_OUTPUT);
  zifWrite(resetPin, active ? false : true);
}

void frontendHvOn(uint8_t hvppPin) {
  HV_apply(hvppPin);
  halDigitalWrite(HVxP_ON_12V, HAL_LOW);   // LOW value power switch ON 12V
}

void frontendHvOff() {
  halDigitalWrite(HVxP_ON_12V, HAL_HIGH);  // HIGH value power switch OFF 12V
}

bool frontendHvFault() {
  return halDigitalRead(VPP_CSENSE) != 0;
}

bool frontendUpdiHvPulse(uint16_t pulseUs) {
  // Stock shield: route the 12 V switch through the 4053 to ZIF logical pin
  // 4 (XPROG_PIN_RESET; supported HV_apply route). The external HV-UPDI
  // adapter couples pin 4 through R_HV/clamp protection to the target
  // UPDI/RESET line; UPDI data stays on pin 3. Keep the Mega side of pin 4
  // high-Z and the 12 V switch off outside the pulse.
  HV_apply(XPROG_PIN_RESET);
  zifMode(XPROG_PIN_RESET, HAL_INPUT);
  halDelayUs(2);
  halDigitalWrite(HVxP_ON_12V, HAL_LOW);   // 12 V on
  halDelayUs(10);
  bool fault = frontendHvFault();
  if (!fault && pulseUs > 10) halDelayUs((uint16_t)(pulseUs - 10));
  if (!fault && frontendHvFault()) fault = true;
  halDigitalWrite(HVxP_ON_12V, HAL_HIGH);  // 12 V off / tri-state
  zifMode(XPROG_PIN_RESET, HAL_INPUT);
  halDelayUs(2);
  return !fault;
}

void frontendUpdiHvRelease() {
  halDigitalWrite(HVxP_ON_12V, HAL_HIGH);
  zifMode(XPROG_PIN_RESET, HAL_INPUT);
  halDelayUs(2);
}

void frontendDisconnect() {
  // Stock shield releases all ZIF pins via setupHVxP(false). Release the
  // optional discharge sink too.
  frontendDischarge(false);
}

void frontendVccSwitch(bool /*on*/) {
  // The shield switches target VCC through the selected package's ZIF VCC
  // pins (drivesVcc), never through a dedicated switch pin.
}

#endif /* ATMEGAPROG_FRONTEND_SHIELD */
