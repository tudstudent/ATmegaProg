/*
  ATmegaProg-fixture configuration

  Frontend selection (compile-time):
    1 = ATMEGAPROG_FRONTEND_SHIELD       stock ATmegaProg Mega 2560 shield/ZIF40/4053
    2 = ATMEGAPROG_FRONTEND_BARE_MEGA2560 bare Mega 2560 direct-wired fixture with
                                          HVPP/ISP/HVSP/TPI/PDI headers and external
                                          target VCC from external supply

  Override with -DATMEGAPROG_FRONTEND=1 or -DATMEGAPROG_FRONTEND=2
  (PlatformIO does this per environment; Arduino IDE users can edit the default below).
*/

#pragma once

#define ATMEGAPROG_FRONTEND_SHIELD         1
#define ATMEGAPROG_FRONTEND_BARE_MEGA2560  2

#ifndef ATMEGAPROG_FRONTEND
#define ATMEGAPROG_FRONTEND ATMEGAPROG_FRONTEND_SHIELD
#endif

#if (ATMEGAPROG_FRONTEND != ATMEGAPROG_FRONTEND_SHIELD) && \
    (ATMEGAPROG_FRONTEND != ATMEGAPROG_FRONTEND_BARE_MEGA2560)
#error "Unknown ATMEGAPROG_FRONTEND selection"
#endif

/*
  Bare fixed-signal HVPP fixture profile (packageTable[]/HVxPpinsTable[]
  index in package_db.cpp): generic logical placeholders for the fixed
  D22-D40 HVPP signal map (DATA0-7, PAGEL/XA1/XA0/BS1/BS2/OE/WR/RDY, XTAL1,
  reset via D39/D40). It is target-independent: any HVPP-capable AVR can be
  connected through a user-supplied passive adapter mapping its package pins
  to these fixture signals. The profile is internal pin routing, not a target
  restriction.
*/
#define ATMEGAPROG_BARE_HVPP_PROFILE 10

/*
  Bare HVSP profile (packageTable/HVxPpinsTable index):
    12 = 8-pin ATtiny25/45/85 (default): PEN0=SDI, PEN1=SII, PEN2=SDO
    13 = 14-pin ATtiny24/44/84: PEN0/1/2 on D48/D49/A8, SDO on D47
  Override with -DATMEGAPROG_BARE_HVSP_PACKAGE=13 at build time (e.g. a
  PlatformIO build_flags entry or Arduino compiler flag). The bare frontend
  uses this profile automatically for every HVSP ENTER; no ZIF package
  selection command is needed (target VCC is external, reset via D39/D40).
*/
#ifndef ATMEGAPROG_BARE_HVSP_PACKAGE
#define ATMEGAPROG_BARE_HVSP_PACKAGE 12
#endif

/*
  Optional bare-frontend target-VCC switch circuit on D3 / PE5.
  0 (default) keeps the bare frontend's target VCC permanently external and
  the logical VCC placeholder a no-op. Set to 1 (e.g.
  -DATMEGAPROG_BARE_VCC_SWITCH=1) when the optional external high-side load
  switch described in docs/hardware/bare_all_protocols_wiring.md is fitted:
  frontendInit() turns the switch on and HVPP/HVSP ENTER honors toggleVtg
  (VCC off, powerOffDelay, VCC on). The Mega still never drives target VCC
  directly; only the external load-switch control pin is driven.
*/
#ifndef ATMEGAPROG_BARE_VCC_SWITCH
#define ATMEGAPROG_BARE_VCC_SWITCH 0
#endif
#if (ATMEGAPROG_BARE_VCC_SWITCH != 0) && (ATMEGAPROG_BARE_VCC_SWITCH != 1)
#error "ATMEGAPROG_BARE_VCC_SWITCH must be 0 or 1"
#endif
/*
  Optional bare VCC-switch control polarity (only with
  ATMEGAPROG_BARE_VCC_SWITCH=1). 0 (default) = active-high: D3/PE5 HIGH turns
  the external high-side switch on (Q4/Q5 P-MOS design in the wiring doc).
  1 = active-low: D3/PE5 LOW turns the switch on, HIGH/Hi-Z off (e.g. a PNP
  high-side switch with base pulled to its emitter by a resistor). Polarity is
  a board property only; no chip-specific behavior is involved.
*/
#ifndef ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW
#define ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW 0
#endif
#if (ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW != 0) && \
    (ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW != 1)
#error "ATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW must be 0 or 1"
#endif
#if (ATMEGAPROG_BARE_HVSP_PACKAGE != 12) && \
    (ATMEGAPROG_BARE_HVSP_PACKAGE != 13)
#error "ATMEGAPROG_BARE_HVSP_PACKAGE must be 12 (8-pin) or 13 (14-pin)"
#endif

/*
  Host USB-serial (ATmega16U2) baud profile (compile-time):
    115200  = stock Arduino Mega 2560 16U2 firmware (default, always safe)
    1000000 = custom 1 Mbaud full-duplex 16U2 bridge (fixed 8N1, ignores
              host line coding)
  2 Mbaud and any other rate are not supported. Override with
  -DATMEGAPROG_BAUDRATE=1000000UL (PlatformIO *_custom envs); the stock
  16U2 link stays at 115200. Only the serial link changes: protocol
  behavior and target-side timing are unaffected.
*/
#define ATMEGAPROG_BAUDRATE_STOCK   115200UL
#define ATMEGAPROG_BAUDRATE_CUSTOM  1000000UL
#ifndef ATMEGAPROG_BAUDRATE
#define ATMEGAPROG_BAUDRATE ATMEGAPROG_BAUDRATE_STOCK
#endif
#if (ATMEGAPROG_BAUDRATE != ATMEGAPROG_BAUDRATE_STOCK) && \
    (ATMEGAPROG_BAUDRATE != ATMEGAPROG_BAUDRATE_CUSTOM)
#error "ATmegaProg supports only 115200 (stock 16U2 firmware) or 1000000 (custom 1 Mbaud full-duplex 16U2 bridge); 2000000 and other baud rates are unsupported"
#endif

#define ATMEGAPROG_SPI_CLOCK    (1000000UL/6)

/* Legacy aliases (previously defined in frontend.h) */
#define BAUDRATE   ATMEGAPROG_BAUDRATE
#define SPI_CLOCK  ATMEGAPROG_SPI_CLOCK
