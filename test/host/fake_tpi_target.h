/*
  fake_tpi_target.h
  Host-side bit-level fake TPI target on the frontend XPROG logical pins
  (XPROG_PIN_VCC/CLK/DATA/RESET/GND; shield ZIF adapter or bare D41/D42/D43). Observes PortWrite/DdrWrite events via
  hosthal::setPinObserver, decodes 12-bit TPI frames (start 0, 8 data bits
  LSB-first, even parity, 2 stop bits high), validates host TX framing, and
  drives response frames on the half-duplex DATA line for read commands.

  Models the TPI registers used by the engine: TPIPCR/TPISR/TPIIR, SKEY +
  NVMEN, pointer (SSTPR+0/+1), NVMCMD/NVMCSR at configurable I/O addresses
  (default 0x33/0x32), word writes (SST_PI x2), chip/section erase dummy
  (SST + 0xFF), SLD_PI reads, and configurable busy/error behaviors.
*/

#pragma once

#include <algorithm>
#include <deque>
#include <map>
#include <vector>

#include "V2commands.h"
#include "frontends/frontend.h"
#include "hal/hal.h"
#include "host_hal.h"

class FakeTpiTarget {
 public:
  FakeTpiTarget() {
    clk_ = pinOf(XPROG_PIN_CLK);
    data_ = pinOf(XPROG_PIN_DATA);
    reset_ = pinOf(XPROG_PIN_RESET);
    vcc_ = pinOf(XPROG_PIN_VCC);
    gnd_ = pinOf(XPROG_PIN_GND);
    mem_.assign(65536, 0xFF);
  }

  void attach() { hosthal::setPinObserver(&FakeTpiTarget::observerThunk, this); }

  // ---- configuration ----
  void setIdentity(uint8_t id) { identity_ = id; }
  void setNvmenAllowed(bool allowed) { nvmenAllowed_ = allowed; }
  void setBusyPolls(int polls) { busyPolls_ = polls; }
  void setBusyForever(bool forever) { busyForever_ = forever; }
  void setNvmRegAddrs(uint8_t cmdReg, uint8_t csrReg) {
    nvmCmdAddr_ = cmdReg;
    nvmCsrAddr_ = csrReg;
  }
  void corruptNextParity() { corruptParity_ = true; }
  void corruptNextStop() { corruptStop_ = true; }
  void dropNextResponse() { dropResponse_ = true; }
  void setMem(uint16_t address, uint8_t value) { mem_[address] = value; }

  // ---- observations ----
  uint8_t mem(uint16_t address) const { return mem_[address]; }
  uint16_t pointer() const { return pointer_; }
  uint8_t nvmCmd() const { return nvmCmd_; }
  uint8_t tpipcr() const { return tpipcr_; }
  int tpipcrWrites() const { return tpipcrWrites_; }
  int nvmCmdWrites() const { return nvmCmdWrites_; }
  int nvmcsrReads() const { return nvmcsrReads_; }
  int tpiSrReads() const { return tpiSrReads_; }
  int txFramingErrors() const { return txFramingErrors_; }
  const std::vector<uint8_t>& receivedBytes() const { return receivedBytes_; }
  const std::vector<uint8_t>& keyBytes() const { return keyBytes_; }
  bool keyMatched() const { return keyMatched_; }
  bool nvmen() const { return nvmen_; }
  int entrySetupClocks() const { return entrySetupClocks_; }
  int eraseCount() const { return eraseCount_; }
  int chipEraseCount() const { return chipEraseCount_; }
  int sectionEraseCount() const { return sectionEraseCount_; }
  uint8_t lastEraseCmd() const { return lastEraseCmd_; }
  uint16_t lastEraseAddr() const { return lastEraseAddr_; }
  int wordWrites() const { return wordWrites_; }
  int responseBytesQueued() const { return responseBytesQueued_; }
  int readClocks() const { return readClocks_; }

 private:
  struct Pin {
    uint8_t port;
    uint8_t mask;
  };

  enum TxState { TX_IDLE, TX_DATA, TX_PARITY, TX_STOP1, TX_STOP2 };
  enum ArgKind { ARG_NONE, ARG_SSTCS, ARG_SSTPR, ARG_SOUT, ARG_SST };
  enum { REG_TPISR = 0x00, REG_TPIPCR = 0x02, REG_TPIIR = 0x0F };

  static Pin pinOf(uint8_t logicalPin) {
    Pin p;
    p.port = 0xFF;
    p.mask = 0;
    frontendLogicalPin(logicalPin, p.port, p.mask);
    return p;
  }

  static void observerThunk(void* ctx, uint8_t port, bool isDdr, uint8_t value) {
    static_cast<FakeTpiTarget*>(ctx)->onWrite(port, isDdr, value);
  }

