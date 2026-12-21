/*
  fake_xmega_target.h
  Host-side bit-level fake XMEGA PDI target on the frontend XPROG logical
  pins (XPROG_PIN_CLK/DATA/VCC/GND; shield ZIF adapter or bare D41/D42). Observes PortWrite/DdrWrite via
  hosthal::setPinObserver and models:

  - PDI enable sequence timing (CLK high + DATA low >= 100 us, DATA high
    delay >= 20 us, >= 16 idle clocks before first start) and records that
    VCC (logical pin 1) is never driven by the programmer in PDI mode.
  - 12-bit PDI DATA frames (start 0, 8 data LSB-first, even parity, stop1/2
    high); host TX direction decodes frames/args, RX direction drives DATA
    with guard time (default 128 bits, CTRL=0x02 -> 32 bits) before the first
    response byte; repeat/LD_PI response bytes stream back-to-back.
  - PDI registers RESET (key 0x59 / clear-to-zero with configurable silicon
    retry count), CTRL (0x02 -> 32-bit guard), STATUS (NVMEN bit 1), KEY +
    8-byte key sequence.
  - PDI instructions used by the engine: LDS/STS 4-byte address + 1 byte,
    ST pointer direct 4 (0x6B), LD indirect 0x20 / indirect PI 0x24,
    REPEAT 0xA0, ST indirect PI 0x64, LDCS/STCS.
  - NVM registers at configurable nvmBase (default 0x010001C0): CMD, CTRLA,
    STATUS (busy bit 7 with busyPolls/busyForever), DAT0..2, LOCKBITS; NVM
    command triggers for chip/section/page/EEPROM erase, page load/write,
    fuse/lock byte writes and CRC; address-keyed memory with app/boot/
    usersig/eeprom/fuse/lock regions and a 256-byte page buffer.
*/

#pragma once

#include <algorithm>
#include <cstring>
#include <deque>
#include <map>
#include <vector>

#include "V2commands.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"
#include "targets/prog_device_db.h"

class FakeXmegaTarget {
 public:
  // Fake memory map regions (absolute PDI addresses used by tests).
  static const uint32_t kAppBase = 0x00800000;
  static const uint32_t kBootBase = 0x00810000;
  static const uint32_t kUsersigBase = 0x00820000;
  static const uint32_t kFuseBase = 0x00840000;
  static const uint32_t kLockBase = 0x00850000;
  static const uint32_t kEepromBase = 0x00880000;
  static const uint32_t kRegionSize = 0x00010000;
  static const uint16_t kFlashPageSize = 256;
  static const uint32_t kNvmBaseDefault = 0x010001C0;

  FakeXmegaTarget() {
    clk_ = pinOf(XPROG_PIN_CLK);
    data_ = pinOf(XPROG_PIN_DATA);
    vcc_ = pinOf(XPROG_PIN_VCC);
    gnd_ = pinOf(XPROG_PIN_GND);
    for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
    crcDat_[0] = 0x34;
    crcDat_[1] = 0x12;
    crcDat_[2] = 0x56;
    // Default to ATxmega128A1 (1E 97 4C) at the fixed XMEGA signature
    // memory address so the PDI auto-config path has a known identity.
    setSignature(0x1E, 0x97, 0x4C);
  }

  void setSignature(uint8_t s0, uint8_t s1, uint8_t s2) {
    mem_[0x01000090UL] = s0;
    mem_[0x01000091UL] = s1;
    mem_[0x01000092UL] = s2;
  }
  void applyDevice(const ProgXmegaDevice& d) {
    setSignature(d.sig[0], d.sig[1], d.sig[2]);
    nvmBase_ = d.nvmBase;
    eepPageSize_ = d.eepPageSize;
    flashPageSize_ = d.flashPageSize;
    appBase_ = d.appBase;
    appSize_ = d.appSize ? d.appSize : kRegionSize;
    bootBase_ = d.bootBase;
    bootSize_ = d.bootSize ? d.bootSize : kRegionSize;
    userBase_ = d.userBase;
    userSize_ = d.userSize ? d.userSize : kRegionSize;
    fuseBase_ = d.fuseBase;
    fuseSize_ = d.fuseSize ? d.fuseSize : kRegionSize;
    lockBase_ = d.lockBase;
    lockSize_ = d.lockSize ? d.lockSize : kRegionSize;
    eepBase_ = d.eepBase;
    eepSize_ = d.eepSize ? d.eepSize : kRegionSize;
  }
  void setFlashPageSize(uint16_t size) { flashPageSize_ = size; }

