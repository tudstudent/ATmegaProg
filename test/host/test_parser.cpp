/*
  test_parser.cpp
  Hardened STK500v2 frame parser tests (src/protocol/parser.cpp).

  Spec locked here:
    - request body limit STK_MAX_REQUEST_BODY = 275; oversized header dropped;
    - zero-length body -> response body [0x00, STATUS_CMD_UNKNOWN], no handler;
    - bad checksum -> response body [ANSWER_CKSUM_ERROR, ANSWER_CKSUM_ERROR];
    - safe header resync on MESSAGE_START in GET_TOKEN / MSG_SIZE_1 and in
      MSG_SIZE_2 only when the combined length is oversized; GET_SEQ_NUM
      accepts any byte incl. 0x1B; body/checksum treat 0x1B as data;
    - unchanged 100 ms (wrap-safe, > 100) inter-byte timeout and seq echo.
*/

#include <cstring>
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

const std::vector<uint8_t>& signOnResponseBody() {
  static const std::vector<uint8_t> body = {CMD_SIGN_ON, STATUS_CMD_OK, 0x08,
                                            'S', 'T', 'K', '5', '0', '0', '_', '2'};
  return body;
}

void expectSignOnResponse(const std::vector<uint8_t>& out, uint8_t seq) {
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
  CHECK_BYTES_EQ(testutil::frameBody(out), signOnResponseBody());
}

struct Rng {
  uint32_t x;
  explicit Rng(uint32_t seed) : x(seed) {}
  uint32_t next() {
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
  }
};

// Session embedded between canary buffers to catch msgBuffer overruns.
struct GuardedSession {
  uint8_t pre[32];
  Session s;
  uint8_t post[32];
};

bool canariesIntact(const GuardedSession& g) {
  for (int i = 0; i < 32; i++) {
    if (g.pre[i] != 0xA5 || g.post[i] != 0xA5) return false;
  }
  return true;
}

bool parserInvariantsHold(const Session& s) {
  if (s.msgState > STK_PROCESS) return false;
  if (s.msgState != STK_MSG_SIZE_2 && s.msgLength > STK_MAX_REQUEST_BODY) return false;
  if (s.msgCPoint > s.msgLength) return false;
  if (s.msgState == STK_GET_DATA && !(s.msgLength > 0 && s.msgCPoint < s.msgLength)) {
    return false;
  }
  return true;
}

}  // namespace

TEST_CASE(parser_valid_frame_dispatches_and_responds) {
  Session s = fresh();
  hosthal::reset();
  std::vector<uint8_t> out = testutil::send(s, 0x31, {CMD_SIGN_ON});
  expectSignOnResponse(out, 0x31);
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
  expectSignOnResponse(r1, 0x40);
  CHECK(testutil::frameIsValid(r2));
  CHECK_EQ((int)testutil::frameSeq(r2), 0x41);
  CHECK_BYTES_EQ(testutil::frameBody(r2),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x10}));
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
  CHECK_BYTES_EQ(testutil::frameBody(r2),
                 (std::vector<uint8_t>{CMD_GET_PARAMETER, STATUS_CMD_OK, 0x02}));
}

TEST_CASE(parser_bad_token_and_oversize_drop_to_idle) {
  Session s = fresh();
  hosthal::reset();

  // 0x1B header with a bad TOKEN (not 0x1B) -> dropped to idle, no response.
  feedPartial(s, {MESSAGE_START, 0x22, 0x00, 0x05, 0x0F});
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK(hosthal::takeSerialOut().empty());

  // Header claiming 276 bytes (0x0114) and size-low != 0x1B -> idle.
  feedPartial(s, {MESSAGE_START, 0x33, 0x01, 0x14});
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK(hosthal::takeSerialOut().empty());

  // Any non-start bytes after the drop are ignored.
  feedPartial(s, std::vector<uint8_t>(8, 0x5A));
  CHECK_EQ((int)s.msgState, (int)STK_START);

  expectSignOnResponse(testutil::send(s, 0x34, {CMD_SIGN_ON}), 0x34);
}

TEST_CASE(parser_request_sequence_is_echoed_including_0x1b) {
  Session s = fresh();
  hosthal::reset();
  // 0x1B is a valid sequence number and must NOT be treated as a restart.
  for (uint8_t seq : {(uint8_t)0x00, (uint8_t)0x1B, (uint8_t)0x7F, (uint8_t)0xFF}) {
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
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_LOAD_ADDRESS, STATUS_CMD_OK}));
  CHECK_EQ(s.STKP_address, (uint32_t)0x1B1B1B1B);
  CHECK_EQ((int)s.msgState, (int)STK_START);
}

