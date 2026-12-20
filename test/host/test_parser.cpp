/*
  test_parser.cpp
  BASELINE CHARACTERIZATION of src/protocol/parser.cpp (as of b12558f).

  These tests intentionally lock the CURRENT parser behavior, including its
  known quirks (zero-length body wedging, silent checksum drop, no mid-frame
  resync). Branch 3 (parser hardening) is expected to update the tests marked
  "BASELINE:" when the hardened spec lands.
*/

#include <vector>

#include "V2commands.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "protocol/parser.h"
#include "test_runner.h"

namespace {

Session fresh() {
  Session s;
  sessionInitDefaults(s);
  return s;
}

void feedPartial(Session& s, const std::vector<uint8_t>& bytes) {
  for (uint8_t b : bytes) stk500v2Process(s, b);
}

}  // namespace

TEST_CASE(parser_valid_frame_dispatches_and_responds) {
  Session s = fresh();
  hosthal::reset();
  std::vector<uint8_t> out = testutil::send(s, 0x31, {CMD_SIGN_ON});

  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x31);
  std::vector<uint8_t> expectedBody = {CMD_SIGN_ON, STATUS_CMD_OK, 0x08,
                                       'S', 'T', 'K', '5', '0', '0', '_', '2'};
  CHECK_BYTES_EQ(testutil::frameBody(out), expectedBody);
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.seqNum, 0x32);
}

TEST_CASE(parser_concatenated_frames_in_one_stream) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> stream = testutil::buildFrame(0x40, {CMD_SIGN_ON});
  std::vector<uint8_t> f2 =
      testutil::buildFrame(0x41, {CMD_GET_PARAMETER, PARAM_BUILD_NUMBER_LOW});
  stream.insert(stream.end(), f2.begin(), f2.end());

  testutil::feed(s, stream);
  std::vector<uint8_t> out = hosthal::takeSerialOut();
  CHECK_EQ((size_t)out.size(), (size_t)(17 + 9));

  std::vector<uint8_t> r1(out.begin(), out.begin() + 17);
  std::vector<uint8_t> r2(out.begin() + 17, out.end());
  CHECK(testutil::frameIsValid(r1));
  CHECK(testutil::frameIsValid(r2));
  CHECK_EQ((int)testutil::frameSeq(r1), 0x40);
  CHECK_EQ((int)testutil::frameSeq(r2), 0x41);
  CHECK_BYTES_EQ(testutil::frameBody(r2), (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x10}));
  CHECK_EQ((int)s.seqNum, 0x42);
}

TEST_CASE(parser_garbage_bytes_ignored_before_and_between_frames) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> stream = {0x00, 0xFF, 0x55};
  std::vector<uint8_t> f1 = testutil::buildFrame(0x10, {CMD_SIGN_ON});
  stream.insert(stream.end(), f1.begin(), f1.end());
  stream.push_back(0xAA);
  stream.push_back(0x00);
  std::vector<uint8_t> f2 = testutil::buildFrame(0x11, {CMD_GET_PARAMETER, PARAM_HW_VER});
  stream.insert(stream.end(), f2.begin(), f2.end());

  testutil::feed(s, stream);
  std::vector<uint8_t> out = hosthal::takeSerialOut();
  CHECK_EQ((size_t)out.size(), (size_t)(17 + 9));
  std::vector<uint8_t> r2(out.begin() + 17, out.end());
  CHECK(testutil::frameIsValid(r2));
  CHECK_EQ((int)testutil::frameSeq(r2), 0x11);
  CHECK_BYTES_EQ(testutil::frameBody(r2), (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x02}));
}

TEST_CASE(parser_false_start_and_bad_token_or_oversize_header_dropped) {
  Session s = fresh();
  hosthal::reset();

  // 0x1B followed by header with a bad TOKEN -> dropped.
  feedPartial(s, {MESSAGE_START, 0x22, 0x00, 0x05, 0x0F});
  CHECK_EQ((int)s.msgState, (int)STK_START);

  // 0x1B header claiming 0x0120 = 288 bytes (> 285) -> dropped at size byte.
  feedPartial(s, {MESSAGE_START, 0x33, 0x01, 0x20});
  CHECK_EQ((int)s.msgState, (int)STK_START);

  std::vector<uint8_t> out = testutil::send(s, 0x34, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x34);
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_SIGN_ON, STATUS_CMD_OK, 0x08, 'S', 'T', 'K', '5', '0', '0', '_', '2'}));
}