  void attach() { hosthal::setPinObserver(&FakeXmegaTarget::observerThunk, this); }

  // ---- configuration ----
  void setNvmBase(uint32_t base) { nvmBase_ = base; }
  void setEepPageSize(uint16_t size) { eepPageSize_ = size; }
  void setNvmenAllowed(bool allowed) { nvmenAllowed_ = allowed; }
  void setResetClearWrites(int writes) { resetClearWrites_ = writes; }
  void setResetNeverClears(bool never) { resetNeverClears_ = never; }
  void setBusyPolls(int polls) { busyPolls_ = polls; }
  void setBusyForever(bool forever) { busyForever_ = forever; }
  void setCrcResult(uint8_t dat0, uint8_t dat1, uint8_t dat2) {
    crcDat_[0] = dat0;
    crcDat_[1] = dat1;
    crcDat_[2] = dat2;
  }
  void corruptNextParity() { corruptParity_ = true; }
  void corruptNextStop() { corruptStop_ = true; }
  void dropNextResponse() { dropResponse_ = true; }
  void setMem(uint32_t address, uint8_t value) { mem_[address] = value; }
  uint8_t mem(uint32_t address) const {
    std::map<uint32_t, uint8_t>::const_iterator it = mem_.find(address);
    return it == mem_.end() ? 0xFF : it->second;
  }

  // ---- observations ----
  const std::vector<uint8_t>& receivedBytes() const { return receivedBytes_; }
  const std::vector<uint8_t>& keyBytes() const { return keyBytes_; }
  bool keyMatched() const { return keyMatched_; }
  bool nvmen() const { return nvmen_; }
  bool vccEverOutput() const { return vccEverOutput_; }
  bool enableLowOk() const { return enableLowOk_; }
  bool enableHighOk() const { return enableHighOk_; }
  bool enabled() const { return enabled_; }
  uint64_t enableLowUs() const { return enableLowUs_; }
  uint64_t enableHighUs() const { return enableHighUs_; }
  int entrySetupIdleClocks() const { return entrySetupIdleClocks_; }
  int txFramingErrors() const { return txFramingErrors_; }
  int statusReads() const { return statusReads_; }
  int readClocks() const { return readClocks_; }
  uint8_t resetReg() const { return resetReg_; }
  uint8_t ctrlReg() const { return ctrlReg_; }
  int resetZeroWrites() const { return resetZeroWrites_; }
  bool resetCleared() const { return resetCleared_; }
  uint32_t pointer() const { return pointer_; }
  uint8_t nvmCmd() const { return nvmCmd_; }
  uint8_t lastCrcCmd() const { return lastCrcCmd_; }
  uint8_t dat(int i) const { return (i >= 0 && i < 3) ? crcDat_[i] : 0; }
  uint8_t lastEraseCmd() const { return lastEraseCmd_; }
  int controllerBusyReads() const { return busyReads_; }
  int nvmStatusReads() const { return nvmStatusReads_; }
  int chipEraseCount() const { return chipEraseCount_; }
  int eepromEraseCount() const { return eepromEraseCount_; }
  int bufferEraseCount() const { return bufferEraseCount_; }
  int pageWriteCount() const { return pageWriteCount_; }
  int byteWriteCount() const { return byteWriteCount_; }
  int eepromBufferZeroWrites() const { return eepromZeroWrites_; }
  int pageBufferWrites() const { return pageBufWrites_; }
  const std::vector<uint8_t>& nvmCmdLog() const { return nvmCmdLog_; }
  int readNvmCmdCount() const { return readNvmCmdCount_; }
  uint32_t lastNvmRegAddress() const { return lastNvmRegAddress_; }

