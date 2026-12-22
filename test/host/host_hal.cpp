/*
  host_hal.cpp
  Fake host implementation of src/hal/hal.h. See host_hal.h for features.
*/

#include <chrono>
#include <cstring>
#include <deque>

#include "hal/hal.h"
#include "host_hal.h"

namespace hosthal {
namespace detail {

const size_t kPinCount = 70;

struct PinReadScript {
  uint8_t port;
  uint8_t mask;
  std::deque<uint8_t> levels;
};

struct State {
  bool logEnabled = true;
  bool wallClock = false;
  std::chrono::steady_clock::time_point wallStart =
      std::chrono::steady_clock::now();
  uint64_t virtualUs = 0;

  uint8_t ddr[HAL_PORT_COUNT];
  uint8_t port[HAL_PORT_COUNT];
  uint8_t extMask[HAL_PORT_COUNT];
  uint8_t extVal[HAL_PORT_COUNT];

  uint8_t pinDir[kPinCount];
  uint8_t pinOut[kPinCount];
  uint8_t pinIn[kPinCount];
  uint16_t pinAnalog[kPinCount] = {};

  std::deque<uint8_t> serialIn;
  std::vector<uint8_t> serialOut;

  uint8_t spiFixedResponse = 0xFF;
  std::deque<uint8_t> spiResponses;
  std::vector<uint8_t> spiMosi;
  std::vector<uint8_t> spiMiso;
  int spiBeginCnt = 0;
  int spiBeginTxCnt = 0;
  int spiEndCnt = 0;
  uint32_t spiClockHz = 0;

  bool pdiUsartActive = false;
  uint32_t pdiUsartBaudHz = 0;
  int pdiUsartBeginCnt = 0;
  int pdiUsartEndCnt = 0;
  int pdiUsartBeginRxCnt = 0;
  bool tpiUsartActive = false;
  uint32_t tpiUsartBaudHz = 0;
  int tpiUsartBeginCnt = 0;
  int tpiUsartEndCnt = 0;
  std::vector<uint8_t> pdiUsartTx;
  PdiUsartTxHook pdiUsartTxHook = nullptr;
  PdiUsartRxHook pdiUsartRxHook = nullptr;
  void* pdiUsartCtx = nullptr;

  bool clockActive = false;
  uint8_t clockPort = 0;
  uint8_t clockMask = 0;
  uint8_t clockPscale = 0;
  uint16_t clockCmatch = 0;
  int clockStartCnt = 0;
  int clockStopCnt = 0;

  bool calClockActive = false;
  uint8_t calClockPort = 0;
  uint8_t calClockMask = 0;
  int calClockStartCnt = 0;
  int calClockStopCnt = 0;

  std::vector<PinReadScript> pinReadScripts;

  PinObserver pinObserver = nullptr;
  void* pinObserverCtx = nullptr;
  PinReadObserver pinReadObserver = nullptr;
  void* pinReadObserverCtx = nullptr;
  TimeObserver timeObserver = nullptr;
  void* timeObserverCtx = nullptr;

