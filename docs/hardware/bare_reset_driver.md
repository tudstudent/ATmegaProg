# Bare fixture RESET driver (`bare_mega2560` frontend)

Standalone reference schematic for the generic bare fixed-signal HVPP/HVSP RESET circuit driven
by Mega 2560 **D39** (12 V high-side enable) and **D40** (RESET-low sink enable).
The circuit is an **all-MOSFET** design with modern parts: P-channel high-side
switch **Q1 IRF9540N** (or IRF4905 alternative), logic-level N-channel gate
driver **Q2 IRLZ44N**, and logic-level N-channel low-side sink **Q3 IRLZ44N**.
All three switching devices are MOSFETs (no bipolar devices or base-drive
resistors). This schematic belongs to the ATmegaProg fork's
bare Mega 2560 fixture and is independent of any other rig/project schematics.

![Bare fixed-signal HVPP/HVSP fixture RESET driver schematic](bare_reset_driver.svg)

Raster/PDF copies: [`bare_reset_driver.png`](bare_reset_driver.png),
[`bare_reset_driver.pdf`](bare_reset_driver.pdf).
Per-protocol wiring schematics for every protocol are indexed in
[`schematics/README.md`](schematics/README.md).

## Why this circuit

HVPP normal entry (classic HVPP parts; see e.g. DS8160 §31.6.1 and equivalent
datasheets) requires the target RESET pin to be **held at 0 V while XTAL1 is
pulsed at least 6 times**, and then raised to **12 V**. For any HVPP-capable
AVR whose `RSTDISBL` fuse disables RESET or whose clock fuses select External
Crystal/RC (qualified XTAL1 pulses unavailable), the generic alternate-entry
sequence applies VCC and +12 V RESET together through the same driver; see
`bare_all_protocols_wiring.md` §1.1. HVSP entry uses the same reset driver
output raised to 12 V after the SCI synchronization pulses. A high-side switch
alone can only apply 12 V or release RESET to the 5 V pull-up; it cannot
pull RESET low. This design uses:

- **Q1 (IRF9540N, P-channel MOSFET; alternative IRF4905)**: high-side switch
  from the external +12 V reset-driver supply through R4 100 Ω to
  `HVPP_Reset`. Its source is at +12 V and its gate is pulled up to +12 V by
  R2 10 kΩ (gate-source VGS = 0 V = off when Q2 is off).
- **Q2 (IRLZ44N, logic-level N-channel MOSFET)**: gate driven from Mega D39
  with R1 10 kΩ gate pulldown; source at GND; drain pulls Q1's gate low
  through the optional R3 100 Ω gate series resistor when D39 is high.
- **Q3 (IRLZ44N, logic-level N-channel MOSFET)**: gate driven from Mega D40
  through R7 1 kΩ with R8 10 kΩ gate pulldown; source at GND; drain sinks
  `HVPP_Reset` through R6 330 Ω 0.5 W (overlap-current limiter).

The firmware in `src/frontends/frontend_bare.h` drives D39 and D40
non-overlapping with a 2 µs dead time:

| State | D39 (12 V enable) | D40 (sink enable) | Q2 (IRLZ44N) | Q1 (IRF9540N) | Q3 (IRLZ44N) | Target RESET |
|---|---|---|---|---|---|---|
| Idle / safe (after `frontendInit`) | 0 | 1 | off (R1) | off (R2, VGS = 0 V) | on (VGS ≈ 4.55 V) | low (≈ 0.16 V) |
| HVPP entry (`frontendHvOn`, after dead time) | 0 → **1** | **0** → 0 | on (5 V gate) | on (VGS ≈ −11.9 V) | off (R8) | 12 V through R4 (≈ 11.8–11.9 V) |
| HVPP exit (`frontendHvOff`, after dead time) | **0** | 0 → **1** | off (R1) | off (R2, VGS = 0 V) | on (VGS ≈ 4.55 V) | low again (≈ 0.16 V) |
| Mega in reset / D39, D40 Hi-Z | Hi-Z | Hi-Z | off (R1) | off (R2, VGS = 0 V) | off (R8) | pulled to target VDD by R5 |

Firmware order:

1. `frontendResetLow(true)`: D40 = 1 (sink ON), D39 = 0.
2. `frontendHvOn()`: D40 = 0 (sink OFF) → 2 µs dead time → D39 = 1 (12 V ON).
3. `frontendHvOff()`: D39 = 0 (12 V OFF) → 2 µs dead time → D40 = 1 (sink ON).

## Bill of materials

