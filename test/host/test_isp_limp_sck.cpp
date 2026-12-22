/*
  test_isp_limp_sck.cpp
  Full AVR068 5.7.10 / AVR079 11.6 ISP SCK duration mapping (hardware SPI
  divider selection, ZIF40 virtual-SPI pulse width, low-speed GPIO software
  SPI on the IDC06/bare direct header, live SET_PARAMETER reconfiguration on
  both frontends, PARAM2 16-bit STK600 form) and ScratchMonkey-parity
  software-SPI limp-mode retry tests: normal ENTER paths stay unchanged,
  failed polls switch to bounded software SPI retries with delays never faster
  than the requested SCK, 50 ms/50 ms reset retries, pollIndex 3/4 capture,
  subsequent transactions keep using the working software SPI, LEAVE resets
  limp state, and exhausted retries fail with STATUS_CMD_FAILED.
*/

#include <vector>

#include "V2commands.h"
#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "host_test_utils.h"
#include "programmer/session.h"
#include "targets/isp.h"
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

// Hold the direct-header MISO pin high so normal software-SPI ENTER reads
// 0xFF and matches pollValue=0xFF without entering limp mode.
inline void holdMisoHigh() {
  const uint8_t port = portOf(IDC06_PIN_MISO);
  const uint8_t mask = maskOf(IDC06_PIN_MISO);
  hosthal::driveExternal(port, mask, mask);
}

}  // namespace

TEST_CASE(isp_sck_duration_formula_and_divider_rounding) {
  Session s = fresh();
  // AVR068 5.7.10 one-byte duration values (STK500, 7.3728 MHz reference).
  s.sckDurationStk600 = false;
  struct Avr068 {
    uint16_t dur;
    uint32_t hz;
  };
  const Avr068 avr[] = {
      {0, 1843200}, {1, 460800}, {2, 115200}, {3, 57600},
      {4, 63558},   // 7372800 / (24*4 + 20) = 7372800/116 = 63558.6
      {76, 3998},    // ~4 kHz documented lower end: 7372800/1844 = 3998.26
      {254, 1205},   // 7372800/6116 = 1205.49 (CalcSckDur clamps at 254)
  };
  for (const Avr068& c : avr) {
    s.PARAM_SCK_DURATION_VAL = c.dur;
    CHECK_EQ(ispSckClockHz(s), c.hz);
  }
  // STK600 two-byte form (AVR079 11.6): f = 8 MHz / (duration + 1).
  s.sckDurationStk600 = true;
  const struct {
    uint16_t dur;
    uint32_t hz;
  } stk600[] = {
      {0, 8000000}, {1, 4000000}, {7, 1000000}, {15, 500000},
      {63, 125000}, {199, 40000}, {1999, 4000}, {4095, 1953},
      {0x1234, 1716}, {65535, 122},
  };
  for (const auto& c : stk600) {
    s.PARAM_SCK_DURATION_VAL = c.dur;
    CHECK_EQ(ispSckClockHz(s), c.hz);
  }

  // Hardware divider picks the largest ATmega2560 SPI clock <= requested
  // (never faster); below the 125 kHz minimum returns 0 -> software path.
  CHECK_EQ(ispSckHardwareClockHz(1843200), (uint32_t)1000000);
  CHECK_EQ(ispSckHardwareClockHz(460800), (uint32_t)250000);
  CHECK_EQ(ispSckHardwareClockHz(8000000), (uint32_t)8000000);
  CHECK_EQ(ispSckHardwareClockHz(3999999), (uint32_t)2000000);
  CHECK_EQ(ispSckHardwareClockHz(125000), (uint32_t)125000);
  CHECK_EQ(ispSckHardwareClockHz(124999), (uint32_t)0);
  CHECK_EQ(ispSckHardwareClockHz(4000), (uint32_t)0);
  // Quarter-cycle delays round UP so actual SCK <= requested.
  CHECK_EQ(ispSckSoftwareQuarterUs(4000), (uint16_t)63);   // 3968 Hz actual
  CHECK_EQ(ispSckSoftwareQuarterUs(8000000), (uint16_t)1);
  CHECK_EQ(ispSckSoftwareQuarterUs(1205), (uint16_t)208);  // 1201 Hz actual
}