 private:
  struct Pin {
    uint8_t port;
    uint8_t mask;
  };
  enum TxState { TX_IDLE, TX_DATA, TX_PARITY, TX_STOP1, TX_STOP2 };
  enum RxState {
    R_CMD, R_STCS_VAL, R_KEY, R_LDS_ADDR, R_STS_ADDR, R_STS_DATA,
    R_ST_ADDR, R_REPEAT_COUNT, R_STPI_DATA
  };
  enum {
    REG_STATUS = 0x00, REG_RESET = 0x01, REG_CTRL = 0x02,
    NVM_ADDR0 = 0x00, NVM_ADDR1 = 0x01, NVM_ADDR2 = 0x02,
    NVM_DAT0 = 0x04, NVM_DAT1 = 0x05, NVM_DAT2 = 0x06,
    NVM_CMD = 0x0A, NVM_CTRLA = 0x0B, NVM_STATUS = 0x0F,
    NVM_LOCKBITS = 0x10
  };
  enum {
    NVM_NOOP = 0x00, NVM_CHIPERASE = 0x40, NVM_READNVM = 0x43,
    NVM_LOADFLASHPAGEBUFF = 0x23, NVM_ERASEFLASHPAGEBUFF = 0x26,
    NVM_FLASHCRC = 0x78, NVM_ERASEAPPSEC = 0x20,
    NVM_ERASEAPPSECPAGE = 0x22, NVM_WRITEAPPSECPAGE = 0x24,
    NVM_ERASEWRITEAPPSECPAGE = 0x25, NVM_APPCRC = 0x38,
    NVM_ERASEBOOTSEC = 0x68, NVM_ERASEBOOTSECPAGE = 0x2A,
    NVM_WRITEBOOTSECPAGE = 0x2C, NVM_ERASEWRITEBOOTSECPAGE = 0x2D,
    NVM_BOOTCRC = 0x39, NVM_ERASEUSERSIG = 0x18, NVM_WRITEUSERSIG = 0x1A,
    NVM_WRITEFUSE = 0x4C, NVM_WRITELOCK = 0x08,
    NVM_LOADEEPROMPAGEBUFF = 0x33, NVM_ERASEEEPROMPAGEBUFF = 0x36,
    NVM_ERASEEEPROM = 0x30, NVM_ERASEEEPROMPAGE = 0x32,
    NVM_ERASEWRITEEEPROMPAGE = 0x35
  };

  static Pin pinOf(uint8_t logicalPin) {
    Pin p;
    p.port = 0xFF;
    p.mask = 0;
    frontendLogicalPin(logicalPin, p.port, p.mask);
    return p;
  }
  static void observerThunk(void* ctx, uint8_t port, bool isDdr, uint8_t value) {
    // value is already applied to hosthal; port/DDR registers are readable.
    (void)value;
    static_cast<FakeXmegaTarget*>(ctx)->onWrite(port, isDdr);
  }

  void onWrite(uint8_t port, bool isDdr);
  void resetRuntimeForEnable();
  void onClockRise(bool hostTx, bool dataBit);
  void decodeHostBit(bool bit);
  void processHostByte(uint8_t b);
  void executeCommand(uint8_t op);
  void handleRxClock();

  void queueResponse(uint8_t b) {
    if (dropResponse_) {
      dropResponse_ = false;
      return;
    }
    std::vector<uint8_t> bits;
    uint8_t parity = 0;
    bits.push_back(0);
    for (int i = 0; i < 8; i++) {
      uint8_t v = (uint8_t)((b >> i) & 1);
      bits.push_back(v);
      parity ^= v;
    }
    bits.push_back(parity);
    bits.push_back(1);
    bits.push_back(1);
    if (corruptParity_) {
      bits[9] ^= 1;
      corruptParity_ = false;
    }
    if (corruptStop_) {
      bits[11] = 0;
      corruptStop_ = false;
    }
    for (size_t i = 0; i < bits.size(); i++) responseBits_.push_back(bits[i]);
  }

  uint8_t readCs(uint8_t reg);
  void writeCs(uint8_t reg, uint8_t value);
  uint8_t readMemByte(uint32_t addr);
  void writeMemByte(uint32_t addr, uint8_t value);
  uint8_t readNvmReg(uint8_t reg);
  void writeNvmReg(uint8_t reg, uint8_t value);
  void writeStPiByte(uint8_t value);
  void triggerCmdExec();
  void triggerMemoryWrite(uint32_t addr, uint8_t value);
  uint16_t pageSizeAt(uint32_t addr) const;
  void eraseRange(uint32_t base, uint32_t size);
  void erasePage(uint32_t addr);
  void commitPage(uint32_t addr);
  void startBusy() { busyLeft_ = busyPolls_; }
  bool isNvmReg(uint32_t addr, uint8_t& reg) const {
    uint32_t base = nvmBase_ & ~0x3Fu;
    if ((addr & ~0x3Fu) == base) {
      reg = (uint8_t)(addr & 0x3Fu);
      return true;
    }
    return false;
  }

  Pin clk_, data_, vcc_, gnd_;
  bool prevClkLevel_ = false;
  bool prevDataOut_ = false;

