# Per-protocol wiring schematics

Reference wiring diagrams for every protocol supported by both the ATmegaProg
Mega 2560 shield and the bare direct-wire frontend. Each diagram has an
editable vector source (`.svg`) and raster/print renders (`.png`, `.pdf`).
These are passive wiring and level-safety references only; read
[`../bringup_checklist.md`](../bringup_checklist.md) before power-on and use
spare targets only.

| Protocol / transport | Schematic | Wiring summary |
|---|---|---|
| ISP (STK500v2 / AVR ISP) | [SVG](isp_wiring.svg) · [PNG](isp_wiring.png) · [PDF](isp_wiring.pdf) | Bare D50–D53 + external target VDD; shield IDC06 6-pin header |
| HVPP (classic AVR high-voltage parallel) | [SVG](hvpp_wiring.svg) · [PNG](hvpp_wiring.png) · [PDF](hvpp_wiring.pdf) | Bare fixed-signal fixture D22–D40 + passive package adapter + external D39/D40 all-MOSFET reset driver + optional D3/PE5 → Q5 N-MOSFET/Q4 P-MOSFET target-VCC switch (shares [`bare_vcc_switch.svg`](bare_vcc_switch.svg)). Shows the generic HVPP alternate-entry case (any part with RESET disabled by `RSTDISBL` or External Crystal/RC clock fuses where qualified XTAL1 pulses cannot be applied) and an ATmega64A 64-lead pin map as one worked adapter example; bench-validated on an ATmega64A example (2026-12-31, stock 115200 + custom 1 Mbaud) |
| HVSP (classic AVR high-voltage serial) | [SVG](hvsp_wiring.svg) · [PNG](hvsp_wiring.png) · [PDF](hvsp_wiring.pdf) | Bare D44–D49/A8 (8-pin profile 12 or 14-pin profile 13) + `HVPP_Reset` driver |
| TPI (reduced-core tinyAVR, XPROG, default bit-bang) | [SVG](tpi_wiring.svg) · [PNG](tpi_wiring.png) · [PDF](tpi_wiring.pdf) | Bare D41/D42/D43; shield XPROG adapter pins 2/3/4/40; external target VDD |
| TPI hardware-USART3 fast path (optional, 1 MHz default, baud selectable 50..2000 kHz) | [SVG](tpi_usart_fast_path.svg) · [PNG](tpi_usart_fast_path.png) · [PDF](tpi_usart_fast_path.pdf) | D14/TXD3 + D15/RXD3 via two 220 Ω to TPIDATA, XCK3 (TQFP-100 pin 65) to TPICLK, RESET still on D43 / shield ZIF pin 4; opt-in `XPRG_PARAM_TPI_USART=1`; 5 V target VDD |
| Optional bare target-VCC load switch (`toggleVtg`) | [SVG](bare_vcc_switch.svg) · [PNG](bare_vcc_switch.png) · [PDF](bare_vcc_switch.pdf) | D3/PE5 → Q5 N-MOSFET → Q4 P-MOSFET gating external target VDD; opt-in `-DATMEGAPROG_BARE_VCC_SWITCH=1` (active-high reference; add `-DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1` only for an active-low external switch). Enables generic HVPP alternate entry (`PARAM_HVPP_ENTRY_ALT=1`, DS8160 §31.6.1) for any part with `RSTDISBL` or External Crystal/RC fuses; bench-validated on an ATmega64A example (2026-12-31, stock 115200 + custom 1 Mbaud) |
| PDI (XMEGA, default bit-bang) | [SVG](pdi_wiring.svg) · [PNG](pdi_wiring.png) · [PDF](pdi_wiring.pdf) | Bare D41/D42; shield XPROG pins 2/3/40; external 3.3 V XMEGA VCC + mandatory level-safe adapter |
| PDI hardware-USART3 fast path (optional, 2 MHz default, baud selectable 50..8000 kHz; 8 MHz ATmega2560 max) | [SVG](pdi_usart_fast_path.svg) · [PNG](pdi_usart_fast_path.png) · [PDF](pdi_usart_fast_path.pdf) | D14/TXD3 + D15/RXD3 via two 220 Ω to PDI_DATA, XCK3 (TQFP-100 pin 65) to PDI_CLK; opt-in `XPRG_PARAM_PDI_USART=1`; external 3.3 V + level-safe adapter |
| UPDI (tinyAVR 0/1/2, megaAVR 0, AVR-Dx, XPROG) | [SVG](updi_wiring.svg) · [PNG](updi_wiring.png) · [PDF](updi_wiring.pdf) | Bare D42 (XPROG DATA) only; shield XPROG pin 3 + GND pin 40; external target VCC + 4.7–10 kΩ pull-up; built-in 131-signature/140-part table auto-configures geometry at ENTER; level-safe adapter for 3.3 V parts (firmware internal pull-up is on the Mega 5 V rail) |
| UPDI 12 V HV activation (optional, external pulse/protection adapter) | [SVG](updi_hv_wiring.svg) · [PNG](updi_hv_wiring.png) · [PDF](updi_hv_wiring.pdf) | Shield ZIF pin 4 (4053 12 V route) or bare D39/D40 reset-driver output -> R_HV 100 Ω -> target UPDI/RESET; DATA pin 3 / D42 -> R_DATA 1 kΩ -> same node; 5.1 V clamp + 4.7-10 kΩ pull-up; opt-in `XPRG_PARAM_12V_UPDI_ACTIVATION=1`, pulse `UPDI_HV_PULSE_US` 0x1E; 3.3 V parts need TXS0108E-like level-safe adapter |
| JTAG (classic AVR + XMEGA, XPROG mode 1) | [SVG](jtag_wiring.svg) · [PNG](jtag_wiring.png) · [PDF](jtag_wiring.pdf) | Bare D4/D5/D6/D7 = TCK/TMS/TDI/TDO; shield logical ZIF pins 5/6/7/8/40; external target VCC; **10 kΩ TDO→target VDD pull-up required** (TDO has no internal pull-up and is tri-stated outside shift states); optional 10 kΩ TMS/TDI pull-ups to target VDD and 10 kΩ TCK pull-down to GND (not pull-up); 3.3 V level shifter for XMEGA (pull TDO to 3.3 V side) |
| XM64 target board — PDI (Barion XM64, ATxmega128A3U, SV1 2x3) | [SVG](xm64_pdi_wiring.svg) · [PNG](xm64_pdi_wiring.png) · [PDF](xm64_pdi_wiring.pdf) | Bare D41 PDI_CLK → 1 kΩ/2 kΩ divider or 74LVC125/1T45 on 3.3 V → SV1 pin 5 (RESET/PDI_CLK, MCU pin 57); D42 PDI_DATA ↔ **BSS138/2N7002 pass-MOSFET + two 10 kΩ pull-ups** (gate = XM64 3.3 V rail, source = SV1 pin 1, 10 kΩ to 3.3 V; drain = Mega D42, 10 kΩ to Mega 5 V) ↔ SV1 pin 1 (PDI_DATA, MCU pin 56); GND common; SV1 pin 2 = VCC 3.3 V rail reference only (Mega never drives it); SV1 pin 6 = GND; SV1 pins 3/4 = NC; D43 unused. **TXS0108E is not applicable to PDI** (neither PDI_DATA nor PDI_CLK) — its always-on ~4 kΩ smart pull-up fights the XMEGA PDI_DATA bus keeper; hardware PDI via TXS on DATA failed (`RSP_FAILED`/timeout) even at 3.3/3.3 V and after OE/channel checks, while direct JTAGICE mkII PDI works (`Vtarget 3.3 V`, signature `1E 97 42`). Verified SV1 pinout (vendor PDF/crop + `XM64/docs/programming/README.md` §2.3; old `XM64_pinmap.md` was right, but the modified local KiCad netlist under `hardware_schematics/Barion_XM64` swaps SV1 pins 2/6 and must not be used for physical wiring) with physical 2x3 orientation + DMM continuity verification; JP7/JP8 power rules; ATmegaProg PDI read-only smoke `1e9742` pending BSS138/2N7002 shifter. See [`../xm64_wiring.md`](../xm64_wiring.md) |
| XM64 target board — JTAG (Barion XM64, ATxmega128A3U, JP3 Port B) | [SVG](xm64_jtag_wiring.svg) · [PNG](xm64_jtag_wiring.png) · [PDF](xm64_jtag_wiring.pdf) | Bare D4 TCK / D5 TMS / D6 TDI / D7 TDO → **TXS0108E** auto-direction level shifter **for JTAG only** (same VCCA/XM64 3.3 V, VCCB/Mega 5 V, OE/GND/100 nF rules; Ch3–Ch6 used; **not applicable to PDI**) → A3 → JP3.7/PB6 (MCU pin 12), A4 → JP3.5/PB4 (pin 10), A5 → JP3.6/PB5 (pin 11), A6 ↔ JP3.8/PB7 (pin 13, TDO 3.3 V output) / B6 ↔ D7 (TDO input, shifted to 5 V); discrete 74LVC125/74LVC244 + optional 74AHCT125 = fallback only; PDI uses BSS138/2N7002 (PDI_DATA) + divider/74LVC (PDI_CLK), not TXS. JP3 bottom-edge rightmost 8-pin header, silkscreen 0→7 = PB0..PB7 = pins 1..8, pins 1–4 unused. Needs Fuse Byte 4 `JTAGEN` + `MCUCR.JTAGD` clear; IDCODE `0x?974203F`. See [`../xm64_wiring.md`](../xm64_wiring.md) |
| debugWIRE (XPROG mode 4) | [SVG](debugwire_wiring.svg) · [PNG](debugwire_wiring.png) · [PDF](debugwire_wiring.pdf) | Bare D2/PE4 (logical 39) or shield IDC06 RESET J9 pin 5 (logical 44/PB4/D10 via 4053); external target VCC + external 10–20 kΩ pull-up; remove RESET capacitor/external reset source |
| RESET discharge sink (`PARAM_DISCHARGEDELAY` / STK600 TPI reset high-resistance interval) | [SVG](discharge_sink.svg) · [PNG](discharge_sink.png) · [PDF](discharge_sink.pdf) | D17/PH0 (both frontends; input/low safe off) → R1 1 kΩ → Q1 NPN 2N3904/BC547 or logic-level N-MOSFET → R2 510 Ω 0.5 W → target RESET/TPI RESET; R3 100 kΩ pull-down. Firmware asserts D17 for `PARAM_DISCHARGEDELAY` ms to pre-discharge the reset capacitor while RESET is released, then drives the new TPI RESET level push-pull (discharge-only shunt; no series resistance on recharge; delay 0 bypasses). TPI reset node: shield ZIF pin 4/PF4 (XPROG_PIN_RESET), bare D43; not IDC06 reset |

