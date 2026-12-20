/*
  test_isp_multi_poll.cpp
  ISP chip erase delay/poll, fuse/lock/signature/OSCCAL pollIndex response
  selection, SPI_MULTI bounded rxStart/extra-zero-clock semantics, LEAVE and
  shield UI signature helper tests.
*/

#include "isp_test_utils.h"
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "protocol/commands.h"
#endif

using namespace isptest;
using cmdtest::expectSimpleResponse;

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(isp_chip_erase_delay_and_poll) {
  // method 0: send command bytes 3..6, delay eraseDelay ms.
  Session s = preparedIsp();
  hosthal::setSpiFixedResponse(0xFF);
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0x50, {CMD_CHIP_ERASE_ISP, 5, 0, 0xAC, 0x80, 0x00, 0x00});
  expectBody(out, 0x50, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m1 = {0xAC, 0x80, 0x00, 0x00};
  CHECK_BYTES_EQ(spiMosi(), m1);
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(5) >= 0);

  // method 0 with eraseDelay 0: no ms delay, still OK.
  s = preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s, 0x51, {CMD_CHIP_ERASE_ISP, 0, 0, 0xAC, 0x80, 0, 0});
  expectBody(out, 0x51, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  CHECK_EQ(countDelayMs(), 0);

  // method 1: poll 0xF0 until nonzero; ready on first poll (eraseDelay 0
  // must not cause a false timeout).
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  hosthal::clearEvents();
  out = testutil::send(s, 0x52, {CMD_CHIP_ERASE_ISP, 0, 1, 0xAC, 0x80, 0, 0});
  expectBody(out, 0x52, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m2 = {0xAC, 0x80, 0, 0, 0xF0, 0, 0, 0};
  CHECK_BYTES_EQ(spiMosi(), m2);
  CHECK_EQ(countDelayMs(), 0);
  CHECK_EQ(countDelayUs(10), 0);

  // method 1: busy (0) once, then ready (nonzero); one 10 us poll gap.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x01);
  hosthal::queueSpiResponse(std::vector<uint8_t>(8, 0));  // cmd + poll1 busy
  hosthal::clearEvents();
  out = testutil::send(s, 0x53, {CMD_CHIP_ERASE_ISP, 0, 1, 0xAC, 0x80, 0, 0});
  expectBody(out, 0x53, {CMD_CHIP_ERASE_ISP, STATUS_CMD_OK});
  const std::vector<uint8_t> m3 = {0xAC, 0x80, 0, 0, 0xF0, 0, 0, 0,
                                   0xF0, 0, 0, 0};
  CHECK_BYTES_EQ(spiMosi(), m3);
  CHECK_EQ(countDelayUs(10), 1);
  CHECK_EQ(countDelayMs(), 0);

  // method 1 timeout: fixed 0x00 -> 100 ms bounded poll, RDY_BSY_TOUT.
  s = preparedIsp();
  hosthal::setSpiFixedResponse(0x00);
  hosthal::clearEvents();
  uint64_t t0 = hosthal::nowUs();
  out = testutil::send(s, 0x54, {CMD_CHIP_ERASE_ISP, 0, 1, 0xAC, 0x80, 0, 0});
  uint64_t elapsed = hosthal::nowUs() - t0;
  expectSimpleResponse(out, 0x54, CMD_CHIP_ERASE_ISP, STATUS_RDY_BSY_TOUT);
  CHECK_EQ((int)s.STKError, CMD_CHIP_ERASE_ISP);
  expectTimeoutWindow(elapsed, 100);
  CHECK_EQ(countSpiTransfers(), 4 + ((int)(elapsed / 10) + 1) * 4);
}

TEST_CASE(isp_fuse_lock_signature_osccal_pollindex) {
  // Program fuse / lock: 4 command bytes at body[1..4], body [cmd, OK, OK],
  // 20 ms write delay.
  Session s = preparedIsp();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xA0, {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0x00, 0x00});
  expectBody(out, 0xA0, {CMD_PROGRAM_FUSE_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAC, 0x80, 0x00, 0x00}));
  CHECK_EQ(countDelayMs(), 1);
  CHECK(findDelayMs(20) >= 0);

  s = preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s, 0xA1, {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0x00, 0x00});
  expectBody(out, 0xA1, {CMD_PROGRAM_LOCK_ISP, STATUS_CMD_OK, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAC, 0xE0, 0x00, 0x00}));
  CHECK_EQ(countDelayMs(), 1);

  // Read fuse/lock/signature/osccal: send body[2..5], response byte at
  // relative index pollIndex-1 (ScratchMonkey SPITransaction).
  const uint8_t cmds[4] = {CMD_READ_FUSE_ISP, CMD_READ_LOCK_ISP,
                           CMD_READ_SIGNATURE_ISP, CMD_READ_OSCCAL_ISP};
  const uint8_t responses[4] = {0x11, 0x22, 0x33, 0x44};
  uint8_t seq = 0xB0;
  for (int c = 0; c < 4; c++) {
    for (uint8_t pollIndex = 1; pollIndex <= 4; pollIndex++) {
      Session t = preparedIsp();
      hosthal::queueSpiResponse(std::vector<uint8_t>{
          responses[0], responses[1], responses[2], responses[3]});
      hosthal::clearEvents();
      std::vector<uint8_t> body = {cmds[c], pollIndex, 0x30, 0x00, 0x01, 0x00};
      out = testutil::send(t, seq, body);
      uint8_t expected = responses[pollIndex - 1];
      expectBody(out, seq, {cmds[c], STATUS_CMD_OK, expected, STATUS_CMD_OK});
      CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0x30, 0x00, 0x01, 0x00}));
      if (cmds[c] == CMD_READ_SIGNATURE_ISP) {
        CHECK_EQ((int)t.signature[1], (int)expected);
      }
      seq++;
    }
  }

  // Signature index > 2 is returned but not stored.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0, 0, 0, 0x55});
  hosthal::clearEvents();
  out = testutil::send(s, 0xC0,
                       {CMD_READ_SIGNATURE_ISP, 4, 0x30, 0x00, 0x03, 0x00});
  expectBody(out, 0xC0,
             {CMD_READ_SIGNATURE_ISP, STATUS_CMD_OK, 0x55, STATUS_CMD_OK});
  CHECK_EQ((int)s.signature[0], 0);
  CHECK_EQ((int)s.signature[1], 0);
  CHECK_EQ((int)s.signature[2], 0);
}

