/*
  frame.h
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  STK500v2 response framing (formerly messageSend()/sendchar() in stk500v2.h).
*/

#pragma once

struct Session;

/*
  Send the response stored in s.msgBuffer[0..s.msgLength-1]:
    MESSAGE_START, seqNum, len hi, len lo, TOKEN, body..., XOR checksum
  and increment s.seqNum.
*/
void frameSendResponse(Session& s);
