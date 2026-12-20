/*
  frame.cpp
  part of ATmegaProg-fixture (derived from rocob/ATmegaProg)

  STK500v2 response framing, moved verbatim from messageSend()/sendchar()
  in stk500v2.h. Output goes through the HAL serial byte stream.
*/

#include "../V2commands.h"
#include "../programmer/session.h"
#include "../hal/hal.h"
#include "frame.h"

void frameSendResponse(Session& s) {
  halSerialWrite(MESSAGE_START);
  uint8_t checksum = MESSAGE_START ^ 0;

  halSerialWrite(s.seqNum);
  checksum ^= s.seqNum;

  uint8_t c = ((s.msgLength >> 8) & 0xFF);
  halSerialWrite(c);
  checksum ^= c;

  c = s.msgLength & 0x00FF;
  halSerialWrite(c);
  checksum ^= c;

  halSerialWrite(TOKEN);
  checksum ^= TOKEN;

  for (uint16_t i = 0; i < s.msgLength; i++) {
    c = s.msgBuffer[i];
    halSerialWrite(c);
    checksum ^= c;
  }
  halSerialWrite(checksum);
  s.seqNum++;
}
