/*
  test_tpi_usart.cpp
  Tests the optional ATmega2560 hardware-USART3 TPI fast path (TXD3=D14,
  RXD3=D15, XCK3=PJ2; external 220 ohm TX/RX resistors to TPIDATA and
  XCK3->TPICLK, with the normal VCC/GND/RESET wiring). The fake responder is
  a byte-level TPI target that decodes host frames delivered through the
  shared halPdiUsart* USART3 transport and returns TPI responses through it,
  so the full XPROG TPI engine runs over the fast transport on both
  frontends.
*/

#include <cstring>
#include <deque>
#include <map>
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

using namespace xprogtest;
using namespace pditest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

class FakeUsartTpiTarget {
 public:
  FakeUsartTpiTarget() { mem_.assign(65536, 0xFF); }

  void attach() {
    hosthal::setPdiUsartHooks(&FakeUsartTpiTarget::txThunk,
                              &FakeUsartTpiTarget::rxThunk, this);
  }
  void setMem(uint16_t address, uint8_t value) { mem_[address] = value; }
  uint8_t mem(uint16_t address) const { return mem_[address]; }
  void setDropResponses(bool drop) { if (drop) drop_ = true; }
  void setFramingError(bool err) { framingError_ = err; }
  bool nvmen() const { return nvmen_; }
  bool keyMatched() const { return keyMatched_; }
  uint8_t tpipcr() const { return tpipcr_; }
  int responseBytesQueued() const { return responseBytesQueued_; }
  const std::vector<uint8_t>& rxBytes() const { return rx_; }

 private:
  static void txThunk(void* ctx, uint8_t b) {
    static_cast<FakeUsartTpiTarget*>(ctx)->onTx(b);
  }
  static uint8_t rxThunk(void* ctx, uint8_t* out) {
    return static_cast<FakeUsartTpiTarget*>(ctx)->onRx(out);
  }

  void pushOut(uint8_t b) {
    if (drop_) return;
    out_.push_back(b);
    responseBytesQueued_++;
  }

  // Byte-stream TPI command decoder. Fixed/variable argument counts are
  // accumulated in args_ until the command is complete.
  void onTx(uint8_t b) {
    rx_.push_back(b);
    if (waitCount_ > 0) {
      args_.push_back(b);
      if (--waitCount_ == 0) finishCommand();
      return;
    }
    args_.clear();
    args_.push_back(b);
    if (b == 0x68 || b == 0x69 || b == 0xC2 || b == 0xF3 || b == 0x64 ||
        b == 0x60) {
      waitCount_ = 1;
      return;
    }
    if (b == 0xE0) {
      waitCount_ = 8;
      return;
    }
    finishCommand();
  }

  void finishCommand() {
    const uint8_t cmd = args_[0];
    if (cmd == 0x68) {
      pointer_ = (uint16_t)((pointer_ & 0xFF00u) | args_[1]);
    } else if (cmd == 0x69) {
      pointer_ = (uint16_t)((pointer_ & 0x00FFu) | ((uint16_t)args_[1] << 8));
    } else if (cmd == 0xC2) {
      tpipcr_ = args_[1];
    } else if (cmd == 0x8F) {  // SLDCS TPIIR
      pushOut(0x80);
    } else if (cmd == 0x80) {  // SLDCS TPISR
      pushOut(nvmen_ ? 0x02 : 0x00);
    } else if (cmd == 0xE0) {  // SKEY + 8 key bytes
      const uint8_t key[8] = {0xFF, 0x88, 0xD8, 0xCD,
                              0x45, 0xAB, 0x89, 0x12};
      keyMatched_ = (args_.size() == 9 &&
                     memcmp(&args_[1], key, 8) == 0);
      if (keyMatched_) nvmen_ = true;
    } else if (cmd == 0xF3) {  // SOUT NVMCMD (default I/O 0x33)
      nvmCmd_ = args_[1];
    } else if ((cmd & 0xF0) == 0x70) {  // SIN (NVMCSR default 0x72)
      pushOut(0x00);                    // NVMBSY clear
    } else if (cmd == 0x24) {  // SLD_PI
      pushOut(mem_[pointer_++]);
    } else if (cmd == 0x64) {  // SST_PI
      mem_[pointer_++] = args_[1];
    }  // 0x60 SST (erase trigger) needs no response
    args_.clear();
  }