| Ref | Value / part | Notes |
|---|---|---|
| Q1 | IRF9540N (P-channel MOSFET, TO-220) | High-side 12 V switch; alternative **IRF4905** (P-channel MOSFET, TO-220) is also suitable. VDS ≥ 55 V > 12 V, VGS ±20 V, low RDS(on); source → +12 V, drain → R4. |
| Q2 | IRLZ44N (logic-level N-channel MOSFET, TO-220) | High-side gate driver: D39 gate (R1 pulldown), source → GND, drain → R3/Q1 gate. Logic-level gate drive at 5 V; VDS 55 V > 12 V. |
| Q3 | IRLZ44N (logic-level N-channel MOSFET, TO-220) | Low-side RESET sink: D40 gate through R7/R8 divider, source → GND, drain → R6 → `HVPP_Reset`. Logic-level gate drive (≈ 4.55 V); VDS 55 V > 12 V, RDS(on) low. |
| R1 | 10 kΩ | Q2 gate pull-down to GND (keeps Q2/Q1 off when D39 is Hi-Z) |
| R2 | 10 kΩ | Q1 gate-source pull-up to +12 V (keeps Q1 off when Q2 is off) |
| R3 | 100 Ω (optional) | Q1 gate series resistor between Q2 drain and Q1 gate; with R2 sets Q1 VGS ≈ −11.9 V when Q2 is on |
| R4 | 100 Ω | 12 V series resistor from Q1 drain to `HVPP_Reset` |
| R5 | 10 kΩ | `HVPP_Reset` pull-up to external target +5 V VDD |
| R6 | 330 Ω, **0.5 W** | Q3 drain series resistor; limits overlap fault current — **do not short** |
| R7 | 1 kΩ | D40 → Q3 gate |
| R8 | 10 kΩ | Q3 gate pull-down to GND (keeps Q3 off when D40 is Hi-Z) |

R3 is optional; if omitted, Q1 gate is pulled low directly by Q2's drain
(VGS is then slightly more negative, still well within Q1's ±20 V rating).
The equations below assume R3 = 100 Ω is fitted.

## Connections (netlist)

| Net | Connections |
|---|---|
| `+12V` (external +12 V reset-driver supply) | Q1 S, R2 top |
| `+5V` (external target VDD supply, 5.00 V) | R5 top, target VCC/AVCC |
| `GND` (common ground) | Q2 S, Q3 S, R1 bottom, R8 bottom, target GND, Mega 2560 GND, external supply common ground |
| `D39` (Mega 2560 D39 / PG2) | Q2 G, R1 top |
| `D40` (Mega 2560 D40 / PG1) | R7 left |
| `Q1_G` | Q1 G, R2 bottom, R3 right |
| `Q2_D` | Q2 D, R3 left |
| `Q1_D` | Q1 D, R4 left |
| `HVPP_Reset` | R4 right, R5 bottom, R6 top, selected target RESET pin (e.g. ATmega64A pin 20; HVSP target RESET via selector jumper only) |
| `Q3_D` | Q3 D, R6 bottom |
| `Q3_G` | Q3 G, R7 right, R8 top |

### TO-220 pinout caution

All three MOSFETs are TO-220 parts. **Verify the exact part/manufacturer
datasheet before wiring.** A common TO-220 power-MOSFET pinout is
1 = Gate, 2 = Drain, 3 = Source with the metal tab internally connected to
the Drain (pin 2), but pinouts can vary by part/package variant and a
seller's clone. Confirm with the datasheet and a DMM diode/continuity check
before applying power. If a tab/heatsink is grounded, use an insulating pad
and shoulder washer because the tab is normally the Drain (12 V switching
node on Q1, drain nodes on Q2/Q3), never ground it directly.

If your fixture already has the equivalent D39 high-side stage
(Q1/Q2/R1–R4), only Q3, R6, R7, R8 and R5 are needed for the low-side sink.

## Electrical notes

- **RESET driven low (D39 = 0, D40 = 1):**
  - Q2 gate is low through R1 → Q2 off. R2 pulls Q1 gate to +12 V, so
    VGS(Q1) = 0 V → Q1 off and no 12 V reaches `HVPP_Reset`. Q1's body diode
    (anode drain/HVPP_Reset side, cathode source/+12 V) is reverse-biased.
  - Q3 gate is driven from D40 = 5 V through the R7/R8 divider:
    VGS(Q3) ≈ 5 V × 10 kΩ / (1 kΩ + 10 kΩ) = **4.55 V**. The IRLZ44N is a
    logic-level MOSFET fully enhanced at 4.5–5 V gate drive; its RDS(on) is
    low (datasheet low-milliohm/tens-of-milliohm class), so the drain-source
    drop at the small sink current is negligible.
  - With R5 = 10 kΩ to target +5 V VDD and R6 = 330 Ω, the sink current is
    ≈ 5 V / (10 kΩ + 330 Ω) ≈ 0.48 mA; the `HVPP_Reset` node sits at
    ≈ 0.48 mA × 330 Ω ≈ **0.16 V** plus negligible Q3 VDS drop. This is well
    below VIL (0.3 × VDD = 1.5 V). Q3's body diode (anode GND/source, cathode
    drain) is reverse-biased.