TEST_CASE(parser_request_sequence_is_echoed) {
  Session s = fresh();
  hosthal::reset();
  for (uint8_t seq : {(uint8_t)0x00, (uint8_t)0x7F, (uint8_t)0xFF}) {
    std::vector<uint8_t> out = testutil::send(s, seq, {CMD_GET_PARAMETER, PARAM_SW_MAJOR});
    CHECK(testutil::frameIsValid(out));
    CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x02}));
    CHECK_EQ((int)s.seqNum, (int)(uint8_t)(seq + 1));
  }
}

TEST_CASE(parser_start_byte_inside_payload_is_data) {
  Session s = fresh();
  hosthal::reset();
  std::vector<uint8_t> out = testutil::send(
      s, 0x12, {CMD_LOAD_ADDRESS, MESSAGE_START, MESSAGE_START, MESSAGE_START, MESSAGE_START});
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out), (std::vector<uint8_t>{CMD_LOAD_ADDRESS, STATUS_CMD_OK}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x1B1B1B1B);
}

TEST_CASE(parser_inter_byte_gap_up_to_100ms_is_accepted) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> frame = testutil::buildFrame(0x20, {CMD_SIGN_ON});
  for (size_t i = 0; i < frame.size(); i++) {
    if (i > 0) hosthal::advanceMs(100);  // exactly 100 ms: not > 100
    stk500v2Process(s, frame[i]);
  }
  std::vector<uint8_t> out = hosthal::takeSerialOut();
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x20);
}

TEST_CASE(parser_BASELINE_inter_byte_timeout_101ms_discards_partial_frame) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> frame = testutil::buildFrame(0x50, {CMD_SIGN_ON});
  feedPartial(s, std::vector<uint8_t>(frame.begin(), frame.begin() + 4));
  CHECK_EQ((int)s.msgState, (int)STK_GET_TOKEN);

  hosthal::advanceMs(101);
  stk500v2Process(s, 0x00);  // any byte triggers the timeout reset first
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.msgCPoint, 0);
  CHECK_EQ((int)s.msgLength, 0);
  CHECK(hosthal::takeSerialOut().empty());

  std::vector<uint8_t> out = testutil::send(s, 0x51, {CMD_GET_PARAMETER, PARAM_SW_MINOR});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x51);
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x0A}));
}

TEST_CASE(parser_inter_byte_gap_of_101ms_between_frame_bytes_times_out) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> frame = testutil::buildFrame(0x60, {CMD_SIGN_ON});
  stk500v2Process(s, frame[0]);
  hosthal::advanceMs(101);
  stk500v2Process(s, frame[1]);  // timeout resets first; this byte is garbage
  CHECK_EQ((int)s.msgState, (int)STK_START);
  for (size_t i = 2; i < frame.size(); i++) stk500v2Process(s, frame[i]);
  CHECK(hosthal::takeSerialOut().empty());

  std::vector<uint8_t> out = testutil::send(s, 0x61, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x61);
}

TEST_CASE(parser_timeout_arithmetic_is_wrap_safe_across_millis_rollover) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  hosthal::advanceMs(0xFFFFFFF0u);
  std::vector<uint8_t> frame = testutil::buildFrame(0x70, {CMD_SIGN_ON});
  feedPartial(s, std::vector<uint8_t>(frame.begin(), frame.begin() + 4));
  hosthal::advanceMs(0x20);  // crosses the 32-bit millis wrap, delta = 32 ms
  for (size_t i = 4; i < frame.size(); i++) stk500v2Process(s, frame[i]);
  std::vector<uint8_t> out = hosthal::takeSerialOut();
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x70);

  hosthal::advanceMs(0xFFFFFF00u);
  std::vector<uint8_t> frame2 = testutil::buildFrame(0x71, {CMD_SIGN_ON});
  feedPartial(s, std::vector<uint8_t>(frame2.begin(), frame2.begin() + 3));
  hosthal::advanceMs(0x200);  // crosses wrap, delta = 512 ms > 100 -> reset
  stk500v2Process(s, 0x00);
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.msgLength, 0);
}