  uint8_t onRx(uint8_t* out) {
    if (framingError_) return 2;
    if (out_.empty()) return 1;
    *out = out_.front();
    out_.pop_front();
    return 0;
  }

  std::vector<uint8_t> mem_;
  uint16_t pointer_ = 0;
  uint8_t tpipcr_ = 0;
  uint8_t nvmCmd_ = 0;
  bool nvmen_ = false;
  bool keyMatched_ = false;
  bool drop_ = false;
  bool framingError_ = false;
  std::deque<uint8_t> out_;
  std::vector<uint8_t> args_;
  uint8_t waitCount_ = 0;
  std::vector<uint8_t> rx_;
  int responseBytesQueued_ = 0;
};

std::vector<uint8_t> setUsartBody(uint8_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_TPI_USART, value};
}

std::vector<uint8_t> setUsartBaudBody(uint16_t khz) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_TPI_USART_BAUD_KHZ,
          (uint8_t)(khz >> 8), (uint8_t)khz};
}

}  // namespace

TEST_CASE(tpi_usart_set_param_validation_and_default_off) {
  Session s = fresh();
  CHECK(!s.xprogTpiUsart);
  CHECK_EQ((int)s.xprogTpiUsartBaudKhz, 1000);
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);

  out = testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_SET_PARAM,
                                 XPRG_PARAM_TPI_USART});
  expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  CHECK(!s.xprogTpiUsart);

  out = testutil::send(s, 0x12, setUsartBody(2));
  expectXprog(out, 0x12, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
  CHECK(!s.xprogTpiUsart);

  out = testutil::send(s, 0x13, setUsartBody(1));
  expectXprog(out, 0x13, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK(s.xprogTpiUsart);

  out = testutil::send(s, 0x14, setUsartBody(0));
  expectXprog(out, 0x14, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK(!s.xprogTpiUsart);

  // Baud parameter: exact 2-byte length and 50..2000 kHz range.
  out = testutil::send(s, 0x15,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_TPI_USART_BAUD_KHZ});
  expectXprog(out, 0x15, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  out = testutil::send(s, 0x16,
                       {CMD_XPROG, XPRG_CMD_SET_PARAM,
                        XPRG_PARAM_TPI_USART_BAUD_KHZ, 0x07});
  expectXprog(out, 0x16, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  std::vector<uint8_t> extra = setUsartBaudBody(1000);
  extra.push_back(0x00);
  out = testutil::send(s, 0x17, extra);
  expectXprog(out, 0x17, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.xprogTpiUsartBaudKhz, 1000);

  const uint16_t invalid[] = {0, 49, 2001, 4000};
  uint8_t seq = 0x18;
  for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
    out = testutil::send(s, seq++, setUsartBaudBody(invalid[i]));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_ILLEGAL_PARAM);
    CHECK_EQ((int)s.xprogTpiUsartBaudKhz, 1000);
  }
  const uint16_t valid[] = {50, 500, 1000, 2000};
  for (size_t i = 0; i < sizeof(valid) / sizeof(valid[0]); i++) {
    out = testutil::send(s, seq++, setUsartBaudBody(valid[i]));
    expectXprog(out, seq - 1, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogTpiUsartBaudKhz, (int)valid[i]);
  }
  CHECK(!cmdtest::hasHardwareActivity());
}

TEST_CASE(tpi_usart_fast_path_enter_read_write_leave) {
  Session s = fresh();
  FakeUsartTpiTarget target;
  target.attach();
  target.setMem(0x1234, 0x11);
  target.setMem(0x1235, 0x22);
  target.setMem(0x1236, 0x33);
  target.setMem(0x1237, 0x44);

  std::vector<uint8_t> out =
      testutil::send(s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x21, setUsartBody(1));
  expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  hosthal::clearEvents();
  out = testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_TPI);
  CHECK(hosthal::tpiUsartActive());
  CHECK_EQ(hosthal::tpiUsartBeginCount(), 1);
  CHECK_EQ(hosthal::tpiUsartBaudHz(), (uint32_t)1000000);
  CHECK(cmdtest::hasEvent(hosthal::EventType::TpiUsartBegin, 1000000));
  CHECK(target.nvmen());
  CHECK(target.keyMatched());
  CHECK_EQ((int)target.tpipcr(), 0x07);
  // Fast path never bit-bangs the XPROG DATA/CLK pins; only RESET/VCC/GND
  // use the logical adapter pins.
  CHECK(!everPinOutput(XPROG_PIN_DATA));
  CHECK(!everPinOutput(XPROG_PIN_CLK));
#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
#endif
  // VCC/RESET entry timing is unchanged.
  CHECK_EQ(countMs(150), 2);
  CHECK_EQ(countMs(10), 1);

  // Single-byte and multi-byte reads through the USART3 responder.
  out = testutil::send(s, 0x23,
                       readBody(XPRG_MEM_TYPE_APPL, 0x00001234u, 1));
  expectXprog(out, 0x23, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              std::vector<uint8_t>({0x11}));
  out = testutil::send(s, 0x24,
                       readBody(XPRG_MEM_TYPE_APPL, 0x00001234u, 4));
  expectXprog(out, 0x24, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
              std::vector<uint8_t>({0x11, 0x22, 0x33, 0x44}));

  // Word writes through the USART3 responder.
  out = testutil::send(
      s, 0x25,
      writeBody(XPRG_MEM_TYPE_APPL, XPRG_WRITE_MODE_WRITE, 0x00002000u,
                {0xAA, 0xBB, 0xCC, 0xDD}));
  expectXprog(out, 0x25, XPRG_CMD_WRITE_MEM, XPRG_ERR_OK);
  CHECK_EQ((int)target.mem(0x2000), 0xAA);
  CHECK_EQ((int)target.mem(0x2001), 0xBB);
  CHECK_EQ((int)target.mem(0x2002), 0xCC);
  CHECK_EQ((int)target.mem(0x2003), 0xDD);

  out = testutil::send(s, 0x26, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  expectXprog(out, 0x26, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!hosthal::tpiUsartActive());
  CHECK_EQ(hosthal::tpiUsartEndCount(), 1);
  CHECK(!hosthal::pdiUsartActive());
}

TEST_CASE(tpi_usart_baud_param_selection) {
  const uint16_t khzValues[] = {500, 1000, 2000, 50};
  for (size_t i = 0; i < sizeof(khzValues) / sizeof(khzValues[0]); i++) {
    const uint16_t khz = khzValues[i];
    Session s = fresh();
    FakeUsartTpiTarget target;
    target.attach();
    std::vector<uint8_t> out =
        testutil::send(s, 0x30, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
    expectSimpleResponse(out, 0x30, CMD_XPROG_SETMODE, STATUS_CMD_OK);
    out = testutil::send(s, 0x31, setUsartBody(1));
    expectXprog(out, 0x31, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    out = testutil::send(s, 0x32, setUsartBaudBody(khz));
    expectXprog(out, 0x32, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogTpiUsartBaudKhz, (int)khz);
    hosthal::clearEvents();
    out = testutil::send(s, 0x33, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    expectXprog(out, 0x33, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ(hosthal::tpiUsartBeginCount(), 1);
    CHECK_EQ(hosthal::tpiUsartBaudHz(), (uint32_t)khz * 1000UL);
    CHECK(cmdtest::hasEvent(hosthal::EventType::TpiUsartBegin,
                            (uint32_t)khz * 1000UL));
  }
}

TEST_CASE(tpi_usart_fast_path_timeout_cleans_up) {
  Session s = fresh();
  FakeUsartTpiTarget target;
  target.attach();
  target.setDropResponses(true);
  std::vector<uint8_t> out =
      testutil::send(s, 0x40, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x40, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x41, setUsartBody(1));
  expectXprog(out, 0x41, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  out = testutil::send(s, 0x42, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x42, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_TIMEOUT);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!hosthal::tpiUsartActive());
  CHECK_EQ(hosthal::tpiUsartEndCount(), 1);
  CHECK(!everPinOutput(XPROG_PIN_DATA));
  CHECK(!everPinOutput(XPROG_PIN_CLK));
}

TEST_CASE(tpi_usart_fast_path_framing_error_maps_failed) {
  Session s = fresh();
  FakeUsartTpiTarget target;
  target.attach();
  target.setFramingError(true);
  std::vector<uint8_t> out =
      testutil::send(s, 0x50, {CMD_XPROG_SETMODE, XPRG_MODE_TPI});
  expectSimpleResponse(out, 0x50, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x51, setUsartBody(1));
  expectXprog(out, 0x51, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x52, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  expectXprog(out, 0x52, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_FAILED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!hosthal::tpiUsartActive());
  CHECK_EQ(hosthal::tpiUsartEndCount(), 1);
}