  std::vector<Event> events;
  std::vector<DelayEvent> delays;
  std::vector<UiEvent> ui;
};

State& st() {
  static State s;
  return s;
}

uint64_t wallElapsedUs() {
  State& s = st();
  if (!s.wallClock) return 0;
  return (uint64_t)std::chrono::duration_cast<std::chrono::microseconds>(
             std::chrono::steady_clock::now() - s.wallStart)
      .count();
}

uint64_t clockUs() { return st().virtualUs + wallElapsedUs(); }

void logEvent(EventType type, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0) {
  State& s = st();
  if (!s.logEnabled) return;
  Event e;
  e.type = type;
  e.time_us = clockUs();
  e.a = a;
  e.b = b;
  e.c = c;
  s.events.push_back(e);
}

uint8_t pinReadValue(uint8_t p) {
  State& s = st();
  uint8_t out = (uint8_t)(s.port[p] & s.ddr[p]);
  uint8_t inputMask = (uint8_t)~s.ddr[p];
  uint8_t ext = (uint8_t)(s.extVal[p] & s.extMask[p] & inputMask);
  uint8_t pullup = (uint8_t)(s.port[p] & ~s.extMask[p] & inputMask);
  return (uint8_t)(out | ext | pullup);
}

// pinReadValue + optional per-sample scripted bit (queuePinReads).
uint8_t pinReadSample(uint8_t p) {
  State& s = st();
  uint8_t v = pinReadValue(p);
  for (PinReadScript& sc : s.pinReadScripts) {
    if (sc.port == p && !sc.levels.empty()) {
      const uint8_t level = sc.levels.front();
      sc.levels.pop_front();
      if (level) v |= sc.mask;
      else       v &= (uint8_t)~sc.mask;
      break;
    }
  }
  return v;
}

}  // namespace detail

void reset() {
  detail::State& s = detail::st();
  bool logEnabled = s.logEnabled;
  s = detail::State();
  s.logEnabled = logEnabled;
  s.wallStart = std::chrono::steady_clock::now();
  for (size_t i = 0; i < detail::kPinCount; i++) s.pinAnalog[i] = 1023;
}

void setEventLog(bool enabled) { detail::st().logEnabled = enabled; }
bool eventLogEnabled() { return detail::st().logEnabled; }

void useWallClock(bool enable) {
  detail::State& s = detail::st();
  s.wallClock = enable;
  s.wallStart = std::chrono::steady_clock::now();
}

void notifyTimeAdvanced() {
  detail::State& s = detail::st();
  if (s.timeObserver) s.timeObserver(s.timeObserverCtx, detail::clockUs());
}
void advanceUs(uint64_t us) { detail::st().virtualUs += us; notifyTimeAdvanced(); }
void advanceMs(uint32_t ms) { detail::st().virtualUs += (uint64_t)ms * 1000ULL; notifyTimeAdvanced(); }
uint64_t nowUs() { return detail::clockUs(); }
uint32_t nowMs() { return (uint32_t)(detail::clockUs() / 1000ULL); }

uint8_t portReg(uint8_t port) {
  return port < HAL_PORT_COUNT ? detail::st().port[port] : 0;
}
uint8_t ddrReg(uint8_t port) {
  return port < HAL_PORT_COUNT ? detail::st().ddr[port] : 0;
}
uint8_t pinReg(uint8_t port) {
  return port < HAL_PORT_COUNT ? detail::pinReadValue(port) : 0;
}
void setPortReg(uint8_t port, uint8_t value) {
  if (port < HAL_PORT_COUNT) detail::st().port[port] = value;
}
void setDdrReg(uint8_t port, uint8_t value) {
  if (port < HAL_PORT_COUNT) detail::st().ddr[port] = value;
}
void driveExternal(uint8_t port, uint8_t mask, uint8_t value) {
  if (port >= HAL_PORT_COUNT) return;
  detail::State& s = detail::st();
  s.extMask[port] |= mask;
  s.extVal[port] = (uint8_t)((s.extVal[port] & ~mask) | (value & mask));
}
void releaseExternal(uint8_t port) {
  if (port >= HAL_PORT_COUNT) return;
  detail::st().extMask[port] = 0;
  detail::st().extVal[port] = 0;
}
void queuePinReads(uint8_t port, uint8_t mask,
                   const std::vector<uint8_t>& levels) {
  detail::PinReadScript sc;
  sc.port = port;
  sc.mask = mask;
  for (uint8_t level : levels) sc.levels.push_back(level ? 1 : 0);
  detail::st().pinReadScripts.push_back(sc);
}
void setPinObserver(PinObserver observer, void* ctx) {
  detail::st().pinObserver = observer;
  detail::st().pinObserverCtx = ctx;
}
void setPinReadObserver(PinReadObserver observer, void* ctx) {
  detail::st().pinReadObserver = observer;
  detail::st().pinReadObserverCtx = ctx;
}
void setTimeObserver(TimeObserver observer, void* ctx) {
  detail::st().timeObserver = observer;
  detail::st().timeObserverCtx = ctx;
}

uint8_t pinDir(uint8_t pin) { return pin < detail::kPinCount ? detail::st().pinDir[pin] : 0; }
uint8_t pinOut(uint8_t pin) { return pin < detail::kPinCount ? detail::st().pinOut[pin] : 0; }
void setPinInput(uint8_t pin, bool high) {
  if (pin < detail::kPinCount) detail::st().pinIn[pin] = high ? 1 : 0;
}
void setAnalogValue(uint8_t pin, uint16_t value) {
  if (pin < detail::kPinCount) detail::st().pinAnalog[pin] = value > 1023 ? 1023 : value;
}
uint16_t analogValue(uint8_t pin) {
  return pin < detail::kPinCount ? detail::st().pinAnalog[pin] : 0;
}

void feedSerial(const uint8_t* data, size_t len) {
  detail::State& s = detail::st();
  for (size_t i = 0; i < len; i++) s.serialIn.push_back(data[i]);
}
void feedSerial(const std::vector<uint8_t>& bytes) {
  feedSerial(bytes.data(), bytes.size());
}
size_t serialPending() { return detail::st().serialIn.size(); }
std::vector<uint8_t> takeSerialOut() {
  detail::State& s = detail::st();
  std::vector<uint8_t> out;
  out.swap(s.serialOut);
  return out;
}
void clearSerialOut() { detail::st().serialOut.clear(); }

void setSpiFixedResponse(uint8_t value) { detail::st().spiFixedResponse = value; }
void queueSpiResponse(const std::vector<uint8_t>& bytes) {
  detail::State& s = detail::st();
  for (uint8_t b : bytes) s.spiResponses.push_back(b);
}
const std::vector<uint8_t>& spiMosiLog() { return detail::st().spiMosi; }
const std::vector<uint8_t>& spiMisoLog() { return detail::st().spiMiso; }
int spiBeginCount() { return detail::st().spiBeginCnt; }
int spiBeginTransactionCount() { return detail::st().spiBeginTxCnt; }
int spiEndCount() { return detail::st().spiEndCnt; }
uint32_t spiBeginTransactionClockHz() { return detail::st().spiClockHz; }

void setPdiUsartHooks(PdiUsartTxHook tx, PdiUsartRxHook rx, void* ctx) {
  detail::State& s = detail::st();
  s.pdiUsartTxHook = tx;
  s.pdiUsartRxHook = rx;
  s.pdiUsartCtx = ctx;
}
bool pdiUsartActive() { return detail::st().pdiUsartActive; }
int pdiUsartBeginCount() { return detail::st().pdiUsartBeginCnt; }
uint32_t pdiUsartBaudHz() { return detail::st().pdiUsartBaudHz; }
int pdiUsartEndCount() { return detail::st().pdiUsartEndCnt; }
int pdiUsartBeginRxCount() { return detail::st().pdiUsartBeginRxCnt; }
const std::vector<uint8_t>& pdiUsartTxLog() { return detail::st().pdiUsartTx; }
bool tpiUsartActive() { return detail::st().tpiUsartActive; }
int tpiUsartBeginCount() { return detail::st().tpiUsartBeginCnt; }
uint32_t tpiUsartBaudHz() { return detail::st().tpiUsartBaudHz; }
int tpiUsartEndCount() { return detail::st().tpiUsartEndCnt; }

bool clockOutActive() { return detail::st().clockActive; }
uint8_t clockOutPort() { return detail::st().clockPort; }
uint8_t clockOutMask() { return detail::st().clockMask; }
uint8_t clockOutPscale() { return detail::st().clockPscale; }
uint16_t clockOutCmatch() { return detail::st().clockCmatch; }
int clockOutStartCount() { return detail::st().clockStartCnt; }
int clockOutStopCount() { return detail::st().clockStopCnt; }

bool calClockActive() { return detail::st().calClockActive; }
uint8_t calClockPort() { return detail::st().calClockPort; }
uint8_t calClockMask() { return detail::st().calClockMask; }
int calClockStartCount() { return detail::st().calClockStartCnt; }
int calClockStopCount() { return detail::st().calClockStopCnt; }

const std::vector<Event>& events() { return detail::st().events; }
const std::vector<DelayEvent>& delayEvents() { return detail::st().delays; }
void clearEvents() {
  detail::State& s = detail::st();
  s.events.clear();
  s.delays.clear();
}
void clearUiEvents() { detail::st().ui.clear(); }
const std::vector<UiEvent>& uiEvents() { return detail::st().ui; }

void recordUi(UiEvent::Kind kind, uint32_t a, uint32_t b, uint32_t c,
              const char* text) {
  detail::State& s = detail::st();
  UiEvent e;
  e.kind = kind;
  e.a = a;
  e.b = b;
  e.c = c;
  if (text) e.text = text;
  s.ui.push_back(e);
  detail::logEvent(EventType::UiCall, (uint32_t)kind, a, b);
}

}  // namespace hosthal