TEST_CASE(parser_bad_checksum_dropped_silently_BASELINE) {
  // BASELINE: no ANSWER_CKSUM_ERROR response is sent; frame is dropped and
  // the parser returns to idle. Branch 3 changes this to a checksum error
  // response.
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> frame = testutil::buildFrame(0x80, {CMD_SIGN_ON});
  frame.back() ^= 0xFF;
  testutil::feed(s, frame);
  CHECK(hosthal::takeSerialOut().empty());
  CHECK_EQ((int)s.msgState, (int)STK_START);

  std::vector<uint8_t> out = testutil::send(s, 0x81, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x81);
}

TEST_CASE(parser_body_length_286_is_dropped_285_is_accepted) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();

  // Oversized: header claims 286 bytes; parser drops at the size check and
  // ignores the following non-start bytes.
  std::vector<uint8_t> oversize = {MESSAGE_START, 0x90, 0x01, 0x1E, TOKEN};
  testutil::feed(s, oversize);
  testutil::feed(s, std::vector<uint8_t>(10, 0x00));
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK(hosthal::takeSerialOut().empty());

  // Boundary: 285-byte body is accepted (msgBuffer capacity), handler replies.
  std::vector<uint8_t> body(285, 0x00);
  body[0] = CMD_SIGN_ON;
  std::vector<uint8_t> out = testutil::send(s, 0x91, body);
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x91);
  CHECK_EQ((int)s.msgState, (int)STK_START);
}

TEST_CASE(parser_zero_length_body_wedges_until_timeout_BASELINE) {
  // BASELINE: a zero-length body frame (1B seq 00 00 0E cs) enters
  // STK_GET_DATA with msgLength == 0. The checksum byte is stored as data and
  // no response is produced; the parser only recovers via the 100 ms timeout.
  // Branch 3 must reject zero-length bodies safely instead.
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  uint8_t seq = 0xA0;
  uint8_t cs = (uint8_t)(MESSAGE_START ^ seq ^ 0x00 ^ 0x00 ^ TOKEN);
  testutil::feed(s, std::vector<uint8_t>{MESSAGE_START, seq, 0x00, 0x00, TOKEN, cs});

  CHECK(hosthal::takeSerialOut().empty());
  CHECK_EQ((int)s.msgLength, 0);
  CHECK_EQ((int)s.msgState, (int)STK_GET_DATA);
  CHECK_EQ((int)s.msgCPoint, 1);  // the checksum byte was consumed as body data

  hosthal::advanceMs(101);
  stk500v2Process(s, 0x00);  // timeout resets state first; 0x00 is garbage
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.msgCPoint, 0);
  CHECK_EQ((int)s.msgLength, 0);

  std::vector<uint8_t> out = testutil::send(s, 0xA1, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0xA1);
}

TEST_CASE(parser_truncated_frame_swallows_following_frame_BASELINE) {
  // BASELINE: there is no MESSAGE_START resync inside a frame body. A
  // truncated frame that claims more body bytes than supplied consumes the
  // next frame's bytes as its own payload/checksum; that next frame is lost.
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> stream = {MESSAGE_START, 0x60, 0x00, 0x05, TOKEN, 0x01, 0x00};
  std::vector<uint8_t> swallowed = testutil::buildFrame(0x61, {CMD_SIGN_ON});
  stream.insert(stream.end(), swallowed.begin(), swallowed.end());
  testutil::feed(s, stream);

  CHECK(hosthal::takeSerialOut().empty());
  CHECK_EQ((int)s.msgState, (int)STK_START);

  // A complete frame after that is processed normally.
  std::vector<uint8_t> out = testutil::send(s, 0x62, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x62);
}

TEST_CASE(parser_invalid_frame_without_checksum_match_keeps_idle) {
  Session s = fresh();
  hosthal::reset();
  // A lone 0x1B at the end of a chunk leaves the parser waiting for seq; the
  // next valid frame still parses because its first byte is consumed as seq
  // only if it arrives without timeout. Feed 0x1B, then wait >100 ms, then a
  // valid frame: the stale 0x1B is discarded by timeout and the frame works.
  hosthal::clearSerialOut();
  stk500v2Process(s, MESSAGE_START);
  CHECK_EQ((int)s.msgState, (int)STK_GET_SEQ_NUM);
  hosthal::advanceMs(101);
  std::vector<uint8_t> out = testutil::send(s, 0x77, {CMD_SIGN_ON});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), 0x77);
}
