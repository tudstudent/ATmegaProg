# Host-side tests for the portable ATmegaProg core (protocol/programmer/
# targets/frontends) compiled with the host g++ against test/host fake HAL.
#
#   make            build host_tests_{bare,shield,bare_vcc,baud_custom} and
#                   sim_main_{bare,shield}
#   make check      run all C++ test binaries
#   make clean      remove build/
#
# Run from test/ (or `make -C test ...`). No network, no PlatformIO needed.
# Python integration tests + firmware size gate are wrapped by
# test/run_host_tests.ps1 (or run manually, see test/README.md).

CXX ?= g++
CXXFLAGS ?= -std=c++11 -Wall -Wextra -O1 -g
SRC_DIR := ../src
HOST_DIR := host
BUILD := build

ifeq ($(OS),Windows_NT)
  EXE := .exe
  MKDIR_BUILD = if not exist "$(BUILD)" mkdir "$(BUILD)"
  RMDIR_BUILD = if exist "$(BUILD)" rmdir /S /Q "$(BUILD)"
else
  EXE :=
  MKDIR_BUILD = mkdir -p "$(BUILD)"
  RMDIR_BUILD = rm -rf "$(BUILD)"
endif

# Portable core sources (same files on AVR and host; hal_avr.*, ui_u8g2.cpp
# and app_shield.cpp are AVR-only and deliberately excluded).
CORE_FILES := \
	programmer/session.cpp \
	protocol/frame.cpp \
	protocol/parser.cpp \
	protocol/commands.cpp \
	protocol/cmd_general.cpp \
	protocol/cmd_xprog.cpp \
	protocol/cmd_isp.cpp \
	protocol/cmd_hvpp.cpp \
	protocol/cmd_hvsp.cpp \
	targets/device_db.cpp \
	targets/prog_device_db.cpp \
	targets/prog_device_apply.cpp \
	targets/package_db.cpp \
	targets/hvpp.cpp \
	targets/hvsp.cpp \
	targets/isp.cpp \
	targets/bitbang_spi.cpp \
	targets/tpi.cpp \
	targets/pdi.cpp \
	targets/xmega_nvm.cpp \
	targets/updi.cpp \
	targets/updi_nvm.cpp \
	targets/jtag_tap.cpp \
	targets/jtag.cpp \
	targets/jtag_bsdl.cpp \
	targets/jtag_ocd.cpp \
	targets/classic_jtag.cpp \
	targets/debugwire.cpp \
	frontends/frontend_bare.cpp \
	frontends/frontend_shield.cpp

