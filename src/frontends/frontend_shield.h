/*
  frontend_shield.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Stock ATmegaProg Mega 2560 shield frontend (ZIF40 + 4053 + OLED/keys).
  Pin mapping and hardware behaviour preserved from upstream rocob/ATmegaProg;
  register access now goes through the portable HAL port bank so this file
  is Arduino-independent.
*/

#pragma once

#include "../config.h"
#include "../hal/hal.h"

#if defined(__AVR__) && !defined(ARDUINO_AVR_MEGA2560)
  #error "Shield frontend requires ATmega2560"
#endif

#define SELA        6
#define SELB        7
#define SELC        8
#define HVxP_ON_12V 9
#define VPP_CSENSE  2
#define LED_RUN     5
#define LED_ERR     4
#define LED_PROG    3
// UI keys from the stock Rev2 schematic (SW2/SW3/SW4, nets KEY_U/KEY_D/KEY_O):
// KEY_U -> PB6 (D12), KEY_D -> PB5 (D11), KEY_O -> PJ1 (D14).
// D10/PB4 is NOT a key: it is the RST net feeding 4053 U2 Z1 (IDC06 reset).
// Note D14/PJ1 is also USART3 TXD3; the OK button and the optional USART3
// fast path share that pin (see docs/hardware/xprog_adapter.md).
#define KEY_UP      12  // PB6 / D12
#define KEY_DOWN    11  // PB5 / D11
#define KEY_OK      14  // PJ1 / D14 (shared with USART3 TXD3)
#define VTG_PIN     54  // A0
#define VTG_REF     INTERNAL2V56 // DEFAULT

/*
  XPROG adapter wiring on logical ZIF40 socket pins (shared by TPI, PDI/XMEGA
  and UPDI; see docs/hardware/xprog_adapter.md):
    1  target VCC  (TPI: driven 5 V; PDI/UPDI: MUST NOT be driven, external)
    2  XPROG_CLK   (TPICLK / PDI_CLK; unused by UPDI)
    3  XPROG_DATA  (TPIDATA / PDI_DATA / UPDI DATA, half-duplex)
    4  target RESET (TPI RESET; unused by PDI/UPDI)
    40 GND
*/
#define XPROG_PIN_VCC   1
#define XPROG_PIN_CLK   2
#define XPROG_PIN_DATA  3
#define XPROG_PIN_RESET 4
#define XPROG_PIN_GND   40

/*
  Passive JTAG header mapped to fixed logical ZIF40 positions (see
  docs/hardware/jtag_adapter.md): ZIF pin 5 = TCK (PF5), 6 = TMS (PF6),
  7 = TDI (PF7), 8 = TDO (PK0, input), 40 = GND (PB0). ZIF pin 1 (VCC) is
  forced to input/high-Z by the JTAG engine and is NEVER driven: supply the
  target from an external supply at its own voltage (3.3 V for XMEGA).
*/
#define JTAG_PIN_TCK 5
#define JTAG_PIN_TMS 6
#define JTAG_PIN_TDI 7
#define JTAG_PIN_TDO 8
#define JTAG_PIN_GND 40
#define JTAG_PIN_VCC 1

// Switched 510 ohm reset-line discharge sink control: D17/PH0 (free: not a
// ZIF logical pin, IDC06, 4053, key/LED, VTG ADC or I2C pin). See frontend.h.
#define SHIELD_PIN_DISCHARGE DISCHARGE_PIN

// PROGMODE_ISP External IDC06 connector (J9, stock Rev2 schematic):
//   J9 pin 1 MISO -> R16 100R -> PB3 (D50, hardware SPI MISO)  = logical 43
//   J9 pin 2 VTG  -> target VTG selector (J10: +3V3/+5V)
//   J9 pin 3 SCK  -> R14 100R -> PB1 (D52, hardware SPI SCK)   = logical 41
//   J9 pin 4 MOSI -> R15 100R -> PB2 (D51, hardware SPI MOSI)  = logical 42
//   J9 pin 5 RSTH -> 4053 U2 Z output; Z1 = RST net = PB4 (D10) = logical 44
//   J9 pin 6 GND
// The reset line is NOT a hardware-SPI pin: PB4/D10 is bit-banged through
// the 4053 Z channel (U2 Inh tied low, Z1 selected while HV is disabled), so
// firmware logical 44 drives IDC06 pin 5. Logical 40 = PB0 is the ZIF40
// contact-40 net (not IDC06).
#define IDC06_PIN_SCK   41  // PB1 / D52 -> R14 -> J9 pin 3
#define IDC06_PIN_MOSI  42  // PB2 / D51 -> R15 -> J9 pin 4
#define IDC06_PIN_MISO  43  // PB3 / D50 <- R16 <- J9 pin 1
#define IDC06_PIN_RESET 44  // PB4 / D10 -> 4053 U2 Z1 (RST) -> RSTH -> J9 pin 5