// ---------------------------------------------------------------------------
// Global HAL symbols declared in src/hal/hal.h (host implementations)
// ---------------------------------------------------------------------------

uint32_t halMillis(void) { return hosthal::nowMs(); }
void halDelayMs(uint32_t ms) {
  if (hosthal::detail::st().logEnabled) {
    hosthal::DelayEvent d = {hosthal::detail::clockUs(), ms, true};
    hosthal::detail::st().delays.push_back(d);
  }
  hosthal::detail::logEvent(hosthal::EventType::DelayMs, ms);
  hosthal::detail::st().virtualUs += (uint64_t)ms * 1000ULL;
  hosthal::notifyTimeAdvanced();
}
void halDelayUs(uint16_t us) {
  if (hosthal::detail::st().logEnabled) {
    hosthal::DelayEvent d = {hosthal::detail::clockUs(), us, false};
    hosthal::detail::st().delays.push_back(d);
  }
  hosthal::detail::logEvent(hosthal::EventType::DelayUs, us);
  hosthal::detail::st().virtualUs += us;
  hosthal::notifyTimeAdvanced();
}

uint8_t halPortGet(uint8_t port) { return hosthal::portReg(port); }
void halPortSet(uint8_t port, uint8_t value) {
  hosthal::detail::logEvent(hosthal::EventType::PortWrite, port, value);
  hosthal::setPortReg(port, value);
  hosthal::detail::State& st = hosthal::detail::st();
  if (st.pinObserver) st.pinObserver(st.pinObserverCtx, port, false, value);
}
uint8_t halDdrGet(uint8_t port) { return hosthal::ddrReg(port); }
void halDdrSet(uint8_t port, uint8_t value) {
  hosthal::detail::logEvent(hosthal::EventType::DdrWrite, port, value);
  hosthal::setDdrReg(port, value);
  hosthal::detail::State& st = hosthal::detail::st();
  if (st.pinObserver) st.pinObserver(st.pinObserverCtx, port, true, value);
}
uint8_t halPinGet(uint8_t port) {
  hosthal::detail::State& st = hosthal::detail::st();
  if (st.pinReadObserver) st.pinReadObserver(st.pinReadObserverCtx, port);
  if (port >= HAL_PORT_COUNT) return 0;
  return hosthal::detail::pinReadSample(port);
}

