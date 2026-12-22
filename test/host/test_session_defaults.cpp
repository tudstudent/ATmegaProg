/*
  test_session_defaults.cpp
  Session initialisation/default value tests (src/programmer/session.cpp).
*/

#include <cstddef>
#include <cstring>

#include "programmer/session.h"
#include "targets/types.h"
#include "test_runner.h"

TEST_CASE(session_defaults_parameter_values) {
  Session s;
  sessionInitDefaults(s);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 50);
  CHECK_EQ((int)s.PARAM_VADJUST_VAL, 50);
  CHECK_EQ((int)s.PARAM_OSC_PSCALE_VAL, 1);
  CHECK_EQ((int)s.PARAM_OSC_CMATCH_VAL, 80);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 4);
  CHECK_EQ(sizeof(s.PARAM_SCK_DURATION_VAL), (size_t)2);
  CHECK_EQ(s.sckDurationStk600, false);
  CHECK_EQ((int)s.PARAM_AREF0_VAL, 500);
  CHECK_EQ((int)s.PARAM_AREF1_VAL, 500);
  CHECK_EQ((int)s.PARAM_CLOCK_CONF_VAL, 0);
  CHECK_EQ((int)s.rcIdTableRev, 1);
  CHECK_EQ((int)s.ecIdTableRev, 1);
  CHECK_EQ((int)s.paramResetLevel, 1);
  CHECK_EQ((int)s.PARAM_RESET_POLARITY_VAL, 1);
  CHECK_EQ((int)s.PARAM_CONTROLLER_INIT_VAL, 0);
  CHECK_EQ((int)s.PARAM_DISCHARGEDELAY_VAL, 0);
  CHECK_EQ((int)s.statusLedMask, 0);
  CHECK_EQ(s.ispSckSoft, false);
  CHECK_EQ((int)s.ispSckQuarterUs, 0);
  CHECK_EQ((int)s.ispLimpQuarterUs, 0);
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0x010001C0);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x33);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x32);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x1000);
  CHECK_EQ((int)s.xprogUpdiNvmVer, 0xFF);
  CHECK_EQ((int)s.xprogUpdiFlags, 0);
  CHECK_EQ(s.xprogUpdiAppBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiAppSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashSize, (uint32_t)0);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);
  CHECK_EQ((int)s.xprogJtagVariant, 2);
  CHECK_EQ((int)s.jtagActiveVariant, 0);
  CHECK_EQ((int)s.xprogJtagPageSize, 256);
  CHECK_EQ((int)s.xprogJtagPageMode, 1);
  CHECK_EQ((int)s.xprogJtagChainLen, 1);
  CHECK_EQ((int)s.xprogJtagChainPos, 0);
  CHECK_EQ((int)s.xprogJtagHalfUs, 2);
  CHECK_EQ(s.jtagIdcode, (uint32_t)0);
  CHECK_EQ((int)s.xprogPdiBitUs, 1);
  CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);
  CHECK_EQ((int)s.xprogUpdiBitUs, 10);
  CHECK_EQ((int)s.xprogTpiDelayUs, 1);
  CHECK_EQ((int)s.dwRampzAddr, 0);
  CHECK_EQ(s.xprogTpiUsart, false);
  CHECK_EQ((int)s.xprogTpiUsartBaudKhz, 1000);
  CHECK_EQ((int)s.dwSpmDelayMs, 5);
  CHECK_EQ((int)s.dwEepromDelayMs, 5);
  CHECK_EQ((int)s.dwEepPageSize, 1);
  CHECK_EQ((int)s.dwEepMode, 0);
  CHECK_EQ((int)s.dwEepReadyTimeoutMs, 20);
  CHECK_EQ((int)s.dwPc, 0);
  CHECK_EQ((int)s.dwHwbp, 0);
  CHECK_EQ((int)s.dwState, 0);
  CHECK_EQ((int)s.dwStopCause, 0);
  // Classic AVR JTAG boundary-scan / OCD defaults.
  CHECK_EQ((int)s.jtagBsIrBits, 4);
  CHECK_EQ((int)s.jtagBsPart, 0);
  CHECK_EQ((int)s.jtagBsBsrBits, 0);
  CHECK_EQ((int)s.jtagBsOpcodeValid, 0x2F);
  CHECK_EQ((int)s.jtagBsOpcode[0], 0x0);
  CHECK_EQ((int)s.jtagBsOpcode[1], 0x1);
  CHECK_EQ((int)s.jtagBsOpcode[2], 0x2);
  CHECK_EQ((int)s.jtagBsOpcode[3], 0xF);
  CHECK_EQ((int)s.jtagBsOpcode[5], 0xC);
  CHECK_EQ((int)s.jtagBsActive, 0);
  CHECK_EQ((int)s.jtagOcdActive, 0);
  CHECK_EQ((int)s.jtagOcdState, 0);
  CHECK_EQ((int)s.jtagOcdCause, 0);
  CHECK_EQ((int)s.jtagOcdOcdrAddr, 0);
  CHECK_EQ((int)s.jtagOcdSregAddr, 0x3F);
  CHECK_EQ((int)s.jtagOcdSplAddr, 0x3D);
  CHECK_EQ((int)s.jtagOcdSphAddr, 0x3E);
  CHECK_EQ((int)s.jtagOcdSpmDelayMs, 5);
  CHECK_EQ((int)s.jtagOcdEepDelayMs, 5);
  CHECK_EQ((int)s.jtagOcdEepPageSize, 1);
  CHECK_EQ((int)s.jtagOcdEepTimeoutMs, 20);
}