TEST_CASE(parser_header_resync_restarts_on_message_start_in_token_state) {
  // Header 1B 22 00 01 (body length 1) followed by 0x1B instead of TOKEN:
  // the 0x1B restarts header parsing and the remaining bytes are a valid frame.
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> stream = {MESSAGE_START, 0x22, 0x00, 0x01};
  std::vector<uint8_t> valid = testutil::buildFrame(0x33, {CMD_SIGN_ON});
  stream.insert(stream.end(), valid.begin(), valid.end());
  testutil::feed(s, stream);
  std::vector<uint8_t> out = hosthal::takeSerialOut();
  expectSignOnResponse(out, 0x33);
  CHECK_EQ((int)s.msgState, (int)STK_START);
}

TEST_CASE(parser_header_resync_restarts_on_message_start_in_size_high_state) {
  // 1B 22 then 0x1B where the size high byte belongs: 0x1B as size-high can
  // never be valid (>= 0x1B00 > 275), so it restarts the header.
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> stream = {MESSAGE_START, 0x22};
  std::vector<uint8_t> valid = testutil::buildFrame(0x33, {CMD_SIGN_ON});
  stream.insert(stream.end(), valid.begin(), valid.end());
  testutil::feed(s, stream);
  std::vector<uint8_t> out = hosthal::takeSerialOut();
  expectSignOnResponse(out, 0x33);
}

TEST_CASE(parser_header_resync_restarts_on_message_start_when_size_low_overflows) {
  // 1B 44 01 starts a 0x0100 (256) byte body; the following 0x1B makes
  // 0x011B = 283 > 275, so that 0x1B restarts the header instead of idling.
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> stream = {MESSAGE_START, 0x44, 0x01};
  std::vector<uint8_t> valid = testutil::buildFrame(0x45, {CMD_SIGN_ON});
  stream.insert(stream.end(), valid.begin(), valid.end());
  testutil::feed(s, stream);
  std::vector<uint8_t> out = hosthal::takeSerialOut();
  expectSignOnResponse(out, 0x45);
}

TEST_CASE(parser_valid_frame_with_size_low_0x1b_body_length_27) {
  // Size low 0x1B is valid when the combined length is small (27 == 0x001B);
  // 0x1B bytes inside the body are payload data.
  Session s = fresh();
  hosthal::reset();
  std::vector<uint8_t> body(27, 0);
  body[0] = CMD_SIGN_ON;
  for (size_t i = 1; i < body.size(); i++) body[i] = (uint8_t)i;
  body[5] = MESSAGE_START;
  body[13] = MESSAGE_START;
  body[26] = MESSAGE_START;
  std::vector<uint8_t> frame = testutil::buildFrame(0x47, body);
  CHECK_EQ((int)frame[2], 0x00);
  CHECK_EQ((int)frame[3], 0x1B);

  std::vector<uint8_t> out = testutil::send(s, 0x47, body);
  expectSignOnResponse(out, 0x47);
  CHECK_EQ((int)s.msgState, (int)STK_START);
}

TEST_CASE(parser_size_low_0x1b_with_bad_token_is_dropped) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  // Header 1B 48 00 1B (length 27) followed by token 0x0F (not 0x0E/0x1B).
  feedPartial(s, {MESSAGE_START, 0x48, 0x00, 0x1B, 0x0F});
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK(hosthal::takeSerialOut().empty());
  expectSignOnResponse(testutil::send(s, 0x49, {CMD_SIGN_ON}), 0x49);
}

TEST_CASE(parser_max_body_275_accepted_276_dropped) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();

  // 276-byte body header (0x0114) -> dropped at size-low byte (not 0x1B).
  feedPartial(s, {MESSAGE_START, 0x90, 0x01, 0x14});
  CHECK_EQ((int)s.msgState, (int)STK_START);
  feedPartial(s, std::vector<uint8_t>(10, 0x00));
  CHECK(hosthal::takeSerialOut().empty());

  // 275-byte body (0x0113) is accepted and delivered to the handler intact.
  std::vector<uint8_t> body(275, 0x00);
  body[0] = CMD_SIGN_ON;
  body[274] = 0xA5;
  std::vector<uint8_t> out = testutil::send(s, 0x91, body);
  expectSignOnResponse(out, 0x91);
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.msgBuffer[274], 0xA5);
}

