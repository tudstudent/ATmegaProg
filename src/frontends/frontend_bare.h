/*
  frontend_bare.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Bare Arduino Mega 2560 direct-wired frontend for all protocol engines:
  HVPP (target-independent fixed-signal fixture D22-D40; any HVPP-capable
  AVR can be connected through a user-supplied passive adapter), ISP (direct
  header), XPROG/TPI, XPROG/PDI/XMEGA and HVSP (direct headers). No ZIF
  socket, 4053, OLED or keys are needed; target VCC is ALWAYS supplied
  externally (per-target voltage) and never driven directly by the Mega.
  An optional compile-time external high-side load switch controlled by
  D3/PE5 (-DATMEGAPROG_BARE_VCC_SWITCH=1) only gates that external supply.

  Logical pin map (1..40 are the IDs used by packageTable/HVxPpinsTable and
  the protocol engines; getOffsetPin leaves them unchanged because all bare
  profiles use size=40):
    1..8   DATA0..DATA7    -> D22..D29 = PA0..PA7  (PORTA)   HVPP
    9      PAGEL           -> D36      = PC1               HVPP
    10     XA1             -> D35      = PC2               HVPP
    11     XA0             -> D34      = PC3               HVPP
    12     BS1             -> D33      = PC4               HVPP
    13     BS2             -> D37      = PC0               HVPP
    14     OE              -> D31      = PC6               HVPP
    15     WR              -> D32      = PC5               HVPP
    16     RDY/BSY         -> D30      = PC7 (input)       HVPP
    17     XTAL1           -> D38      = PD7               HVPP
    18     RESET (HVPP/HVSP placeholder; actual reset goes through D39/D40)
    19     VCC placeholder (no-op; external target VDD supply; XPROG VCC)
    20     GND placeholder (no-op; common ground hardwired; XPROG GND)
    21     XPROG_CLK       -> D41      = PG0               TPI/PDI CLK (unused by UPDI)
    22     XPROG_DATA      -> D42      = PL7               TPI/PDI/UPDI DATA (half-duplex)
    23     XPROG_RESET     -> D43      = PL6               TPI target RESET (unused for PDI/UPDI)
    24     ISP_RESET       -> D53      = PB0               ISP direct header
    25     ISP_MOSI        -> D51      = PB2               ISP direct header (hardware SPI)
    26     ISP_MISO        -> D50      = PB3               ISP direct header (hardware SPI)
    27     ISP_SCK         -> D52      = PB1               ISP direct header (hardware SPI)
    31     HVSP_SCI        -> D44      = PL5               HVSP direct header
    32     HVSP_SDI        -> D45      = PL4               HVSP direct header (PEN0 on 8-pin)
    33     HVSP_SII        -> D46      = PL3               HVSP direct header (PEN1 on 8-pin)
    34     HVSP_SDO        -> D47      = PL2               HVSP direct header (PEN2 on 8-pin)
    35     HVSP_PEN0       -> D48      = PL1               HVSP direct header (14-pin profile 13)
    36     HVSP_PEN1       -> D49      = PL0               HVSP direct header (14-pin profile 13)
    37     HVSP_PEN2       -> A8/D62   = PK0               HVSP direct header (14-pin profile 13)
    38     HVSP_PEN3       -> A9/D63   = PK1 (reserved/future)
    41     JTAG_TCK        -> D4       = PG5               direct JTAG header
    42     JTAG_TMS        -> D5       = PE3               direct JTAG header
    43     JTAG_TDI        -> D6       = PH3               direct JTAG header
    44     JTAG_TDO        -> D7       = PH4 (input)       direct JTAG header
    47     CLOCKOUT        -> D13      = PB7               OC1C hardware clock out
                                                          (wire to target XTAL1/CLKI)
    (D3/PE5 is reserved for the optional external target-VCC load switch,
     not a logical protocol pin; see BARE_PIN_VCC_SWITCH below.)

  XPROG adapter macros (same names as frontend_shield.h):
    XPROG_PIN_VCC=19, XPROG_PIN_GND=20 are no-op placeholders: the bare board
    never switches XMEGA/TPI/UPDI/JTAG VCC or grounds the target; both are
    hardwired to the external supply/common ground. XPROG_PIN_CLK=21, DATA=22,
    RESET=23 map to D41/D42/D43. UPDI uses only DATA D42 with external target
    VCC; TPI targets accept external 5 V; XMEGA PDI targets require external
    3.3 V and a level-safe adapter (see docs/hardware/bare_all_protocols_wiring.md
    and docs/hardware/jtag_adapter.md). JTAG uses direct D4-D7 (logical 41-44)
    with JTAG_PIN_VCC/GND mapped to the same no-op placeholders.

  Reset frontend (external circuit, shared by HVPP and HVSP targets):
    D39 = PG2 : 12 V high-side switch enable, active HIGH (Q2 IRLZ44N drives
                Q1 IRF9540N/IRF4905 P-MOSFET high-side switch)
    D40 = PG1 : reset-low sink enable, active HIGH (Q3 IRLZ44N low-side sink)
    D39 and D40 are driven non-overlapping:
      hold reset low : D39=0, D40=1
      apply 12 V     : D40=0, short dead time, D39=1
      remove 12 V    : D39=0, short dead time, D40=1
    HVPP/HVSP target RESET must be connected to the reset-driver output (via a
    selector jumper when both fixtures are wired); never connect it to a Mega
    GPIO. The bare fixture has no 12 V current-sense channel; protect the
    target with the external supply current limit.

  All extended protocol pins are put into safe input/low state by
  frontendInit() and frontendDisconnect(); the D13/PB7 clock output (logical
  47) is left alone by those hooks so an active STK500 oscillator is not
  stopped by unrelated protocol release. Placeholders 18/19/20 and unmapped
  IDs are no-ops in zifMode/zifWrite/zifRead.

  Register access goes through the portable HAL port bank so this file is
  Arduino-independent.
*/

