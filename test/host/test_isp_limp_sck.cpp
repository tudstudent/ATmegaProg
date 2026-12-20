/*
  test_isp_limp_sck.cpp
  ISP SCK-duration mapping (hardware SPI configured clock and ZIF40 bitbang
  pulse width) and ScratchMonkey-parity software-SPI limp-mode retry tests:
  normal ENTER paths stay unchanged, failed polls switch to bounded software
  SPI steps 2..7 (quarter-cycle 4..128 us), 50 ms/50 ms reset retries, pollIndex
  3/4 capture, subsequent transactions keep using the working software SPI,
  LEAVE resets limp state, and exhausted retries fail with STATUS_CMD_FAILED.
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
#include "isp_test_utils.h"

using namespace isptest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

inline std::vector<uint8_t> bitLevels(const std::vector<uint8_t>& bytes) {
  std::vector<uint8_t> out;
  for (uint8_t b : bytes) {
    for (int bit = 7; bit >= 0; --bit) {
      out.push_back((uint8_t)((b >> bit) & 1));
    }
  }
  return out;
}

inline void appendBytes(std::vector<uint8_t>& dst,
                        const std::vector<uint8_t>& bytes) {
  const std::vector<uint8_t> bits = bitLevels(bytes);
  dst.insert(dst.end(), bits.begin(), bits.end());
}

inline uint8_t portOf(uint8_t logicalPin) {
  return frontendPinPort(logicalPin);
}

inline uint8_t maskOf(uint8_t logicalPin) {
  return frontendPinMask(logicalPin);
}

inline void setSckByte(Session& s, uint8_t value, uint8_t seq) {
  std::vector<uint8_t> out = testutil::send(
      s, seq, {CMD_SET_PARAMETER, PARAM_SCK_DURATION, value});
  expectBody(out, seq, {CMD_SET_PARAMETER, STATUS_CMD_OK});
}

inline void setSckWord(Session& s, uint8_t hi, uint8_t lo, uint8_t seq) {
  std::vector<uint8_t> out = testutil::send(
      s, seq, {CMD_SET_PARAMETER, PARAM2_SCK_DURATION, hi, lo});
  expectBody(out, seq, {CMD_SET_PARAMETER, STATUS_CMD_OK});
}

inline std::vector<uint8_t> enterBody(uint8_t timeoutMs, uint8_t synchLoops,
                                      uint8_t pollValue, uint8_t pollIndex) {
  return {CMD_ENTER_PROGMODE_ISP, timeoutMs, 0, 0, synchLoops, 0, pollValue,
          pollIndex, 0xAC, 0x53, 0x00, 0x00};
}

inline int countMs(uint32_t ms) {
  int n = 0;
  for (const hosthal::Event& e : hosthal::events()) {
    if (e.type == hosthal::EventType::DelayMs && e.a == ms) n++;
  }
  return n;
}

}  // namespace

TEST_CASE(isp_sck_duration_maps_to_hardware_spi_clock) {
  struct Case {
    int kind;  // 0 = default (4), 1 = 1-byte SET, 2 = 2-byte 0xC0 SET
    uint8_t a;
    uint8_t b;
    uint32_t expectedHz;
  };
  const Case cases[] = {
      {0, 0, 0, 125000},        // default PARAM_SCK_DURATION_VAL = 4
      {1, 0, 0, 2000000},         // 0 -> 16 MHz / 8
      {1, 1, 0, 500000},          // 1 -> 16 MHz / 32
      {1, 2, 0, 125000},          // else -> 16 MHz / 128
      {1, 3, 0, 125000},
      {1, 4, 0, 125000},
      {2, 0x00, 0x00, 2000000},   // 0xC0 2-byte value 0
      {2, 0x00, 0x01, 500000},    // 0xC0 2-byte value 1
      {2, 0x12, 0x34, 125000},    // 0xC0 other values -> 125 kHz
  };
  for (const Case& c : cases) {
    Session s = fresh();
    if (c.kind == 1) setSckByte(s, c.a, 0x30);
    if (c.kind == 2) setSckWord(s, c.a, c.b, 0x31);
    hosthal::setSpiFixedResponse(0x53);
    std::vector<uint8_t> out =
        testutil::send(s, 0x40, enterBody(200, 2, 0x53, 3));
    expectSimpleResponse(out, 0x40, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ(hosthal::spiBeginTransactionClockHz(), c.expectedHz);
    CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
    CHECK_EQ((int)s.ispLimpStep, 0);
  }
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
TEST_CASE(isp_sck_duration_maps_to_zif40_bitbang_pulse_width) {
  struct Case {
    int kind;  // 0 = default (4), 1 = 1-byte SET, 2 = 2-byte 0xC0 SET
    uint8_t a;
    uint8_t b;
    uint32_t pulseUs;
  };
  const Case cases[] = {
      {0, 0, 0, 4},            // default 4 -> 125 kHz -> ceil(500000/125k)=4 us
      {1, 0, 0, 1},              // 2 MHz -> 1 us
      {1, 1, 0, 1},              // 500 kHz -> 1 us
      {1, 2, 0, 4},              // 125 kHz -> 4 us
      {1, 4, 0, 4},
      {2, 0x00, 0x00, 1},
      {2, 0x00, 0x01, 1},
      {2, 0x12, 0x34, 4},
  };
  for (const Case& c : cases) {
    Session s = fresh();
    s.currentMCUpackage = 1;  // ATmega328 shield profile -> ZIF40 target
    if (c.kind == 1) setSckByte(s, c.a, 0x50);
    if (c.kind == 2) setSckWord(s, c.a, c.b, 0x51);
    // MISO reads low (pollValue 0x00) so the first normal poll matches.
    std::vector<uint8_t> out =
        testutil::send(s, 0x52, enterBody(200, 2, 0x00, 3));
    expectSimpleResponse(out, 0x52, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ(s.targetISP, false);
    CHECK_EQ(s.ispLimpStep, 0);
    // BitBangedSPI: 4 bytes * 8 bits * 2 half-cycle delays.
    CHECK_EQ(countDelayUs(c.pulseUs), 64);
    CHECK_EQ(countDelayUs(c.pulseUs == 4 ? 1 : 4), 0);
    CHECK_EQ(countMs(20), 1);
    CHECK_EQ(countMs(50), 0);
    CHECK_EQ(hosthal::spiBeginCount(), 0);
    CHECK_EQ(countSpiTransfers(), 0);
    CHECK_EQ(hosthal::clockOutStartCount(), 0);
  }
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(isp_enter_normal_idc06_stays_hardware_no_limp) {
  Session s = fresh();
  hosthal::setSpiFixedResponse(0x53);
  std::vector<uint8_t> out =
      testutil::send(s, 0x60, enterBody(200, 2, 0x53, 3));
  expectSimpleResponse(out, 0x60, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.targetISP, true);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ(s.STKError, 0);
  CHECK_EQ(hosthal::spiBeginCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 125000);
  CHECK_EQ(hosthal::spiEndCount(), 0);
  CHECK_EQ(countSpiTransfers(), 4);
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAC, 0x53, 0x00, 0x00}));
  CHECK_EQ(countMs(20), 1);
  CHECK_EQ(countMs(50), 0);
  CHECK_EQ(countDelayUs(100), 2);
  CHECK_EQ(countDelayUs(4), 0);
  CHECK_EQ(countDelayUs(8), 0);
  // No automatic slave-clock output on shield.
  CHECK_EQ(hosthal::clockOutStartCount(), 0);
  CHECK(!hosthal::clockOutActive());

  out = testutil::send(s, 0x61, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectBody(out, 0x61, {CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK});
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ(hosthal::spiEndCount(), 1);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);
}

TEST_CASE(isp_enter_limp_idc06_retry_then_success_and_leave_resets) {
  Session s = fresh();
  // Hardware SPI always returns 0x00 != pollValue 0xFF.
  hosthal::setSpiFixedResponse(0x00);
  // Software-SPI MISO script: retry at step 2 sees 0x00 in the poll byte,
  // retry at step 3 sees 0xFF (third byte, pollIndex 3).
  std::vector<uint8_t> levels;
  appendBytes(levels, {0x00, 0x00, 0x00, 0x00});
  appendBytes(levels, {0x00, 0x00, 0xFF, 0x00});
  hosthal::queuePinReads(portOf(IDC06_PIN_MISO),
                         maskOf(IDC06_PIN_MISO), levels);

  std::vector<uint8_t> out =
      testutil::send(s, 0x70, enterBody(200, 1, 0xFF, 3));
  expectSimpleResponse(out, 0x70, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.STKError, 0);
  CHECK_EQ(s.targetISP, true);
  CHECK_EQ((int)s.ispLimpStep, 3);  // failed step 2, succeeded step 3
  CHECK_EQ(hosthal::spiBeginCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 125000);
  CHECK_EQ(hosthal::spiEndCount(), 1);  // hardware SPI ended on limp switch
  CHECK_EQ(countSpiTransfers(), 4);     // only the normal attempt used HW SPI
  CHECK_EQ(countMs(20), 1);
  CHECK_EQ(countDelayUs(100), 2);
  CHECK_EQ(countMs(50), 4);        // 2 retries * (50 ms + 50 ms)
  CHECK_EQ(countDelayUs(4), 128);       // retry step 2 quarter cycle (4 us)
  CHECK_EQ(countDelayUs(8), 128);       // retry step 3 quarter cycle (8 us)
  CHECK_EQ(countDelayUs(2), 0);         // no transfer at pre-slowdown step 1

  // IDC06 software-SPI pins: RESET/MOSI/SCK outputs, MISO input (shield
  // logical 41..44 on PORTB bits 1..4; bare logical 24..27 on PORTB bits 0..3).
  const uint8_t idcPort = portOf(IDC06_PIN_MOSI);
  const uint8_t resetMask = maskOf(IDC06_PIN_RESET);
  const uint8_t mosiMask = maskOf(IDC06_PIN_MOSI);
  const uint8_t misoMask = maskOf(IDC06_PIN_MISO);
  const uint8_t sckMask = maskOf(IDC06_PIN_SCK);
  const uint8_t allMask = (uint8_t)(resetMask | mosiMask | misoMask | sckMask);
  const uint8_t outMask = (uint8_t)(resetMask | mosiMask | sckMask);
  CHECK_EQ((int)(hosthal::ddrReg(idcPort) & allMask), (int)outMask);
  CHECK(cmdtest::countBitTransitions(idcPort, mosiMask) > 0);  // MOSI activity
  CHECK(cmdtest::countBitTransitions(idcPort, sckMask) > 0);   // SCK activity

  // Subsequent command uses the software-SPI path with the working step 3
  // (quarter-cycle 8 us), no hardware SPI transfers.
  hosthal::clearEvents();
  out = testutil::send(s, 0x71,
                       {CMD_READ_SIGNATURE_ISP, 4, 0x30, 0x00, 0x01, 0x00});
  expectBody(out, 0x71,
             {CMD_READ_SIGNATURE_ISP, STATUS_CMD_OK, 0x00, STATUS_CMD_OK});
  CHECK_EQ(countSpiTransfers(), 0);
  CHECK_EQ(countDelayUs(8), 128);  // 4 bytes * 8 bits * 4 quarter delays
  CHECK_EQ(countDelayUs(4), 0);
  CHECK_EQ((int)s.ispLimpStep, 3);
  CHECK_EQ((int)s.signature[1], 0);

  hosthal::clearEvents();
  out = testutil::send(s, 0x72, {CMD_SPI_MULTI, 1, 1, 0, 0xAA});
  expectBody(out, 0x72,
             {CMD_SPI_MULTI, STATUS_CMD_OK, 0x00, STATUS_CMD_OK});
  CHECK_EQ(countSpiTransfers(), 0);
  CHECK_EQ(countDelayUs(8), 32);  // 1 byte * 8 bits * 4 quarter delays

  // LEAVE resets limp state; hardware SPI was already ended at switch.
  hosthal::clearEvents();
  out = testutil::send(s, 0x73, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectBody(out, 0x73, {CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK});
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ(hosthal::spiEndCount(), 1);
  CHECK_EQ((int)hosthal::ddrReg(idcPort), 0);

  // Next ENTER starts in normal hardware-SPI mode again.
  hosthal::setSpiFixedResponse(0x53);
  hosthal::clearEvents();
  out = testutil::send(s, 0x74, enterBody(200, 2, 0x53, 3));
  expectSimpleResponse(out, 0x74, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ(hosthal::spiBeginCount(), 2);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 2);
  CHECK_EQ(hosthal::spiEndCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 125000);
  CHECK_EQ(countSpiTransfers(), 4);
  CHECK_EQ(countMs(50), 0);
}

TEST_CASE(isp_enter_limp_pollindex4_captures_fourth_byte) {
  Session s = fresh();
  hosthal::setSpiFixedResponse(0x00);
  // Retry 1 has pollValue in the third byte only; retry 2 has it in the
  // fourth byte -> pollIndex 4 must ignore retry 1 and match retry 2.
  std::vector<uint8_t> levels;
  appendBytes(levels, {0x00, 0x00, 0xFF, 0x00});
  appendBytes(levels, {0x00, 0x00, 0x00, 0xFF});
  hosthal::queuePinReads(portOf(IDC06_PIN_MISO),
                         maskOf(IDC06_PIN_MISO), levels);

  std::vector<uint8_t> out =
      testutil::send(s, 0x80, enterBody(200, 1, 0xFF, 4));
  expectSimpleResponse(out, 0x80, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ((int)s.ispLimpStep, 3);
  CHECK_EQ(countMs(50), 4);
  CHECK_EQ(countDelayUs(4), 128);
  CHECK_EQ(countDelayUs(8), 128);
  CHECK_EQ(hosthal::spiEndCount(), 1);
}

TEST_CASE(isp_enter_limp_exhausted_fails_bounded) {
  Session s = fresh();
  hosthal::setSpiFixedResponse(0x00);
  // Software MISO stays low -> every retry (steps 2..7) fails.
  std::vector<uint8_t> out =
      testutil::send(s, 0x90, enterBody(200, 1, 0xFF, 3));
  CHECK(testutil::frameIsValid(out));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_ENTER_PROGMODE_ISP,
                                       STATUS_CMD_FAILED}));
  CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_ISP);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ(s.targetISP, true);
  CHECK_EQ(hosthal::spiBeginCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
  CHECK_EQ(hosthal::spiEndCount(), 1);
  CHECK_EQ(countSpiTransfers(), 4);
  CHECK_EQ(countMs(20), 1);
  CHECK_EQ(countMs(50), 12);  // 6 retries * (50 ms + 50 ms)
  const uint32_t quarters[] = {4, 8, 16, 32, 64, 128};
  for (uint32_t quarter : quarters) {
    CHECK_EQ(countDelayUs(quarter), 128);
  }
  CHECK_EQ(countDelayUs(2), 0);
  // Pins released/inputs after failed entry.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0);
  CHECK_EQ(hosthal::clockOutStartCount(), 0);
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
TEST_CASE(isp_enter_limp_zif40_switches_to_software_spi) {
  Session s = fresh();
  s.currentMCUpackage = 1;  // ATmega328 shield profile: ZIF40, MISO lp30
  const uint8_t zifMiso = 30;  // MOSI 29, MISO 30, SCK 31
  // Normal virtualSPI loop reads 0x00 (poll byte 0 != 0xFF); limp retry at
  // step 2 reads third byte 0xFF -> success.
  std::vector<uint8_t> levels;
  appendBytes(levels, {0x00, 0x00, 0x00, 0x00});
  appendBytes(levels, {0x00, 0x00, 0xFF, 0x00});
  hosthal::queuePinReads(portOf(zifMiso), maskOf(zifMiso),
                         levels);

  std::vector<uint8_t> out =
      testutil::send(s, 0xA0, enterBody(200, 1, 0xFF, 3));
  expectSimpleResponse(out, 0xA0, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.targetISP, false);
  CHECK_EQ((int)s.ispLimpStep, 2);
  CHECK_EQ(hosthal::spiBeginCount(), 0);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 0);
  CHECK_EQ(countSpiTransfers(), 0);
  CHECK_EQ(countMs(20), 1);
  CHECK_EQ(countMs(50), 2);
  // Normal virtualSPI (64 x 4 us) + limp step 2 (128 x 4 us).
  CHECK_EQ(countDelayUs(4), 192);
  CHECK_EQ(countDelayUs(8), 0);
  CHECK_EQ(countDelayUs(100), 2);
  // ZIF40 software-SPI pins: MOSI(29)/SCK(31) outputs on PORTC bits 5/7,
  // MISO(30) input bit 6.
  CHECK_EQ((int)(hosthal::ddrReg(HAL_PORTC) & 0xE0), 0xA0);
  CHECK(cmdtest::countBitTransitions(HAL_PORTC, 0x20) > 0);  // MOSI lp29
  CHECK(cmdtest::countBitTransitions(HAL_PORTC, 0x80) > 0);  // SCK lp31

  // LEAVE resets limp state and releases pins.
  hosthal::clearEvents();
  out = testutil::send(s, 0xA1, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectBody(out, 0xA1, {CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK});
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
}

#endif  // ATMEGAPROG_FRONTEND_SHIELD