TEST_CASE(parser_zero_length_body_returns_unknown_without_dispatch) {
  Session s = fresh();
  hosthal::reset();
  // Prime msgBuffer with a real command so stale-content dispatch is detectable.
  std::vector<uint8_t> out =
      testutil::send(s, 0x9E, {CMD_SET_PARAMETER, PARAM_VTARGET, 45});
  CHECK(testutil::frameIsValid(out));
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 45);

  hosthal::clearSerialOut();
  // Zero-length frame: 1B A0 00 00 0E cs (cs = 1B^A0^0E = B5).
  testutil::feed(s, {MESSAGE_START, 0xA0, 0x00, 0x00, TOKEN, 0xB5});
  // Response: seq A0, len 2, body [0x00, STATUS_CMD_UNKNOWN], checksum 7E.
  std::vector<uint8_t> expected = {MESSAGE_START, 0xA0, 0x00, 0x02, TOKEN,
                                   0x00, STATUS_CMD_UNKNOWN, 0x7E};
  CHECK_BYTES_EQ(hosthal::takeSerialOut(), expected);
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.msgLength, 0);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 45);  // stale SET_PARAMETER not re-run
  CHECK_EQ((int)s.STKError, 0);

  // Next valid frame works immediately (no timeout needed).
  expectSignOnResponse(testutil::send(s, 0xA1, {CMD_SIGN_ON}), 0xA1);
}

TEST_CASE(parser_zero_length_body_with_bad_checksum_returns_checksum_error) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  // Expected checksum is B5; send 00 instead -> checksum error, not [00,C9].
  testutil::feed(s, {MESSAGE_START, 0xA2, 0x00, 0x00, TOKEN, 0x00});
  std::vector<uint8_t> expected = {MESSAGE_START, 0xA2, 0x00, 0x02, TOKEN,
                                   ANSWER_CKSUM_ERROR, ANSWER_CKSUM_ERROR, 0xB5};
  CHECK_BYTES_EQ(hosthal::takeSerialOut(), expected);
  CHECK_EQ((int)s.msgState, (int)STK_START);
  expectSignOnResponse(testutil::send(s, 0xA3, {CMD_SIGN_ON}), 0xA3);
}

TEST_CASE(parser_bad_checksum_returns_ack_error_and_skips_handler) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> frame =
      testutil::buildFrame(0x80, {CMD_SET_PARAMETER, PARAM_VTARGET, 0x99});
  frame.back() ^= 0xFF;
  testutil::feed(s, frame);

  // Response: seq 80, len 2, body [B0, B0], checksum 97.
  std::vector<uint8_t> expected = {MESSAGE_START, 0x80, 0x00, 0x02, TOKEN,
                                   ANSWER_CKSUM_ERROR, ANSWER_CKSUM_ERROR, 0x97};
  CHECK_BYTES_EQ(hosthal::takeSerialOut(), expected);
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 50);  // handler must not run
  CHECK_EQ((int)s.STKError, 0);

  // Next valid frame works immediately.
  expectSignOnResponse(testutil::send(s, 0x81, {CMD_SIGN_ON}), 0x81);
}

TEST_CASE(parser_truncated_frame_yields_checksum_error_then_recovers) {
  // A truncated header/body swallows the beginning of the next frame as body
  // data (0x1B is data in GET_DATA), then reports a checksum error for the
  // truncated frame. The next complete frame afterwards is processed normally.
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  std::vector<uint8_t> stream = {MESSAGE_START, 0x60, 0x00, 0x05, TOKEN, 0x01, 0x00};
  std::vector<uint8_t> swallowed = testutil::buildFrame(0x61, {CMD_SIGN_ON});
  stream.insert(stream.end(), swallowed.begin(), swallowed.end());
  testutil::feed(s, stream);

  std::vector<uint8_t> expected = {MESSAGE_START, 0x60, 0x00, 0x02, TOKEN,
                                   ANSWER_CKSUM_ERROR, ANSWER_CKSUM_ERROR, 0x77};
  CHECK_BYTES_EQ(hosthal::takeSerialOut(), expected);
  CHECK_EQ((int)s.msgState, (int)STK_START);

  expectSignOnResponse(testutil::send(s, 0x62, {CMD_SIGN_ON}), 0x62);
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
  expectSignOnResponse(out, 0x20);
}