  // Configuration (persists across re-enable; fake memory persists too).
  uint32_t nvmBase_ = kNvmBaseDefault;
  uint16_t flashPageSize_ = kFlashPageSize;
  uint16_t eepPageSize_ = 32;
  uint32_t appBase_ = kAppBase;
  uint32_t appSize_ = kRegionSize;
  uint32_t bootBase_ = kBootBase;
  uint32_t bootSize_ = kRegionSize;
  uint32_t userBase_ = kUsersigBase;
  uint32_t userSize_ = kRegionSize;
  uint32_t fuseBase_ = kFuseBase;
  uint32_t fuseSize_ = kRegionSize;
  uint32_t lockBase_ = kLockBase;
  uint32_t lockSize_ = kRegionSize;
  uint32_t eepBase_ = kEepromBase;
  uint32_t eepSize_ = kRegionSize;
  bool nvmenAllowed_ = true;
  int resetClearWrites_ = 1;
  bool resetNeverClears_ = false;
  int busyPolls_ = 0;
  bool busyForever_ = false;
  uint8_t crcDat_[3];
  bool corruptParity_ = false;
  bool corruptStop_ = false;
  bool dropResponse_ = false;
  std::map<uint32_t, uint8_t> mem_;

  // Runtime state (reset at each PDI enable sequence).
  std::vector<uint8_t> receivedBytes_;
  std::vector<uint8_t> keyBytes_;
  bool keyMatched_ = false;
  bool nvmen_ = false;
  bool vccEverOutput_ = false;
  bool enableLowOk_ = false;
  bool enableHighOk_ = false;
  bool enabled_ = false;
  bool enableLowActive_ = false;
  bool enableHighActive_ = false;
  bool enableClockSeen_ = false;
  uint64_t enableLowStartUs_ = 0;
  uint64_t enableLowUs_ = 0;
  uint64_t enableHighStartUs_ = 0;
  uint64_t enableHighUs_ = 0;
  int entrySetupIdleClocks_ = -1;
  int setupHighClocks_ = 0;
  bool seenFirstStart_ = false;
  int txFramingErrors_ = 0;
  int statusReads_ = 0;
  int readClocks_ = 0;
  uint8_t resetReg_ = 0;
  uint8_t ctrlReg_ = 0;
  int resetZeroWrites_ = 0;
  int resetClearCount_ = 0;
  bool resetCleared_ = false;
  int guardBits_ = 128;
  int guardRemaining_ = 0;

  // Host TX frame decoder.
  TxState txState_ = TX_IDLE;
  uint8_t txByte_ = 0;
  uint8_t txBit_ = 0;
  uint8_t txParity_ = 0;

  // Target RX response stream.
  std::deque<uint8_t> responseBits_;

  // Instruction/argument state machine.
  RxState rxState_ = R_CMD;
  uint8_t regArg_ = 0;
  uint32_t argAddr_ = 0;
  uint8_t argBytes_ = 0;
  uint8_t keyRemaining_ = 0;
  int repeatCount_ = 0;
  bool repeatPending_ = false;
  int stPiRemaining_ = 0;
  uint32_t pointer_ = 0;

  // NVM controller model.
  uint8_t nvmCmd_ = 0;
  uint8_t ctrla_ = 0;
  uint8_t nvmRegs_[0x40];
  uint8_t pageBuf_[512];
  int busyLeft_ = 0;
  int busyReads_ = 0;
  int nvmStatusReads_ = 0;
  uint8_t lastCrcCmd_ = 0;
  uint8_t lastEraseCmd_ = 0;
  int chipEraseCount_ = 0;
  int eepromEraseCount_ = 0;
  int bufferEraseCount_ = 0;
  int pageWriteCount_ = 0;
  int byteWriteCount_ = 0;
  int eepromZeroWrites_ = 0;
  int pageBufWrites_ = 0;
  std::vector<uint8_t> nvmCmdLog_;
  int readNvmCmdCount_ = 0;
  uint32_t lastNvmRegAddress_ = 0;
};

