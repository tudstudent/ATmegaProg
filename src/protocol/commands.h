/*
  commands.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  STK500v2 command dispatcher (general, ISP, HVPP, HVSP) and the internal
  signature read helpers used by the shield UI.
*/

#pragma once

#include <stdint.h>

struct Session;

/* Execute the command in s.msgBuffer[0], filling s.msgBuffer/s.msgLength with the response. */
bool stk500v2Commands(Session& s);

/* Internal helpers used by the shield UI (synthesize commands in msgBuffer). */
void signatureReadISP(Session& s);
void signatureReadOLD(Session& s);