void halPinMode(uint8_t pin, uint8_t mode) {
  hosthal::detail::logEvent(hosthal::EventType::PinMode, pin, mode);
  if (pin < hosthal::detail::kPinCount) hosthal::detail::st().pinDir[pin] = mode;
}
void halDigitalWrite(uint8_t pin, uint8_t level) {
  hosthal::detail::logEvent(hosthal::EventType::DigitalWrite, pin, level);
  if (pin < hosthal::detail::kPinCount) hosthal::detail::st().pinOut[pin] = level;
}
uint8_t halDigitalRead(uint8_t pin) {
  if (pin >= hosthal::detail::kPinCount) return HAL_LOW;
  return hosthal::detail::st().pinIn[pin] ? HAL_HIGH : HAL_LOW;
}
uint16_t halAnalogRead(uint8_t pin) {
  return hosthal::analogValue(pin);
}

void halSerialBegin(uint32_t baud) {
  hosthal::detail::logEvent(hosthal::EventType::SerialBegin, baud);
}
bool halSerialAvailable(void) { return !hosthal::detail::st().serialIn.empty(); }
uint8_t halSerialRead(void) {
  std::deque<uint8_t>& in = hosthal::detail::st().serialIn;
  if (in.empty()) return 0;
  uint8_t b = in.front();
  in.pop_front();
  return b;
}
void halSerialWrite(uint8_t b) {
  hosthal::detail::logEvent(hosthal::EventType::SerialWrite, b);
  hosthal::detail::st().serialOut.push_back(b);
}

