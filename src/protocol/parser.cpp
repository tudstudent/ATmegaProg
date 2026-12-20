/*
  parser.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  STK500v2 frame parser, moved verbatim from stk500v2_process() in
  stk500v2.h. Behavior unchanged (including the quirks of this branch).
*/

#include "../V2commands.h"
#include "../programmer/session.h"
#include "../hal/hal.h"
#include "commands.h"
#include "frame.h"
#include "parser.h"

void stk500v2Process(Session& s, uint8_t ch) {
//                                                          if (STKdump) lcdPrintHex(ch);

  // Inter-byte timeout: abandon a partial STK500v2 packet after 100 ms so
  // a dropped byte cannot leave the parser wedged until the next command.
  uint32_t now = halMillis();
  if (s.msgState != STK_START && (now - s.msgLastByteMs) > 100UL) {
    s.msgState = STK_START;
    s.msgCPoint = 0;
    s.msgLength = 0;
  }
  s.msgLastByteMs = now;

  if (s.msgState != STK_START && s.msgState != STK_GET_CHECK) {
    s.msgChecksum ^= ch;
  }

  switch (s.msgState) {
    case STK_START:
      if (ch != MESSAGE_START) break; // no start sign
      s.msgState = STK_GET_SEQ_NUM;
      s.msgChecksum = ch ^ 0;
      break;

    case STK_GET_SEQ_NUM:
      // if (ch != seqNum +1 && progMode) {
      // msgState = STK_START;         // seqNum not increment +1 -> DROP
      // } else {
        s.seqNum = ch;
        s.msgState = STK_MSG_SIZE_1;
      // }
      break;

    case STK_MSG_SIZE_1:
      s.msgLength = ch * 256;
      s.msgState = STK_MSG_SIZE_2;
      break;

    case STK_MSG_SIZE_2:
      s.msgLength += ch;
      if (s.msgLength > 285) {
        s.msgState = STK_START;         // big packet -> DROP
      } else {
        s.msgState = STK_GET_TOKEN;
      }
      break;

    case STK_GET_TOKEN:
      if (ch != TOKEN) {              // valid token -> DROP
        s.msgState = STK_START;
      } else {
        s.msgState = STK_GET_DATA;
        s.msgCPoint = 0;
      }
      break;

    case STK_GET_DATA:
      s.msgBuffer[s.msgCPoint] = ch;
      s.msgCPoint++;
      if (s.msgCPoint == s.msgLength) {
        s.msgState = STK_GET_CHECK;
      }
      break;

    case STK_GET_CHECK:
      if (s.msgChecksum != ch) {        // valid checksum
        s.msgState = STK_START;
      } else {
        s.msgState = STK_PROCESS;
        stk500v2Commands(s);          // execute command
        frameSendResponse(s);
        s.msgState = STK_START;
      }
      break;

    default:
      s.msgState = STK_START;
      break;
  }
}