#pragma once

#include "../config.h"
#include "../hal/hal.h"

#if defined(__AVR__) && !defined(ARDUINO_AVR_MEGA2560)
#error "Bare fixture frontend requires ATmega2560"
#endif

// Direct ISP header (uses the existing IDC06/hardware-SPI and software-SPI
// limp-mode code paths; all four pins are on PORTB).
#define IDC06_PIN_RESET 24  // D53 = PB0
#define IDC06_PIN_MOSI  25  // D51 = PB2
#define IDC06_PIN_MISO  26  // D50 = PB3
#define IDC06_PIN_SCK   27  // D52 = PB1

// XPROG adapter logical pins (VCC/GND are placeholders and are never driven).
#define XPROG_PIN_VCC   19
#define XPROG_PIN_CLK   21
#define XPROG_PIN_DATA  22
#define XPROG_PIN_RESET 23
#define XPROG_PIN_GND   20

// Direct-wire JTAG header on spare Mega 2560 pins D4-D7:
//   TCK=D4 (PG5), TMS=D5 (PE3), TDI=D6 (PH3), TDO=D7 (PH4, input).
// GND/VCC are placeholders (common ground hardwired; target VCC external and
// never driven by the Mega), so JTAG uses the same pin-safety model as PDI.
#define BARE_LP_JTAG_TCK 41
#define BARE_LP_JTAG_TMS 42
#define BARE_LP_JTAG_TDI 43
#define BARE_LP_JTAG_TDO 44
#define JTAG_PIN_TCK BARE_LP_JTAG_TCK
#define JTAG_PIN_TMS BARE_LP_JTAG_TMS
#define JTAG_PIN_TDI BARE_LP_JTAG_TDI
#define JTAG_PIN_TDO BARE_LP_JTAG_TDO
#define JTAG_PIN_GND XPROG_PIN_GND
#define JTAG_PIN_VCC XPROG_PIN_VCC

// Logical pin IDs
#define BARE_LP_DATA0   1
#define BARE_LP_DATA7   8
#define BARE_LP_PAGEL   9
#define BARE_LP_XA1     10
#define BARE_LP_XA0     11
#define BARE_LP_BS1     12
#define BARE_LP_BS2     13
#define BARE_LP_OE      14
#define BARE_LP_WR      15
#define BARE_LP_RDY     16
#define BARE_LP_XTAL    17
#define BARE_LP_RESET   18
#define BARE_LP_VCC     19
#define BARE_LP_GND     20

#define BARE_LP_XPROG_CLK   21
#define BARE_LP_XPROG_DATA  22
#define BARE_LP_XPROG_RESET 23
#define BARE_LP_ISP_RESET   24
#define BARE_LP_ISP_MOSI    25
#define BARE_LP_ISP_MISO    26
#define BARE_LP_ISP_SCK     27
#define BARE_LP_HVSP_SCI    31
#define BARE_LP_HVSP_SDI    32
#define BARE_LP_HVSP_SII    33
#define BARE_LP_HVSP_SDO    34
#define BARE_LP_HVSP_PEN0   35
#define BARE_LP_HVSP_PEN1   36
#define BARE_LP_HVSP_PEN2   37
#define BARE_LP_HVSP_PEN3   38

