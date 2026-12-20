/*
  pdi_test_utils.h
  Shared helpers for the XPROG PDI/XMEGA host tests: XPROG request builders,
  ENTER helper with the fake XMEGA target, adapter pin/delay trace helpers.
*/

#pragma once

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

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD
#include "fake_xmega_target.h"
#endif

namespace pditest {

inline std::vector<uint8_t> eraseBody(uint8_t type, uint32_t addr) {
  return {CMD_XPROG, XPRG_CMD_ERASE, type,
          (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
          (uint8_t)(addr >> 8), (uint8_t)addr};
}

inline std::vector<uint8_t> writeBody(uint8_t memType, uint8_t writeMode,
                                      uint32_t addr,
                                      const std::vector<uint8_t>& data) {
  std::vector<uint8_t> b = {
      CMD_XPROG, XPRG_CMD_WRITE_MEM, memType, writeMode,
      (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
      (uint8_t)(addr >> 8), (uint8_t)addr,
      (uint8_t)(data.size() >> 8), (uint8_t)data.size()};
  b.insert(b.end(), data.begin(), data.end());
  return b;
}

inline std::vector<uint8_t> readBody(uint8_t memType, uint32_t addr,
                                     uint16_t len) {
  return {CMD_XPROG, XPRG_CMD_READ_MEM, memType,
          (uint8_t)(addr >> 24), (uint8_t)(addr >> 16),
          (uint8_t)(addr >> 8), (uint8_t)addr,
          (uint8_t)(len >> 8), (uint8_t)len};
}

inline std::vector<uint8_t> crcBody(uint8_t type) {
  return {CMD_XPROG, XPRG_CMD_CRC, type};
}

inline int findDelayMs(uint32_t ms, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayMs && ev[i].a == ms) {
      return (int)i;
    }
  }
  return -1;
}

inline int findDelayUs(uint32_t us, size_t from = 0) {
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = from; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DelayUs && ev[i].a == us) {
      return (int)i;
    }
  }
  return -1;
}

#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD

inline bool everPinOutput(uint8_t logicalPin) {
  const uint8_t port = xprogtest::adapterPort(logicalPin);
  const uint8_t mask = xprogtest::adapterMask(logicalPin);
  const std::vector<hosthal::Event>& ev = hosthal::events();
  for (size_t i = 0; i < ev.size(); i++) {
    if (ev[i].type == hosthal::EventType::DdrWrite && ev[i].a == port &&
        (ev[i].b & mask) != 0) {
      return true;
    }
  }
  return false;
}

inline void enterPdiExpectStatus(Session& s, FakeXmegaTarget& target,
                                 uint8_t seq, uint8_t status) {
  std::vector<uint8_t> out =
      testutil::send(s, seq, {CMD_XPROG_SETMODE, XPRG_MODE_PDI});
  cmdtest::expectSimpleResponse(out, seq, CMD_XPROG_SETMODE, STATUS_CMD_OK);
  target.attach();
  out = testutil::send(s, (uint8_t)(seq + 1), {CMD_XPROG,
                                               XPRG_CMD_ENTER_PROGMODE});
  xprogtest::expectXprog(out, (uint8_t)(seq + 1), XPRG_CMD_ENTER_PROGMODE,
                         status);
}

inline void enterPdi(Session& s, FakeXmegaTarget& target, uint8_t seq = 0x10) {
  enterPdiExpectStatus(s, target, seq, XPRG_ERR_OK);
}

inline bool endsWith(const std::vector<uint8_t>& all,
                     const std::vector<uint8_t>& suffix) {
  if (all.size() < suffix.size()) return false;
  size_t off = all.size() - suffix.size();
  for (size_t i = 0; i < suffix.size(); i++) {
    if (all[off + i] != suffix[i]) return false;
  }
  return true;
}

inline std::vector<uint8_t> addrLe32(uint32_t a) {
  return {(uint8_t)a, (uint8_t)(a >> 8), (uint8_t)(a >> 16),
          (uint8_t)(a >> 24)};
}

#endif  // SHIELD

}  // namespace pditest
