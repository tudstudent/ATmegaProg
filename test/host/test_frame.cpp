/*
  test_frame.cpp
  STK500v2 response framing / checksum tests (src/protocol/frame.cpp).
*/

#include <vector>

#include "V2commands.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "protocol/frame.h"
#include "test_runner.h"

namespace {

Session freshSession() {
  Session s;
  sessionInitDefaults(s);
  return s;
}

std::vector<uint8_t> encodeResponse(Session& s) {
  hosthal::reset();
  hosthal::clearSerialOut();
  frameSendResponse(s);
  return hosthal::takeSerialOut();
}

}  // namespace

TEST_CASE(frame_sign_on_response_golden_bytes) {
  Session s = freshSession();
  s.seqNum = 0x11;
  s.msgLength = 11;
  const uint8_t body[11] = {0x01, 0x00, 0x08, 'S', 'T', 'K',
                            '5',  '0',  '0',  '_',  '2'};
  for (int i = 0; i < 11; i++) s.msgBuffer[i] = body[i];

  std::vector<uint8_t> out = encodeResponse(s);
  std::vector<uint8_t> expected = {
      MESSAGE_START, 0x11, 0x00, 0x0B, TOKEN, 0x01, 0x00, 0x08,
      'S',           'T',  'K',  '5',  '0',   '0',  '_',  '2',
      0x12 /* XOR of all preceding bytes */};
  CHECK_BYTES_EQ(out, expected);
  CHECK_EQ((int)s.seqNum, 0x12);
}

TEST_CASE(frame_checksum_is_xor_of_header_and_body) {
  Session s = freshSession();
  s.seqNum = 0x42;
  s.msgLength = 4;
  s.msgBuffer[0] = 0x06;
  s.msgBuffer[1] = 0x00;
  s.msgBuffer[2] = 0xAB;
  s.msgBuffer[3] = 0xCD;

  std::vector<uint8_t> out = encodeResponse(s);
  CHECK_EQ((size_t)out.size(), (size_t)10);
  uint8_t expectedChecksum =
      (uint8_t)(MESSAGE_START ^ 0x42 ^ 0x00 ^ 0x04 ^ TOKEN ^ 0x06 ^ 0x00 ^ 0xAB ^ 0xCD);
  CHECK_EQ((int)out.back(), (int)expectedChecksum);
}

TEST_CASE(frame_empty_body_encoding) {
  Session s = freshSession();
  s.seqNum = 0x00;
  s.msgLength = 0;

  std::vector<uint8_t> out = encodeResponse(s);
  std::vector<uint8_t> expected = {MESSAGE_START, 0x00, 0x00, 0x00, TOKEN,
                                   (uint8_t)(MESSAGE_START ^ 0x00 ^ 0x00 ^ 0x00 ^ TOKEN)};
  CHECK_BYTES_EQ(out, expected);
  CHECK_EQ((int)s.seqNum, 1);
}

TEST_CASE(frame_max_body_length_header_encoding) {
  Session s = freshSession();
  s.seqNum = 0x7F;
  s.msgLength = 285;  // msgBuffer capacity
  for (int i = 0; i < 285; i++) s.msgBuffer[i] = (uint8_t)(i * 3 + 1);

  std::vector<uint8_t> out = encodeResponse(s);
  CHECK_EQ((size_t)out.size(), (size_t)(285 + 6));
  CHECK_EQ((int)out[2], 0x01);  // 285 = 0x011D
  CHECK_EQ((int)out[3], 0x1D);
  CHECK(testutil::frameIsValid(out));
  std::vector<uint8_t> expectedBody(s.msgBuffer, s.msgBuffer + 285);
  CHECK_BYTES_EQ(testutil::frameBody(out), expectedBody);
}

TEST_CASE(frame_sequence_number_wraps_at_8_bits) {
  Session s = freshSession();
  s.seqNum = 0xFF;
  s.msgLength = 2;
  s.msgBuffer[0] = 0x01;
  s.msgBuffer[1] = 0x00;

  std::vector<uint8_t> out = encodeResponse(s);
  CHECK_EQ((int)out[1], 0xFF);
  CHECK_EQ((int)s.seqNum, 0x00);
  CHECK(testutil::frameIsValid(out));

  s.msgLength = 2;
  out = encodeResponse(s);
  CHECK_EQ((int)out[1], 0x00);
  CHECK_EQ((int)s.seqNum, 0x01);
}
