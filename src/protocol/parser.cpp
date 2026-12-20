/*
  parser.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Hardened STK500v2 frame parser. See parser.h for the rules (275-byte body
  limit, zero-length and checksum-error responses, safe header resync,
  100 ms inter-byte timeout).
*/

#include "../V2commands.h"
#include "../programmer/session.h"
#include "../hal/hal.h"
#include "commands.h"
#include "frame.h"
#include "parser.h"

namespace {

// Drop any in-progress frame and return to idle.
void resetToIdle(Session& s) {
  s.msgState = STK_START;
  s.msgCPoint = 0;
  s.msgLength = 0;
  s.msgChecksum = 0;
}

// Start a new header with MESSAGE_START already consumed (used from idle and
// for header resync). MESSAGE_START is part of the frame checksum.
void startHeader(Session& s) {
  s.msgState = STK_GET_SEQ_NUM;
  s.msgCPoint = 0;
  s.msgLength = 0;
  s.msgChecksum = MESSAGE_START;
}

// Send a 2-byte response body ([b0, b1]) for the current request sequence
// number (parser errors, zero-length body) without running any handler, then
// return to idle.
void sendTwoByteResponse(Session& s, uint8_t b0, uint8_t b1) {
  s.msgLength = 2;
  s.msgBuffer[0] = b0;
  s.msgBuffer[1] = b1;
  frameSendResponse(s);
  resetToIdle(s);
}

}  // namespace

void stk500v2Process(Session& s, uint8_t ch) {
  // Inter-byte timeout: abandon a partial STK500v2 packet after 100 ms so
  // a dropped byte cannot leave the parser wedged until the next command.
  uint32_t now = halMillis();
  if (s.msgState != STK_START && (now - s.msgLastByteMs) > 100UL) {
    resetToIdle(s);
  }
  s.msgLastByteMs = now;

  // Every byte after MESSAGE_START and before the checksum byte contributes
  // to the XOR checksum (GET_CHECK compares it instead).
  if (s.msgState != STK_START && s.msgState != STK_GET_CHECK) {
    s.msgChecksum ^= ch;
  }

  switch (s.msgState) {
    case STK_START:
      if (ch == MESSAGE_START) startHeader(s);
      break;

    case STK_GET_SEQ_NUM:
      // Any byte (including MESSAGE_START) is a valid sequence number.
      s.seqNum = ch;
      s.msgState = STK_MSG_SIZE_1;
      break;

    case STK_MSG_SIZE_1:
      if (ch == MESSAGE_START) {
        // 0x1B in the high size byte implies >= 0x1B00 > 275: never valid,
        // so treat it as the start of a new header.
        startHeader(s);
      } else {
        s.msgLength = (uint16_t)ch << 8;
        s.msgState = STK_MSG_SIZE_2;
      }
      break;

    case STK_MSG_SIZE_2: {
      uint16_t len = (uint16_t)(s.msgLength + ch);
      if (len > STK_MAX_REQUEST_BODY) {
        // Oversized header. If this byte is MESSAGE_START (e.g. a false
        // header 1B seq 01 followed by 1B), restart from it; otherwise idle.
        if (ch == MESSAGE_START) startHeader(s);
        else resetToIdle(s);
      } else {
        s.msgLength = len;
        s.msgState = STK_GET_TOKEN;
      }
      break;
    }

    case STK_GET_TOKEN:
      if (ch != TOKEN) {
        if (ch == MESSAGE_START) startHeader(s);
        else resetToIdle(s);
      } else {
        s.msgCPoint = 0;
        // Zero-length body: TOKEN is the last byte before the checksum, so
        // go straight to GET_CHECK instead of waiting for body data.
        s.msgState = (s.msgLength == 0) ? STK_GET_CHECK : STK_GET_DATA;
      }
      break;

    case STK_GET_DATA:
      // msgLength <= STK_MAX_REQUEST_BODY < sizeof(msgBuffer), and
      // msgCPoint < msgLength whenever this state is entered.
      s.msgBuffer[s.msgCPoint++] = ch;
      if (s.msgCPoint == s.msgLength) {
        s.msgState = STK_GET_CHECK;
      }
      break;

    case STK_GET_CHECK:
      if (s.msgChecksum != ch) {
        // Bad checksum: report ANSWER_CKSUM_ERROR, never dispatch the command.
        sendTwoByteResponse(s, ANSWER_CKSUM_ERROR, ANSWER_CKSUM_ERROR);
      } else if (s.msgLength == 0) {
        // Zero-length body: never dispatch a handler (msgBuffer is stale).
        sendTwoByteResponse(s, 0x00, STATUS_CMD_UNKNOWN);
      } else {
        s.msgState = STK_PROCESS;
        stk500v2Commands(s);          // execute command
        frameSendResponse(s);
        resetToIdle(s);
      }
      break;

    default:
      resetToIdle(s);
      break;
  }
}