void halSpiBegin(void) {
  hosthal::detail::st().spiBeginCnt++;
  hosthal::detail::logEvent(hosthal::EventType::SpiBegin);
}
void halSpiBeginTransaction(uint32_t clockHz) {
  hosthal::detail::st().spiClockHz = clockHz;
  hosthal::detail::st().spiBeginTxCnt++;
  hosthal::detail::logEvent(hosthal::EventType::SpiBeginTransaction, clockHz);
}
void halSpiEnd(void) {
  hosthal::detail::st().spiEndCnt++;
  hosthal::detail::logEvent(hosthal::EventType::SpiEnd);
}
uint8_t halSpiTransfer(uint8_t b) {
  hosthal::detail::State& s = hosthal::detail::st();
  uint8_t r = s.spiFixedResponse;
  if (!s.spiResponses.empty()) {
    r = s.spiResponses.front();
    s.spiResponses.pop_front();
  }
  s.spiMosi.push_back(b);
  s.spiMiso.push_back(r);
  hosthal::detail::logEvent(hosthal::EventType::SpiTransfer, b, r);
  return r;
}

void halPdiUsartBegin(uint32_t baudHz) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.pdiUsartActive = true;
  s.pdiUsartBaudHz = baudHz;
  s.pdiUsartBeginCnt++;
  hosthal::detail::logEvent(hosthal::EventType::PdiUsartBegin, baudHz);
}
void halTpiUsartBegin(uint32_t baudHz) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.tpiUsartActive = true;
  s.pdiUsartActive = true;
  s.tpiUsartBaudHz = baudHz;
  s.tpiUsartBeginCnt++;
  hosthal::detail::logEvent(hosthal::EventType::TpiUsartBegin, baudHz);
}
void halPdiUsartEnd(void) {
  hosthal::detail::State& s = hosthal::detail::st();
  if (s.tpiUsartActive) {
    s.tpiUsartActive = false;
    s.tpiUsartEndCnt++;
  } else {
    s.pdiUsartEndCnt++;
  }
  s.pdiUsartActive = false;
  hosthal::detail::logEvent(hosthal::EventType::PinMode, 0xFE, 0);
}
void halPdiUsartSendByte(uint8_t b) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.pdiUsartTx.push_back(b);
  hosthal::detail::logEvent(hosthal::EventType::SpiTransfer, 0x100u + b, 0);
  if (s.pdiUsartTxHook) s.pdiUsartTxHook(s.pdiUsartCtx, b);
}
void halPdiUsartBeginRx(void) {
  hosthal::detail::st().pdiUsartBeginRxCnt++;
}
uint8_t halPdiUsartRecvByte(uint8_t& out) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.pdiUsartBeginRxCnt++;
  if (!s.pdiUsartRxHook) return 1;
  return s.pdiUsartRxHook(s.pdiUsartCtx, &out);
}

void halClockOutStart(uint8_t port, uint8_t bitMask, uint8_t pscale,
                      uint16_t cmatch) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.clockActive = true;
  s.clockPort = port;
  s.clockMask = bitMask;
  s.clockPscale = pscale;
  s.clockCmatch = cmatch;
  s.clockStartCnt++;
  // Keep the historical event packing (pscale<<8 | low cmatch byte) for
  // existing event-trace assertions; full 16-bit cmatch is via getter.
  hosthal::detail::logEvent(hosthal::EventType::ClockOutStart, port, bitMask,
                            ((uint32_t)pscale << 8) | (cmatch & 0xFF));
}
void halClockOutStop(void) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.clockActive = false;
  s.clockStopCnt++;
  hosthal::detail::logEvent(hosthal::EventType::ClockOutStop);
}

void halCalClockStart(uint8_t port, uint8_t bitMask) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.calClockActive = true;
  s.calClockPort = port;
  s.calClockMask = bitMask;
  s.calClockStartCnt++;
  hosthal::detail::logEvent(hosthal::EventType::CalClockStart, port, bitMask);
}

void halCalClockStop(void) {
  hosthal::detail::State& s = hosthal::detail::st();
  s.calClockActive = false;
  s.calClockStopCnt++;
  hosthal::detail::logEvent(hosthal::EventType::CalClockStop);
}