- **12 V applied (D39 = 1, D40 = 0):**
  - Q3 gate is low through R8 → Q3 off.
  - Q2 gate is driven by D39 = 5 V (R1 pulldown) → Q2 on with
    VGS(Q2) ≈ 5 V; its drain pulls Q1 gate down through R3.
  - R2 10 kΩ from +12 V and R3 100 Ω + Q2 RDS(on) to GND form a divider:
    VG(Q1) ≈ 12 V × 100 Ω / (10 kΩ + 100 Ω) ≈ 0.12 V, so
    **VGS(Q1) = VG − 12 V ≈ −11.9 V**. This is safely within the
    IRF9540N/IRF4905 ±20 V gate-source rating and fully turns Q1 on. With R3
    omitted, VGS(Q1) is approximately −12 V (still within ±20 V).
  - Q1 RDS(on) is low; with the target RESET pin load and R5 = 10 kΩ, the
    load current is ≈ (12 V − 5 V)/10 kΩ ≈ 0.7 mA. R4 100 Ω drops only
    ≈ 0.07 V, so `HVPP_Reset` is ≈ **11.8–11.9 V**. R5 back-feeds ≈ 0.7 mA
    into the target +5 V VDD rail; this is the standard 10 kΩ HVPP pull-up
    arrangement and is negligible for the external target VDD supply with
    the target connected (the target VDD supply must be present before HVPP
    entry). Q1's body diode is reverse-biased during normal operation.
- **Overlap fault tolerance (D39 = D40 = 1, never generated by firmware):**
  - Q1 and Q3 would both be on, with the fault current limited by
    R4 + R6 = 100 Ω + 330 Ω = 430 Ω to ≈ (12 V − 0.2 V)/430 Ω ≈ **27 mA**.
  - R6 dissipation ≈ (27 mA)² × 330 Ω ≈ **0.25 W** → use a **0.5 W** part
    (or larger) for margin. R4 dissipation ≈ (27 mA)² × 100 Ω ≈ 0.075 W
    (1/4 W part is fine).
  - Q1 and Q3 both have VDS ratings ≥ 55 V (IRF9540N ≥ 100 V, IRF4905 55 V,
    IRLZ44N 55 V), well above 12 V; their body diodes remain reverse-biased
    (Q1 anode drain → cathode source; Q3 anode source/GND → cathode drain).
  - During an overlap, R6 drops most of the 12 V (HVPP_Reset sits at ≈ 8.9 V
    rather than 0 V or 12 V), so this is a fault-tolerance provision, not a
    valid reset state. The 2 µs firmware dead-time ordering prevents overlap.
    R6 is required — do not short it.
- **Hi-Z safety:** when the Mega is in reset or D39/D40 are inputs, R1 pulls
  Q2 gate low (Q2 off), R2 pulls Q1 gate to +12 V (Q1 off), R8 pulls Q3 gate
  low (Q3 off), and R5 pulls `HVPP_Reset` to target VDD. No unintended HV or
  reset hold occurs.
- **No 12 V to Mega or 3.3 V logic:** D39 drives only Q2's insulated gate;
  D40 drives only Q3's insulated gate through R7 (≈ 4.55 V divider); Q1's
  gate is controlled via Q2's drain/R3. The 12 V rail is confined to Q1
  source/drain, R2/R4, `HVPP_Reset`, R6, and Q3 drain. **12 V never reaches
  the Mega 2560 pins or 3.3 V logic.** Never connect the +12 V supply to a
  Mega GPIO or directly to a target pin. Verify the exact IRLZ44N gate-drive
  limits in its datasheet; 5 V/4.55 V drive is the intended logic-level
  operating point.

## Bring-up checks (after wiring, before connecting a target)

1. Unpowered resistance/continuity checks: R1/R2/R5/R8 ≈ 10 kΩ, R3/R4 ≈ 100 Ω,
   R6 ≈ 330 Ω, R7 ≈ 1 kΩ; no drain-source or gate-source short on Q1/Q2/Q3;
   verify the TO-220 pinout of the actual parts against their datasheets.
2. With the external +12 V reset-driver supply and external target VDD +5 V
   supplied and Mega idle: D39 ≈ 0 V, D40 ≈ 5 V, `HVPP_Reset` ≈ 0.16 V
   (≤ 0.2 V); Q1 is off (no 12 V on RESET) and Q3 is on.
3. Trigger HVPP entry (`avrdude -c stk500pp -p <part> ...`, e.g. `-p m64a`, on the spare target
   only; target VDD present first): D40 falls to 0 V, then D39 rises to 5 V;
   `HVPP_Reset` rises to ≈ 11.8–11.9 V. Q2 gate ≈ 5 V when on; Q1 gate
   ≈ 0.1 V when on (VGS ≈ −11.9 V); Q3 gate ≈ 0 V when off. On leave: D39
   falls to 0 V, then D40 rises to 5 V; never both high together.
4. Verify on a scope if available (2 µs dead time is short; check no overlap
   and that 12 V appears only on the RESET net / Q1 drain path). Never
   connect the original chip; use a spare target only.
