/*
  parser.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Byte-fed STK500v2 frame parser state machine (formerly stk500v2_process
  in stk500v2.h). Semantics unchanged, including the 100 ms inter-byte
  timeout and silent drop on checksum error.
*/

#pragma once

#include <stdint.h>

struct Session;

#define STK_START           0
#define STK_GET_SEQ_NUM     1
#define STK_MSG_SIZE_1      2
#define STK_MSG_SIZE_2      3
#define STK_GET_TOKEN       4
#define STK_GET_DATA        5
#define STK_GET_CHECK       6
#define STK_PROCESS         7

/* Feed one received byte; dispatches a command and sends the response when a frame completes. */
void stk500v2Process(Session& s, uint8_t ch);