// debugWIRE single-wire target dW/RESET pin: reuses the IDC06 connector
// RESET line (J9 pin 5, logical 44 / PB4 via the 4053) as a dedicated
// open-drain debugWIRE pin; external 10-20 kOhm pull-up to target VDD and
// external target VCC are required. The engine only drives it in DEBUGWIRE
// mode and releases it.
#define DEBUGWIRE_PIN_DATA IDC06_PIN_RESET

/*
  ZIF logical pin index -> HAL port id.
  Original mapping (index pinIdx>>3): DDR_REGS[] = { &DDRF, &DDRK, &DDRL, &DDRC, &DDRA, &DDRB }
*/
inline uint8_t shieldPort(uint8_t pinIdx) {
  uint8_t p = pinIdx >> 3;
  if (p == 0) return HAL_PORTF;
  if (p == 1) return HAL_PORTK;
  if (p == 2) return HAL_PORTL;
  if (p == 3) return HAL_PORTC;
  if (p == 4) return HAL_PORTA;
  return HAL_PORTB;
}

// Direction setup (mode: HAL_OUTPUT / HAL_INPUT / HAL_INPUT_PULLUP)
inline void zifMode(uint8_t pinIdx, uint8_t mode) {
  uint8_t port = shieldPort(pinIdx);
  uint8_t mask = (1 << (pinIdx & 7));

  if (mode == HAL_OUTPUT)
    halDdrSet(port, halDdrGet(port) | mask);
  else {
    halDdrSet(port, halDdrGet(port) & ~mask);

    if (mode == HAL_INPUT_PULLUP)
      halPortSet(port, halPortGet(port) | mask);
    else
      halPortSet(port, halPortGet(port) & ~mask);
  }
}

// Write HIGH/LOW
inline void zifWrite(uint8_t pinIdx, bool state) {
  uint8_t port = shieldPort(pinIdx);
  uint8_t mask = (1 << (pinIdx & 7));

  if (state) halPortSet(port, halPortGet(port) | mask);
  else       halPortSet(port, halPortGet(port) & ~mask);
}

// Read state of pin
inline bool zifRead(uint8_t pinIdx) {
  uint8_t port = shieldPort(pinIdx);
  uint8_t mask = (1 << (pinIdx & 7));

  return (halPinGet(port) & mask) != 0;
}

// Frontend-agnostic logical-pin lookup helpers (used by host test helpers/fake
// targets). Shield logical pins are dense ZIF40/IDC06 indices.
inline bool frontendLogicalPin(uint8_t pinIdx, uint8_t& port, uint8_t& mask) {
  port = shieldPort(pinIdx);
  mask = (uint8_t)(1u << (pinIdx & 7));
  return true;
}

inline uint8_t frontendPinPort(uint8_t pinIdx) {
  return shieldPort(pinIdx);
}

inline uint8_t frontendPinMask(uint8_t pinIdx) {
  return (uint8_t)(1u << (pinIdx & 7));
}

/*
  Atomic data-bus fast path: the shield routes its data pins across ZIF ports
  and package-dependent positions, so there is no single-port fast path; the
  caller keeps the per-pin zif loop.
*/
inline bool frontendFastDataMode(const uint8_t[8], uint8_t) { return false; }
inline bool frontendFastDataWrite(const uint8_t[8], uint8_t) { return false; }
inline bool frontendFastDataRead(const uint8_t[8], uint8_t&) { return false; }

/*
  No atomic HVPP control path on the shield: ZIF logical pin assignments are
  package-dependent and may span PORTF/PORTK/PORTL/PORTC/PORTA/PORTB, so the
  generic ordered per-pin fallback is always used.
*/
inline bool frontendFastControlWrite(const uint8_t[7], uint8_t) { return false; }

/*
  Manual/UI clock output on a ZIF logical pin (hal_avr.cpp). Pin 47 (D13/PB7)
  uses the Timer1 OC1C hardware toggle; arbitrary logical pins use the Timer2
  CTC ISR fallback. Uses the last configured AVR068 oscillator pscale/cmatch
  (initial defaults 1/80; manual start overrides an effective pscale 0 to 1).
  frontendClockOutSet() (frontend.h) is the host-parameterized entry point.
*/
void xtalSetup(uint8_t p);
extern volatile uint8_t xtalPin;