TEST_CASE(isp_sck_duration_maps_to_hardware_spi_clock) {
  struct Case {
    int kind;  // 0 = default (4), 1 = 1-byte SET, 2 = 2-byte 0xC0 SET
    uint8_t a;
    uint8_t b;
    uint32_t requestedHz;
    uint32_t expectedHwHz;
  };
  const Case cases[] = {
      {1, 0, 0, 1843200, 1000000},      // AVR068 d=0 -> 1 MHz divider
      {1, 1, 0, 460800, 250000},        // AVR068 d=1 -> 250 kHz (not 500k)
      {2, 0x00, 0x00, 8000000, 8000000},// STK600 d=0 -> 8 MHz exact
      {2, 0x00, 0x01, 4000000, 4000000},
      {2, 0x00, 0x03, 2000000, 2000000},
      {2, 0x00, 0x07, 1000000, 1000000},
      {2, 0x00, 0x0F, 500000, 500000},
      {2, 0x00, 0x1F, 250000, 250000},
      {2, 0x00, 0x3F, 125000, 125000},
  };
  for (const Case& c : cases) {
    Session s = fresh();
    if (c.kind == 1) setSckByte(s, c.a, 0x30);
    if (c.kind == 2) setSckWord(s, c.a, c.b, 0x31);
    CHECK(ispSckClockHz(s) <= c.expectedHwHz * 2);  // sanity
    hosthal::setSpiFixedResponse(0x53);
    std::vector<uint8_t> out =
        testutil::send(s, 0x40, enterBody(200, 2, 0x53, 3));
    expectSimpleResponse(out, 0x40, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ(hosthal::spiBeginTransactionClockHz(), c.expectedHwHz);
    CHECK(c.expectedHwHz <= c.requestedHz);  // never faster than requested
    CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
    CHECK_EQ((int)s.ispLimpStep, 0);
    CHECK_EQ(s.ispSckSoft, false);
  }
  // Default duration 4 = AVR068 63,558 Hz -> below the 125 kHz hardware
  // minimum: ENTER uses the GPIO software-SPI path (no hardware SPI begin).
  {
    Session s = fresh();
    holdMisoHigh();
    std::vector<uint8_t> out =
        testutil::send(s, 0x41, enterBody(200, 1, 0xFF, 3));
    expectSimpleResponse(out, 0x41, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ(hosthal::spiBeginCount(), 0);
    CHECK_EQ(hosthal::spiBeginTransactionCount(), 0);
    CHECK_EQ(s.ispSckSoft, true);
    const uint16_t quarter = ispSckSoftwareQuarterUs(ispSckClockHz(s));
    CHECK_EQ((int)s.ispSckQuarterUs, (int)quarter);
    CHECK_EQ(countDelayUs(quarter), 128);  // 4 bytes * 8 bits * 4 quarters
    CHECK(1000000UL / (4UL * quarter) <= ispSckClockHz(s));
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
      {0, 0, 0, 8},              // default 4 -> 63558 Hz -> ceil(500000/63558)=8
      {1, 0, 0, 1},              // 1.8432 MHz -> 1 us
      {1, 1, 0, 2},              // 460.8 kHz -> ceil(1.085)=2 us
      {1, 2, 0, 5},              // 115.2 kHz -> ceil(4.34)=5 us
      {1, 4, 0, 8},
      {1, 76, 0, 126},           // ~3998 Hz -> ceil(125.05)=126 us
      {1, 254, 0, 415},          // ~1205 Hz -> ceil(414.77)=415 us
      {2, 0x00, 0x00, 1},        // STK600 8 MHz request -> 1 us (<= 8 MHz)
      {2, 0x00, 0xC7, 13},       // STK600 199 -> 40 kHz -> ceil(12.5)=13 us
      {2, 0x07, 0xCF, 125},      // STK600 1999 -> 4 kHz -> 125 us exactly
      {2, 0x0F, 0xFF, 257},      // STK600 max 4095 -> 1953 Hz -> ceil=257 us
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
    CHECK_EQ(countMs(20), 1);
    CHECK_EQ(countMs(50), 0);
    CHECK_EQ(hosthal::spiBeginCount(), 0);
    CHECK_EQ(countSpiTransfers(), 0);
    CHECK_EQ(hosthal::clockOutStartCount(), 0);
    // Actual bit-banged SCK = 1e6/(2*pulseUs) never exceeds the requested SCK.
    if (1000000UL / (2UL * c.pulseUs) > ispSckClockHz(s)) {
      FAIL_MSG("bit-banged SCK exceeded requested frequency");
    }
  }
}

#endif  // ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

TEST_CASE(isp_low_speed_software_sck_and_live_parameter_update) {
  Session s = fresh();
  holdMisoHigh();
  // AVR068 duration 76 -> 3998 Hz requested -> quarter 63 us (3968 Hz actual).
  setSckByte(s, 76, 0x30);
  hosthal::clearEvents();
  std::vector<uint8_t> out =
      testutil::send(s, 0x31, enterBody(200, 1, 0xFF, 3));
  expectSimpleResponse(out, 0x31, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ(s.ispSckSoft, true);
  CHECK_EQ((int)s.ispSckQuarterUs, 63);
  CHECK_EQ(hosthal::spiBeginCount(), 0);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 0);
  CHECK_EQ(countDelayUs(63), 128);
  CHECK(1000000UL / (4UL * 63UL) <= ispSckClockHz(s));

  // Live SET during the active session: 1-byte duration 254 (~1205 Hz) ->
  // quarter 208 us, no hardware SPI begin/end events.
  setSckByte(s, 254, 0x32);
  CHECK_EQ((int)s.ispSckQuarterUs, 208);
  CHECK_EQ(s.ispSckSoft, true);
  hosthal::clearEvents();
  out = testutil::send(s, 0x33, {CMD_SPI_MULTI, 1, 1, 0, 0xAA});
  expectBody(out, 0x33, {CMD_SPI_MULTI, STATUS_CMD_OK, 0xFF, STATUS_CMD_OK});
  CHECK_EQ(countDelayUs(208), 32);  // 1 byte * 8 bits * 4 quarters
  CHECK_EQ(hosthal::spiBeginCount(), 0);

  // Live switch to STK600 PARAM2 duration 7 (1 MHz requested): hardware SPI
  // is begun live at the 1 MHz divider and transfers use halSpiTransfer.
  setSckWord(s, 0x00, 0x07, 0x34);
  CHECK_EQ(s.ispSckSoft, false);
  CHECK_EQ(hosthal::spiBeginCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 1000000);
  hosthal::setSpiFixedResponse(0x5A);
  hosthal::clearEvents();
  out = testutil::send(s, 0x35, {CMD_SPI_MULTI, 1, 1, 0, 0xAA});
  expectBody(out, 0x35, {CMD_SPI_MULTI, STATUS_CMD_OK, 0x5A, STATUS_CMD_OK});
  CHECK_EQ(countSpiTransfers(), 1);

  // Live switch back to slow duration 76: hardware SPI ends and the GPIO
  // software path resumes with the new quarter delay.
  setSckByte(s, 76, 0x36);
  CHECK_EQ(s.ispSckSoft, true);
  CHECK_EQ(hosthal::spiEndCount(), 1);
  CHECK_EQ((int)s.ispSckQuarterUs, 63);
  hosthal::clearEvents();
  out = testutil::send(s, 0x37, {CMD_SPI_MULTI, 1, 1, 0, 0xAA});
  expectBody(out, 0x37, {CMD_SPI_MULTI, STATUS_CMD_OK, 0xFF, STATUS_CMD_OK});
  CHECK_EQ(countDelayUs(63), 32);
  CHECK_EQ(countSpiTransfers(), 0);

  // LEAVE releases the software path without calling halSpiEnd again.
  hosthal::clearEvents();
  out = testutil::send(s, 0x38, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  expectBody(out, 0x38, {CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK});
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(s.ispSckSoft, false);
  CHECK_EQ(hosthal::spiEndCount(), 1);
}

TEST_CASE(isp_enter_normal_idc06_stays_hardware_no_limp) {
  Session s = fresh();
  setSckByte(s, 0, 0x5F);  // AVR068 d=0 -> 1.8432 MHz requested -> 1 MHz hw
  hosthal::setSpiFixedResponse(0x53);
  std::vector<uint8_t> out =
      testutil::send(s, 0x60, enterBody(200, 2, 0x53, 3));
  expectSimpleResponse(out, 0x60, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.targetISP, true);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ(s.ispSckSoft, false);
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ(hosthal::spiBeginCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 1000000);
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
  setSckByte(s, 0, 0x6E);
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
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 1000000);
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
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 1000000);
  CHECK_EQ(countSpiTransfers(), 4);
  CHECK_EQ(countMs(50), 0);
}

TEST_CASE(isp_enter_limp_pollindex4_captures_fourth_byte) {
  Session s = fresh();
  setSckByte(s, 0, 0x7C);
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
  setSckByte(s, 0, 0x8E);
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
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB) & 0x0F, 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB) & 0x0F, 0);
  CHECK_EQ(hosthal::clockOutStartCount(), 0);
}

