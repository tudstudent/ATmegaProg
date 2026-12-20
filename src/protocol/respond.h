/*
  respond.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Shared 2-byte response helpers used by all command families. Every helper
  keeps msgBuffer[0] (the command echo) untouched and sets msgLength = 2.
*/

#pragma once

#include <stdint.h>

#include "../V2commands.h"
#include "../programmer/session.h"

// Reply [cmd, status] for the current command.
inline void respondStatus(Session& s, uint8_t status) {
  s.msgLength = 2;
  s.msgBuffer[1] = status;
}

// Reply [cmd, STATUS_CMD_OK].
inline void respondOk(Session& s) {
  respondStatus(s, STATUS_CMD_OK);
}

// Error reply [cmd, status]: also latch STKError to the command byte.
inline void respondError(Session& s, uint8_t status) {
  s.STKError = s.msgBuffer[0];
  respondStatus(s, status);
}

// Command failed: latch STKError and reply STATUS_CMD_FAILED.
inline void respondFailed(Session& s) {
  respondError(s, STATUS_CMD_FAILED);
}
