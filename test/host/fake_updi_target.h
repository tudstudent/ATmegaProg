/*
  fake_updi_target.h
  Host-side bit-level fake UPDI target on the frontend XPROG logical DATA pin
  (shield logical pin 3 / bare D42 = XPROG_PIN_DATA; VCC/GND are external on
  bare and never driven by the programmer). Models the single-wire UPDI UART
  (8E2: start 0, 8 data LSB-first, even parity, two stop bits high), open-drain
  host signalling observed via hosthal::setPinObserver/setTimeObserver, target
  responses driven via hosthal::setPinReadObserver, BREAK/SYNCH/key/SIB/CS/ASI
  registers, repeat/pointer semantics, NVMCTRL v0/v2/v3/v4/v5/v6 command
  differences, page buffer staging, lock/chip-erase key unlock and error
  injection. Protocol facts follow avrdude serialupdi/updi_* and Microchip
  UPDI documentation (see docs/protocol-reference.md).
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
#include "targets/updi.h"  // kUpdiBitUs
#include "targets/prog_device_db.h"

class FakeUpdiTarget {
 public:
  FakeUpdiTarget() {
    data_ = pinOf(XPROG_PIN_DATA);
    clk_ = pinOf(XPROG_PIN_CLK);
    reset_ = pinOf(XPROG_PIN_RESET);
    vcc_ = pinOf(XPROG_PIN_VCC);
    gnd_ = pinOf(XPROG_PIN_GND);
    setSibVersion('0');
  }

  void attach() {
    hosthal::setPinObserver(&FakeUpdiTarget::pinThunk, this);
    hosthal::setPinReadObserver(&FakeUpdiTarget::readThunk, this);
    hosthal::setTimeObserver(&FakeUpdiTarget::timeThunk, this);
  }

  // ---- configuration ----
  void setBitUs(uint8_t us) { bitUs_ = us; }
  void setSibVersion(char v) {
    version_ = v;
    addr24_ = (v != '0');
    const char* tmpl = "tinyAVR 2:0:1:1:0:0:0:0:0:0:0:0:0:0:0:0";
    for (uint8_t i = 0; i < 32; i++) {
      sib_[i] = (tmpl[i] != 0) ? (uint8_t)tmpl[i] : (uint8_t)' ';
    }
    sib_[9] = ':';
    sib_[10] = (uint8_t)v;
  }
  void setNvmBase(uint16_t base) { nvmBase_ = base; }
  void setFlashPageSize(uint16_t size) { flashPageSize_ = size; }
  void setEepromPageSize(uint16_t size) { eepromPageSize_ = size; }
  void setUserRowPageSize(uint16_t size) { userRowPageSize_ = size; }
  void setSignature(uint8_t s0, uint8_t s1, uint8_t s2) {
    // Signature row base is 0x1100 on tiny/mega/DA/DB/DD and 0x1080 on
    // AVR-Ex/DU/Lx/Sx per avrdude.conf; mirror into both for convenience.
    mem_[0x1100] = s0;
    mem_[0x1101] = s1;
    mem_[0x1102] = s2;
    mem_[0x1080] = s0;
    mem_[0x1081] = s1;
    mem_[0x1082] = s2;
  }
  void setSibFamily(const char* fam) {
    for (uint8_t i = 0; i < 7; i++) sib_[i] = (uint8_t)' ';
    for (uint8_t i = 0; i < 7 && fam[i] != 0; i++) sib_[i] = (uint8_t)fam[i];
  }
  void applyDevice(const ProgUpdiDevice& d) {
    setSignature(d.sig[0], d.sig[1], d.sig[2]);
    mem_[d.sigBase] = d.sig[0];
    mem_[d.sigBase + 1] = d.sig[1];
    mem_[d.sigBase + 2] = d.sig[2];
    setSibVersion((char)d.nvmVer);
    if (d.family == PROG_UPDI_FAMILY_TINYAVR) setSibFamily("tinyAVR");
    else if (d.family == PROG_UPDI_FAMILY_MEGAAVR) setSibFamily("megaAVR");
    else setSibFamily("AVR");
    nvmBase_ = d.nvmBase;
    flashPageSize_ = d.flashPage;
    eepromPageSize_ = d.eepPage ? d.eepPage : 1;
    userRowBase_ = d.userBase ? d.userBase : 0x1300;
    userRowSize_ = d.userSize ? d.userSize : 0x80;
    userRowPageSize_ = d.userPage ? d.userPage :
                       ((char)d.nvmVer == '0' ? eepromPageSize_ : userRowSize_);
  }
  void setLocked(bool locked) { locked_ = locked; }
  void setChipEraseKeyAllowed(bool allowed) { chipEraseKeyAllowed_ = allowed; }
  void setNvmKeyAllowed(bool allowed) { nvmKeyAllowed_ = allowed; }
  void setUnlockBlocked(bool blocked) { unlockBlocked_ = blocked; }
  void setNvmProgBlocked(bool blocked) { nvmProgBlocked_ = blocked; }
  void setRequireDoubleBreak(bool require) {
    requireDoubleBreak_ = require;
    linkReady_ = !require;
    if (require) breakThreshold_ = 3;
  }
  void setBreakThreshold(int n) { breakThreshold_ = n; }
  void setNeverRespond(bool never) {
    neverRespond_ = never;
    linkReady_ = !never;
  }
  void setBusyPolls(int polls) { busyPolls_ = polls; }
  void setBusyForever(bool forever) { busyForever_ = forever; }
  void setStatusError(bool error) { statusError_ = error; }
  // Arm a persistent NVM status error once N flash page erases have completed.
  void setStatusErrorAfterFlashErases(int count) {
    statusErrorAfterFlashErases_ = count;
  }
  void corruptNextParity() { corruptParity_ = true; }
  void corruptNextStop() { corruptStop_ = true; }
  void corruptNextAck() { corruptAck_ = true; }
  void dropNextResponse() { dropResponse_ = true; }
  void setMem(uint32_t address, uint8_t value) { mem_[address] = value; }
  void setMemBytes(uint32_t address, const std::vector<uint8_t>& bytes) {
    for (size_t i = 0; i < bytes.size(); i++) mem_[address + (uint32_t)i] = bytes[i];
  }

  // ---- observations ----
  uint8_t mem(uint32_t address) const {
    std::map<uint32_t, uint8_t>::const_iterator it = mem_.find(address);
    return it == mem_.end() ? 0xFF : it->second;
  }
  uint8_t sibByte(uint8_t i) const { return i < 32 ? sib_[i] : 0; }
  const std::vector<uint8_t>& receivedBytes() const { return receivedBytes_; }
  const std::vector<uint8_t>& keyBytes() const { return keyBytes_; }
  bool keyMatched() const { return keyMatched_; }
  int lastKeyKind() const { return lastKeyKind_; }
  int breakCount() const { return breakCount_; }
  int sibReadCount() const { return sibReadCount_; }
  int txFramingErrors() const { return txFramingErrors_; }
  int ackCount() const { return ackCount_; }
  uint32_t pointer() const { return pointer_; }
  uint8_t ctrlA() const { return ctrla_; }
  uint8_t ctrlB() const { return ctrlb_; }
  uint8_t resetReq() const { return resetReq_; }
  uint8_t keyStatus() const { return keyStatus_; }
  bool nvmp() const { return nvmp_; }
  bool locked() const { return locked_; }
  bool unlockedViaKey() const { return unlockedViaKey_; }
  int chipEraseViaKeyCount() const { return chipEraseViaKeyCount_; }
  int nvmKeyAcceptedCount() const { return nvmKeyAcceptedCount_; }
  int statusReads() const { return statusReads_; }
  int sysStatusReads() const { return sysStatusReads_; }
  int chipEraseCount() const { return chipEraseCount_; }
  int eepromEraseCount() const { return eepromEraseCount_; }
  int flashPageEraseCount() const { return flashPageEraseCount_; }
  const std::vector<uint32_t>& flashPageEraseAddrs() const {
    return flashPageEraseAddrs_;
  }
  int eepromPageEraseCount() const { return eepromPageEraseCount_; }
  int pageWriteCount() const { return pageWriteCount_; }
  int fuseWriteCount() const { return fuseWriteCount_; }
  const std::vector<uint8_t>& nvmCmdLog() const { return nvmCmdLog_; }
  uint32_t lastFlashPageEraseAddr() const { return lastFlashEraseAddr_; }
  uint32_t lastEepromPageEraseAddr() const { return lastEepromEraseAddr_; }
  bool vccEverDriven() const { return vccEverDriven_; }

 private:
  struct Pin {
    uint8_t port;
    uint8_t mask;
  };
  enum ParseState {
    P_SYNC, P_OPCODE, P_STCS_VAL, P_KEY, P_REPEAT_COUNT,
    P_LDS_ADDR, P_STS_ADDR, P_STS_DATA, P_STP_ADDR, P_STPI_DATA
  };
  static const uint8_t kStatA = 0x40;

  static Pin pinOf(uint8_t logicalPin) {
    Pin p;
    p.port = 0xFF;
    p.mask = 0;
    frontendLogicalPin(logicalPin, p.port, p.mask);
    return p;
  }
  static void pinThunk(void* ctx, uint8_t port, bool isDdr, uint8_t value) {
    (void)isDdr;
    (void)value;
    static_cast<FakeUpdiTarget*>(ctx)->onPin(port);
  }
  static void readThunk(void* ctx, uint8_t port) {
    static_cast<FakeUpdiTarget*>(ctx)->onPinRead(port);
  }
  static void timeThunk(void* ctx, uint64_t nowUs) {
    static_cast<FakeUpdiTarget*>(ctx)->onTime(nowUs);
  }

  bool hostDrivesLow() const {
    if (data_.port == 0xFF) return false;
    const uint8_t ddr = hosthal::ddrReg(data_.port);
    const uint8_t port = hosthal::portReg(data_.port);
    return (ddr & data_.mask) != 0 && (port & data_.mask) == 0;
  }
  bool hostLineHigh() const { return !hostDrivesLow(); }

  void onPin(uint8_t port) {
    if (port == vcc_.port && vcc_.port != 0xFF) {
      if ((hosthal::ddrReg(port) & vcc_.mask) != 0) vccEverDriven_ = true;
    }
    if (port != data_.port || port == 0xFF) return;
    processLine(hosthal::nowUs());
  }
  void onPinRead(uint8_t port) {
    if (port == data_.port && data_.port != 0xFF) {
      updateTargetLine(hosthal::nowUs());
    }
  }
  void onTime(uint64_t now) {
    processLine(now);
    if (rxActive_) {
      while (rxActive_ && now >= rxNextSample_) {
        sampleRxBit(hostDriveBit());
        rxNextSample_ += bitUs_;
      }
    }
    updateTargetLine(now);
  }
  uint8_t hostDriveBit() const { return hostLineHigh() ? 1 : 0; }

  void processLine(uint64_t now) {
    const bool low = hostDrivesLow();
    if (low && !prevLow_) {
      prevLow_ = true;
      lowStart_ = now;
      if (!rxActive_ && hostDrivesLow()) startRx(now);
    } else if (!low && prevLow_) {
      prevLow_ = false;
      const uint64_t dur = now - lowStart_;
      if (dur >= (uint64_t)12 * bitUs_) handleBreak();
      lowStart_ = 0;
    }
    if (low && rxActive_ && now - lowStart_ >= (uint64_t)12 * bitUs_) {
      rxActive_ = false;  // long low is a BREAK; discard frame samples
    }
  }

  void startRx(uint64_t now) {
    rxActive_ = true;
    rxSamples_ = 0;
    rxData_ = 0;
    rxParity_ = 0;
    rxStop1_ = 0;
    rxStop2_ = 0;
    rxNextSample_ = now + bitUs_ + bitUs_ / 2;
  }
  void sampleRxBit(uint8_t bit) {
    if (rxSamples_ < 8) {
      if (bit) rxData_ |= (uint8_t)(1u << rxSamples_);
    } else if (rxSamples_ == 8) {
      rxParity_ = bit;
    } else if (rxSamples_ == 9) {
      rxStop1_ = bit;
    } else if (rxSamples_ == 10) {
      rxStop2_ = bit;
    }
    rxSamples_++;
    if (rxSamples_ == 11) {
      rxActive_ = false;
      uint8_t parity = 0;
      for (uint8_t i = 0; i < 8; i++) parity ^= (uint8_t)((rxData_ >> i) & 1);
      if (rxParity_ != parity || !rxStop1_ || !rxStop2_) {
        txFramingErrors_++;
        return;
      }
      processHostByte(rxData_);
    }
  }

  void handleBreak() {
    breakCount_++;
    rxActive_ = false;
    parseState_ = P_SYNC;
    keyRemaining_ = 0;
    repeatPending_ = false;
    pendingEraseFlash_ = false;
    staged_.clear();
    keyStatus_ = 0;
    nvmp_ = false;
    ctrla_ = 0;
    ctrlb_ = 0;
    txBits_.clear();
    if (requireDoubleBreak_ && !linkReady_ && breakCount_ >= breakThreshold_) {
      linkReady_ = true;
    }
  }

  // ---- target -> host UART ----
  void queueResponseByte(uint8_t b) {
    if (dropResponse_) {
      dropResponse_ = false;
      return;
    }
    const uint64_t now = hosthal::nowUs();
    if (!txBits_.empty() &&
        now >= txStart_ + txBits_.size() * (uint64_t)bitUs_) {
      txBits_.clear();
    }
    std::vector<uint8_t> bits;
    bits.reserve(12);
    bits.push_back(0);
    uint8_t parity = 0;
    for (uint8_t i = 0; i < 8; i++) {
      const uint8_t v = (uint8_t)((b >> i) & 1);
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
    if (txBits_.empty()) txStart_ = now + bitUs_;
    txBits_.insert(txBits_.end(), bits.begin(), bits.end());
  }
  void queueAck() {
    if (rsdActive()) return;
    ackCount_++;
    if (corruptAck_) {
      corruptAck_ = false;
      queueResponseByte(0x41);
    } else {
      queueResponseByte(0x40);
    }
  }
  bool rsdActive() const { return (ctrla_ & 0x08) != 0; }
  void updateTargetLine(uint64_t now) {
    if (data_.port == 0xFF) return;
    bool level = true;
    if (!txBits_.empty()) {
      if (now >= txStart_) {
        const uint64_t idx = (now - txStart_) / bitUs_;
        if (idx >= txBits_.size()) {
          txBits_.clear();
          level = true;
        } else {
          level = txBits_[(size_t)idx] != 0;
        }
      }
    }
    hosthal::driveExternal(data_.port, data_.mask, level ? data_.mask : 0);
  }

  // ---- host -> target parser ----
  uint8_t addrBytesFor(uint8_t code) const {
    if (code == 0x00) return 1;
    if (code == 0x04) return 2;
    if (code == 0x08) return 3;
    return 2;
  }
  uint8_t dataBytesFor(uint8_t code) const {
    if (code == 0x00) return 1;
    if (code == 0x01) return 2;
    if (code == 0x02) return 3;
    return 1;
  }
  void finishKey() {
    keyMatched_ = false;
    lastKeyKind_ = 0;
    static const uint8_t kNvm[8] = {0x20, 0x67, 0x6F, 0x72,
                                    0x50, 0x4D, 0x56, 0x4E};
    static const uint8_t kErase[8] = {0x65, 0x73, 0x61, 0x72,
                                      0x45, 0x4D, 0x56, 0x4E};
    static const uint8_t kUrow[8] = {0x65, 0x74, 0x26, 0x73,
                                     0x55, 0x4D, 0x56, 0x4E};
    if (keyBytes_.size() != 8) return;
    if (std::equal(keyBytes_.begin(), keyBytes_.end(), kNvm)) {
      keyMatched_ = true;
      lastKeyKind_ = 1;
      if (nvmKeyAllowed_) keyStatus_ |= (1u << 4);
    } else if (std::equal(keyBytes_.begin(), keyBytes_.end(), kErase)) {
      keyMatched_ = true;
      lastKeyKind_ = 2;
      if (chipEraseKeyAllowed_) keyStatus_ |= (1u << 3);
    } else if (std::equal(keyBytes_.begin(), keyBytes_.end(), kUrow)) {
      keyMatched_ = true;
      lastKeyKind_ = 3;
      keyStatus_ |= (1u << 5);
    }
  }
  void processHostByte(uint8_t b) {
    receivedBytes_.push_back(b);
    if (!linkReady_ || neverRespond_) return;
    switch (parseState_) {
      case P_SYNC:
        if (b == 0x55) parseState_ = P_OPCODE;
        return;
      case P_OPCODE:
        handleOpcode(b);
        return;
      case P_STCS_VAL:
        writeCs(pendingReg_, b);
        parseState_ = P_SYNC;
        return;
      case P_KEY:
        keyBytes_.push_back(b);
        if (--keyRemaining_ == 0) {
          finishKey();
          parseState_ = P_SYNC;
        }
        return;
      case P_REPEAT_COUNT:
        repeatCount_ = b;
        repeatPending_ = true;
        parseState_ = P_SYNC;
        return;
      case P_LDS_ADDR:
        addrAcc_ |= ((uint32_t)b << (8 * (addrIdx_)));
        addrIdx_++;
        if (--addrRemaining_ == 0) {
          for (uint8_t i = 0; i < dataSize_; i++) {
            queueResponseByte(readMemByte(addrAcc_ + i));
          }
          parseState_ = P_SYNC;
        }
        return;
      case P_STS_ADDR:
        addrAcc_ |= ((uint32_t)b << (8 * addrIdx_));
        addrIdx_++;
        if (--addrRemaining_ == 0) {
          queueAck();
          dataRemaining_ = dataSize_;
          dataIdx_ = 0;
          parseState_ = P_STS_DATA;
        }
        return;
      case P_STS_DATA:
        dataBuf_[dataIdx_++] = b;
        if (--dataRemaining_ == 0) {
          writePacket(addrAcc_, dataBuf_, dataSize_);
          queueAck();
          parseState_ = P_SYNC;
        }
        return;
      case P_STP_ADDR:
        addrAcc_ |= ((uint32_t)b << (8 * addrIdx_));
        addrIdx_++;
        if (--addrRemaining_ == 0) {
          pointer_ = addrAcc_;
          queueAck();
          parseState_ = P_SYNC;
        }
        return;
      case P_STPI_DATA:
        dataBuf_[dataIdx_++] = b;
        if (dataIdx_ == dataSize_) {
          writePacket(pointAddr_, dataBuf_, dataSize_);
          if (stpiInc_) pointAddr_ += dataSize_;
          dataIdx_ = 0;
          dataRemaining_ -= dataSize_;
          if (!rsdActive()) queueAck();
          if (dataRemaining_ == 0) parseState_ = P_SYNC;
        }
        return;
    }
  }
  void handleOpcode(uint8_t b) {
    parseState_ = P_SYNC;
    if ((b & 0xF0) == 0xE0) {
      if (b & 0x04) {
        const uint8_t count = (uint8_t)(8u << (b & 0x03));
        sibReadCount_++;
        for (uint8_t i = 0; i < count && i < 32; i++) {
          queueResponseByte(sib_[i]);
        }
      } else {
        keyRemaining_ = (uint8_t)(8u << (b & 0x03));
        keyBytes_.clear();
        keyMatched_ = false;
        parseState_ = P_KEY;
      }
      return;
    }
    if ((b & 0xF0) == 0x80) {
      queueResponseByte(csRead((uint8_t)(b & 0x0F)));
      return;
    }
    if ((b & 0xF0) == 0xC0) {
      pendingReg_ = (uint8_t)(b & 0x0F);
      parseState_ = P_STCS_VAL;
      return;
    }
    if ((b & 0xF0) == 0x00 || (b & 0xF0) == 0x40) {
      const bool store = (b & 0x40) != 0;
      addrRemaining_ = addrBytesFor((uint8_t)(b & 0x0C));
      addrIdx_ = 0;
      addrAcc_ = 0;
      dataSize_ = dataBytesFor((uint8_t)(b & 0x03));
      parseState_ = store ? P_STS_ADDR : P_LDS_ADDR;
      return;
    }
    if ((b & 0xF0) == 0x20) {
      const uint8_t ptrMode = (uint8_t)(b & 0x0C);
      const uint8_t size = dataBytesFor((uint8_t)(b & 0x03));
      const uint16_t repeats = repeatPending_ ? (uint16_t)(repeatCount_ + 1) : 1;
      repeatPending_ = false;
      for (uint16_t r = 0; r < repeats; r++) {
        for (uint8_t i = 0; i < size; i++) {
          queueResponseByte(readMemByte(pointer_ + i));
        }
        if (ptrMode == 0x04) pointer_ += size;
      }
      return;
    }
    if ((b & 0xF0) == 0x60) {
      const uint8_t ptrMode = (uint8_t)(b & 0x0C);
      const uint8_t size = dataBytesFor((uint8_t)(b & 0x03));
      dataSize_ = size;
      if (ptrMode == 0x08) {
        // For ST PTR_ADDRESS the size field encodes pointer width:
        // DATA_16 (0x01) -> 2 address bytes, DATA_24 (0x02) -> 3 bytes.
        addrRemaining_ = size;
        addrIdx_ = 0;
        addrAcc_ = 0;
        parseState_ = P_STP_ADDR;
        return;
      }
      const uint16_t repeats = repeatPending_ ? (uint16_t)(repeatCount_ + 1) : 1;
      repeatPending_ = false;
      dataRemaining_ = (uint16_t)(repeats * size);
      dataIdx_ = 0;
      pointAddr_ = pointer_;
      stpiInc_ = (ptrMode == 0x04);
      parseState_ = P_STPI_DATA;
      return;
    }
    if ((b & 0xFC) == 0xA0) {
      parseState_ = P_REPEAT_COUNT;
      return;
    }
  }

  // ---- registers / memory ----
  uint8_t statusOffset() const {
    if (version_ == '0' || version_ == '2') return 0x02;
    if (version_ == '6') return 0x07;
    return 0x06;
  }
  uint8_t errMask() const {
    if (version_ == '0') return 0x04;
    if (version_ == '2') return 0x30;
    return 0x70;
  }
  bool isPageBufferVersion() const {
    return version_ == '0' || version_ == '3' || version_ == '5';
  }
  bool isBinaryVersion() const {
    return version_ == '2' || version_ == '4' || version_ == '6';
  }
  bool isFlashAddr(uint32_t a) const {
    if (addr24_) return a >= 0x800000 && a < 0x820000;
    return a >= 0x8000 && a <= 0xFFFF;
  }
  bool isEepromAddr(uint32_t a) const { return a >= 0x1400 && a < 0x1800; }
  bool isUserRowAddr(uint32_t a) const {
    const uint32_t sz = userRowSize_ ? userRowSize_ : 0x80;
    return a >= userRowBase_ && a < userRowBase_ + sz;
  }
  bool isNvmAddr(uint32_t a) const {
    return a >= nvmBase_ && a < (uint32_t)nvmBase_ + 0x10;
  }
  uint16_t pageSizeFor(uint32_t a) const {
    if (isFlashAddr(a)) return flashPageSize_;
    if (isUserRowAddr(a)) {
      return version_ == '0' ? eepromPageSize_ : userRowPageSize_;
    }
    return eepromPageSize_;
  }
  uint8_t readNvmReg(uint8_t off) {
    if (off == statusOffset()) {
      statusReads_++;
      uint8_t st = 0;
      if (busyForever_) {
        st |= 0x01;
      } else if (busyLeft_ > 0) {
        busyLeft_--;
        st |= 0x01;
      }
      if (statusError_) st |= errMask();
      return st;
    }
    if (off == 0x00) return nvmCmd_;
    if (off == 0x06) return nvmDataL_;
    if (off == 0x07) return nvmDataH_;
    if (off == 0x08) return nvmAddrL_;
    if (off == 0x09) return nvmAddrH_;
    return 0;
  }
  void writeNvmReg(uint8_t off, uint8_t value) {
    if (off == 0x00) {
      nvmCmd_ = value;
      nvmCmdLog_.push_back(value);
      executeNvmCmd(value);
    } else if (off == 0x01) {
      // NVMCTRL CTRLB: not used by the engine tests.
    } else if (off == 0x06) {
      nvmDataL_ = value;
    } else if (off == 0x07) {
      nvmDataH_ = value;
    } else if (off == 0x08) {
      nvmAddrL_ = value;
    } else if (off == 0x09) {
      nvmAddrH_ = value;
    }
  }
  void startBusy() { busyLeft_ = busyPolls_; }
  void eraseRange(uint32_t base, uint32_t size) {
    const uint32_t end = base + size;
    for (std::map<uint32_t, uint8_t>::iterator it = mem_.begin();
         it != mem_.end();) {
      if (it->first >= base && it->first < end) {
        it = mem_.erase(it);
      } else {
        ++it;
      }
    }
  }
  void eraseFlashPage(uint32_t addr) {
    const uint16_t ps = flashPageSize_;
    if (ps == 0) return;
    const uint32_t base = addr - (addr % ps);
    lastFlashEraseAddr_ = base;
    flashPageEraseAddrs_.push_back(base);
    eraseRange(base, ps);
  }
  void eraseNvmPage(uint32_t addr) {
    if (isFlashAddr(addr)) {
      eraseFlashPage(addr);
      flashPageEraseCount_++;
      if (statusErrorAfterFlashErases_ > 0 &&
          flashPageEraseCount_ >= statusErrorAfterFlashErases_) {
        statusError_ = true;
      }
    } else {
      const uint16_t ps = pageSizeFor(addr);
      if (ps == 0) return;
      const uint32_t base = addr - (addr % ps);
      lastEepromEraseAddr_ = base;
      eraseRange(base, ps);
      eepromPageEraseCount_++;
    }
    staged_.clear();
    startBusy();
  }
  void eraseEepromPage(uint32_t addr) {
    const uint16_t ps = eepromPageSize_;
    if (ps == 0) return;
    const uint32_t base = 0x1400 + ((addr - 0x1400) / ps) * ps;
    lastEepromEraseAddr_ = base;
    eraseRange(base, ps);
  }
  void eraseEepromAll() {
    eraseRange(0x1400, 0x400);
  }
  void eraseChipAll() {
    for (std::map<uint32_t, uint8_t>::iterator it = mem_.begin();
         it != mem_.end();) {
      const uint32_t a = it->first;
      if (isFlashAddr(a) || isEepromAddr(a) || isUserRowAddr(a)) {
        it = mem_.erase(it);
      } else {
        ++it;
      }
    }
    staged_.clear();
  }
  void commitPage(bool erase) {
    if (erase) {
      std::map<uint32_t, bool> erased;
      for (std::map<uint32_t, uint8_t>::iterator it = staged_.begin();
           it != staged_.end(); ++it) {
        const uint16_t ps = pageSizeFor(it->first);
        if (ps == 0) continue;
        const uint32_t base = it->first - (it->first % ps);
        if (erased.insert(std::make_pair(base, true)).second) {
          eraseRange(base, ps);
        }
      }
    }
    for (std::map<uint32_t, uint8_t>::iterator it = staged_.begin();
         it != staged_.end(); ++it) {
      mem_[it->first] = it->second;
    }
    staged_.clear();
    pageWriteCount_++;
    startBusy();
  }
  void executeNvmCmd(uint8_t cmd) {
    if (version_ == '0') {
      switch (cmd) {
        case 0x01: commitPage(false); break;
        case 0x02:
          eraseNvmPage(lastWriteAddr_);
          break;
        case 0x03: commitPage(true); break;
        case 0x04: staged_.clear(); startBusy(); break;
        case 0x05:
          eraseChipAll();
          chipEraseCount_++;
          startBusy();
          break;
        case 0x06:
          eraseEepromAll();
          eepromEraseCount_++;
          startBusy();
          break;
        case 0x07: {
          const uint32_t a = (uint32_t)nvmAddrL_ | ((uint32_t)nvmAddrH_ << 8);
          mem_[a] = nvmDataL_;
          fuseWriteCount_++;
          startBusy();
          break;
        }
        default: break;
      }
      return;
    }
    if (isBinaryVersion()) {
      switch (cmd) {
        case 0x08: pendingEraseFlash_ = true; break;
        case 0x20:
          eraseChipAll();
          chipEraseCount_++;
          startBusy();
          break;
        case 0x30:
          eraseEepromAll();
          eepromEraseCount_++;
          startBusy();
          break;
        default: break;  // 0x02/0x13/0x18: data writes arrive directly
      }
      return;
    }
    // NVMCTRL v3/v5
    switch (cmd) {
      case 0x04: commitPage(false); break;
      case 0x05: commitPage(true); break;
      case 0x08:
        eraseFlashPage(lastWriteAddr_);
        staged_.clear();
        flashPageEraseCount_++;
        if (statusErrorAfterFlashErases_ > 0 &&
            flashPageEraseCount_ >= statusErrorAfterFlashErases_) {
          statusError_ = true;
        }
        startBusy();
        break;
      case 0x0F: staged_.clear(); startBusy(); break;
      case 0x14: commitPage(false); break;
      case 0x15: commitPage(true); break;
      case 0x17:
        eraseEepromPage(lastWriteAddr_);
        staged_.clear();
        eepromPageEraseCount_++;
        startBusy();
        break;
      case 0x1F: staged_.clear(); startBusy(); break;
      case 0x20:
        eraseChipAll();
        chipEraseCount_++;
        startBusy();
        break;
      case 0x30:
        eraseEepromAll();
        eepromEraseCount_++;
        startBusy();
        break;
      default: break;
    }
  }
  void writePacket(uint32_t addr, const uint8_t* data, uint8_t n) {
    for (uint8_t i = 0; i < n; i++) {
      const uint32_t a = addr + i;
      if (isNvmAddr(a)) {
        writeNvmReg((uint8_t)(a - nvmBase_), data[i]);
        continue;
      }
      const bool nvmRegion = isFlashAddr(a) || isEepromAddr(a) || isUserRowAddr(a);
      if (nvmp_ && isBinaryVersion() && pendingEraseFlash_ && nvmRegion) {
        eraseNvmPage(a);
        pendingEraseFlash_ = false;
        continue;
      }
      if (nvmp_ && nvmRegion && isPageBufferVersion()) {
        staged_[a] = data[i];
        if (isFlashAddr(a)) lastFlashWriteAddr_ = a;
        lastWriteAddr_ = a;
      } else {
        mem_[a] = data[i];
        if (isFlashAddr(a)) lastFlashWriteAddr_ = a;
        lastWriteAddr_ = a;
        if (nvmp_ && isBinaryVersion() && nvmRegion) startBusy();
      }
    }
  }
  uint8_t readMemByte(uint32_t addr) {
    if (isNvmAddr(addr)) return readNvmReg((uint8_t)(addr - nvmBase_));
    std::map<uint32_t, uint8_t>::const_iterator it = mem_.find(addr);
    return it == mem_.end() ? 0xFF : it->second;
  }
  uint8_t csRead(uint8_t reg) {
    switch (reg) {
      case 0x00: return kStatA;
      case 0x02: return ctrla_;
      case 0x03: return ctrlb_;
      case 0x07: return keyStatus_;
      case 0x08: return resetReq_;
      case 0x0B:
        sysStatusReads_++;
        return sysStatus();
      default: return 0;
    }
  }
  void writeCs(uint8_t reg, uint8_t value) {
    switch (reg) {
      case 0x02: ctrla_ = value; break;
      case 0x03: ctrlb_ = value; break;
      case 0x07: keyStatus_ = value; break;
      case 0x08:
        resetReq_ = value;
        if (value == 0x59) {
          systemReset_ = true;
          nvmp_ = false;
        } else if (value == 0x00) {
          systemReset_ = false;
          applyResetKeys();
        }
        break;
      default: break;
    }
  }
  uint8_t sysStatus() const {
    uint8_t st = 0;
    if (locked_) st |= (1u << 0);
    if (urowprog_) st |= (1u << 2);
    if (nvmp_) st |= (1u << 3);
    if (systemReset_) st |= (1u << 5);
    return st;
  }
  void applyResetKeys() {
    if (keyStatus_ & (1u << 3)) {
      if (chipEraseKeyAllowed_ && !unlockBlocked_) {
        eraseChipAll();
        locked_ = false;
        unlockedViaKey_ = true;
        chipEraseViaKeyCount_++;
      }
      keyStatus_ &= (uint8_t)~(1u << 3);
    }
    if (keyStatus_ & (1u << 4)) {
      nvmKeyAcceptedCount_++;
      keyStatus_ &= (uint8_t)~(1u << 4);
      if (!locked_ && !nvmProgBlocked_) nvmp_ = true;
    }
    if (keyStatus_ & (1u << 5)) {
      keyStatus_ &= (uint8_t)~(1u << 5);
      if (locked_ && !unlockBlocked_) urowprog_ = true;
    }
  }

  Pin data_, clk_, reset_, vcc_, gnd_;
  uint8_t bitUs_ = kUpdiBitUs;
  char version_ = '0';
  bool addr24_ = false;
  uint8_t sib_[32];
  uint16_t nvmBase_ = 0x1000;
  uint16_t flashPageSize_ = 64;
  uint16_t eepromPageSize_ = 32;
  uint16_t userRowPageSize_ = 32;
  uint32_t userRowBase_ = 0x1300;
  uint32_t userRowSize_ = 0x80;
  bool locked_ = false;
  bool chipEraseKeyAllowed_ = true;
  bool nvmKeyAllowed_ = true;
  bool unlockBlocked_ = false;
  bool nvmProgBlocked_ = false;
  bool requireDoubleBreak_ = false;
  bool linkReady_ = true;
  bool neverRespond_ = false;
  int breakThreshold_ = 3;
  int busyPolls_ = 0;
  bool busyForever_ = false;
  int busyLeft_ = 0;
  bool statusError_ = false;
  int statusErrorAfterFlashErases_ = 0;
  bool corruptParity_ = false;
  bool corruptStop_ = false;
  bool corruptAck_ = false;
  bool dropResponse_ = false;
  bool vccEverDriven_ = false;

  uint8_t ctrla_ = 0;
  uint8_t ctrlb_ = 0;
  uint8_t resetReq_ = 0;
  uint8_t keyStatus_ = 0;
  bool nvmp_ = false;
  bool urowprog_ = false;
  bool systemReset_ = false;
  bool unlockedViaKey_ = false;
  int chipEraseViaKeyCount_ = 0;
  int nvmKeyAcceptedCount_ = 0;

  // Parser state.
  ParseState parseState_ = P_SYNC;
  uint8_t pendingReg_ = 0;
  std::vector<uint8_t> keyBytes_;
  int keyRemaining_ = 0;
  bool keyMatched_ = false;
  int lastKeyKind_ = 0;
  uint16_t repeatCount_ = 0;
  bool repeatPending_ = false;
  uint8_t addrRemaining_ = 0;
  uint8_t addrIdx_ = 0;
  uint32_t addrAcc_ = 0;
  uint8_t dataSize_ = 1;
  uint8_t dataRemaining_ = 0;
  uint8_t dataIdx_ = 0;
  uint8_t dataBuf_[4] = {0, 0, 0, 0};
  uint32_t pointer_ = 0;
  uint32_t pointAddr_ = 0;
  bool stpiInc_ = false;
  uint32_t lastWriteAddr_ = 0;
  uint32_t lastFlashWriteAddr_ = 0;
  uint32_t lastFlashEraseAddr_ = 0;
  uint32_t lastEepromEraseAddr_ = 0;
  bool pendingEraseFlash_ = false;

  // UART RX state.
  bool prevLow_ = false;
  uint64_t lowStart_ = 0;
  bool rxActive_ = false;
  uint64_t rxNextSample_ = 0;
  uint8_t rxSamples_ = 0;
  uint8_t rxData_ = 0;
  uint8_t rxParity_ = 0;
  uint8_t rxStop1_ = 0;
  uint8_t rxStop2_ = 0;

  // UART TX state.
  std::vector<uint8_t> txBits_;
  uint64_t txStart_ = 0;

  std::map<uint32_t, uint8_t> mem_;
  std::map<uint32_t, uint8_t> staged_;
  uint8_t nvmCmd_ = 0;
  uint8_t nvmDataL_ = 0;
  uint8_t nvmDataH_ = 0;
  uint8_t nvmAddrL_ = 0;
  uint8_t nvmAddrH_ = 0;
  std::vector<uint8_t> receivedBytes_;
  std::vector<uint8_t> nvmCmdLog_;
  int breakCount_ = 0;
  int sibReadCount_ = 0;
  int txFramingErrors_ = 0;
  int ackCount_ = 0;
  int statusReads_ = 0;
  int sysStatusReads_ = 0;
  int chipEraseCount_ = 0;
  int eepromEraseCount_ = 0;
  int flashPageEraseCount_ = 0;
  std::vector<uint32_t> flashPageEraseAddrs_;
  int eepromPageEraseCount_ = 0;
  int pageWriteCount_ = 0;
  int fuseWriteCount_ = 0;
};
