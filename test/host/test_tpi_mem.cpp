/*
  test_tpi_mem.cpp
  TPI WRITE_MEM / READ_MEM tests via the bit-level FakeTpiTarget: pointer
  setup, NVMCMD word-write 0x1D with SST_PI low/high bytes, memory updates,
  busy polling/timeout, EVEN/truncated/oversize validation, read data order
  and post-increment, 256-byte read limit, PHY parity/stop-bit/timeout errors,
  and no pin activity on malformed requests.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "test_runner.h"
#include "commands_test_utils.h"
#include "xprog_test_utils.h"

using namespace xprogtest;
using cmdtest::fresh;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

namespace {

std::vector<uint8_t> suffixFrom(const FakeTpiTarget& target, size_t from) {
  const std::vector<uint8_t>& all = target.receivedBytes();
  return std::vector<uint8_t>(all.begin() + from, all.end());
}

std::vector<uint8_t> pointerBytes(uint16_t address) {
  return {0x68, (uint8_t)(address & 0xFF),
          0x69, (uint8_t)((address >> 8) & 0xFF)};
}

}  // namespace

TEST_CASE(tpi_write_memory_words_and_memory_effect) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x10);
  const size_t base = target.receivedBytes().size();
  hosthal::clearEvents();

  std::vector<uint8_t> out = testutil::send(
      s, 0x12,
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
       XPRG_WRITE_MODE_WRITE,
       0x00, 0x00, 0x12, 0x34, 0x00, 0x04,
       0x11, 0x22, 0x33, 0x44});
  expectXprog(out, 0x12, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK_EQ(target.pointer(), 0x1238);
  CHECK_EQ(target.mem(0x1234), 0x11);
  CHECK_EQ(target.mem(0x1235), 0x22);
  CHECK_EQ(target.mem(0x1236), 0x33);
  CHECK_EQ(target.mem(0x1237), 0x44);
  CHECK_EQ(target.wordWrites(), 2);
  CHECK_EQ(target.nvmCmd(), 0x00);
  CHECK_EQ(target.nvmCmdWrites(), 2);  // word-write + no-op
  CHECK_EQ(target.nvmcsrReads(), 3);   // after each word + after no-op

  std::vector<uint8_t> expected = pointerBytes(0x1234);
  const std::vector<uint8_t> tail = {
      0xF3, 0x1D,                   // SOUT NVMCMD <- word write
      0x64, 0x11, 0x64, 0x22, 0x72, // word 0 + busy poll
      0x64, 0x33, 0x64, 0x44, 0x72, // word 1 + busy poll
      0xF3, 0x00, 0x72};            // no-op + busy poll
  expected.insert(expected.end(), tail.begin(), tail.end());
  CHECK_BYTES_EQ(suffixFrom(target, base), expected);
}

TEST_CASE(tpi_write_memory_eeprom_and_mode_flags) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x14);
  const size_t base = target.receivedBytes().size();

  // Memory type EEPROM, writeMode ERASE|WRITE (0x03), 2 bytes at 0x00FE.
  std::vector<uint8_t> out = testutil::send(
      s, 0x16,
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_EEPROM,
       (uint8_t)(XPRG_WRITE_MODE_ERASE | XPRG_WRITE_MODE_WRITE),
       0x00, 0x00, 0x00, 0xFE, 0x00, 0x02, 0x5A, 0xA5});
  expectXprog(out, 0x16, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ(target.mem(0x00FE), 0x5A);
  CHECK_EQ(target.mem(0x00FF), 0xA5);
  CHECK_EQ(target.pointer(), 0x0100);
  CHECK_EQ(target.wordWrites(), 1);
  std::vector<uint8_t> expected = pointerBytes(0x00FE);
  const std::vector<uint8_t> tail = {0xF3, 0x1D, 0x64, 0x5A, 0x64, 0xA5,
                                     0x72, 0xF3, 0x00, 0x72};
  expected.insert(expected.end(), tail.begin(), tail.end());
  CHECK_BYTES_EQ(suffixFrom(target, base), expected);
}

TEST_CASE(tpi_write_memory_busy_polling_and_timeout) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x18);
  target.setBusyPolls(1);  // one busy NVMCSR read per word
  const size_t base = target.receivedBytes().size();
  hosthal::clearEvents();

  std::vector<uint8_t> out = testutil::send(
      s, 0x1A,
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
       XPRG_WRITE_MODE_WRITE,
       0x00, 0x00, 0x00, 0x10, 0x00, 0x02, 0xAA, 0xBB});
  expectXprog(out, 0x1A, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  // One word: busy then ready (2 reads); final no-op poll: 1 read.
  CHECK_EQ(target.nvmcsrReads(), 3);
  CHECK_EQ(target.mem(0x0010), 0xAA);
  CHECK_EQ(target.mem(0x0011), 0xBB);
  std::vector<uint8_t> expected = pointerBytes(0x0010);
  const std::vector<uint8_t> tail = {
      0xF3, 0x1D, 0x64, 0xAA, 0x64, 0xBB,
      0x72, 0x72,  // busy, ready
      0xF3, 0x00, 0x72};
  expected.insert(expected.end(), tail.begin(), tail.end());
  CHECK_BYTES_EQ(suffixFrom(target, base), expected);

  // Busy forever -> bounded timeout on the word poll; response TIMEOUT.
  Session s2 = fresh();
  FakeTpiTarget target2;
  enterTpi(s2, target2, 0x1C);
  target2.setBusyForever(true);
  out = testutil::send(
      s2, 0x1E,
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
       XPRG_WRITE_MODE_WRITE,
       0x00, 0x00, 0x00, 0x20, 0x00, 0x02, 0x11, 0x22});
  expectXprog(out, 0x1E, XPRG_CMD_WRITE_MEM, XPRG_ERR_TIMEOUT);
  CHECK_EQ(target2.nvmcsrReads(), 200);
  CHECK_EQ(target2.wordWrites(), 1);
  CHECK_EQ(target2.nvmCmd(), 0x1D);  // timed out before no-op cleanup
}

TEST_CASE(tpi_write_memory_malformed_rejected_without_activity) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x20);
  const size_t framesBefore = target.receivedBytes().size();
  const int pollsBefore = target.nvmcsrReads();

  const std::vector<uint8_t> valid = {
      CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
      XPRG_WRITE_MODE_WRITE,
      0x00, 0x00, 0x12, 0x34, 0x00, 0x04,
      0x11, 0x22, 0x33, 0x44};
  uint8_t seq = 0x22;
  for (size_t len = 2; len < 10; len++) {
    std::vector<uint8_t> body(valid.begin(), valid.begin() + len);
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_WRITE_MEM,
                          XPRG_ERR_FAILED);
  }
  // Odd length.
  expectXprogNoActivity(
      s, seq++,
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
       XPRG_WRITE_MODE_WRITE, 0, 0, 0, 0, 0, 3, 0x11, 0x22, 0x33},
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // Truncated data (len 2 but only one byte present).
  expectXprogNoActivity(
      s, seq++,
      {CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
       XPRG_WRITE_MODE_WRITE, 0, 0, 0, 0, 0, 2, 0x11},
      XPRG_CMD_WRITE_MEM, XPRG_ERR_FAILED);
  // Oversized even length (> 256), request body still <= 275.
  std::vector<uint8_t> big = {
      CMD_XPROG, XPRG_CMD_WRITE_MEM, XPRG_MEM_TYPE_APPL,
      XPRG_WRITE_MODE_WRITE, 0, 0, 0, 0, 0x01, 0x02};
  big.resize(10 + 258, 0x00);
  CHECK_EQ(big.size(), (size_t)268);
  expectXprogNoActivity(s, seq++, big, XPRG_CMD_WRITE_MEM,
                        XPRG_ERR_FAILED);
  CHECK_EQ(target.receivedBytes().size(), framesBefore);
  CHECK_EQ(target.nvmcsrReads(), pollsBefore);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
}

TEST_CASE(tpi_read_memory_data_pointer_and_limits) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x30);
  target.setMem(0x1234, 0xAA);
  target.setMem(0x1235, 0x55);
  target.setMem(0x1236, 0x01);
  const size_t base = target.receivedBytes().size();
  hosthal::clearEvents();

  std::vector<uint8_t> out = testutil::send(
      s, 0x32,
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
       0x00, 0x00, 0x12, 0x34, 0x00, 0x03});
  expectXprog(out, 0x32, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              {0xAA, 0x55, 0x01});
  CHECK_EQ(target.txFramingErrors(), 0);
  CHECK_EQ(target.pointer(), 0x1237);
  std::vector<uint8_t> expected = pointerBytes(0x1234);
  expected.insert(expected.end(), {0x24, 0x24, 0x24});
  CHECK_BYTES_EQ(suffixFrom(target, base), expected);

  // Zero-length read: pointer is still programmed, no SLD_PI frames sent,
  // response is [0x50, 0x05, OK].
  Session s0 = fresh();
  FakeTpiTarget target0;
  enterTpi(s0, target0, 0x34);
  const size_t base0 = target0.receivedBytes().size();
  out = testutil::send(
      s0, 0x36,
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
       0x00, 0x00, 0x12, 0x34, 0x00, 0x00});
  expectXprog(out, 0x36, XPRG_CMD_READ_MEM, XPRG_ERR_OK);
  CHECK_EQ(target0.pointer(), 0x1234);
  CHECK_BYTES_EQ(suffixFrom(target0, base0), pointerBytes(0x1234));

  // Max read length 256 accepted -> 259-byte response body.
  Session s2 = fresh();
  FakeTpiTarget target2;
  enterTpi(s2, target2, 0x38);
  target2.setMem(0x2000, 0x12);
  const size_t base2 = target2.receivedBytes().size();
  out = testutil::send(
      s2, 0x3A,
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
       0x00, 0x00, 0x20, 0x00, 0x01, 0x00});
  CHECK(testutil::frameIsValid(out));
  {
    std::vector<uint8_t> body = testutil::frameBody(out);
    CHECK_EQ(body.size(), (size_t)259);
    CHECK_EQ((int)body[0], CMD_XPROG);
    CHECK_EQ((int)body[1], XPRG_CMD_READ_MEM);
    CHECK_EQ((int)body[2], XPRG_ERR_OK);
    CHECK_EQ((int)body[3], 0x12);
    CHECK_EQ((int)body[4], 0xFF);
    CHECK_EQ((int)body[258], 0xFF);
  }
  CHECK_EQ(target2.pointer(), 0x2100);
  CHECK_EQ(target2.receivedBytes().size() - base2, (size_t)(4 + 256));
}

TEST_CASE(tpi_read_memory_malformed_and_limits_rejected) {
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x40);
  const size_t framesBefore = target.receivedBytes().size();

  const std::vector<uint8_t> valid = {
      CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
      0x00, 0x00, 0x12, 0x34, 0x00, 0x01};
  uint8_t seq = 0x42;
  for (size_t len = 2; len < 9; len++) {
    std::vector<uint8_t> body(valid.begin(), valid.begin() + len);
    expectXprogNoActivity(s, seq++, body, XPRG_CMD_READ_MEM,
                          XPRG_ERR_FAILED);
  }
  // Lengths above the 256-byte XPROG read limit.
  expectXprogNoActivity(
      s, seq++,
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
       0, 0, 0, 0, 0x01, 0x01},
      XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);  // 257
  expectXprogNoActivity(
      s, seq++,
      {CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
       0, 0, 0, 0, 0x01, 0x10},
      XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);  // 272
  CHECK_EQ(target.receivedBytes().size(), framesBefore);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
}

TEST_CASE(tpi_read_memory_phy_parity_stop_and_timeout_errors) {
  const std::vector<uint8_t> readOne = {
      CMD_XPROG, XPRG_CMD_READ_MEM, XPRG_MEM_TYPE_APPL,
      0x00, 0x00, 0x01, 0x00, 0x00, 0x01};

  // Response parity error -> XPRG_ERR_FAILED, no data bytes.
  Session s = fresh();
  FakeTpiTarget target;
  enterTpi(s, target, 0x50);
  target.setMem(0x0100, 0x55);
  target.corruptNextParity();
  std::vector<uint8_t> out = testutil::send(s, 0x52, readOne);
  expectXprog(out, 0x52, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);
  CHECK_EQ(target.txFramingErrors(), 0);

  // Response stop-bit error -> XPRG_ERR_FAILED, no data bytes.
  Session s2 = fresh();
  FakeTpiTarget target2;
  enterTpi(s2, target2, 0x54);
  target2.setMem(0x0100, 0x55);
  target2.corruptNextStop();
  out = testutil::send(s2, 0x56, readOne);
  expectXprog(out, 0x56, XPRG_CMD_READ_MEM, XPRG_ERR_FAILED);

  // No response at all -> 256 start-bit scan slots then XPRG_ERR_TIMEOUT.
  Session s3 = fresh();
  FakeTpiTarget target3;
  enterTpi(s3, target3, 0x58);
  target3.dropNextResponse();
  const int clocksBefore = target3.readClocks();
  out = testutil::send(s3, 0x5A, readOne);
  expectXprog(out, 0x5A, XPRG_CMD_READ_MEM, XPRG_ERR_TIMEOUT);
  CHECK_EQ(target3.readClocks() - clocksBefore, 256);
}

#endif  // SHIELD