The shared bare HVPP/HVSP reset driver is documented separately in
[`../bare_reset_driver.md`](../bare_reset_driver.md) with its own
[`SVG`](../bare_reset_driver.svg), [`PNG`](../bare_reset_driver.png) and
[`PDF`](../bare_reset_driver.pdf).

The HVPP schematic (`hvpp_wiring.*`) and the optional VCC-switch schematic
(`bare_vcc_switch.*`) both show the generic extra MOSFET load switch on
D3/PE5: Q5 logic-level N-MOSFET driven by D3/PE5 through R13, switching Q4
logic-level P-MOSFET high-side between the external target VDD supply and
target VCC/AVCC.

**Generic alternate-entry condition:** any HVPP-capable AVR whose RESET pin is
disabled by `RSTDISBL`, or whose clock fuses select External Crystal/RC so
qualified XTAL1 entry pulses cannot be applied, may not arm with normal
XTAL1-pulse entry. Fit this switch and use the generic alternate-entry selector
`PARAM_HVPP_ENTRY_ALT=1` (DS8160 §31.6.1 alternate VCC+12 V RESET sequence), or
reprogram the target to External Clock (`CKSEL=0000` via ISP/JTAG) before
normal HVPP entry. This is a generic fixture/fuse condition and capability
path, not a part-specific rule. The reference Q5/Q4 circuit is active-high
(D3 HIGH = VCC ON); an external active-low switch build adds
`-DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1`. ATmega64A (`lfuse=0xBF`,
`CKSEL=1111`) is one bench-validated example; pin map and circuit details:
[`../bare_all_protocols_wiring.md`](../bare_all_protocols_wiring.md) §1.1–1.2;
bench evidence:
[`../atmega64a_hvpp_validation.md`](../atmega64a_hvpp_validation.md).