TEST_CASE(session_defaults_state_flags) {
  Session s;
  sessionInitDefaults(s);
  CHECK_EQ((int)s.seqNum, 0);
  CHECK_EQ((int)s.msgLength, 0);
  CHECK_EQ((int)s.msgCPoint, 0);
  CHECK_EQ((int)s.msgState, 0);
  CHECK_EQ((int)s.msgChecksum, 0);
  CHECK_EQ(s.msgLastByteMs, (uint32_t)0);
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.currentMCUpackage, 0);
  CHECK_EQ((int)s.targetISP, 0);  // ZIF40
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ(s.newClear, true);
  CHECK_EQ(s.STKdump, false);
  CHECK_EQ((int)s.viewMode, 0);
  CHECK_EQ((int)s.STKP_address, 0);
  CHECK_EQ(s.controlStackLoaded, false);
  CHECK_EQ(s.deviceParamsLoaded, false);
  CHECK_EQ((int)s.deviceCode, 0);
  CHECK_EQ((int)s.devicePageSize, 0);
  CHECK_EQ(s.deviceFlashSize, (uint32_t)0);
  CHECK_EQ((int)s.xprogMode, 0);
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0x010001C0);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x33);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x32);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x1000);
  CHECK_EQ((int)s.xprogUpdiNvmVer, 0xFF);
  CHECK_EQ((int)s.xprogUpdiFlags, 0);
  CHECK_EQ(s.xprogUpdiAppBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiAppSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashSize, (uint32_t)0);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);
}