TEST_CASE(isp_spi_multi_bounded_semantics) {
  // rxStart=0: capture each TX transfer response.
  Session s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0xA1, 0xA2, 0xA3, 0xA4});
  hosthal::clearEvents();
  std::vector<uint8_t> out = testutil::send(
      s, 0xD0, {CMD_SPI_MULTI, 4, 4, 0, 0x11, 0x22, 0x33, 0x44});
  expectBody(out, 0xD0, {CMD_SPI_MULTI, STATUS_CMD_OK, 0xA1, 0xA2, 0xA3,
                         0xA4, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0x11, 0x22, 0x33, 0x44}));

  // rxStart=2: skip first two responses, capture the next numRX.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x10, 0x20, 0x30, 0x40});
  hosthal::clearEvents();
  out = testutil::send(
      s, 0xD1, {CMD_SPI_MULTI, 4, 2, 2, 0xAA, 0xBB, 0xCC, 0xDD});
  expectBody(out, 0xD1,
             {CMD_SPI_MULTI, STATUS_CMD_OK, 0x30, 0x40, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(),
                 (std::vector<uint8_t>{0xAA, 0xBB, 0xCC, 0xDD}));

  // numRX > numTX-rxStart: extra zero clocks until numRX captured.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x10, 0x20, 0x30, 0x40});
  hosthal::clearEvents();
  out = testutil::send(s, 0xD2, {CMD_SPI_MULTI, 2, 3, 1, 0xAA, 0xBB});
  expectBody(out, 0xD2, {CMD_SPI_MULTI, STATUS_CMD_OK, 0x20, 0x30, 0x40,
                          STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(),
                 (std::vector<uint8_t>{0xAA, 0xBB, 0x00, 0x00}));

  // rxStart == numTX: the TX transfer response is skipped; all captured bytes
  // come from extra zero clocks.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x99, 0x01, 0x02});
  hosthal::clearEvents();
  out = testutil::send(s, 0xD3, {CMD_SPI_MULTI, 1, 2, 1, 0xAA});
  expectBody(out, 0xD3,
             {CMD_SPI_MULTI, STATUS_CMD_OK, 0x01, 0x02, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAA, 0x00, 0x00}));

  // numTX=0: numRX bytes from extra zero clocks.
  s = preparedIsp();
  hosthal::queueSpiResponse(std::vector<uint8_t>{0x01, 0x02});
  hosthal::clearEvents();
  out = testutil::send(s, 0xD4, {CMD_SPI_MULTI, 0, 2, 0});
  expectBody(out, 0xD4,
             {CMD_SPI_MULTI, STATUS_CMD_OK, 0x01, 0x02, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0x00, 0x00}));

  // numRX=0: TX loop runs, no captures, no extra clocks.
  s = preparedIsp();
  hosthal::clearEvents();
  out = testutil::send(s, 0xD5, {CMD_SPI_MULTI, 2, 0, 0, 0xAA, 0xBB});
  expectBody(out, 0xD5, {CMD_SPI_MULTI, STATUS_CMD_OK, STATUS_CMD_OK});
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAA, 0xBB}));
}

TEST_CASE(isp_leave_and_ui_signature_helpers) {
  // LEAVE requires ISP mode (gated), resets target/pins and ends hardware SPI.
  Session s = preparedIsp();
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  int endBefore = hosthal::spiEndCount();
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0xE0, {CMD_LEAVE_PROGMODE_ISP, 0x00, 0x00});
  expectBody(out, 0xE0, {CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK});
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.newClear, true);
  CHECK_EQ(hosthal::spiEndCount(), endBefore + 1);
  CHECK_EQ(countSpiTransfers(), 0);

  // Shield UI helpers work with the hardened validation: synthesized ENTER
  // has msgLength=12, signature read commands have msgLength=6 and valid
  // pollIndex (ISP helper uses raw 4-byte transaction; OLD helper uses
  // CMD_READ_SIGNATURE_ISP with pollIndex 4).
  hosthal::reset();
  Session s1;
  sessionInitDefaults(s1);
  hosthal::setSpiFixedResponse(0x53);
  signatureReadISP(s1);
  CHECK_EQ((int)s1.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s1.STKError, 0);
  CHECK_EQ((int)s1.signature[0], 0x53);
  CHECK_EQ((int)s1.signature[1], 0x53);
  CHECK_EQ((int)s1.signature[2], 0x53);

  hosthal::reset();
  Session s2;
  sessionInitDefaults(s2);
  hosthal::setSpiFixedResponse(0x53);
  signatureReadOLD(s2);
  CHECK_EQ((int)s2.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s2.STKError, 0);
  CHECK_EQ((int)s2.signature[0], 0x53);
  CHECK_EQ((int)s2.signature[1], 0x53);
  CHECK_EQ((int)s2.signature[2], 0x53);
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD
