/*
  test_isp_validation.cpp
  ISP gating and validation tests on both frontends: data/control commands
  (incl. LEAVE) require progMode ISP, ENTER validates body length, malformed/
  truncated bodies are rejected without activity and pollIndex 1..4 is
  enforced. Bare additionally verifies the fixed IDC06-style D50-D53 path
  without ZIF package setup; shield keeps ZIF40/IDC06 behavior.
*/

#include "isp_test_utils.h"

using namespace isptest;
using cmdtest::fresh;
using cmdtest::hasHardwareActivity;


TEST_CASE(isp_commands_require_isp_progmode) {
  const std::vector<std::vector<uint8_t> > cases = {
      {CMD_LEAVE_PROGMODE_ISP},
      {CMD_CHIP_ERASE_ISP, 0, 0, 0, 0, 0, 0},
      {CMD_PROGRAM_FLASH_ISP, 0, 2, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
       0x11, 0x22},
      {CMD_READ_FLASH_ISP, 0, 2, 0x20},
      {CMD_PROGRAM_EEPROM_ISP, 0, 1, 0x81, 5, 0xC1, 0xC2, 0xA0, 0xFF, 0xFF,
       0x11},
      {CMD_READ_EEPROM_ISP, 0, 1, 0xA0},
      {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0, 0},
      {CMD_READ_FUSE_ISP, 3, 0x30, 0, 0, 0},
      {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0, 0},
      {CMD_READ_LOCK_ISP, 3, 0x58, 0, 0, 0},
      {CMD_READ_SIGNATURE_ISP, 3, 0x30, 0, 1, 0},
      {CMD_READ_OSCCAL_ISP, 3, 0x38, 0, 0, 0},
      {CMD_SPI_MULTI, 1, 1, 0, 0x55},
  };
  for (int mode = 0; mode < 2; mode++) {
    Session s = fresh();
    s.STKP_address = 0x1234;
    if (mode == 1) s.progMode = STK_PROGMODE_HVPP;
    uint8_t seq = 0x20;
    for (const std::vector<uint8_t>& body : cases) {
      expectIspFailedNoActivity(s, seq++, body, body[0]);
      CHECK_EQ((int)s.progMode,
               mode == 1 ? (int)STK_PROGMODE_HVPP : (int)STK_PROGMODE_NONE);
    }
  }
}

TEST_CASE(isp_enter_body_validation) {
  for (size_t len = 1; len <= 11; len++) {
    Session s = fresh();
    std::vector<uint8_t> body(len, 0);
    body[0] = CMD_ENTER_PROGMODE_ISP;
    hosthal::clearEvents();
    std::vector<uint8_t> out = testutil::send(s, (uint8_t)(0x30 + len), body);
    CHECK(testutil::frameIsValid(out));
    CHECK_BYTES_EQ(testutil::frameBody(out),
                   (std::vector<uint8_t>{CMD_ENTER_PROGMODE_ISP,
                                         STATUS_CMD_FAILED}));
    CHECK_EQ((int)s.STKError, CMD_ENTER_PROGMODE_ISP);
    CHECK(!hasHardwareActivity());
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
    CHECK_EQ(s.targetISP, false);
    CHECK_EQ(hosthal::spiBeginCount(), 0);
  }
}