TEST_CASE(session_defaults_all_bytes_zero_then_defaults) {
  Session s;
  std::memset(&s, 0xAA, sizeof(s));
  sessionInitDefaults(s);

  for (size_t i = 0; i < sizeof(s.msgBuffer); i++) {
    if (s.msgBuffer[i] != 0) {
      FAIL_MSG("msgBuffer not zeroed");
      break;
    }
  }
  CHECK_EQ((int)s.signature[0], 0);
  CHECK_EQ((int)s.signature[1], 0);
  CHECK_EQ((int)s.signature[2], 0);
  CHECK_EQ((int)s.ZIF40_PIN_RESET, 0);
  CHECK_EQ((int)s.ZIF40_PIN_MOSI, 0);
  CHECK_EQ((int)s.ZIF40_PIN_MISO, 0);
  CHECK_EQ((int)s.ZIF40_PIN_SCK, 0);

  CHECK_EQ((int)s.STKP_timeout, 0);
  CHECK_EQ((int)s.STKP_stabDelay, 0);
  CHECK_EQ((int)s.STKP_cmdexeDelay, 0);
  CHECK_EQ((int)s.STKP_synchLoops, 0);
  CHECK_EQ((int)s.STKP_byteDelay, 0);
  CHECK_EQ((int)s.STKP_pollValue, 0);
  CHECK_EQ((int)s.STKP_pollIndex, 0);
  CHECK_EQ((int)s.STKP_progModeDelay, 0);
  CHECK_EQ((int)s.STKP_latchCycles, 0);
  CHECK_EQ((int)s.STKP_toggleVtg, 0);
  CHECK_EQ((int)s.STKP_powerOffDelay, 0);
  CHECK_EQ((int)s.STKP_resetDelayMs, 0);
  CHECK_EQ((int)s.STKP_resetDelayUs, 0);

  CHECK_EQ((int)s.currentMCU.size, 0);
  CHECK_EQ((int)s.currentMCU.RESET, 0);
  CHECK_EQ((int)s.HVPP.DATA[7], 0);
  CHECK_EQ((int)s.HVSP.SDO, 0);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], 0);
  CHECK_EQ((int)s.PARAM_DISCHARGEDELAY_VAL, 0);
  CHECK_EQ((int)s.statusLedMask, 0);
  CHECK_EQ(s.sckDurationStk600, false);
  CHECK_EQ((int)s.PARAM_AREF0_VAL, 500);
  CHECK_EQ((int)s.PARAM_AREF1_VAL, 500);
  CHECK_EQ((int)s.PARAM_CLOCK_CONF_VAL, 0);
  CHECK_EQ((int)s.rcIdTableRev, 1);
  CHECK_EQ((int)s.ecIdTableRev, 1);
  CHECK_EQ((int)s.paramResetLevel, 1);
  CHECK_EQ(s.ispSckSoft, false);
  CHECK_EQ((int)s.ispSckQuarterUs, 0);
  CHECK_EQ((int)s.ispLimpQuarterUs, 0);
  CHECK_EQ((int)s.xprogMode, 0);
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0x010001C0);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x33);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x32);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x1000);
  CHECK_EQ((int)s.xprogUpdiNvmVer, 0xFF);
  CHECK_EQ((int)s.xprogUpdiFlags, 0);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);
  CHECK_EQ(s.controlStackLoaded, false);
  CHECK_EQ((int)s.xprogPdiBitUs, 1);
  CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);
  CHECK_EQ((int)s.xprogUpdiBitUs, 10);
  CHECK_EQ((int)s.xprogTpiDelayUs, 1);
  CHECK_EQ((int)s.dwRampzAddr, 0);
  CHECK_EQ(s.xprogTpiUsart, false);
  CHECK_EQ((int)s.xprogTpiUsartBaudKhz, 1000);
  CHECK_EQ((int)s.dwSpmDelayMs, 5);
  CHECK_EQ((int)s.dwEepromDelayMs, 5);
  CHECK_EQ((int)s.dwEepPageSize, 1);
  CHECK_EQ((int)s.dwEepMode, 0);
  CHECK_EQ((int)s.dwEepReadyTimeoutMs, 20);
  CHECK_EQ((int)s.dwPc, 0);
  CHECK_EQ((int)s.dwHwbp, 0);
  CHECK_EQ((int)s.dwState, 0);
  CHECK_EQ((int)s.dwStopCause, 0);
}

