/*
  host_hal.h
  Test-only fake HAL for compiling the portable ATmegaProg core on a host.

  Implements the symbols declared in src/hal/hal.h (virtual time, port bank,
  Arduino-numbered pins, serial, hardware SPI, clock-out) and records an
  ordered event trace so tests can assert timing / ordering / pin activity.
  Also hosts the UI call capture used by fake_ui_shield.cpp.
*/

#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace hosthal {

// One entry per recorded HAL mutation / delay / SPI / clock-out / UI call.
enum class EventType : uint8_t {
  PortWrite,
  DdrWrite,
  PinMode,
  DigitalWrite,
  DelayUs,
  DelayMs,
  SerialBegin,
  SerialWrite,
  SpiBegin,
  SpiBeginTransaction,
  SpiEnd,
  SpiTransfer,
  ClockOutStart,
  ClockOutStop,
  UiCall,
  PdiUsartBegin,
  TpiUsartBegin,
  CalClockStart,
  CalClockStop
};

struct Event {
  EventType type;
  uint64_t time_us;
  uint32_t a;
  uint32_t b;
  uint32_t c;
};

struct DelayEvent {
  uint64_t time_us;  // time at which the delay started
  uint32_t value;    // microseconds or milliseconds as requested
  bool is_ms;
  bool operator==(const DelayEvent& o) const {
    return time_us == o.time_us && value == o.value && is_ms == o.is_ms;
  }
};

struct UiEvent {
  enum Kind : uint8_t {
    UiBegin = 1,
    UiPrintLogo,
    UiShowVTarget,
    UiAnalogInit,
    UiHeartbeat,
    UiViewMcu,
    UiPrintInfo,
    UiTraceCommand,
    UiTraceParam,
    UiTraceHex,
    UiTraceLine,
    UiStatusLeds
  };
  Kind kind;
  uint32_t a;
  uint32_t b;
  uint32_t c;
  std::string text;
};

// ---- lifecycle ----
// Resets all fake hardware, virtual time, event/UI/Delay logs and buffers.
void reset();
// Event recording is enabled by default; sim_main disables it for speed.
void setEventLog(bool enabled);
bool eventLogEnabled();

// Simulator support: when enabled, halMillis() advances with the real wall
// clock (plus virtual delays), so inter-byte timeouts work while blocked on
// stdin. Unit tests keep the default deterministic virtual clock.
void useWallClock(bool enable);

// ---- time helpers (deterministic tests) ----
void advanceUs(uint64_t us);
void advanceMs(uint32_t ms);
uint64_t nowUs();
uint32_t nowMs();

// ---- fake port bank (port ids: HAL_PORTA..HAL_PORTL from hal.h) ----
uint8_t portReg(uint8_t port);
uint8_t ddrReg(uint8_t port);
uint8_t pinReg(uint8_t port);
// Direct backdoor writes for test setup (do not record events).
void setPortReg(uint8_t port, uint8_t value);
void setDdrReg(uint8_t port, uint8_t value);
// Strong external drive for input pins: bit set in mask -> pin reads value bit;
// bit clear -> pulled up/down by PORT bit (AVR pull-up semantics).
void driveExternal(uint8_t port, uint8_t mask, uint8_t value);
void releaseExternal(uint8_t port);
// Scripted per-sample levels for halPinGet(port): each halPinGet(port) call
// pops one queued level and overrides the masked bit until the queue is
// exhausted; normally used to emulate software-SPI MISO bit streams.
void queuePinReads(uint8_t port, uint8_t mask,
                   const std::vector<uint8_t>& levels);
