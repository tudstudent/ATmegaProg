/*
  parser.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  Byte-fed STK500v2 frame parser state machine.

  Wire format:
    MESSAGE_START | seq | size_hi | size_lo | TOKEN | body[size] | checksum
  where checksum is the XOR of every preceding byte (including MESSAGE_START
  and TOKEN) and the request sequence number is echoed in every response.

  Hardened parser rules:
  - Request body limit is STK_MAX_REQUEST_BODY (275 bytes, the AVR068/STK500
    hardware limit). A header advertising more is a header error: it is
    dropped to idle without a response (or restarted, see resync below).
    Session::msgBuffer is larger (285 bytes), but the parser never accepts or
    forwards more than 275 request body bytes.
  - Zero-length body: such a frame still carries TOKEN and a checksum. After
    a valid TOKEN the parser moves straight to the checksum state (there is
    no data byte to wait for). On a valid checksum no command handler is
    dispatched (msgBuffer would still hold stale bytes from the previous
    command); the parser sends a response with the request's seq and the
    2-byte body [0x00, STATUS_CMD_UNKNOWN] and returns to idle.
  - Bad checksum: no command handler is dispatched; the parser sends a
    response with the request's seq and the 2-byte body
    [ANSWER_CKSUM_ERROR, ANSWER_CKSUM_ERROR] (0xB0, 0xB0) and returns to
    idle. The sequence number is echoed in both error responses just like in
    normal responses (frameSendResponse increments Session::seqNum after
    sending, as usual).
  - Header resync (safe subset that cannot break a valid frame):
      * GET_TOKEN: MESSAGE_START in place of TOKEN restarts header parsing at
        that byte (bad tokens != 0x1B drop to idle).
      * MSG_SIZE_1: a 0x1B high size byte would always exceed 275, so it
        restarts header parsing at that byte.
      * MSG_SIZE_2: if the combined length exceeds 275, a current byte equal
        to MESSAGE_START restarts header parsing from it; any other oversized
        header byte drops to idle. A 0x1B size-low byte with a small combined
        length (e.g. 27 = 0x001B) is a normal, valid length.
      * GET_SEQ_NUM accepts any byte (including 0x1B) as the sequence number.
      * GET_DATA and GET_CHECK treat 0x1B as ordinary body data/checksum; a
        frame truncated into the next one is reported as a checksum error for
        the first frame rather than resynced in the middle of a body.
  - Inter-byte timeout: a partial frame is abandoned after more than 100 ms
    without a byte (wrap-safe 32-bit millis subtraction); the byte that
    triggers the timeout is then processed as idle input, so a following
    MESSAGE_START starts a fresh frame.

  STK_PROCESS is the transient state used while a command is executed.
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

/* AVR068 / STK500 standard maximum request body size (Session::msgBuffer is
   285 bytes; oversized requests are rejected while parsing the header). */
#define STK_MAX_REQUEST_BODY 275

/* Feed one received byte; dispatches a command and sends the response when a frame completes. */
void stk500v2Process(Session& s, uint8_t ch);