TEST_CASE(session_defaults_twice_is_idempotent_and_clears_dirty_state) {
  Session s;
  sessionInitDefaults(s);
  s.seqNum = 9;
  s.msgLength = 123;
  s.msgCPoint = 45;
  s.msgBuffer[0] = 0x55;
  s.msgState = 4;
  s.msgChecksum = 0x77;
  s.msgLastByteMs = 9999;
  s.STKP_address = 0x12345678;
  s.PARAM_VTARGET_VAL = 10;
  s.STKError = 0x20;
  s.progMode = STK_PROGMODE_HVPP;
  s.signature[1] = 0x96;
  s.newClear = false;
  s.STKdump = true;
  s.viewMode = 2;
  s.currentMCUpackage = 10;
  s.targetISP = true;
  s.ispLimpStep = 7;
  s.PARAM_SCK_DURATION_VAL = 0xBEEF;
  s.sckDurationStk600 = true;
  s.PARAM_AREF0_VAL = 449;
  s.PARAM_AREF1_VAL = 551;
  s.PARAM_CLOCK_CONF_VAL = 0xABCD;
  s.rcIdTableRev = 0x1234;
  s.ecIdTableRev = 0x5678;
  s.paramResetLevel = 0;
  s.ispSckSoft = true;
  s.ispSckQuarterUs = 123;
  s.ispLimpQuarterUs = 456;
  s.PARAM_DISCHARGEDELAY_VAL = 0x44;
  s.statusLedMask = 0x0F;
  s.controlStackLoaded = true;
  s.xprogMode = 0x55;
  s.xprogNvmBase = 0x12345678;
  s.xprogEepPageSize = 0x1234;
  s.xprogNvmCmdReg = 0xAA;
  s.xprogNvmCsrReg = 0xBB;
  s.xprogFlashPageSize = 0x1234;
  s.xprogUpdiNvmBase = 0x2000;
  s.xprogUpdiNvmVer = '3';
  s.xprogUpdiFlags = 0xFF;
  s.xprogUpdiAppBase = 0x12345678u;
  s.xprogUpdiAppSize = 0x11111111u;
  s.xprogUpdiBootBase = 0x22222222u;
  s.xprogUpdiBootSize = 0x33333333u;
  s.xprogUpdiFlashBase = 0x44444444u;
  s.xprogUpdiFlashSize = 0x55555555u;
  s.xprogUpdiHvPulseUs = 750;
  s.xprogPdiBitUs = 7;
  s.xprogPdiUsartBaudKhz = 500;
  s.xprogUpdiBitUs = 25;
  s.xprogTpiDelayUs = 9;
  s.dwRampzAddr = 0x3B;
  s.xprogTpiUsart = true;
  s.xprogTpiUsartBaudKhz = 750;
  s.dwSpmDelayMs = 33;
  s.dwEepromDelayMs = 44;
  s.xprogJtagPageMode = 2;
  s.xprogJtagChainLen = 4;
  s.xprogJtagChainPos = 2;
  s.xprogJtagHalfUs = 17;
  for (int i = 0; i < 32; i++) s.controlStack[i] = (uint8_t)(0xA0 + i);

  sessionInitDefaults(s);
  CHECK_EQ((int)s.seqNum, 0);
  CHECK_EQ((int)s.msgLength, 0);
  CHECK_EQ((int)s.msgCPoint, 0);
  CHECK_EQ((int)s.msgBuffer[0], 0);
  CHECK_EQ((int)s.msgState, 0);
  CHECK_EQ((int)s.msgChecksum, 0);
  CHECK_EQ(s.msgLastByteMs, (uint32_t)0);
  CHECK_EQ(s.STKP_address, (uint32_t)0);
  CHECK_EQ((int)s.PARAM_VTARGET_VAL, 50);
  CHECK_EQ((int)s.STKError, 0);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ((int)s.signature[1], 0);
  CHECK_EQ(s.newClear, true);
  CHECK_EQ(s.STKdump, false);
  CHECK_EQ((int)s.viewMode, 0);
  CHECK_EQ((int)s.currentMCUpackage, 0);
  CHECK_EQ(s.targetISP, false);
  CHECK_EQ((int)s.ispLimpStep, 0);
  CHECK_EQ((int)s.PARAM_SCK_DURATION_VAL, 4);
  CHECK_EQ(s.sckDurationStk600, false);
  CHECK_EQ((int)s.PARAM_AREF0_VAL, 500);
  CHECK_EQ((int)s.PARAM_AREF1_VAL, 500);
  CHECK_EQ((int)s.PARAM_CLOCK_CONF_VAL, 0);
  CHECK_EQ((int)s.rcIdTableRev, 1);
  CHECK_EQ((int)s.ecIdTableRev, 1);
  CHECK_EQ((int)s.paramResetLevel, 1);
  CHECK_EQ(s.ispSckSoft, false);
  CHECK_EQ((int)s.ispSckQuarterUs, 0);
  CHECK_EQ((int)s.ispLimpQuarterUs, 0);
  CHECK_EQ((int)s.PARAM_DISCHARGEDELAY_VAL, 0);
  CHECK_EQ((int)s.statusLedMask, 0);
  CHECK_EQ(s.controlStackLoaded, false);
  CHECK_EQ((int)s.xprogMode, 0);
  CHECK_EQ(s.xprogNvmBase, (uint32_t)0x010001C0);
  CHECK_EQ((int)s.xprogEepPageSize, 32);
  CHECK_EQ((int)s.xprogNvmCmdReg, 0x33);
  CHECK_EQ((int)s.xprogNvmCsrReg, 0x32);
  CHECK_EQ((int)s.xprogFlashPageSize, 64);
  CHECK_EQ((int)s.xprogUpdiNvmBase, 0x1000);
  CHECK_EQ((int)s.xprogUpdiNvmVer, 0xFF);
  CHECK_EQ((int)s.xprogUpdiFlags, 0);
  CHECK_EQ(s.xprogUpdiAppBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiAppSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiBootSize, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashBase, (uint32_t)0);
  CHECK_EQ(s.xprogUpdiFlashSize, (uint32_t)0);
  CHECK_EQ((int)s.xprogUpdiHvPulseUs, 500);
  CHECK_EQ((int)s.xprogPdiBitUs, 1);
  CHECK_EQ((int)s.xprogPdiUsartBaudKhz, 2000);
  CHECK_EQ((int)s.xprogUpdiBitUs, 10);
  CHECK_EQ((int)s.xprogTpiDelayUs, 1);
  CHECK_EQ((int)s.dwRampzAddr, 0);
  CHECK_EQ(s.xprogTpiUsart, false);
  CHECK_EQ((int)s.xprogTpiUsartBaudKhz, 1000);
  CHECK_EQ((int)s.dwSpmDelayMs, 5);
  CHECK_EQ((int)s.dwEepromDelayMs, 5);
  CHECK_EQ((int)s.xprogJtagPageMode, 1);
  CHECK_EQ((int)s.xprogJtagChainLen, 1);
  CHECK_EQ((int)s.xprogJtagChainPos, 0);
  CHECK_EQ((int)s.xprogJtagHalfUs, 2);
  for (int i = 0; i < 32; i++) CHECK_EQ((int)s.controlStack[i], 0);
}

TEST_CASE(types_layout_invariants_used_by_progmem_and_hvsp_copy) {
  CHECK_EQ(sizeof(AVRDevice), (size_t)20);
  CHECK_EQ(sizeof(AVRPackage), (size_t)12);
  CHECK_EQ(sizeof(HVSP_Pins), (size_t)8);
  CHECK_EQ(sizeof(HVPP_Pins), (size_t)16);
  CHECK_EQ(offsetof(HVPP_Pins, DATA), (size_t)8);
  CHECK_EQ(offsetof(HVPP_Pins, RDY), (size_t)7);
  CHECK_EQ(offsetof(HVSP_Pins, SDO), (size_t)7);
  CHECK_EQ(offsetof(HVSP_Pins, PEN3), (size_t)0);
  CHECK_EQ(offsetof(AVRPackage, RESET), (size_t)6);
  CHECK_EQ(offsetof(AVRPackage, XTAL), (size_t)10);
}
