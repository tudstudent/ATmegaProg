/*
  test_xprog_timing_params.cpp
  Vendor XPROG runtime transport-timing parameters (both frontends):
    XPRG_PARAM_PDI_BIT_US (0xE1)          PDI bit-bang half-bit delay 1..50 us
    XPRG_PARAM_PDI_USART_BAUD_KHZ (0xE2)  USART3 PDI baud 50..8000 kHz
    XPRG_PARAM_UPDI_BIT_US (0xE3)         UPDI 8E2 bit time 4..100 us
    XPRG_PARAM_TPI_DELAY_US (0xE4)        TPI bit-bang phase delay 1..20 us
    XPRG_PARAM_DW_SPM_DELAY_MS (0x15)     debugWIRE post-SPM delay 0..50 ms
    XPRG_PARAM_DW_EEPROM_DELAY_MS (0x16)  debugWIRE EEPROM byte delay 0..50 ms
  Covers defaults, exact body-length validation, range validation, storage,
  and virtual-time timing effects through the bit-level fake targets.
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
#include "pdi_test_utils.h"
#include "updi_test_utils.h"
#include "debugwire_test_utils.h"
#include "fake_tpi_target.h"

using namespace xprogtest;
using namespace pditest;
using namespace upditest;
using namespace dwtest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

std::vector<uint8_t> param8(uint8_t id, uint8_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, id, value};
}

std::vector<uint8_t> param16(uint8_t id, uint16_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, id,
          (uint8_t)(value >> 8), (uint8_t)value};
}

}  // namespace

TEST_CASE(xprog_timing_param_defaults) {
  Session s = fresh();
  CHECK_EQ((int)s.xprogPdiBitUs, 1);
  CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);
  CHECK_EQ((int)s.xprogUpdiBitUs, 10);
  CHECK_EQ((int)s.xprogTpiDelayUs, 1);
  CHECK_EQ((int)s.dwSpmDelayMs, 5);
  CHECK_EQ((int)s.dwEepromDelayMs, 5);
}

TEST_CASE(xprog_timing_param_validation_8bit) {
  struct Param8 {
    uint8_t id;
    uint8_t minv;
    uint8_t maxv;
    uint8_t def;
    uint8_t* field;
  };
  Session s = fresh();
  const Param8 params[] = {
      {XPRG_PARAM_PDI_BIT_US, 1, 50, 1, &s.xprogPdiBitUs},
      {XPRG_PARAM_UPDI_BIT_US, 4, 100, 10, &s.xprogUpdiBitUs},
      {XPRG_PARAM_TPI_DELAY_US, 1, 20, 1, &s.xprogTpiDelayUs},
      {XPRG_PARAM_DW_SPM_DELAY_MS, 0, 50, 5, &s.dwSpmDelayMs},
      {XPRG_PARAM_DW_EEPROM_DELAY_MS, 0, 50, 5, &s.dwEepromDelayMs},
  };
  hosthal::clearEvents();
  uint8_t seq = 0x10;
  for (size_t i = 0; i < sizeof(params) / sizeof(params[0]); i++) {
    const Param8& p = params[i];
    CHECK_EQ((int)*p.field, (int)p.def);

    // Malformed length (missing value, extra byte) -> FAILED, unchanged.
    std::vector<uint8_t> out = testutil::send(
        s, seq++, {CMD_XPROG, XPRG_CMD_SET_PARAM, p.id});
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
    CHECK_EQ((int)*p.field, (int)p.def);
    std::vector<uint8_t> extra = param8(p.id, p.maxv);
    extra.push_back(0x00);
    out = testutil::send(s, seq++, extra);
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
    CHECK_EQ((int)*p.field, (int)p.def);

    // Range: below min (or 0xFF when min == 0) and above max rejected.
    if (p.minv > 0) {
      out = testutil::send(s, seq++, param8(p.id, (uint8_t)(p.minv - 1)));
      expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
      CHECK_EQ((int)*p.field, (int)p.def);
    }
    out = testutil::send(s, seq++, param8(p.id, (uint8_t)(p.maxv + 1)));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
    CHECK_EQ((int)*p.field, (int)p.def);

    // Boundaries accepted and stored.
    out = testutil::send(s, seq++, param8(p.id, p.minv));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)*p.field, (int)p.minv);
    out = testutil::send(s, seq++, param8(p.id, p.maxv));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)*p.field, (int)p.maxv);
    out = testutil::send(s, seq++, param8(p.id, p.def));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)*p.field, (int)p.def);
  }
  CHECK(!cmdtest::hasHardwareActivity());
}

TEST_CASE(xprog_timing_param_validation_pdi_usart_baud) {
  Session s = fresh();
  CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);
  hosthal::clearEvents();
  uint8_t seq = 0x20;

  // Wrong lengths: too short, missing low byte, extra trailing byte.
  std::vector<uint8_t> out = testutil::send(
      s, seq++, {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_PDI_USART_BAUD_KHZ});
  expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  out = testutil::send(
      s, seq++,
      {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_PDI_USART_BAUD_KHZ, 0x07});
  expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  std::vector<uint8_t> extra = param16(XPRG_PARAM_PDI_USART_BAUD_KHZ, 1000);
  extra.push_back(0x00);
  out = testutil::send(s, seq++, extra);
  expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);

  // Out of range: 0, 49 (0x0031) and 8001 (0x1F41) rejected, unchanged.
  out = testutil::send(s, seq++, param16(XPRG_PARAM_PDI_USART_BAUD_KHZ, 0));
  expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param16(XPRG_PARAM_PDI_USART_BAUD_KHZ, 49));
  expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  out = testutil::send(s, seq++, param16(XPRG_PARAM_PDI_USART_BAUD_KHZ, 8001));
  expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);

  // Valid values including both boundaries (50 = 0x0032, 8000 = 0x1F40).
  const uint16_t valid[] = {50, 500, 1000, 4000, 8000, 2000};
  for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
    out = testutil::send(
        s, seq++, param16(XPRG_PARAM_PDI_USART_BAUD_KHZ, valid[i]));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogPdiUsartBaudKhz, (int)valid[i]);
  }
  CHECK(!cmdtest::hasHardwareActivity());
}

TEST_CASE(xprog_pdi_bit_us_selected_timing) {
  // Default 1 us half-bit path uses 1 us delays.
  {
    Session s = fresh();
    FakeXmegaTarget target;
    enterPdi(s, target, 0x10);
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK(target.keyMatched());
    CHECK(countUs(1) > 0);
    CHECK_EQ(countUs(4), 0);
  }
  // Configuring 4 us uses 4 us delays for TX/RX and still completes ENTER.
  {
    Session s = fresh();
    FakeXmegaTarget target;
    std::vector<uint8_t> out =
        testutil::send(s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
    expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
    out = testutil::send(s, 0x21, param8(XPRG_PARAM_PDI_BIT_US, 4));
    expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogPdiBitUs, 4);
    target.attach();
    hosthal::clearEvents();
    out = testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_PDI);
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK(target.enabled());
    CHECK(target.keyMatched());
    CHECK_EQ(target.statusReads(), 1);
    CHECK(countUs(4) > 0);
    CHECK_EQ(countUs(1), 0);
    // Enable timing stays fixed: 100 us low, 20 us high, 24 idle clocks.
    CHECK(countUs(100) >= 1);
    CHECK(countUs(20) >= 1);
    CHECK_EQ(target.entrySetupIdleClocks(), 24);
  }
}

TEST_CASE(xprog_tpi_delay_us_selected_timing) {
  // Default 1 us phase delay path.
  {
    Session s = fresh();
    FakeTpiTarget target;
    enterTpi(s, target, 0x10);
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK(countUs(1) > 0);
    CHECK_EQ(countUs(5), 0);
  }
  // Configure 5 us phase delay, enter and read memory at that timing.
  {
    Session s = fresh();
    FakeTpiTarget target;
    target.setMem(0x40, 0x5A);
    target.setMem(0x41, 0xA5);
    std::vector<uint8_t> out =
        testutil::send(s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
    expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
    out = testutil::send(s, 0x21, param8(XPRG_PARAM_TPI_DELAY_US, 5));
    expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogTpiDelayUs, 5);
    target.attach();
    hosthal::clearEvents();
    out = testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK(target.keyMatched());
    CHECK_EQ(target.entrySetupClocks(), 32);
    CHECK(countUs(5) > 0);
    CHECK_EQ(countUs(1), 0);

    out = testutil::send(s, 0x23, pditest::readBody(XPRG_MEM_TYPE_DATA, 0x40, 2));
    expectXprog(out, 0x23, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0x5A, 0xA5});
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK_EQ(countUs(1), 0);
  }
}

TEST_CASE(xprog_updi_bit_us_selected_timing) {
  // Configure the fake target and host to 20 us (50 kbaud).
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setBitUs(20);
    target.setMem(0x2000, 0x5A);
    setModeUpdi(s, 0x10);
    std::vector<uint8_t> out =
        testutil::send(s, 0x11, param8(XPRG_PARAM_UPDI_BIT_US, 20));
    expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogUpdiBitUs, 20);
    target.attach();
    hosthal::clearEvents();
    out = testutil::send(s, 0x12, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x12, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_UPDI);
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK(target.keyMatched());
    CHECK_EQ(target.sibReadCount(), 1);
    CHECK(countUs(20) > 0);
    CHECK_EQ(countUs(10), 0);
    // 16-bit times BREAK = 320 us at 20 us/bit.
    CHECK(countUs(320) >= 1);

    out = testutil::send(s, 0x13, upditest::readBody(XPRG_MEM_TYPE_DATA, 0x2000, 1));
    expectXprog(out, 0x13, XPRG_CMD_READ_MEM, XPRG_ERR_OK, {0x5A});
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK_EQ(countUs(10), 0);
  }
  // Minimum supported 4 us bit time also round-trips through the fake target.
  {
    Session s = fresh();
    FakeUpdiTarget target;
    target.setBitUs(4);
    setModeUpdi(s, 0x20);
    std::vector<uint8_t> out =
        testutil::send(s, 0x21, param8(XPRG_PARAM_UPDI_BIT_US, 4));
    expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    target.attach();
    hosthal::clearEvents();
    out = testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ(target.txFramingErrors(), 0);
    CHECK(target.keyMatched());
    CHECK(countUs(4) > 0);
    CHECK_EQ(countUs(10), 0);
    CHECK(countUs(64) >= 1);  // 16-bit BREAK = 64 us at 4 us/bit
  }
}

TEST_CASE(xprog_debugwire_spm_and_eeprom_delay_params) {
  // Default delays are 5 ms for each post-SPM step and EEPROM byte.
  {
    Session s = fresh();
    FakeDebugWireTarget target;
    setModeDebugWire(s, 0x10);
    uint8_t q = 0x11;
    configureDw(s, q, 16, 0x3F00);
    target.setFlashPageSize(16);
    target.attach();
    std::vector<uint8_t> out =
        testutil::send(s, q++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    hosthal::clearEvents();
    std::vector<uint8_t> page(16, 0x55);
    out = testutil::send(
        s, q++, dwtest::writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, page));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
    CHECK_EQ(countMs(5), 3);
    hosthal::clearEvents();
    out = testutil::send(
        s, q++, dwtest::writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0010, {0x12}));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
    CHECK_EQ(countMs(5), 1);
  }

  // Configured 12 ms delays replace the fixed 5 ms values.
  {
    Session s = fresh();
    FakeDebugWireTarget target;
    setModeDebugWire(s, 0x10);
    uint8_t q = 0x11;
    configureDw(s, q, 16, 0x3F00);
    std::vector<uint8_t> out =
        testutil::send(s, q++, param8(XPRG_PARAM_DW_SPM_DELAY_MS, 12));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    out = testutil::send(s, q++, param8(XPRG_PARAM_DW_EEPROM_DELAY_MS, 12));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.dwSpmDelayMs, 12);
    CHECK_EQ((int)s.dwEepromDelayMs, 12);
    target.setFlashPageSize(16);
    target.attach();
    out = testutil::send(s, q++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);

    hosthal::clearEvents();
    std::vector<uint8_t> page(16);
    for (uint16_t i = 0; i < 16; i++) page[i] = (uint8_t)(0xA0 + i);
    out = testutil::send(
        s, q++, dwtest::writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, page));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
    CHECK_EQ(countMs(12), 3);
    CHECK_EQ(countMs(5), 0);
    for (uint32_t i = 0; i < page.size(); i++) {
      CHECK_EQ((int)target.flash(0x0040 + i), (int)page[i]);
    }

    hosthal::clearEvents();
    out = testutil::send(
        s, q++, dwtest::writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0010, {0x11, 0x22}));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
    CHECK_EQ(countMs(12), 2);
    CHECK_EQ(countMs(5), 0);
    CHECK_EQ((int)target.eeprom(0x0010), 0x11);
    CHECK_EQ((int)target.eeprom(0x0011), 0x22);
  }

  // Zero delays are valid and skip the delay calls entirely.
  {
    Session s = fresh();
    FakeDebugWireTarget target;
    setModeDebugWire(s, 0x10);
    uint8_t q = 0x11;
    configureDw(s, q, 16, 0x3F00);
    std::vector<uint8_t> out =
        testutil::send(s, q++, param8(XPRG_PARAM_DW_SPM_DELAY_MS, 0));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    out = testutil::send(s, q++, param8(XPRG_PARAM_DW_EEPROM_DELAY_MS, 0));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    target.setFlashPageSize(16);
    target.attach();
    out = testutil::send(s, q++, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);

    hosthal::clearEvents();
    std::vector<uint8_t> page(16, 0x3C);
    out = testutil::send(
        s, q++, dwtest::writeBody(XPRG_MEM_TYPE_APPL, 0, 0x0040, page));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
    CHECK_EQ(countMs(5), 0);
    CHECK_EQ(countMs(0), 0);
    CHECK_EQ((int)target.flash(0x0040), 0x3C);
    CHECK_EQ((int)target.flash(0x004F), 0x3C);

    hosthal::clearEvents();
    out = testutil::send(
        s, q++, dwtest::writeBody(XPRG_MEM_TYPE_EEPROM, 0, 0x0010, {0x77}));
    expectXprog(out, (uint8_t)(q - 1), XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
    CHECK_EQ(countMs(5), 0);
    CHECK_EQ(countMs(0), 0);
    CHECK_EQ((int)target.eeprom(0x0010), 0x77);
  }
}