// Optional synchronous observer invoked after every port/DDR write, used by
// bit-level fake targets (e.g. TPI/PDI/HVSP) that must react to pin edges.
// Cleared by reset().
typedef void (*PinObserver)(void* ctx, uint8_t port, bool isDdr, uint8_t value);
void setPinObserver(PinObserver observer, void* ctx);
// Optional synchronous observer invoked before each halPinGet(port) sample,
// used by bit-level fake targets that need dynamic poll/ready responses.
// Cleared by reset().
typedef void (*PinReadObserver)(void* ctx, uint8_t port);
void setPinReadObserver(PinReadObserver observer, void* ctx);
// Optional synchronous observer invoked after virtual time advances (delays
// and advanceUs/advanceMs), used by asynchronous serial fake targets (UPDI)
// to sample/decode host frames and schedule target responses.
// Cleared by reset().
typedef void (*TimeObserver)(void* ctx, uint64_t nowUs);
void setTimeObserver(TimeObserver observer, void* ctx);

// ---- Arduino-numbered pins (halPinMode / halDigitalWrite / halDigitalRead) ----
uint8_t pinDir(uint8_t pin);
uint8_t pinOut(uint8_t pin);
void setPinInput(uint8_t pin, bool high);
// Fake 10-bit ADC values used by halAnalogRead(pin). reset() sets every pin
// to 1023 (nominal 5.0 V at VTG_PIN -> raw/20 = 51); tests lower the value to
// model an unpowered/weak target.
void setAnalogValue(uint8_t pin, uint16_t value);
uint16_t analogValue(uint8_t pin);

// ---- serial ----
void feedSerial(const uint8_t* data, size_t len);
void feedSerial(const std::vector<uint8_t>& bytes);
size_t serialPending();
std::vector<uint8_t> takeSerialOut();
void clearSerialOut();

// ---- hardware SPI ----
void setSpiFixedResponse(uint8_t value);
void queueSpiResponse(const std::vector<uint8_t>& bytes);
const std::vector<uint8_t>& spiMosiLog();
const std::vector<uint8_t>& spiMisoLog();
int spiBeginCount();
int spiBeginTransactionCount();
int spiEndCount();
// Last clock rate (Hz) passed to halSpiBeginTransaction(clockHz).
uint32_t spiBeginTransactionClockHz();

// ---- optional hardware-USART XPROG fast paths (PDI and TPI) ----
// Both fast paths share the ATmega2560 USART3 synchronous 8E2 transport, so
// the TX/RX hooks and TX log are shared; begin/end/baud are tracked per
// protocol.
typedef void (*PdiUsartTxHook)(void* ctx, uint8_t value);
typedef uint8_t (*PdiUsartRxHook)(void* ctx, uint8_t* value); // 0 OK, 1 timeout, 2 framing error
void setPdiUsartHooks(PdiUsartTxHook tx, PdiUsartRxHook rx, void* ctx);
bool pdiUsartActive();
int pdiUsartBeginCount();
// Last baud rate (Hz) passed to halPdiUsartBegin(baudHz).
uint32_t pdiUsartBaudHz();
int pdiUsartEndCount();
int pdiUsartBeginRxCount();
const std::vector<uint8_t>& pdiUsartTxLog();
bool tpiUsartActive();
int tpiUsartBeginCount();
// Last baud rate (Hz) passed to halTpiUsartBegin(baudHz).
uint32_t tpiUsartBaudHz();
int tpiUsartEndCount();

// ---- clock output (Timer1 OC1C / Timer2 stand-in) ----
bool clockOutActive();
uint8_t clockOutPort();
uint8_t clockOutMask();
uint8_t clockOutPscale();
uint16_t clockOutCmatch();
int clockOutStartCount();
int clockOutStopCount();

// ---- event / delay / UI capture ----
const std::vector<Event>& events();
const std::vector<DelayEvent>& delayEvents();
void clearEvents();
void clearUiEvents();
const std::vector<UiEvent>& uiEvents();

// ---- CMD_OSCCAL calibration clock (halCalClockStart/Stop) ----
bool calClockActive();
uint8_t calClockPort();
uint8_t calClockMask();
int calClockStartCount();
int calClockStopCount();

// Used by fake_ui_shield.cpp.
void recordUi(UiEvent::Kind kind, uint32_t a = 0, uint32_t b = 0, uint32_t c = 0,
              const char* text = 0);

}  // namespace hosthal