CORE_SRCS := $(addprefix $(SRC_DIR)/,$(CORE_FILES))
CORE_HDRS := $(wildcard $(SRC_DIR)/*/*.h) $(SRC_DIR)/config.h $(SRC_DIR)/V2commands.h

HOST_LIB_SRCS := $(HOST_DIR)/host_hal.cpp $(HOST_DIR)/fake_ui_shield.cpp
HOST_HDRS := $(wildcard $(HOST_DIR)/*.h)

TEST_FILES := \
	test_main.cpp \
	test_runner.cpp \
	test_config_baud.cpp \
	test_frame.cpp \
	test_parser.cpp \
	test_session_defaults.cpp \
	test_device_db.cpp \
	test_prog_device_db.cpp \
	test_prog_device_auto.cpp \
	test_package_db.cpp \
	test_frontend_bare.cpp \
	test_frontend_shield.cpp \
	test_commands_baseline.cpp \
	test_commands_general.cpp \
	test_stk500v2_completeness.cpp \
	test_legacy_device_params.cpp \
	test_osccal_jtag.cpp \
	test_stk600_status.cpp \
	test_hvpp_hardware_baseline.cpp \
	test_hvpp_correctness.cpp \
	test_hvpp_program_sequences.cpp \
	test_hvpp_control_stack.cpp \
	test_hvpp_timing.cpp \
	test_hvpp_data_bus.cpp \
	test_hvpp_protocol_completeness.cpp \
	test_isp_validation.cpp \
	test_isp_program_read.cpp \
	test_isp_multi_poll.cpp \
	test_isp_limp_sck.cpp \
	test_xprog_wrapper.cpp \
	test_tpi_enter.cpp \
	test_tpi_erase.cpp \
	test_tpi_mem.cpp \
	test_tpi_usart.cpp \
	test_pdi_phy.cpp \
	test_pdi_mem.cpp \
	test_pdi_erase_crc.cpp \
	test_pdi_usart.cpp \
	test_xprog_timing_params.cpp \
	test_updi_xprog.cpp \
	test_updi_enter.cpp \
	test_updi_mem.cpp \
	test_updi_erase.cpp \
	test_updi_geometry_crc.cpp \
	test_updi_hv.cpp \
	test_jtag_tap_classic.cpp \
	test_jtag_chain.cpp \
	test_jtag_xmega.cpp \
	test_jtag_boundary.cpp \
	test_jtag_ocd.cpp \
	test_hvsp_validation.cpp \
	test_hvsp_enter_leave.cpp \
	test_hvsp_mem.cpp \
	test_hvsp_poll.cpp \
	test_hvsp_attiny15.cpp \
	test_debugwire_enter.cpp \
	test_debugwire_mem.cpp \
	test_debugwire_over64k.cpp \
	test_debugwire_partial_page.cpp \
	test_debugwire_debug.cpp \
	test_debugwire_eeprom.cpp
TEST_SRCS := $(addprefix $(HOST_DIR)/,$(TEST_FILES))

# Optional bare VCC-switch compile variant (focused tests only).
BARE_VCC_TEST_SRCS := $(HOST_DIR)/test_main.cpp $(HOST_DIR)/test_runner.cpp \
	$(HOST_DIR)/test_frontend_bare_vcc.cpp
BARE_VCC_BIN := $(BUILD)/host_tests_bare_vcc$(EXE)

# Focused custom 1 Mbaud baud-profile compile variant (config.h selection).
BAUD_CUSTOM_BIN := $(BUILD)/host_tests_baud_custom$(EXE)

TEST_BINS := $(BUILD)/host_tests_bare$(EXE) $(BUILD)/host_tests_shield$(EXE)
SIM_BINS := $(BUILD)/sim_main_bare$(EXE) $(BUILD)/sim_main_shield$(EXE)

HOST_INCLUDES := -I$(SRC_DIR) -I$(HOST_DIR)

.PHONY: all check clean host_tests sim_main

all: host_tests sim_main

host_tests: $(TEST_BINS) $(BARE_VCC_BIN) $(BAUD_CUSTOM_BIN)

sim_main: $(SIM_BINS)

# ---- C++ unit test binaries -------------------------------------------------
$(BUILD)/host_tests_bare$(EXE): $(CORE_SRCS) $(CORE_HDRS) $(HOST_LIB_SRCS) $(TEST_SRCS) $(HOST_HDRS)
	@$(MKDIR_BUILD)
	$(CXX) $(CXXFLAGS) -DATMEGAPROG_FRONTEND=2 $(HOST_INCLUDES) $(CORE_SRCS) $(HOST_LIB_SRCS) $(TEST_SRCS) -o $@

$(BUILD)/host_tests_shield$(EXE): $(CORE_SRCS) $(CORE_HDRS) $(HOST_LIB_SRCS) $(TEST_SRCS) $(HOST_HDRS)
	@$(MKDIR_BUILD)
	$(CXX) $(CXXFLAGS) -DATMEGAPROG_FRONTEND=1 $(HOST_INCLUDES) $(CORE_SRCS) $(HOST_LIB_SRCS) $(TEST_SRCS) -o $@

$(BARE_VCC_BIN): $(CORE_SRCS) $(CORE_HDRS) $(HOST_LIB_SRCS) $(BARE_VCC_TEST_SRCS) $(HOST_HDRS)
	@$(MKDIR_BUILD)
	$(CXX) $(CXXFLAGS) -DATMEGAPROG_FRONTEND=2 -DATMEGAPROG_BARE_VCC_SWITCH=1 $(HOST_INCLUDES) $(CORE_SRCS) $(HOST_LIB_SRCS) $(BARE_VCC_TEST_SRCS) -o $@

$(BAUD_CUSTOM_BIN): $(CORE_HDRS) $(HOST_DIR)/host_hal.cpp $(HOST_DIR)/host_hal.h $(HOST_DIR)/test_main.cpp $(HOST_DIR)/test_runner.cpp $(HOST_DIR)/test_runner.h $(HOST_DIR)/test_config_baud.cpp
	@$(MKDIR_BUILD)
	$(CXX) $(CXXFLAGS) -DATMEGAPROG_FRONTEND=2 -DATMEGAPROG_BAUDRATE=1000000UL -DATMEGAPROG_TEST_BAUD_CUSTOM=1 $(HOST_INCLUDES) $(HOST_DIR)/host_hal.cpp $(HOST_DIR)/test_main.cpp $(HOST_DIR)/test_runner.cpp $(HOST_DIR)/test_config_baud.cpp -o $@

# ---- Host firmware simulators ----------------------------------------------
$(BUILD)/sim_main_bare$(EXE): $(CORE_SRCS) $(CORE_HDRS) $(HOST_LIB_SRCS) $(HOST_DIR)/sim_main.cpp $(HOST_HDRS)
	@$(MKDIR_BUILD)
	$(CXX) $(CXXFLAGS) -DATMEGAPROG_FRONTEND=2 $(HOST_INCLUDES) $(CORE_SRCS) $(HOST_LIB_SRCS) $(HOST_DIR)/sim_main.cpp -o $@

$(BUILD)/sim_main_shield$(EXE): $(CORE_SRCS) $(CORE_HDRS) $(HOST_LIB_SRCS) $(HOST_DIR)/sim_main.cpp $(HOST_HDRS)
	@$(MKDIR_BUILD)
	$(CXX) $(CXXFLAGS) -DATMEGAPROG_FRONTEND=1 $(HOST_INCLUDES) $(CORE_SRCS) $(HOST_LIB_SRCS) $(HOST_DIR)/sim_main.cpp -o $@

# ---- Run C++ tests ----------------------------------------------------------
check: $(TEST_BINS) $(BARE_VCC_BIN) $(BAUD_CUSTOM_BIN)
	@echo "== host_tests [bare_mega2560] =="
	@"$(BUILD)/host_tests_bare$(EXE)"
	@echo "== host_tests [shield] =="
	@"$(BUILD)/host_tests_shield$(EXE)"
	@echo "== host_tests [bare_mega2560 + ATMEGAPROG_BARE_VCC_SWITCH=1] =="
	@"$(BARE_VCC_BIN)"
	@echo "== host_tests [custom 1 Mbaud: ATMEGAPROG_BAUDRATE=1000000UL] =="
	@"$(BAUD_CUSTOM_BIN)"

clean:
	@$(RMDIR_BUILD)