// Dedicated single-wire debugWIRE target dW/RESET pin: D2 = PE4 (external
// 10-20 kOhm pull-up to target VDD, common ground, external target VCC).
#define BARE_LP_DEBUGWIRE   39
#define DEBUGWIRE_PIN_DATA  BARE_LP_DEBUGWIRE

// Programmable AVR068/STK500 clock output on D13 = PB7 = OC1C (Timer1
// hardware toggle; logical ID 47, same clock-out pin as the shield). User
// wires D13 to target XTAL1/CLKI (3.3 V level-safe adapter for 3.3 V parts).
#define BARE_LP_CLOCKOUT    47

// Optional bare target-VCC high-side load-switch control (D3/PE5, free pin).
// Only active when built with -DATMEGAPROG_BARE_VCC_SWITCH=1; see
// docs/hardware/bare_all_protocols_wiring.md. Logical VCC 19 remains a no-op
// placeholder for TPI/PDI/UPDI/JTAG protocol pin writes; HVPP/HVSP toggleVtg
// uses frontendVccSwitch() instead.
#define BARE_PIN_VCC_SWITCH 3
#define BARE_BIT_PE5        5

// Digital Mega pins
#define BARE_PIN_RESET_12V  39   // PG2 (12 V high-side enable)
#define BARE_PIN_RESET_LOW  40   // PG1 (reset-low sink enable)
#define BARE_PIN_XTAL       38   // PD7

// AVR port bit positions used by the bare frontend (same values as the AVR
// header macros PG0..PG2/PD7/PCx, defined here without Arduino headers).
#define BARE_BIT_PC0  0
#define BARE_BIT_PC1  1
#define BARE_BIT_PC2  2
#define BARE_BIT_PC3  3
#define BARE_BIT_PC4  4
#define BARE_BIT_PC5  5
#define BARE_BIT_PC6  6
#define BARE_BIT_PC7  7
#define BARE_BIT_PD7  7
#define BARE_BIT_PE3  3
#define BARE_BIT_PG0  0
#define BARE_BIT_PG1  1
#define BARE_BIT_PG2  2
#define BARE_BIT_PG5  5
#define BARE_BIT_PH3  3
#define BARE_BIT_PH4  4
#define BARE_BIT_PK0  0
#define BARE_BIT_PK1  1
#define BARE_BIT_PB0  0
#define BARE_BIT_PB1  1
#define BARE_BIT_PB2  2
#define BARE_BIT_PB3  3
#define BARE_BIT_PB7  7
#define BARE_BIT_PE4  4
#define BARE_BIT_PH0  0
#define BARE_PIN_DISCHARGE 17   // D17 = PH0, free switched 510 ohm discharge sink
#define BARE_BIT_PL0  0
#define BARE_BIT_PL1  1
#define BARE_BIT_PL2  2
#define BARE_BIT_PL3  3
#define BARE_BIT_PL4  4
#define BARE_BIT_PL5  5
#define BARE_BIT_PL6  6
#define BARE_BIT_PL7  7