TEST_CASE(isp_limp_from_slow_software_sck_never_speeds_up) {
  // Requested 4 kHz (AVR068 duration 76, quarter 63 us): a failed poll may
  // slow down but the first limp retry must not run faster than the
  // requested SCK (base quarter 63 us, then 126, 252, ...).
  Session s = fresh();
  setSckByte(s, 76, 0x9E);
  // MISO low -> normal software poll sees 0x00 != 0xFF, then all retries fail.
  std::vector<uint8_t> out =
      testutil::send(s, 0x9F, enterBody(200, 1, 0xFF, 3));
  CHECK_BYTES_EQ(testutil::frameBody(out),
                 (std::vector<uint8_t>{CMD_ENTER_PROGMODE_ISP,
                                       STATUS_CMD_FAILED}));
  CHECK_EQ(countDelayUs(63), 128 + 128);   // normal attempt + step 2 retry
  CHECK_EQ(countDelayUs(126), 128);        // step 3
  CHECK_EQ(countDelayUs(252), 128);        // step 4
  CHECK_EQ(countDelayUs(504), 128);        // step 5
  CHECK_EQ(countDelayUs(1008), 128);       // step 6
  CHECK_EQ(countDelayUs(2016), 128);       // step 7
  CHECK_EQ(countDelayUs(4), 0);            // never faster than requested
  CHECK_EQ((int)s.ispLimpStep, 0);         // released after failure
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
TEST_CASE(isp_enter_limp_zif40_switches_to_software_spi) {
  Session s = fresh();
  s.currentMCUpackage = 1;  // ATmega328 shield profile: ZIF40, MISO lp30
  const uint8_t zifMiso = 30;  // MOSI 29, MISO 30, SCK 31
  setSckByte(s, 0, 0xA9);  // 1.8432 MHz -> virtual pulseWidth 1 us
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
  // Normal virtualSPI (64 x 1 us) + limp step 2 (128 x 4 us).
  CHECK_EQ(countDelayUs(1), 64);
  CHECK_EQ(countDelayUs(4), 128);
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

#endif  // ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