## Format and editing

- **SVG** is the editable vector source; **PNG/PDF** are rendered from it for
  quick review and printing.
- All diagrams are generated by
  [`generate_schematics.py`](generate_schematics.py). Edit the generator (or
  the SVG directly) and run `python generate_schematics.py` from this
  directory to regenerate all SVG/PNG/PDF files (`--no-render` writes SVG
  only).
- Rendering PNG/PDF uses headless Chrome/Chromium located via the `CHROME`
  (or `CHROME_PATH`) environment variable, `PATH`, or common install paths.
  `--no-render` writes SVG only and exits 0; with rendering enabled (default)
  a missing browser or failed render exits nonzero with a clear error. The
  regenerated SVG/PNG/PDF files are committed; the SVG remains the source of
  truth.
- There is no `.kicad_sch` file yet because KiCad is not installed in the
  build environment; the schematics are presented as standalone vector
  drawings rather than a KiCad project. The generator is the reproducible
  source for the set.

## Related hardware documentation

- [`../bare_all_protocols_wiring.md`](../bare_all_protocols_wiring.md) — full
  bare Mega 2560 pin allocation, HVPP/HVSP package adapter tables and
  protocol wiring tables.
- [`../xprog_adapter.md`](../xprog_adapter.md) — shield XPROG adapter pin
  mapping, TPI/PDI/UPDI/debugWIRE safety and TPI/PDI USART fast-path details.
- [`../jtag_adapter.md`](../jtag_adapter.md) — JTAG pin maps, classic
  AVR/XMEGA variants and level-safety rules.
- [`../bare_reset_driver.md`](../bare_reset_driver.md) — all-MOSFET
  `HVPP_Reset` driver schematic, BOM, netlist and checks.
- [`../bringup_checklist.md`](../bringup_checklist.md) — bench safety, stop
  rules and validation order.
- [`../xm64_wiring.md`](../xm64_wiring.md) — Barion XM64 target-board wiring
  plan (ATxmega128A3U: **BSS138/2N7002 pass-MOSFET for PDI_DATA** + 3.3 V-safe
  divider/74LVC PDI_CLK shifter for SV1 PDI; TXS0108E for JP3 JTAG only —
  not applicable to PDI; JP7/JP8 power, fallback BOM, DMM checks and the
  PDI-first / JTAG-second test order).
