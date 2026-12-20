/*
  package_db.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  ZIF package / HVPP pin profile tables and the pin preparation routines
  that were part of avr_setup.h.
*/

#pragma once

#include <stdint.h>

struct Session;

/* Prepare ISP pins for package index p (connect=false releases all pins). */
void setupISP(Session& s, uint8_t p, bool connect = true);

/*
  Load package/HVPP (or HVSP) pin profile p into the session and prepare the
  pins. Returns 1 for HVPP, 2 for HVSP, false/0 on error or disconnect.
*/
uint8_t setupHVxP(Session& s, uint8_t p, bool connect = true);