inline void FakeXmegaTarget::resetRuntimeForEnable() {
  receivedBytes_.clear();
  keyBytes_.clear();
  keyMatched_ = false;
  nvmen_ = false;
  enableLowOk_ = false;
  enableHighOk_ = false;
  enabled_ = false;
  enableLowActive_ = false;
  enableHighActive_ = false;
  enableClockSeen_ = false;
  entrySetupIdleClocks_ = -1;
  setupHighClocks_ = 0;
  seenFirstStart_ = false;
  txFramingErrors_ = 0;
  statusReads_ = 0;
  readClocks_ = 0;
  resetReg_ = 0;
  ctrlReg_ = 0;
  resetZeroWrites_ = 0;
  resetClearCount_ = 0;
  resetCleared_ = false;
  guardBits_ = 128;
  guardRemaining_ = 0;
  txState_ = TX_IDLE;
  txByte_ = 0;
  txBit_ = 0;
  txParity_ = 0;
  responseBits_.clear();
  rxState_ = R_CMD;
  regArg_ = 0;
  argAddr_ = 0;
  argBytes_ = 0;
  keyRemaining_ = 0;
  repeatCount_ = 0;
  repeatPending_ = false;
  stPiRemaining_ = 0;
  pointer_ = 0;
  nvmCmd_ = 0;
  ctrla_ = 0;
  std::memset(nvmRegs_, 0, sizeof(nvmRegs_));
  for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
  busyLeft_ = 0;
  busyReads_ = 0;
  nvmStatusReads_ = 0;
  lastCrcCmd_ = 0;
  lastEraseCmd_ = 0;
  chipEraseCount_ = 0;
  eepromEraseCount_ = 0;
  bufferEraseCount_ = 0;
  pageWriteCount_ = 0;
  byteWriteCount_ = 0;
  eepromZeroWrites_ = 0;
  pageBufWrites_ = 0;
  nvmCmdLog_.clear();
  readNvmCmdCount_ = 0;
  lastNvmRegAddress_ = 0;
}

inline void FakeXmegaTarget::onWrite(uint8_t port, bool isDdr) {
  // CLK and DATA may share one port (shield) or be on different ports (bare:
  // CLK=PG0, DATA=PL7), so react to writes on either port and sample both.
  if (port != clk_.port && port != data_.port) return;
  const uint8_t ddrClk = hosthal::ddrReg(clk_.port);
  const uint8_t outClk = hosthal::portReg(clk_.port);
  const uint8_t ddrData = hosthal::ddrReg(data_.port);
  const uint8_t outData = hosthal::portReg(data_.port);
  const uint64_t now = hosthal::nowUs();
  const bool clkOut = (ddrClk & clk_.mask) != 0;
  const bool clkLevel = clkOut && ((outClk & clk_.mask) != 0);
  const bool dataOut = (ddrData & data_.mask) != 0;
  const bool dataBit = (outData & data_.mask) != 0;
  const bool vccOut = vcc_.mask != 0 &&
                      (hosthal::ddrReg(vcc_.port) & vcc_.mask) != 0;
  (void)isDdr;
  if (vccOut) vccEverOutput_ = true;

  const bool clkRise = clkLevel && !prevClkLevel_;
  const bool dataOutFall = prevDataOut_ && !dataOut;
  if (dataOutFall) guardRemaining_ = guardBits_;

  // Enable sequence candidate: CLK high + DATA output low held >= 100 us,
  // followed by DATA high. Short low glitches (normal start/data bits) are
  // ignored without resetting the PDI runtime state. A valid low phase
  // starts a fresh session and the >= 20 us DATA-high delay / two IDLE
  // frames are tracked below.
  const bool lowCondition = dataOut && clkLevel && !dataBit;
  if (lowCondition) {
    if (!enableLowActive_) {
      enableLowActive_ = true;
      enableLowStartUs_ = now;
    }
  } else if (enableLowActive_) {
    const uint64_t dur = now - enableLowStartUs_;
    const bool endedHigh = dataOut && clkLevel && dataBit;
    enableLowActive_ = false;
    if (endedHigh && dur >= 100) {
      resetRuntimeForEnable();
      enableLowOk_ = true;
      enableLowUs_ = dur;
      enableHighActive_ = true;
      enableHighStartUs_ = now;
      enableClockSeen_ = false;
    }
  }
  if (clkRise && enableHighActive_ && !enableClockSeen_ && dataOut &&
      dataBit) {
    enableHighUs_ = now - enableHighStartUs_;
    enableHighOk_ = enableHighUs_ >= 20 && enableHighUs_ <= 100;
    enableClockSeen_ = true;
  }
  if (dataOutFall && enableHighActive_) {
    if (entrySetupIdleClocks_ < 0 && setupHighClocks_ > 0) {
      entrySetupIdleClocks_ = setupHighClocks_;
    }
    enableHighActive_ = false;
  }

  if (clkRise) {
    if (dataOut) {
      decodeHostBit(dataBit);
    } else {
      handleRxClock();
    }
  }
  prevClkLevel_ = clkLevel;
  prevDataOut_ = dataOut;
}

