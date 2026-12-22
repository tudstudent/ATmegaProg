/*
  prog_device_apply.h
  part of ATmegaProg-fixture

  Binds a built-in prog_device_db entry to the active Session, applying only
  fields the host has not explicitly supplied via XPROG_CMD_SET_PARAM.
*/

#pragma once

#include "prog_device_db.h"

struct Session;

#define PROG_DEV_KIND_NONE      0
#define PROG_DEV_KIND_XMEGA     1
#define PROG_DEV_KIND_UPDI      2
#define PROG_DEV_KIND_DEBUGWIRE 3
#define PROG_DEV_KIND_JTAG      4  /* classic AVR JTAG (programming/BS/OCD) */

void progDbClearSelection(Session& s);
bool progDbApplyXmega(Session& s, uint16_t idx);
bool progDbApplyUpdi(Session& s, uint16_t idx);
bool progDbApplyDebugWire(Session& s, uint16_t idx);
bool progDbApplyJtag(Session& s, uint16_t idx);
