/*
  ATmegaProg-fixture configuration

  Frontend selection (compile-time):
    1 = ATMEGAPROG_FRONTEND_SHIELD       stock ATmegaProg Mega 2560 shield/ZIF40/4053
    2 = ATMEGAPROG_FRONTEND_BARE_MEGA2560 bare Mega 2560 + direct-wired ATmega64A fixture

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

/* Bare fixture profile: packageTable[]/HVxPpinsTable[] index in avr_setup.h */
#define ATMEGAPROG_BARE_FIXTURE_PACKAGE 10
#define ATMEGAPROG_BARE_TARGET_NAME     "ATmega64A"

#define ATMEGAPROG_BAUDRATE     115200
#define ATMEGAPROG_SPI_CLOCK    (1000000UL/6)

/* Legacy aliases (previously defined in frontend.h) */
#define BAUDRATE   ATMEGAPROG_BAUDRATE
#define SPI_CLOCK  ATMEGAPROG_SPI_CLOCK