inline void FakeXmegaTarget::handleRxClock() {
  readClocks_++;
  bool bit = true;
  if (guardRemaining_ > 0) {
    guardRemaining_--;
  } else if (!responseBits_.empty()) {
    bit = responseBits_.front() != 0;
    responseBits_.pop_front();
  }
  hosthal::driveExternal(data_.port, data_.mask, bit ? data_.mask : 0);
}

inline void FakeXmegaTarget::decodeHostBit(bool bit) {
  switch (txState_) {
    case TX_IDLE:
      if (!bit) {
        if (!seenFirstStart_) {
          seenFirstStart_ = true;
          enabled_ = enableLowOk_ && enableHighOk_ &&
                     entrySetupIdleClocks_ >= 16;
        }
        txState_ = TX_DATA;
        txByte_ = 0;
        txBit_ = 0;
        txParity_ = 0;
      } else if (!seenFirstStart_) {
        setupHighClocks_++;
      }
      return;
    case TX_DATA:
      if (bit) txByte_ |= (uint8_t)(1u << txBit_);
      txParity_ ^= bit ? 1 : 0;
      txBit_++;
      if (txBit_ == 8) txState_ = TX_PARITY;
      return;
    case TX_PARITY:
      if ((bit ? 1 : 0) != txParity_) txFramingErrors_++;
      txState_ = TX_STOP1;
      return;
    case TX_STOP1:
      if (!bit) txFramingErrors_++;
      txState_ = TX_STOP2;
      return;
    case TX_STOP2:
      if (!bit) txFramingErrors_++;
      txState_ = TX_IDLE;
      processHostByte(txByte_);
      return;
  }
}

inline void FakeXmegaTarget::processHostByte(uint8_t b) {
  receivedBytes_.push_back(b);
  switch (rxState_) {
    case R_CMD:
      executeCommand(b);
      break;
    case R_STCS_VAL:
      writeCs(regArg_, b);
      rxState_ = R_CMD;
      break;
    case R_KEY:
      keyBytes_.push_back(b);
      keyRemaining_--;
      if (keyRemaining_ == 0) {
        static const uint8_t kKey[8] = {0xFF, 0x88, 0xD8, 0xCD,
                                        0x45, 0xAB, 0x89, 0x12};
        keyMatched_ = keyBytes_.size() == 8;
        for (size_t i = 0; keyMatched_ && i < keyBytes_.size(); i++) {
          if (keyBytes_[i] != kKey[i]) keyMatched_ = false;
        }
        if (keyMatched_ && nvmenAllowed_) nvmen_ = true;
        rxState_ = R_CMD;
      }
      break;
    case R_LDS_ADDR:
      argAddr_ |= ((uint32_t)b) << (8 * argBytes_);
      if (++argBytes_ == 4) {
        queueResponse(readMemByte(argAddr_));
        rxState_ = R_CMD;
      }
      break;
    case R_STS_ADDR:
      argAddr_ |= ((uint32_t)b) << (8 * argBytes_);
      if (++argBytes_ == 4) rxState_ = R_STS_DATA;
      break;
    case R_STS_DATA:
      writeMemByte(argAddr_, b);
      rxState_ = R_CMD;
      break;
    case R_ST_ADDR:
      argAddr_ |= ((uint32_t)b) << (8 * argBytes_);
      if (++argBytes_ == 4) {
        pointer_ = argAddr_;
        rxState_ = R_CMD;
      }
      break;
    case R_REPEAT_COUNT:
      repeatCount_ = (int)b + 1;
      repeatPending_ = true;
      rxState_ = R_CMD;
      break;
    case R_STPI_DATA:
      writeStPiByte(b);
      if (--stPiRemaining_ <= 0) rxState_ = R_CMD;
      break;
  }
}

