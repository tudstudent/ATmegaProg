/*
  app_shield.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Shield-only setup/loop body (OLED/keys/package detection state machine).
*/

#pragma once

struct Session;

void appShieldInit(Session& s);
void appShieldPoll(Session& s);