TEST_CASE(isp_malformed_and_truncated_bodies_rejected) {
  Session s = preparedIsp();
  s.STKP_address = 0x5678;
  uint8_t seq = 0x40;

  // CHIP_ERASE_ISP needs >= 7 bytes.
  const std::vector<uint8_t> erase = {CMD_CHIP_ERASE_ISP, 1, 0, 0xAC, 0x80, 0, 0};
  for (size_t len = 1; len < 7; len++) {
    std::vector<uint8_t> b(erase.begin(), erase.begin() + len);
    expectIspFailedNoActivity(s, seq++, b, CMD_CHIP_ERASE_ISP);
  }

  // PROGRAM_FLASH_ISP needs >= 10, even size, 10+size <= msgLength.
  const std::vector<uint8_t> pfl = {
      CMD_PROGRAM_FLASH_ISP, 0, 2, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
      0x11, 0x22};
  for (size_t len = 1; len < 10; len++) {
    std::vector<uint8_t> b(pfl.begin(), pfl.begin() + len);
    expectIspFailedNoActivity(s, seq++, b, CMD_PROGRAM_FLASH_ISP);
  }
  expectIspFailedNoActivity(
      s, seq++,
      {CMD_PROGRAM_FLASH_ISP, 0, 3, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
       0x11, 0x22, 0x33},
      CMD_PROGRAM_FLASH_ISP);  // odd size
  expectIspFailedNoActivity(
      s, seq++,
      {CMD_PROGRAM_FLASH_ISP, 0, 4, 0x81, 5, 0x40, 0x4C, 0x20, 0xFF, 0xFF,
       0x11, 0x22},
      CMD_PROGRAM_FLASH_ISP);  // truncated data

  // READ_FLASH_ISP needs >= 4, even size <= 272.
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP}, CMD_READ_FLASH_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0}, CMD_READ_FLASH_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0, 2}, CMD_READ_FLASH_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0, 1, 0x20},
                            CMD_READ_FLASH_ISP);  // odd
  expectIspFailedNoActivity(s, seq++, {CMD_READ_FLASH_ISP, 0x01, 0x12, 0x20},
                            CMD_READ_FLASH_ISP);  // 274 > 272

  // PROGRAM_EEPROM_ISP needs >= 10 and 10+size <= msgLength.
  const std::vector<uint8_t> pep = {
      CMD_PROGRAM_EEPROM_ISP, 0, 1, 0x81, 5, 0xC1, 0xC2, 0xA0, 0xFF, 0xFF,
      0x11};
  for (size_t len = 1; len < 10; len++) {
    std::vector<uint8_t> b(pep.begin(), pep.begin() + len);
    expectIspFailedNoActivity(s, seq++, b, CMD_PROGRAM_EEPROM_ISP);
  }
  expectIspFailedNoActivity(
      s, seq++,
      {CMD_PROGRAM_EEPROM_ISP, 0, 4, 0x81, 5, 0xC1, 0xC2, 0xA0, 0xFF, 0xFF,
       0x11, 0x22},
      CMD_PROGRAM_EEPROM_ISP);  // truncated data

  // READ_EEPROM_ISP needs >= 4 and size <= 272.
  expectIspFailedNoActivity(s, seq++, {CMD_READ_EEPROM_ISP}, CMD_READ_EEPROM_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_EEPROM_ISP, 0, 1},
                            CMD_READ_EEPROM_ISP);
  expectIspFailedNoActivity(s, seq++, {CMD_READ_EEPROM_ISP, 0x01, 0x12, 0xA0},
                            CMD_READ_EEPROM_ISP);

  // PROGRAM_FUSE_ISP / PROGRAM_LOCK_ISP need >= 5.
  const std::vector<uint8_t> pf = {CMD_PROGRAM_FUSE_ISP, 0xAC, 0x80, 0, 0};
  const std::vector<uint8_t> pl = {CMD_PROGRAM_LOCK_ISP, 0xAC, 0xE0, 0, 0};
  for (size_t len = 1; len < 5; len++) {
    expectIspFailedNoActivity(s, seq++,
                              std::vector<uint8_t>(pf.begin(), pf.begin() + len),
                              CMD_PROGRAM_FUSE_ISP);
    expectIspFailedNoActivity(s, seq++,
                              std::vector<uint8_t>(pl.begin(), pl.begin() + len),
                              CMD_PROGRAM_LOCK_ISP);
  }

  // READ_FUSE/LOCK/SIGNATURE/OSCCAL need >= 6 and pollIndex 1..4.
  const uint8_t readCmds[4] = {CMD_READ_FUSE_ISP, CMD_READ_LOCK_ISP,
                               CMD_READ_SIGNATURE_ISP, CMD_READ_OSCCAL_ISP};
  for (int c = 0; c < 4; c++) {
    const uint8_t cmd = readCmds[c];
    const std::vector<uint8_t> valid = {cmd, 3, 0x30, 0, 0, 0};
    for (size_t len = 1; len < 6; len++) {
      expectIspFailedNoActivity(
          s, seq++, std::vector<uint8_t>(valid.begin(), valid.begin() + len),
          cmd);
    }
    for (uint8_t pollIndex : {0, 5, 0xFF}) {
      expectIspFailedNoActivity(s, seq++, {cmd, pollIndex, 0x30, 0, 0, 0}, cmd);
    }
  }

  // SPI_MULTI needs >= 4, 4+numTX bytes, rxStart <= numTX.
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI}, CMD_SPI_MULTI);
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 1, 1}, CMD_SPI_MULTI);
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 3, 1, 0, 0xAA},
                            CMD_SPI_MULTI);  // truncated TX
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 2, 1, 3, 0xAA, 0xBB},
                            CMD_SPI_MULTI);  // rxStart > numTX
  expectIspFailedNoActivity(s, seq++, {CMD_SPI_MULTI, 0, 1, 1}, CMD_SPI_MULTI);

  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.STKP_address, (uint32_t)0x5678);
}