/*
  Map a bare logical pin ID to its HAL port and bit mask. Returns false for
  placeholders (18/19/20) and unmapped IDs (no pin is ever driven for those).
*/
inline bool barePinMap(uint8_t pinIdx, uint8_t& port, uint8_t& mask) {
  if (pinIdx >= BARE_LP_DATA0 && pinIdx <= BARE_LP_DATA7) {
    port = HAL_PORTA;
    mask = (uint8_t)(1u << (pinIdx - BARE_LP_DATA0));
    return true;
  }
  switch (pinIdx) {
    case BARE_LP_PAGEL: port = HAL_PORTC; mask = (1u << BARE_BIT_PC1); return true;
    case BARE_LP_XA1:   port = HAL_PORTC; mask = (1u << BARE_BIT_PC2); return true;
    case BARE_LP_XA0:   port = HAL_PORTC; mask = (1u << BARE_BIT_PC3); return true;
    case BARE_LP_BS1:   port = HAL_PORTC; mask = (1u << BARE_BIT_PC4); return true;
    case BARE_LP_BS2:   port = HAL_PORTC; mask = (1u << BARE_BIT_PC0); return true;
    case BARE_LP_OE:    port = HAL_PORTC; mask = (1u << BARE_BIT_PC6); return true;
    case BARE_LP_WR:    port = HAL_PORTC; mask = (1u << BARE_BIT_PC5); return true;
    case BARE_LP_RDY:   port = HAL_PORTC; mask = (1u << BARE_BIT_PC7); return true;
    case BARE_LP_XTAL:  port = HAL_PORTD; mask = (1u << BARE_BIT_PD7); return true;

    case BARE_LP_XPROG_CLK:   port = HAL_PORTG; mask = (1u << BARE_BIT_PG0); return true;
    case BARE_LP_XPROG_DATA:  port = HAL_PORTL; mask = (1u << BARE_BIT_PL7); return true;
    case BARE_LP_XPROG_RESET: port = HAL_PORTL; mask = (1u << BARE_BIT_PL6); return true;

    case BARE_LP_ISP_RESET: port = HAL_PORTB; mask = (1u << BARE_BIT_PB0); return true;
    case BARE_LP_ISP_MOSI:  port = HAL_PORTB; mask = (1u << BARE_BIT_PB2); return true;
    case BARE_LP_ISP_MISO:  port = HAL_PORTB; mask = (1u << BARE_BIT_PB3); return true;
    case BARE_LP_ISP_SCK:   port = HAL_PORTB; mask = (1u << BARE_BIT_PB1); return true;

    case BARE_LP_HVSP_SCI:  port = HAL_PORTL; mask = (1u << BARE_BIT_PL5); return true;
    case BARE_LP_HVSP_SDI:  port = HAL_PORTL; mask = (1u << BARE_BIT_PL4); return true;
    case BARE_LP_HVSP_SII:  port = HAL_PORTL; mask = (1u << BARE_BIT_PL3); return true;
    case BARE_LP_HVSP_SDO:  port = HAL_PORTL; mask = (1u << BARE_BIT_PL2); return true;
    case BARE_LP_HVSP_PEN0: port = HAL_PORTL; mask = (1u << BARE_BIT_PL1); return true;
    case BARE_LP_HVSP_PEN1: port = HAL_PORTL; mask = (1u << BARE_BIT_PL0); return true;
    case BARE_LP_HVSP_PEN2: port = HAL_PORTK; mask = (1u << BARE_BIT_PK0); return true;
    case BARE_LP_HVSP_PEN3: port = HAL_PORTK; mask = (1u << BARE_BIT_PK1); return true;
    case BARE_LP_JTAG_TCK: port = HAL_PORTG; mask = (1u << BARE_BIT_PG5); return true;
    case BARE_LP_JTAG_TMS: port = HAL_PORTE; mask = (1u << BARE_BIT_PE3); return true;
    case BARE_LP_JTAG_TDI: port = HAL_PORTH; mask = (1u << BARE_BIT_PH3); return true;
    case BARE_LP_JTAG_TDO: port = HAL_PORTH; mask = (1u << BARE_BIT_PH4); return true;
    case BARE_LP_DEBUGWIRE: port = HAL_PORTE; mask = (1u << BARE_BIT_PE4); return true;
    case BARE_LP_CLOCKOUT: port = HAL_PORTB; mask = (1u << BARE_BIT_PB7); return true;
    default: return false;
  }
}

// Frontend-agnostic logical-pin lookup helpers (also used by host test
// helpers/fake targets). Unmapped placeholders yield port 0xFF / mask 0.
inline bool frontendLogicalPin(uint8_t pinIdx, uint8_t& port, uint8_t& mask) {
  return barePinMap(pinIdx, port, mask);
}

inline uint8_t frontendPinPort(uint8_t pinIdx) {
  uint8_t port = 0xFF;
  uint8_t mask = 0;
  if (!barePinMap(pinIdx, port, mask)) return 0xFF;
  return port;
}

inline uint8_t frontendPinMask(uint8_t pinIdx) {
  uint8_t port = 0xFF;
  uint8_t mask = 0;
  if (!barePinMap(pinIdx, port, mask)) return 0;
  return mask;
}

inline void zifMode(uint8_t pinIdx, uint8_t mode) {
  uint8_t port = 0;
  uint8_t mask = 0;
  if (!barePinMap(pinIdx, port, mask)) return;

  // RDY (PC7) is always an input; ignore attempts to drive it.
  if (pinIdx == BARE_LP_RDY) {
    halDdrSet(port, halDdrGet(port) & ~mask);
    halPortSet(port, halPortGet(port) & ~mask);
    return;
  }

  if (mode == HAL_OUTPUT) {
    halDdrSet(port, halDdrGet(port) | mask);
  } else {
    halDdrSet(port, halDdrGet(port) & ~mask);
    if (mode == HAL_INPUT_PULLUP) halPortSet(port, halPortGet(port) | mask);
    else                          halPortSet(port, halPortGet(port) & ~mask);
  }
}

