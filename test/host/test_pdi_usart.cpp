/*
  test_pdi_usart.cpp
  Tests the optional XMEGA hardware-USART PDI fast path (ATmega2560 USART3
  TXD3=D14 / RXD3=D15 / XCK3=PJ2; external 220 ohm TX/RX resistors and
  XCK->PDI_CLK). The fake responder is a byte-level PDI target that decodes
  host frames delivered through halPdiUsartSendByte and returns PDI
  responses through halPdiUsartRecvByte, so the full XPROG PDI engine is
  exercised over the fast transport on both frontends.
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
#include "pdi_test_utils.h"

using namespace xprogtest;
using namespace pditest;
using cmdtest::expectSimpleResponse;
using cmdtest::fresh;

namespace {

class FakeUsartPdiTarget {
 public:
  FakeUsartPdiTarget() : nvmBase_(0x010001C0) {
    mem_[nvmBase_ | 0x0F] = 0x00;  // NVM STATUS ready (not busy)
  }

  void attach() {
    hosthal::setPdiUsartHooks(&FakeUsartPdiTarget::txThunk,
                              &FakeUsartPdiTarget::rxThunk, this);
  }
  void setNvmBase(uint32_t base) { nvmBase_ = base; }
  void setMem(uint32_t addr, uint8_t v) { mem_[addr] = v; }
  uint8_t mem(uint32_t addr) const {
    auto it = mem_.find(addr);
    return it == mem_.end() ? 0xFF : it->second;
  }
  void setDropResponses(bool drop) { drop_ = drop; }
  void setFramingError(bool err) { framingError_ = err; }
  bool nvmen() const { return nvmen_; }
  const std::vector<uint8_t>& rxBytes() const { return rx_; }

 private:
  static void txThunk(void* ctx, uint8_t b) {
    static_cast<FakeUsartPdiTarget*>(ctx)->onTx(b);
  }
  static uint8_t rxThunk(void* ctx, uint8_t* out) {
    return static_cast<FakeUsartPdiTarget*>(ctx)->onRx(out);
  }

  void pushOut(uint8_t b) {
    if (!drop_) out_.push_back(b);
  }
  // Byte-stream PDI command interpreter. Bytes following an opcode are
  // accumulated in args_ until the command's fixed/variable length is met.
  void onTx(uint8_t b) {
    rx_.push_back(b);
    if (waitCount_ > 0) {
      args_.push_back(b);
      if (--waitCount_ == 0) finishCommand();
      return;
    }
    const uint8_t op = b & 0xF0;
    if (op == 0x00) {  // LDS: 4 addr bytes
      args_.clear(); args_.push_back(b); waitCount_ = 4; return;
    }
    if (op == 0x40) {  // STS: 4 addr + data
      args_.clear(); args_.push_back(b); waitCount_ = 5; return;
    }
    if (op == 0x60) {  // ST pointer/indirect: 4 addr (0x6B) or 1 data (0x64)
      args_.clear(); args_.push_back(b);
      waitCount_ = (b == 0x6B) ? 4 : 1;
      return;
    }
    if (op == 0x80) {  // LDCS: immediate response
      const uint8_t reg = b & 0x0F;
      if (reg == 0) pushOut(nvmen_ ? 0x02 : 0x00);
      else if (reg == 1) pushOut(resetReg_);
      else if (reg == 2) pushOut(ctrlReg_);
      else pushOut(0);
      return;
    }
    if (op == 0xC0) {  // STCS: 1 value byte
      args_.clear(); args_.push_back(b); waitCount_ = 1; return;
    }
    if (op == 0xA0) {  // REPEAT: 1 count byte
      args_.clear(); args_.push_back(b); waitCount_ = 1; return;
    }
    if (op == 0xE0) {  // KEY: 8 key bytes
      args_.clear(); args_.push_back(b); waitCount_ = 8; return;
    }
    if (b == 0x24 || b == 0x20) {  // LD indirect PI / indirect
      uint16_t count = 1;
      if (b == 0x24 && repeatCount_ > 0) {
        count = repeatCount_;
        repeatCount_ = 0;
      }
      for (uint16_t i = 0; i < count; i++) {
        pushOut(mem(pointer_));
        if (b == 0x24) pointer_++;
      }
      return;
    }
  }

  void finishCommand() {
    const uint8_t cmd = args_[0];
    if ((cmd & 0xF0) == 0x00) {  // LDS
      const uint32_t a = args_[1] | ((uint32_t)args_[2] << 8) |
                         ((uint32_t)args_[3] << 16) |
                         ((uint32_t)args_[4] << 24);
      pushOut(mem(a));
    } else if ((cmd & 0xF0) == 0x40) {  // STS
      const uint32_t a = args_[1] | ((uint32_t)args_[2] << 8) |
                         ((uint32_t)args_[3] << 16) |
                         ((uint32_t)args_[4] << 24);
      mem_[a] = args_[5];
      if (a == (nvmBase_ | 0x0A)) nvmCmd_ = args_[5];
    } else if (cmd == 0x6B) {  // ST pointer direct
      pointer_ = args_[1] | ((uint32_t)args_[2] << 8) |
                 ((uint32_t)args_[3] << 16) |
                 ((uint32_t)args_[4] << 24);
    } else if (cmd == 0x64) {  // ST indirect PI
      mem_[pointer_++] = args_[1];
    } else if ((cmd & 0xF0) == 0xC0) {  // STCS
      const uint8_t reg = cmd & 0x0F;
      if (reg == 1) resetReg_ = args_[1];
      else if (reg == 2) ctrlReg_ = args_[1];
    } else if ((cmd & 0xF0) == 0xE0) {  // KEY
      // 8-byte PDI key; after the full key is shifted in, NVMEN becomes set.
      nvmen_ = true;
    } else if ((cmd & 0xF0) == 0xA0) {
      repeatCount_ = (uint16_t)args_[1] + 1;
    }
    args_.clear();
  }

  uint8_t onRx(uint8_t* out) {
    if (framingError_) return 2;
    if (out_.empty()) return 1;
    *out = out_.front();
    out_.pop_front();
    return 0;
  }

  uint32_t nvmBase_;
  std::vector<uint8_t> args_;
  uint8_t waitCount_ = 0;
  std::deque<uint8_t> out_;
  std::map<uint32_t, uint8_t> mem_;
  uint32_t pointer_ = 0;
  uint16_t repeatCount_ = 0;
  uint8_t resetReg_ = 0x59;
  uint8_t ctrlReg_ = 0x02;
  uint8_t nvmCmd_ = 0;
  bool nvmen_ = false;
  bool drop_ = false;
  bool framingError_ = false;
  std::vector<uint8_t> rx_;
};

std::vector<uint8_t> setUsartBody(uint8_t value) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_PDI_USART, value};
}

std::vector<uint8_t> setUsartBaudBody(uint16_t khz) {
  return {CMD_XPROG, XPRG_CMD_SET_PARAM, XPRG_PARAM_PDI_USART_BAUD_KHZ,
          (uint8_t)(khz >> 8), (uint8_t)khz};
}

}  // namespace

TEST_CASE(pdi_usart_set_param_validation_and_default_off) {
  Session s = fresh();
  CHECK(!s.xprogPdiUsart);
  std::vector<uint8_t> out =
      testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);

  out = testutil::send(s, 0x11, {CMD_XPROG, XPRG_CMD_SET_PARAM,
                                 XPRG_PARAM_PDI_USART});
  xprogtest::expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_FAILED);
  CHECK(!s.xprogPdiUsart);

  out = testutil::send(s, 0x12, setUsartBody(2));
  xprogtest::expectXprog(out, 0x12, XPRG_CMD_SET_PARAM,
                         XPRG_ERR_ILLEGAL_PARAM);
  CHECK(!s.xprogPdiUsart);

  out = testutil::send(s, 0x13, setUsartBody(1));
  xprogtest::expectXprog(out, 0x13, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK(s.xprogPdiUsart);

  out = testutil::send(s, 0x14, setUsartBody(0));
  xprogtest::expectXprog(out, 0x14, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  CHECK(!s.xprogPdiUsart);
}

TEST_CASE(pdi_usart_fast_path_enter_read_write_leave) {
  Session s = fresh();
  FakeUsartPdiTarget target;
  target.attach();
  target.setMem(0x00800000u, 0x42);
  target.setMem(0x00800001u, 0x43);
  target.setMem(0x00800002u, 0x44);

  std::vector<uint8_t> out =
      testutil::send(s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x21, setUsartBody(1));
  xprogtest::expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  hosthal::clearEvents();
  out = testutil::send(s, 0x22, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x22, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_PDI);
  CHECK(hosthal::pdiUsartActive());
  CHECK_EQ(hosthal::pdiUsartBeginCount(), 1);
  CHECK(target.nvmen());
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  // No bit-banged XPROG clock/data pin activity: only HAL USART traffic.
  CHECK(!everPinOutput(XPROG_PIN_DATA));
  CHECK(!everPinOutput(XPROG_PIN_CLK));

  // Single-byte LDS read.
  out = testutil::send(s, 0x23, readBody(XPRG_MEM_TYPE_APPL, 0x00800000u, 1));
  xprogtest::expectXprog(out, 0x23, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
                         std::vector<uint8_t>({0x42}));
  CHECK(hosthal::pdiUsartBeginRxCount() >= 1);

  // Multi-byte REPEAT + LD_PI read.
  out = testutil::send(s, 0x24, readBody(XPRG_MEM_TYPE_APPL, 0x00800000u, 3));
  xprogtest::expectXprog(out, 0x24, XPRG_CMD_READ_MEM, XPRG_ERR_OK,
                         std::vector<uint8_t>({0x42, 0x43, 0x44}));

  out = testutil::send(s, 0x25, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
  xprogtest::expectXprog(out, 0x25, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!hosthal::pdiUsartActive());
  CHECK_EQ(hosthal::pdiUsartEndCount(), 1);
  CHECK(!everPinOutput(XPROG_PIN_VCC));
}

TEST_CASE(pdi_usart_fast_path_timeout_cleans_up) {
  Session s = fresh();
  FakeUsartPdiTarget target;
  target.attach();
  target.setDropResponses(true);
  std::vector<uint8_t> out =
      testutil::send(s, 0x30, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x30, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x31, setUsartBody(1));
  xprogtest::expectXprog(out, 0x31, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);

  out = testutil::send(s, 0x32, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x32, XPRG_CMD_ENTER_PROGMODE,
                         XPRG_ERR_TIMEOUT);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!hosthal::pdiUsartActive());
  CHECK_EQ(hosthal::pdiUsartEndCount(), 1);
  CHECK(!everPinOutput(XPROG_PIN_VCC));
  CHECK(!pinDdrBit(XPROG_PIN_DATA));
  CHECK(!pinDdrBit(XPROG_PIN_CLK));
  CHECK(!pinDdrBit(XPROG_PIN_VCC));
}

TEST_CASE(pdi_usart_fast_path_framing_error_maps_failed) {
  Session s = fresh();
  FakeUsartPdiTarget target;
  target.attach();
  target.setFramingError(true);
  std::vector<uint8_t> out =
      testutil::send(s, 0x40, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  expectSimpleResponse(out, 0x40, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  out = testutil::send(s, 0x41, setUsartBody(1));
  xprogtest::expectXprog(out, 0x41, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
  out = testutil::send(s, 0x42, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, 0x42, XPRG_CMD_ENTER_PROGMODE,
                         XPRG_ERR_FAILED);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK(!hosthal::pdiUsartActive());
  CHECK_EQ(hosthal::pdiUsartEndCount(), 1);
  CHECK(!everPinOutput(XPROG_PIN_VCC));
}

TEST_CASE(pdi_usart_baud_param_default_and_selection) {
  // Default USART3 baud is 2 MHz; it must reach halPdiUsartBegin(baudHz).
  {
    Session s = fresh();
    CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);
    FakeUsartPdiTarget target;
    target.attach();
    std::vector<uint8_t> out =
        testutil::send(s, 0x10, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
    expectSimpleResponse(out, 0x10, CMD_XPROG_SETMODE, STATUS_CMD_OK);
    out = testutil::send(s, 0x11, setUsartBody(1));
    xprogtest::expectXprog(out, 0x11, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    hosthal::clearEvents();
    out = testutil::send(s, 0x12, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    xprogtest::expectXprog(out, 0x12, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ(hosthal::pdiUsartBeginCount(), 1);
    CHECK_EQ(hosthal::pdiUsartBaudHz(), (uint32_t)2000000);
    CHECK(cmdtest::hasEvent(hosthal::EventType::PdiUsartBegin, 2000000));
    out = testutil::send(s, 0x13, {CMD_XPROG, XPRG_CMD_LEAVE_PROGMODE});
    xprogtest::expectXprog(out, 0x13, XPRG_CMD_LEAVE_PROGMODE, XPRG_ERR_OK);
  }

  // Selected kHz values reach the HAL as Hz (including the 50/8000 bounds).
  const uint16_t kHzValues[] = {500, 1000, 4000, 50, 8000};
  for (size_t i = 0; i < sizeof(kHzValues) / sizeof(kHzValues[0]); i++) {
    const uint16_t khz = kHzValues[i];
    Session s = fresh();
    FakeUsartPdiTarget target;
    target.attach();
    std::vector<uint8_t> out =
        testutil::send(s, 0x20, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
    expectSimpleResponse(out, 0x20, CMD_XPROG_SETMODE, STATUS_CMD_OK);
    out = testutil::send(s, 0x21, setUsartBody(1));
    xprogtest::expectXprog(out, 0x21, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    out = testutil::send(s, 0x22, setUsartBaudBody(khz));
    xprogtest::expectXprog(out, 0x22, XPRG_CMD_SET_PARAM, XPRG_ERR_OK);
    CHECK_EQ((int)s.xprogPdiUsartBaudKhz, (int)khz);
    hosthal::clearEvents();
    out = testutil::send(s, 0x23, {CMD_XPROG, XPRG_CMD_ENTER_PROGMODE});
    xprogtest::expectXprog(out, 0x23, XPRG_CMD_ENTER_PROGMODE, XPRG_ERR_OK);
    CHECK_EQ(hosthal::pdiUsartBeginCount(), 1);
    CHECK_EQ(hosthal::pdiUsartBaudHz(), (uint32_t)khz * 1000UL);
    CHECK(cmdtest::hasEvent(hosthal::EventType::PdiUsartBegin,
                            (uint32_t)khz * 1000UL));
  }
}
