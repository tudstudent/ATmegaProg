# Target evaluation ICs — full ATmegaProg protocol coverage

**Purpose:** bench bill of materials (BOM) of target ICs needed to evaluate
every ATmegaProg protocol engine on real silicon.

**Status:** planning reference only — **not an order request now**. The
additional chips are small and cheap; add them to a later bulk/group order.
No ATmegaProg target validation is claimed or implied yet. Bench plans and
status for the held parts: [`TARGET_TEST_PLAN.md`](TARGET_TEST_PLAN.md),
[`PROGRAMMER_QUALIFICATION_CHECKLIST.md`](PROGRAMMER_QUALIFICATION_CHECKLIST.md).

## Already available / held

| Part | Supply | Covers | Notes |
|---|---|---|---|
| **ATmega64A** (TQFP/MLF-64) | 5 V | ISP, HVPP, classic AVR JTAG (programming, boundary scan, OCD) | Spare held; needs passive adapters for HVPP/JTAG. |
| **Barion XM64 / ATxmega128A3U** | 3.3 V | PDI, XMEGA JTAG | Confirm `JTAGEN` programmed and `MCUCR.JTAGD` clear (factory default) before JTAG. |

- **XM64 PDI_DATA caveat:** ATmegaProg-to-XM64 PDI DATA needs a non-TXS
  half-duplex shifter (BSS138/2N7002 pass-MOSFET + pull-ups) because TXS0108E
  internal pull-ups corrupt PDI_DATA. mkII direct PDI was verified working on
  XM64; that is mkII bench evidence, not ATmegaProg validation.

## Minimum additional ICs (future shopping list — 3 chips)

| # | Part | Package / adapter | Covers | Notes |
|---|---|---|---|---|
| 1 | **ATtiny85** | Prefer DIP-8 (e.g. `ATtiny85-20PU`); SOIC-8 + breakout acceptable | HVSP (bare default 8-pin profile 12), debugWIRE; also ISP | debugWIRE needs DWEN fuse programmed and lock bits clear (have a recovery plan). Listed in the debugWIRE 54-row table and HVSP profile 12. |
| 2 | **ATtiny102** or **ATtiny104** | SOIC-8/breakout (102) or SOIC-14/breakout (104) | TPI (default bit-bang) | TPI tinyAVR list: ATtiny4/5/9/10/20/40/102/104. Prefer 102/104 over SOT-23 ATtiny4/5/9/10 for wiring. Confirm exact package/adapter availability when ordering. |
| 3 | **One UPDI part:** ATtiny1616 (recommended), or ATtiny412 / ATmega4809 / AVR128DA48 | Breakout/adapter; confirm exact package when ordering | UPDI | Prefer a 5 V-capable part to avoid level shifting. Other UPDI parts cover different NVM versions/families if deeper table coverage is wanted later. |

## Coverage after those 3 chips

Every ATmegaProg protocol engine then has at least one real target:

| Protocol engine | Target |
|---|---|
| ISP | ATmega64A |
| HVPP | ATmega64A |
| Classic AVR JTAG (programming, boundary scan, OCD) | ATmega64A |
| PDI | XM64 (ATxmega128A3U) |
| XMEGA JTAG | XM64 (ATxmega128A3U) |
| HVSP | ATtiny85 |
| debugWIRE | ATtiny85 |
| TPI | ATtiny102/104 |
| UPDI | the one UPDI part chosen (e.g. ATtiny1616) |

Engine/table details: [`docs/supported-ics.md`](docs/supported-ics.md).

## Optional extras (not needed for protocol coverage)

- **ATtiny84** — HVSP 14-pin profile 13 (also debugWIRE).
- **ATtiny15L** — HVSP 16-pulse SCI mode.
- **Extra UPDI family parts** — ATmega4809 (megaAVR-0) and AVR128DA48 (AVR-Dx) to exercise UPDI table / NVM-version variants.
- **XM64 PDI_DATA shifter parts** — BSS138/2N7002 pass-MOSFET(s) + 10 kΩ resistors (or stock them afterward). **TXS0108E is not applicable to PDI** (do not use on PDI_DATA; use BSS138/2N7002 for DATA; a 74LVC/3.3 V buffer or resistor divider serves PDI_CLK).
- **External HV-UPDI protection adapter** — R_HV / R_DATA / 5.1 V clamp / pull-up (not an IC), only if testing 12 V HV-UPDI later.

## Safety and usage notes

- All parts are **spare/sacrificial**: test writes, fuses and lock bits may change.
- **External target VDD only**; the Mega never sources target VCC.
- **debugWIRE:** requires the DWEN fuse programmed and lock bits clear — decide the recovery plan first.
- **ATtiny85/84:** classic AVR, supply at 5 V (ATtiny85 family 1.8–5.5 V for V-grade; 2.7–5.5 V for 20 MHz parts such as ATtiny85-20PU). **ATtiny102/104:** TPI supply per exact datasheet.
- **UPDI:** external pull-up on DATA; use level-safe wiring if the part is powered at 3.3 V.
- No hardware validation is implied yet.