#if ATMEGAPROG_FRONTEND == ATMEGAPROG_FRONTEND_BARE_MEGA2560
TEST_CASE(isp_bare_enter_uses_direct_idc06_without_package_setup) {
  Session s = fresh();  // currentMCUpackage=0: bare ISP needs no package
  frontendInit();
  hosthal::setSpiFixedResponse(0x53);
  // AVR068 duration 0 (1.8432 MHz requested) selects the 1 MHz hardware
  // divider on the direct D50-D53 header.
  std::vector<uint8_t> out = testutil::send(
      s, 0x2F, {CMD_SET_PARAMETER, PARAM_SCK_DURATION, 0});
  cmdtest::expectSimpleResponse(out, 0x2F, CMD_SET_PARAMETER, STATUS_CMD_OK);
  hosthal::clearEvents();

  out = testutil::send(
      s, 0x30,
      {CMD_ENTER_PROGMODE_ISP, 200, 100, 25, 2, 0, 0x53, 3,
       0xAC, 0x53, 0x00, 0x00});
  cmdtest::expectSimpleResponse(out, 0x30, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
  CHECK_EQ(s.targetISP, true);  // always IDC06-style hardware SPI on bare
  CHECK_EQ((int)s.currentMCUpackage, 0);  // no package table setup
  CHECK_EQ(hosthal::spiBeginCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionCount(), 1);
  CHECK_EQ(hosthal::spiBeginTransactionClockHz(), 1000000);
  CHECK_BYTES_EQ(spiMosi(), (std::vector<uint8_t>{0xAC, 0x53, 0x00, 0x00}));

  // Direct ISP header on PORTB: PB0 RESET output low (active), PB1 SCK
  // output, PB2 MOSI output, PB3 MISO input. Other PORTB bits untouched.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0x07);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0x00);
  // No ZIF/HVPP pins were touched by ISP enter; reset driver stays idle.
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTA), 0x00);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0x00);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);  // D40 sink on, D39 off
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTG), 0x06);

  // LEAVE releases PB0..PB3 inputs/low and ends hardware SPI; it must not
  // call setupISP on bare (other ports stay untouched).
  out = testutil::send(s, 0x31, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
  cmdtest::expectSimpleResponse(out, 0x31, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_NONE);
  CHECK_EQ(hosthal::spiEndCount(), 1);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTB), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTB), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
  CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
  CHECK_EQ((int)hosthal::portReg(HAL_PORTG), 0x02);
}

TEST_CASE(isp_bare_accepts_enter_regardless_of_session_package) {
  // After HVPP/HVSP sessions currentMCUpackage may be 10/12/13; bare ISP must
  // still force the direct IDC06 path and never feed that index to setupISP.
  for (uint8_t pkg : {(uint8_t)ATMEGAPROG_BARE_HVPP_PROFILE,
                      (uint8_t)ATMEGAPROG_BARE_HVSP_PACKAGE}) {
    Session s = fresh();
    s.currentMCUpackage = pkg;
    frontendInit();
    hosthal::setSpiFixedResponse(0x53);
    s.PARAM_SCK_DURATION_VAL = 0;  // hardware-capable 1 MHz divider
    std::vector<uint8_t> out = testutil::send(
        s, 0x32,
        {CMD_ENTER_PROGMODE_ISP, 200, 0, 0, 1, 0, 0x53, 3,
         0xAC, 0x53, 0x00, 0x00});
    cmdtest::expectSimpleResponse(out, 0x32, CMD_ENTER_PROGMODE_ISP, STATUS_CMD_OK);
    CHECK_EQ(s.targetISP, true);
    CHECK_EQ((int)s.progMode, (int)STK_PROGMODE_ISP);
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTA), 0);
    CHECK_EQ((int)hosthal::ddrReg(HAL_PORTC), 0);
    out = testutil::send(s, 0x33, {CMD_LEAVE_PROGMODE_ISP, 0, 0});
    cmdtest::expectSimpleResponse(out, 0x33, CMD_LEAVE_PROGMODE_ISP, STATUS_CMD_OK);
  }
}
#endif  // ATMEGAPROG_FRONTEND_BARE_MEGA2560