TEST_CASE(parser_inter_byte_timeout_101ms_discards_partial_frame) {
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

  expectSignOnResponse(testutil::send(s, 0x61, {CMD_SIGN_ON}), 0x61);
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
  expectSignOnResponse(out, 0x70);

  hosthal::advanceMs(0xFFFFFF00u);
  std::vector<uint8_t> frame2 = testutil::buildFrame(0x71, {CMD_SIGN_ON});
  feedPartial(s, std::vector<uint8_t>(frame2.begin(), frame2.begin() + 3));
  hosthal::advanceMs(0x200);  // crosses wrap, delta = 512 ms > 100 -> reset
  stk500v2Process(s, 0x00);
  CHECK_EQ((int)s.msgState, (int)STK_START);
  CHECK_EQ((int)s.msgLength, 0);
}

TEST_CASE(parser_stale_start_byte_is_cleared_by_timeout_then_frame_works) {
  Session s = fresh();
  hosthal::reset();
  hosthal::clearSerialOut();
  stk500v2Process(s, MESSAGE_START);
  CHECK_EQ((int)s.msgState, (int)STK_GET_SEQ_NUM);
  hosthal::advanceMs(101);
  expectSignOnResponse(testutil::send(s, 0x77, {CMD_SIGN_ON}), 0x77);
}

TEST_CASE(parser_fuzz_deterministic_invariants_and_recovery) {
  Rng rng(0x12345678u);
  for (int round = 0; round < 80; round++) {
    GuardedSession g;
    std::memset(&g, 0xA5, sizeof(g));
    sessionInitDefaults(g.s);
    hosthal::reset();
    hosthal::clearSerialOut();

    std::vector<uint8_t> stream;
    if (round % 3 == 0) {
      // Structured partially formed frame (random header/body truncation).
      uint16_t claimed = (uint16_t)(rng.next() % 320);
      stream.push_back(MESSAGE_START);
      stream.push_back((uint8_t)rng.next());
      stream.push_back((uint8_t)(claimed >> 8));
      stream.push_back((uint8_t)(claimed & 0xFF));
      stream.push_back((round % 2 == 0) ? TOKEN : (uint8_t)(rng.next() & 0xFF));
      size_t partial = rng.next() % 12;
      for (size_t i = 0; i < partial; i++) stream.push_back((uint8_t)rng.next());
    } else if (round % 3 == 1) {
      // Raw random bytes.
      size_t len = 1 + (rng.next() % 48);
      for (size_t i = 0; i < len; i++) stream.push_back((uint8_t)rng.next());
    } else {
      // False headers interleaved with random noise, biased towards 0x1B/TOKEN.
      size_t len = 8 + (rng.next() % 24);
      for (size_t i = 0; i < len; i++) {
        uint32_t r = rng.next();
        switch (r % 6) {
          case 0: stream.push_back(MESSAGE_START); break;
          case 1: stream.push_back(TOKEN); break;
          case 2: stream.push_back(0x00); break;
          default: stream.push_back((uint8_t)(r >> 8)); break;
        }
      }
    }

    for (uint8_t b : stream) {
      stk500v2Process(g.s, b);
      if (!parserInvariantsHold(g.s)) {
        FAIL_MSG("parser invariants violated while feeding fuzz stream");
        break;
      }
    }
    if (!canariesIntact(g)) {
      FAIL_MSG("Session guard canaries corrupted by fuzz stream");
    }

    // Any partial state must be abandoned by the 100 ms inter-byte timeout and
    // a following valid SIGN_ON frame must parse and respond.
    hosthal::advanceMs(101);
    hosthal::clearSerialOut();
    uint8_t seq = (uint8_t)(0x80 + round);
    std::vector<uint8_t> out = testutil::send(g.s, seq, {CMD_SIGN_ON});
    CHECK(testutil::frameIsValid(out));
    if (testutil::frameIsValid(out)) {
      CHECK_EQ((int)testutil::frameSeq(out), (int)seq);
      CHECK_BYTES_EQ(testutil::frameBody(out), signOnResponseBody());
    }
    CHECK_EQ((int)g.s.msgState, (int)STK_START);
    if (!canariesIntact(g)) {
      FAIL_MSG("Session guard canaries corrupted after recovery");
    }
  }
}