inline void FakeXmegaTarget::executeCommand(uint8_t op) {
  if (op == 0xE0) {  // KEY
    rxState_ = R_KEY;
    keyRemaining_ = 8;
    keyBytes_.clear();
    keyMatched_ = false;
    return;
  }
  if ((op & 0xF0) == 0xC0) {  // STCS
    regArg_ = (uint8_t)(op & 0x3F);
    rxState_ = R_STCS_VAL;
    return;
  }
  if ((op & 0xF0) == 0x80) {  // LDCS
    queueResponse(readCs((uint8_t)(op & 0x3F)));
    return;
  }
  if (op == 0x0C) {  // LDS(4,1)
    rxState_ = R_LDS_ADDR;
    argAddr_ = 0;
    argBytes_ = 0;
    return;
  }
  if (op == 0x4C) {  // STS(4,1)
    rxState_ = R_STS_ADDR;
    argAddr_ = 0;
    argBytes_ = 0;
    return;
  }
  if (op == 0x6B) {  // ST pointer direct, 4 bytes
    rxState_ = R_ST_ADDR;
    argAddr_ = 0;
    argBytes_ = 0;
    return;
  }
  if (op == 0x20) {  // LD indirect
    queueResponse(readMemByte(pointer_));
    return;
  }
  if (op == 0x24) {  // LD indirect PI
    if (repeatPending_) {
      for (int i = 0; i < repeatCount_; i++) {
        queueResponse(readMemByte(pointer_++));
      }
      repeatPending_ = false;
    } else {
      queueResponse(readMemByte(pointer_++));
    }
    return;
  }
  if (op == 0xA0) {  // REPEAT
    rxState_ = R_REPEAT_COUNT;
    return;
  }
  if (op == 0x64) {  // ST indirect PI
    stPiRemaining_ = repeatPending_ ? repeatCount_ : 1;
    repeatPending_ = false;
    rxState_ = R_STPI_DATA;
    return;
  }
}

inline uint8_t FakeXmegaTarget::readCs(uint8_t reg) {
  if (reg == REG_STATUS) {
    statusReads_++;
    return nvmen_ ? 0x02 : 0x00;
  }
  if (reg == REG_RESET) return resetReg_;
  if (reg == REG_CTRL) return ctrlReg_;
  return 0;
}

inline void FakeXmegaTarget::writeCs(uint8_t reg, uint8_t value) {
  if (reg == REG_RESET) {
    if (value == 0x59) {
      resetReg_ = 0x59;
      resetClearCount_ = 0;
      resetCleared_ = false;
    } else if (value == 0x00) {
      resetZeroWrites_++;
      resetClearCount_++;
      if (!resetNeverClears_ && resetClearCount_ >= resetClearWrites_) {
        resetReg_ = 0x00;
        resetCleared_ = true;
      }
    } else {
      resetReg_ = value;
    }
    return;
  }
  if (reg == REG_CTRL) {
    ctrlReg_ = value;
    guardBits_ = (value == 0x02) ? 32 : 128;
  }
}

inline uint16_t FakeXmegaTarget::pageSizeAt(uint32_t addr) const {
  if (addr >= eepBase_ && addr < eepBase_ + eepSize_) {
    return eepPageSize_ ? eepPageSize_ : 32;
  }
  return flashPageSize_;
}

inline void FakeXmegaTarget::eraseRange(uint32_t base, uint32_t size) {
  std::map<uint32_t, uint8_t>::iterator it = mem_.lower_bound(base);
  while (it != mem_.end() && it->first < base + size) {
    it = mem_.erase(it);
  }
}

inline void FakeXmegaTarget::erasePage(uint32_t addr) {
  uint16_t ps = pageSizeAt(addr);
  uint32_t base = addr & ~(uint32_t)(ps - 1);
  eraseRange(base, ps);
}

inline void FakeXmegaTarget::commitPage(uint32_t addr) {
  uint16_t ps = pageSizeAt(addr);
  uint32_t base = addr & ~(uint32_t)(ps - 1);
  for (uint16_t i = 0; i < ps; i++) {
    uint32_t a = base + i;
    if (pageBuf_[i] == 0xFF) {
      mem_.erase(a);
    } else {
      mem_[a] = pageBuf_[i];
    }
  }
  for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
}

inline uint8_t FakeXmegaTarget::readNvmReg(uint8_t reg) {
  if (reg == NVM_CMD) return nvmCmd_;
  if (reg == NVM_CTRLA) return ctrla_;
  if (reg == NVM_STATUS) {
    nvmStatusReads_++;
    if (busyForever_) {
      busyReads_++;
      return 0x80;
    }
    if (busyLeft_ > 0) {
      busyLeft_--;
      busyReads_++;
      return 0x80;
    }
    return 0x00;
  }
  if (reg == NVM_DAT0) return crcDat_[0];
  if (reg == NVM_DAT1) return crcDat_[1];
  if (reg == NVM_DAT2) return crcDat_[2];
  return nvmRegs_[reg & 0x3F];
}

