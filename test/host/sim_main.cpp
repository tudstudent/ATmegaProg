/*
  sim_main.cpp
  Host firmware simulator: reads raw STK500v2 bytes from stdin, feeds them to
  the portable core (stk500v2Process with a static Session) and writes raw
  response bytes to stdout. Built once per frontend variant
  (-DATMEGAPROG_FRONTEND=1 shield, =2 bare_atmega64a).

  The serial stream is raw binary on stdin/stdout (Windows stdin/stdout are
  switched to binary mode). halMillis() follows the wall clock in the
  simulator, so the firmware's inter-byte timeout behaves like on real
  hardware when the test client pauses between chunks.

  Options:
    --package=N           Initial Session::currentMCUpackage
                          (default: 10 bare fixture / 0 shield)
    --ext=PORT:MASK:VALUE Strong external drive on input pins (repeatable),
                          PORT is A..H,J,K,L and numbers accept 0x.. hex.
    --pin=PIN:LEVEL       Fake Arduino-numbered input pin level (repeatable)
    --spi-rx=BYTE         Fixed hardware-SPI RX byte (default 0xFF)
    --help                Print this help and exit

  SIM_USAGE_END is not printed; see test/README.md for examples.
*/

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "config.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "programmer/session.h"
#include "protocol/parser.h"

namespace {

struct ExtDrive {
  uint8_t port;
  uint8_t mask;
  uint8_t value;
};

struct PinInput {
  uint8_t pin;
  bool high;
};

void printUsage(std::FILE* out) {
  std::fprintf(out,
               "usage: sim_main [--package=N] [--ext=PORT:MASK:VALUE]...\n"
               "                [--pin=PIN:LEVEL]... [--spi-rx=BYTE] [--help]\n");
}

bool parseNumber(const char* text, unsigned long& value) {
  if (!text || !*text) return false;
  if (*text == '-') return false;
  char* end = 0;
  value = std::strtoul(text, &end, 0);
  return end && *end == '\0';
}

int portFromChar(char c) {
  if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
  switch (c) {
    case 'A': return HAL_PORTA;
    case 'B': return HAL_PORTB;
    case 'C': return HAL_PORTC;
    case 'D': return HAL_PORTD;
    case 'E': return HAL_PORTE;
    case 'F': return HAL_PORTF;
    case 'G': return HAL_PORTG;
    case 'H': return HAL_PORTH;
    case 'J': return HAL_PORTJ;
    case 'K': return HAL_PORTK;
    case 'L': return HAL_PORTL;
    default: return -1;
  }
}

}  // namespace

int main(int argc, char** argv) {
  int package = (ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_SHIELD)
                    ? 0
                    : ATMEGAPROG_BARE_FIXTURE_PACKAGE;
  std::vector<ExtDrive> extDrives;
  std::vector<PinInput> pinInputs;
  uint8_t spiRx = 0xFF;

  for (int i = 1; i < argc; i++) {
    const char* arg = argv[i];
    if (std::strcmp(arg, "--help") == 0 || std::strcmp(arg, "-h") == 0) {
      printUsage(stdout);
      return 0;
    } else if (std::strncmp(arg, "--package=", 10) == 0) {
      unsigned long v = 0;
      if (!parseNumber(arg + 10, v) || v > 255) {
        std::fprintf(stderr, "sim_main: bad --package value: %s\n", arg + 10);
        return 2;
      }
      package = (int)v;
    } else if (std::strncmp(arg, "--ext=", 6) == 0) {
      const char* spec = arg + 6;
      int port = portFromChar(*spec);
      if (port < 0 || spec[1] != ':') {
        std::fprintf(stderr, "sim_main: bad --ext port: %s\n", spec);
        return 2;
      }
      std::string rest(spec + 2);
      size_t colon = rest.find(':');
      unsigned long mask = 0, value = 0;
      if (colon == std::string::npos ||
          rest.find(':', colon + 1) != std::string::npos ||
          !parseNumber(rest.substr(0, colon).c_str(), mask) ||
          !parseNumber(rest.substr(colon + 1).c_str(), value) ||
          mask > 255 || value > 255) {
        std::fprintf(stderr, "sim_main: bad --ext spec: %s\n", spec);
        return 2;
      }
      ExtDrive d = {(uint8_t)port, (uint8_t)mask, (uint8_t)value};
      extDrives.push_back(d);
    } else if (std::strncmp(arg, "--pin=", 6) == 0) {
      std::string spec(arg + 6);
      size_t colon = spec.find(':');
      unsigned long pin = 0, level = 0;
      if (colon == std::string::npos ||
          !parseNumber(spec.substr(0, colon).c_str(), pin) ||
          !parseNumber(spec.substr(colon + 1).c_str(), level) || pin > 255) {
        std::fprintf(stderr, "sim_main: bad --pin spec: %s\n", arg + 6);
        return 2;
      }
      PinInput p = {(uint8_t)pin, level != 0};
      pinInputs.push_back(p);
    } else if (std::strncmp(arg, "--spi-rx=", 9) == 0) {
      unsigned long v = 0;
      if (!parseNumber(arg + 9, v) || v > 255) {
        std::fprintf(stderr, "sim_main: bad --spi-rx value: %s\n", arg + 9);
        return 2;
      }
      spiRx = (uint8_t)v;
    } else {
      std::fprintf(stderr, "sim_main: unknown option: %s\n", arg);
      printUsage(stderr);
      return 2;
    }
  }

  hosthal::reset();
  hosthal::setEventLog(false);
  hosthal::useWallClock(true);
  frontendInit();  // mirrors appInit() safe idle state (bare: D39=0, D40=1)
  for (const ExtDrive& d : extDrives) hosthal::driveExternal(d.port, d.mask, d.value);
  for (const PinInput& p : pinInputs) hosthal::setPinInput(p.pin, p.high);
  hosthal::setSpiFixedResponse(spiRx);

  static Session s;
  sessionInitDefaults(s);
  s.currentMCUpackage = (uint8_t)package;
  s.progMode = STK_PROGMODE_NONE;
  s.STKError = 0;

#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
#endif
  std::setvbuf(stdin, 0, _IONBF, 0);

  int c;
  while ((c = std::getchar()) != EOF) {
    stk500v2Process(s, (uint8_t)c);
    std::vector<uint8_t> out = hosthal::takeSerialOut();
    if (!out.empty()) {
      if (std::fwrite(out.data(), 1, out.size(), stdout) != out.size()) return 1;
      std::fflush(stdout);
    }
    hosthal::clearUiEvents();  // simulator does not expose UI trace events
  }
  return 0;
}
