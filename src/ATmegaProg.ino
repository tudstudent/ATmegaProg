/*
  ATmegaProg
  HW v1.0 , FW v1.1.0

  created 2026.03.03
  by Robert Kovaľ <http://www.toroproduction.sk>
  modified 2026.04.21
  by Robert Kovaľ

  This is private source code
  Copyright 2025-2026 Robert Kovaľ and TORO-Production s.r.o.
  This program is Free Software and has ABSOLUTELY NO WARRANTY
  Please report bugs to mail@rocob.biz
  See LICENSE.txt for details.

  Modular layout (mechanical split, behavior unchanged):
    src/app/         application glue, shield UI loop, version.h
    src/protocol/    STK500v2 frame/parser/commands
    src/programmer/  Session state + defaults
    src/targets/     device/package databases + ISP/HVPP/HVSP engines
    src/frontends/   shield (ZIF40/4053/OLED) and bare ATmega64A HVPP pin maps
    src/hal/         portable HAL boundary, AVR implementation, UI sink
  This sketch file is only the Arduino entry shim.
*/

/******************************************************************************
 *                           ZIF 40 connection
 *
 *
 *       PB   /------- PA -------\    /------- PC -------\    / PL \
 *        0  7  6  5  4  3  2  1  0  7  6  5  4  3  2  1  0  7  6  5
 *     40 | | | | | | | | | | H | | | | | | | | | | | | | | | | | | | 21
 *       +----------------------------------------------------------+
 *       |----------------------------------------+                 |
 *       |-------------------+                    |                 |
 *       |>      DIL 14      |   DIL 28           |   DIL 40        |
 *       |°------------------+                    |                 |
 *       |°---------------------------------------+                 |
 *       +°---------------------------------------------------------+
 *     1  H  |  |  H  |  |  |  |  H  H  |  |  |  |  |  |  |  |  |  | 20
 *        1  2  3  4  5  6  7  0  1  2  3  4  5  6  7  0  1  2  3  4
 *         \----- PF ------/    \------- PK -------/    \-- PL ---/
 *
 *
 *  o* pin 1 of ZIF40 is always pin 1 MCU package
 *  H* for this pins apply HV 12V
 ******************************************************************************
*/

#include "app/app.h"

void setup() {
  appInit();
}

void loop() {
  appPoll();
}