inline void FakeXmegaTarget::writeNvmReg(uint8_t reg, uint8_t value) {
  if (reg == NVM_CMD) {
    nvmCmd_ = value;
    if (value == NVM_READNVM) {
      readNvmCmdCount_++;
    } else {
      nvmCmdLog_.push_back(value);
    }
  } else if (reg == NVM_CTRLA) {
    ctrla_ = value;
    if (value & 0x01) triggerCmdExec();
  } else {
    nvmRegs_[reg & 0x3F] = value;
  }
}

inline uint8_t FakeXmegaTarget::readMemByte(uint32_t addr) {
  uint8_t reg = 0;
  if (isNvmReg(addr, reg)) {
    lastNvmRegAddress_ = addr;
    return readNvmReg(reg);
  }
  return mem(addr);
}

inline void FakeXmegaTarget::writeMemByte(uint32_t addr, uint8_t value) {
  uint8_t reg = 0;
  if (isNvmReg(addr, reg)) {
    lastNvmRegAddress_ = addr;
    writeNvmReg(reg, value);
    return;
  }
  triggerMemoryWrite(addr, value);
}

inline void FakeXmegaTarget::writeStPiByte(uint8_t value) {
  if (nvmCmd_ == NVM_LOADFLASHPAGEBUFF ||
      nvmCmd_ == NVM_LOADEEPROMPAGEBUFF) {
    uint16_t ps = pageSizeAt(pointer_);
    uint16_t off = (uint16_t)(pointer_ & (ps - 1));
    pageBuf_[off] = value;
    pageBufWrites_++;
    if (nvmCmd_ == NVM_LOADEEPROMPAGEBUFF && value == 0) {
      eepromZeroWrites_++;
    }
    pointer_++;
    return;
  }
  mem_[pointer_++] = value;
}

inline void FakeXmegaTarget::triggerCmdExec() {
  switch (nvmCmd_) {
    case NVM_CHIPERASE:
      mem_.clear();
      for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
      chipEraseCount_++;
      lastEraseCmd_ = nvmCmd_;
      startBusy();
      break;
    case NVM_ERASEFLASHPAGEBUFF:
    case NVM_ERASEEEPROMPAGEBUFF:
      for (int i = 0; i < 512; i++) pageBuf_[i] = 0xFF;
      bufferEraseCount_++;
      startBusy();
      break;
    case NVM_ERASEEEPROM:
      eraseRange(eepBase_, eepSize_);
      eepromEraseCount_++;
      lastEraseCmd_ = nvmCmd_;
      startBusy();
      break;
    case NVM_APPCRC:
    case NVM_BOOTCRC:
    case NVM_FLASHCRC:
      lastCrcCmd_ = nvmCmd_;
      startBusy();
      break;
    default:
      startBusy();
      break;
  }
}

inline void FakeXmegaTarget::triggerMemoryWrite(uint32_t addr,
                                                uint8_t value) {
  switch (nvmCmd_) {
    case NVM_WRITEFUSE:
    case NVM_WRITELOCK:
      mem_[addr] = value;
      byteWriteCount_++;
      startBusy();
      break;
    case NVM_ERASEAPPSEC:
      eraseRange(appBase_, appSize_);
      lastEraseCmd_ = nvmCmd_;
      startBusy();
      break;
    case NVM_ERASEBOOTSEC:
      eraseRange(bootBase_, bootSize_);
      lastEraseCmd_ = nvmCmd_;
      startBusy();
      break;
    case NVM_ERASEUSERSIG:
      eraseRange(userBase_, userSize_);
      lastEraseCmd_ = nvmCmd_;
      startBusy();
      break;
    case NVM_ERASEAPPSECPAGE:
    case NVM_ERASEBOOTSECPAGE:
    case NVM_ERASEEEPROMPAGE:
      erasePage(addr);
      lastEraseCmd_ = nvmCmd_;
      startBusy();
      break;
    case NVM_WRITEAPPSECPAGE:
    case NVM_WRITEBOOTSECPAGE:
    case NVM_WRITEUSERSIG:
    case NVM_ERASEWRITEEEPROMPAGE:
    case NVM_ERASEWRITEAPPSECPAGE:
    case NVM_ERASEWRITEBOOTSECPAGE:
      commitPage(addr);
      pageWriteCount_++;
      startBusy();
      break;
    default:
      if (value != 0xFF) {
        mem_[addr] = value;
      } else {
        mem_.erase(addr);
      }
      startBusy();
      break;
  }
}