  void onWrite(uint8_t port, bool isDdr, uint8_t value) {
    if (isDdr) return;
    if (port != clk_.port) return;
    const bool clk = (value & clk_.mask) != 0;
    if (clk && !prevClk_) onClockRise();
    prevClk_ = clk;
  }

  void onClockRise() {
    const bool hostTx = (hosthal::ddrReg(data_.port) & data_.mask) != 0;
    if (hostTx) {
      const bool bit = (hosthal::portReg(data_.port) & data_.mask) != 0;
      decodeHostBit(bit);
    } else {
      readClocks_++;
      bool bit = true;
      if (!responseBits_.empty()) {
        bit = responseBits_.front() != 0;
        responseBits_.pop_front();
      }
      hosthal::driveExternal(data_.port, data_.mask, bit ? data_.mask : 0);
    }
  }

  void decodeHostBit(bool bit) {
    switch (txState_) {
      case TX_IDLE:
        if (!bit) {
          if (!seenFirstStart_) {
            seenFirstStart_ = true;
            entrySetupClocks_ = setupHighClocks_;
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

  void processHostByte(uint8_t b) {
    receivedBytes_.push_back(b);
    if (keyRemaining_ > 0) {
      keyBytes_.push_back(b);
      keyRemaining_--;
      if (keyRemaining_ == 0) {
        keyMatched_ = (keyBytes_ == expectedKey());
        if (keyMatched_ && nvmenAllowed_) nvmen_ = true;
      }
      return;
    }
    if (argKind_ != ARG_NONE) {
      handleArg(b);
      argKind_ = ARG_NONE;
      return;
    }
    handleCommand(b);
  }

  static std::vector<uint8_t> expectedKey() {
    return {0xFF, 0x88, 0xD8, 0xCD, 0x45, 0xAB, 0x89, 0x12};
  }

  static uint8_t decodeSio(uint8_t sio) {
    return (uint8_t)(((sio & 0x60) >> 1) | (sio & 0x0F));
  }

  void handleCommand(uint8_t b) {
    if (b & 0x10) {  // SIN / SOUT (bit4 opcode marker)
      const uint8_t sio = (uint8_t)(b & 0x6F);
      const uint8_t reg = decodeSio(sio);
      if ((b & 0x80) == 0) {
        queueResponse(ioRead(reg));
      } else {
        argKind_ = ARG_SOUT;
        pendingReg_ = reg;
      }
      return;
    }
    if (b == 0xE0) {  // SKEY
      keyRemaining_ = 8;
      keyBytes_.clear();
      keyMatched_ = false;
      return;
    }
    if ((b & 0xF0) == 0xC0) {  // SSTCS
      argKind_ = ARG_SSTCS;
      pendingReg_ = (uint8_t)(b & 0x3F);
      return;
    }
    if ((b & 0xF0) == 0x80) {  // SLDCS
      queueResponse(csRead((uint8_t)(b & 0x3F)));
      return;
    }
    if (b == 0x68 || b == 0x69) {  // SSTPR+0 / SSTPR+1
      argKind_ = ARG_SSTPR;
      pendingReg_ = (b == 0x69) ? 1 : 0;
      return;
    }
    if (b == 0x60 || b == 0x64) {  // SST / SST_PI
      argKind_ = ARG_SST;
      pendingPostInc_ = (b == 0x64);
      return;
    }
    if (b == 0x20 || b == 0x24) {  // SLD / SLD_PI
      const uint8_t v = mem_[pointer_];
      if (b == 0x24) pointer_++;
      queueResponse(v);
      return;
    }
  }

  void handleArg(uint8_t b) {
    switch (argKind_) {
      case ARG_SSTCS:
        if (pendingReg_ == REG_TPIPCR) {
          tpipcr_ = b;
          tpipcrWrites_++;
        } else if (pendingReg_ == REG_TPISR && !(b & 0x02)) {
          nvmen_ = false;
        }
        break;
      case ARG_SSTPR:
        if (pendingReg_ == 0) {
          pointer_ = (uint16_t)((pointer_ & 0xFF00) | b);
        } else {
          pointer_ = (uint16_t)((pointer_ & 0x00FF) | ((uint16_t)b << 8));
        }
        break;
      case ARG_SOUT:
        if (pendingReg_ == nvmCmdAddr_) {
          nvmCmd_ = b;
          nvmCmdWrites_++;
        } else {
          ioRegs_[pendingReg_] = b;
        }
        break;
      case ARG_SST:
        handleSst(b);
        break;
      default:
        break;
    }
  }

  void handleSst(uint8_t b) {
    if (nvmCmd_ == 0x1D) {  // word write
      mem_[pointer_] = b;
      if (pendingPostInc_) pointer_++;
      wordBytes_++;
      if (wordBytes_ == 2) {
        wordBytes_ = 0;
        wordWrites_++;
        startBusy();
      }
    } else if (nvmCmd_ == 0x10 || nvmCmd_ == 0x14) {
      lastEraseCmd_ = nvmCmd_;
      lastEraseAddr_ = pointer_;
      eraseCount_++;
      if (nvmCmd_ == 0x10) {
        chipEraseCount_++;
        std::fill(mem_.begin(), mem_.end(), 0xFF);
      } else {
        sectionEraseCount_++;
      }
      startBusy();
    } else {
      mem_[pointer_] = b;
      if (pendingPostInc_) pointer_++;
    }
  }

  void startBusy() { busyLeft_ = busyPolls_; }

  bool busy() const { return busyForever_ || busyLeft_ > 0; }

  uint8_t ioRead(uint8_t reg) {
    if (reg == nvmCsrAddr_) {
      nvmcsrReads_++;
      if (busyForever_) return 0x80;
      if (busyLeft_ > 0) {
        busyLeft_--;
        return 0x80;
      }
      return 0x00;
    }
    if (reg == nvmCmdAddr_) return nvmCmd_;
    auto it = ioRegs_.find(reg);
    return it == ioRegs_.end() ? 0 : it->second;
  }

  uint8_t csRead(uint8_t reg) {
    if (reg == REG_TPIIR) return identity_;
    if (reg == REG_TPISR) {
      tpiSrReads_++;
      return nvmen_ ? 0x02 : 0x00;
    }
    if (reg == REG_TPIPCR) return tpipcr_;
    return 0;
  }

  void queueResponse(uint8_t b) {
    if (dropResponse_) {
      dropResponse_ = false;
      return;
    }
    std::vector<uint8_t> bits;
    bits.reserve(12);
    bits.push_back(0);  // start
    uint8_t parity = 0;
    for (int i = 0; i < 8; i++) {
      const uint8_t bit = (uint8_t)((b >> i) & 1);
      bits.push_back(bit);
      parity ^= bit;
    }
    bits.push_back(parity);
    bits.push_back(1);  // stop 1
    bits.push_back(1);  // stop 2
    if (corruptParity_) {
      bits[9] ^= 1;
      corruptParity_ = false;
    }
    if (corruptStop_) {
      bits[11] = 0;
      corruptStop_ = false;
    }
    for (uint8_t bit : bits) responseBits_.push_back(bit);
    responseBytesQueued_++;
  }

  Pin clk_, data_, reset_, vcc_, gnd_;
  bool prevClk_ = false;

  TxState txState_ = TX_IDLE;
  uint8_t txByte_ = 0;
  uint8_t txBit_ = 0;
  uint8_t txParity_ = 0;
  int txFramingErrors_ = 0;
  int setupHighClocks_ = 0;
  bool seenFirstStart_ = false;
  int entrySetupClocks_ = -1;
  std::vector<uint8_t> receivedBytes_;

  ArgKind argKind_ = ARG_NONE;
  uint8_t pendingReg_ = 0;
  bool pendingPostInc_ = false;

  std::deque<uint8_t> responseBits_;
  int responseBytesQueued_ = 0;
  int readClocks_ = 0;

  std::vector<uint8_t> keyBytes_;
  int keyRemaining_ = 0;
  bool keyMatched_ = false;
  bool nvmenAllowed_ = true;
  bool nvmen_ = false;
  uint8_t identity_ = 0x80;

  uint8_t tpipcr_ = 0;
  int tpipcrWrites_ = 0;
  uint8_t nvmCmd_ = 0;
  uint8_t nvmCmdAddr_ = 0x33;
  uint8_t nvmCsrAddr_ = 0x32;
  int nvmCmdWrites_ = 0;
  int nvmcsrReads_ = 0;
  int tpiSrReads_ = 0;
  std::map<uint8_t, uint8_t> ioRegs_;
  int busyPolls_ = 0;
  bool busyForever_ = false;
  int busyLeft_ = 0;
  uint16_t pointer_ = 0;
  std::vector<uint8_t> mem_;

  int eraseCount_ = 0;
  int chipEraseCount_ = 0;
  int sectionEraseCount_ = 0;
  uint8_t lastEraseCmd_ = 0;
  uint16_t lastEraseAddr_ = 0;
  int wordWrites_ = 0;
  int wordBytes_ = 0;

  bool corruptParity_ = false;
  bool corruptStop_ = false;
  bool dropResponse_ = false;
};