inline void zifWrite(uint8_t pinIdx, bool state) {
  uint8_t port = 0;
  uint8_t mask = 0;
  if (!barePinMap(pinIdx, port, mask)) return;
  if (pinIdx == BARE_LP_RDY) return;

  if (state) halPortSet(port, halPortGet(port) | mask);
  else       halPortSet(port, halPortGet(port) & ~mask);
}

inline bool zifRead(uint8_t pinIdx) {
  uint8_t port = 0;
  uint8_t mask = 0;
  if (!barePinMap(pinIdx, port, mask)) return false;
  // HVPP control outputs 9..15 were not readable through zifRead in the
  // original bare frontend (only DATA/RDY/XTAL and the extended pins).
  if (pinIdx >= BARE_LP_PAGEL && pinIdx <= BARE_LP_WR) return false;
  return (halPinGet(port) & mask) != 0;
}

/*
  Atomic data-bus fast path. The bare fixture wires DATA0..DATA7 (logical
  pins 1..8) directly to PA0..PA7 = PORTA, so the whole bus can be switched,
  written or sampled in one port operation instead of 8 per-pin zif calls
  that expose intermediate states between bits. Only the exact fixed 1..8
  data-pin list and HAL_OUTPUT/HAL_INPUT modes qualify; anything else returns
  false so the caller falls back to the per-pin loops.
*/
inline bool bareDataBusIsFixed(const uint8_t dataPins[8]) {
  for (uint8_t i = 0; i < 8; i++) {
    if (dataPins[i] != (uint8_t)(BARE_LP_DATA0 + i)) return false;
  }
  return true;
}

inline bool frontendFastDataMode(const uint8_t dataPins[8], uint8_t mode) {
  if (!bareDataBusIsFixed(dataPins)) return false;
  if (mode == HAL_OUTPUT) {
    halDdrSet(HAL_PORTA, 0xFF);
    return true;
  }
  if (mode == HAL_INPUT) {
    halDdrSet(HAL_PORTA, 0x00);
    halPortSet(HAL_PORTA, 0x00);
    return true;
  }
  return false;
}

inline bool frontendFastDataWrite(const uint8_t dataPins[8], uint8_t value) {
  if (!bareDataBusIsFixed(dataPins)) return false;
  halPortSet(HAL_PORTA, value);
  return true;
}

inline bool frontendFastDataRead(const uint8_t dataPins[8], uint8_t& value) {
  if (!bareDataBusIsFixed(dataPins)) return false;
  value = halPinGet(HAL_PORTA);
  return true;
}

/*
  Atomic HVPP control fast path. The bare fixed-signal fixture wires all
  seven control signals to PORTC bits 0..6:
    PC0=BS2(13), PC1=PAGEL(9), PC2=XA1(10), PC3=XA0(11),
    PC4=BS1(12), PC5=WR(15), PC6=OE(14); PC7=RDY input.
  Only the exact fixed control-pin list qualifies (ctrlPins ordered
  {BS2, BS1, XA0, XA1, PAGEL, OE, WR}); any other session mapping falls back
  to the ordered per-pin writes. The whole control byte is updated in one
  PORTC write so no intermediate strobe/byte-select state is ever emitted.
*/
inline bool frontendFastControlWrite(const uint8_t ctrlPins[7], uint8_t pattern) {
  if (ctrlPins[0] != BARE_LP_BS2 || ctrlPins[1] != BARE_LP_BS1 ||
      ctrlPins[2] != BARE_LP_XA0 || ctrlPins[3] != BARE_LP_XA1 ||
      ctrlPins[4] != BARE_LP_PAGEL || ctrlPins[5] != BARE_LP_OE ||
      ctrlPins[6] != BARE_LP_WR) {
    return false;
  }
  const uint8_t v = (uint8_t)(
      ((pattern & 0x01) ? 0x01 : 0x00) |  // BS2   -> PC0
      ((pattern & 0x80) ? 0x02 : 0x00) |  // PAGEL -> PC1
      ((pattern & 0x40) ? 0x04 : 0x00) |  // XA1   -> PC2
      ((pattern & 0x20) ? 0x08 : 0x00) |  // XA0   -> PC3
      ((pattern & 0x10) ? 0x10 : 0x00) |  // BS1   -> PC4
      ((pattern & 0x08) ? 0x20 : 0x00) |  // WR    -> PC5
      ((pattern & 0x04) ? 0x40 : 0x00));  // OE    -> PC6
  halPortSet(HAL_PORTC, v);
  return true;
}
