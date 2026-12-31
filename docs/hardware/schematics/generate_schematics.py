#!/usr/bin/env python3
"""Generate per-protocol wiring schematics (SVG source + PNG/PDF renders).

The SVG files are the editable vector sources; PNG and PDF are rendered with
headless Chrome/Chromium located via the CHROME environment variable, PATH, or
common install paths. If rendering is requested (the default) and no browser is
found or a render fails, the script prints a clear error and exits nonzero.
All diagrams are passive wiring / level-safety references for the ATmegaProg
Mega 2560 shield and bare direct-wire frontends.
Run from this directory:
    python generate_schematics.py               # write SVG + render PNG/PDF
    python generate_schematics.py --no-render   # write SVG only, exit 0
    CHROME=/path/to/chrome python generate_schematics.py
"""
from __future__ import annotations

import html
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

W, H = 1600, 1180
FONT = "Arial,Helvetica,sans-serif"

class Svg:
    def __init__(self, title: str, subtitle: str):
        self.parts = []
        self.parts.append(
            f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">'
        )
        self.parts.append(
            "<style>text{font-family:Arial,Helvetica,sans-serif}</style>"
        )
        self.rect(0, 0, W, H, "#ffffff")
        self.rect(14, 14, W - 28, H - 28, "none", "#333333", 2, rx=10)
        self.text(36, 52, title, 22, weight="bold")
        self.text(36, 78, subtitle, 13.5, fill="#555555")
        self.line(36, 94, W - 36, 94, "#999999", 1)

    def text(self, x, y, s, size=13, fill="#111111", weight="normal",
             anchor="start"):
        self.parts.append(
            f'<text x="{x}" y="{y}" font-size="{size}" font-weight="{weight}" '
            f'text-anchor="{anchor}" fill="{fill}">{html.escape(str(s))}</text>'
        )

    def rect(self, x, y, w, h, fill="#ffffff", stroke="#335", sw=1.6, rx=6,
             dash=None):
        d = f' stroke-dasharray="{dash}"' if dash else ""
        self.parts.append(
            f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{rx}" '
            f'fill="{fill}" stroke="{stroke}" stroke-width="{sw}"{d}/>'
        )

    def line(self, x1, y1, x2, y2, stroke="#111111", sw=2.0):
        self.parts.append(
            f'<line x1="{x1}" y1="{y1}" x2="{x2}" y2="{y2}" stroke="{stroke}" '
            f'stroke-width="{sw}" stroke-linecap="round"/>'
        )

    def circle(self, cx, cy, r, fill="#ffffff", stroke="#111111", sw=1.6):
        self.parts.append(
            f'<circle cx="{cx}" cy="{cy}" r="{r}" fill="{fill}" '
            f'stroke="{stroke}" stroke-width="{sw}"/>'
        )

    def poly(self, pts, stroke="#111111", sw=2.0, fill="none"):
        p = " ".join(f"{x},{y}" for x, y in pts)
        self.parts.append(
            f'<polyline points="{p}" fill="{fill}" stroke="{stroke}" '
            f'stroke-width="{sw}" stroke-linejoin="round" stroke-linecap="round"/>'
        )

    def save(self, path: Path):
        self.parts.append("</svg>")
        # Always LF line endings so generated SVGs are byte-reproducible
        # across Windows/Linux checkouts and clean for `git diff --check`.
        path.write_text("\n".join(self.parts) + "\n", encoding="utf-8",
                        newline="\n")


def connector(svg: Svg, x, y, w, title, columns, rows, col_fracs=None):
    """Draw a labeled connector/header table with colored header and rows."""
    title_h, head_h, row_h, pad = 36, 26, 27, 8
    h = title_h + head_h + len(rows) * row_h + pad
    svg.rect(x, y, w, h, "#f7f9ff", "#334466", 2.1)
    svg.rect(x, y, w, title_h, "#dfe7fa", "#334466", 2.1)
    svg.text(x + 12, y + 24, title, 15, weight="bold")
    ncol = len(columns)
    if col_fracs is None:
        col_fracs = [1.0 / ncol] * ncol
    widths = [w * f for f in col_fracs]
    xs = [x]
    for cw in widths[:-1]:
        xs.append(xs[-1] + cw)
    hy = y + title_h
    svg.rect(x + 1, hy, w - 2, head_h, "#eef2fc", "#334466", 1)
    for i, col in enumerate(columns):
        svg.text(xs[i] + 8, hy + 18, col, 12.5, weight="bold", fill="#223355")
        if i:
            svg.line(xs[i], hy, xs[i], y + h - 1, "#b6c2dd", 1)
    ry = hy + head_h
    for r, row in enumerate(rows):
        if r % 2:
            svg.rect(x + 1, ry, w - 2, row_h, "#fbfcff", "none", 0)
        for i, val in enumerate(row):
            cw = widths[i] - 14
            size = 12.2
            if len(val) * 6.1 > cw:
                size = max(9.2, cw / max(1.0, len(val) * 0.57))
            svg.text(xs[i] + 8, ry + 19, val, size)
        svg.line(x + 1, ry + row_h, x + w - 1, ry + row_h, "#d6def0", 1)
        ry += row_h
    return h


def net_tag(svg: Svg, x, y, label, color="#1d4e89"):
    w = max(58, 8 * len(label) + 18)
    svg.rect(x, y - 15, w, 22, "#eef5ff", color, 1.3, rx=4)
    svg.text(x + 8, y + 1, label, 11.5, fill=color, weight="bold")
    return w


def resistor(svg: Svg, x, y1, y2, label, color="#8a3b12"):
    """Vertical zigzag resistor between y1 (top) and y2 (bottom)."""
    mid = (y1 + y2) // 2
    h = 70
    top = mid - h // 2
    bot = mid + h // 2
    svg.line(x, y1, x, top, "#111111", 2)
    pts = [(x, top)]
    n = 6
    for i in range(n):
        yy = top + (i + 0.5) * h / n
        xx = x + (9 if i % 2 == 0 else -9)
        pts.append((xx, yy))
    pts.append((x, bot))
    svg.poly(pts, color, 2.2)
    svg.line(x, bot, x, y2, "#111111", 2)
    svg.text(x + 16, mid - 2, label, 11.5, fill=color)
    svg.text(x + 16, mid + 14, "1/4 W", 10.5, fill="#555555")


def hres(svg: Svg, x1, x2, y, label, color="#8a3b12"):
    """Horizontal zigzag resistor between x1 (left) and x2 (right)."""
    mid = (x1 + x2) // 2
    w = 70
    left = mid - w // 2
    right = mid + w // 2
    svg.line(x1, y, left, y, "#111111", 2)
    pts = [(left, y)]
    n = 6
    for i in range(n):
        xx = left + (i + 0.5) * w / n
        yy = y + (8 if i % 2 == 0 else -8)
        pts.append((xx, yy))
    pts.append((right, y))
    svg.poly(pts, color, 2.2)
    svg.line(right, y, x2, y, "#111111", 2)
    svg.text(mid, y - 20, label, 11.5, fill=color, anchor="middle")


def cap(svg: Svg, x, y1, y2, label):
    mid = (y1 + y2) // 2
    svg.line(x, y1, x, mid - 8, "#111111", 2)
    svg.line(x - 15, mid - 8, x + 15, mid - 8, "#111111", 3)
    svg.line(x - 15, mid + 8, x + 15, mid + 8, "#111111", 3)
    svg.line(x, mid + 8, x, y2, "#111111", 2)
    svg.text(x + 22, mid + 4, label, 11.5, fill="#2b4a2b")


def ground(svg: Svg, x, y, label="GND"):
    svg.line(x, y, x, y + 18, "#111111", 2)
    svg.line(x - 16, y + 18, x + 16, y + 18, "#111111", 2.4)
    svg.line(x - 10, y + 25, x + 10, y + 25, "#111111", 2.2)
    svg.line(x - 4, y + 32, x + 4, y + 32, "#111111", 2)
    svg.text(x + 22, y + 26, label, 11.5)


def supply(svg: Svg, x, y, w, h, voltage, note):
    max_chars = max(30, int((w - 24) / 5.6))
    lines, cur = [], ""
    for word in note.split():
        if cur and len(cur) + 1 + len(word) > max_chars:
            lines.append(cur)
            cur = word
        else:
            cur = (cur + " " + word).strip()
    if cur:
        lines.append(cur)
    need = 54 + len(lines) * 14 + 22
    if h < need:
        h = need
    svg.rect(x, y, w, h, "#fff8ec", "#8a5a00", 2.0)
    svg.text(x + 12, y + 21, f"EXTERNAL SUPPLY  {voltage}", 14,
             weight="bold", fill="#7a4d00")
    for i, line in enumerate(lines):
        svg.text(x + 12, y + 39 + i * 14, line, 10.9, fill="#5a3d00")
    svg.circle(x + 24, y + h - 15, 5.5, "#ffffff", "#8a5a00", 1.8)
    svg.text(x + 36, y + h - 10, "VDD / VCC", 11.2, weight="bold")
    svg.circle(x + 156, y + h - 15, 5.5, "#ffffff", "#8a5a00", 1.8)
    svg.text(x + 168, y + h - 10, "GND (common)", 11.2)


def block(svg: Svg, x, y, w, title, lines, fill="#f2f7f2", stroke="#2e5a2e",
          line_h=19, title_fill="#1d3d1d", line_fill="#1b2a1b"):
    h = 34 + len(lines) * line_h + 8
    svg.rect(x, y, w, h, fill, stroke, 2.0)
    svg.text(x + 12, y + 23, title, 13.5, weight="bold", fill=title_fill)
    for i, line in enumerate(lines):
        svg.text(x + 12, y + 44 + i * line_h, line, 11.3, fill=line_fill)
    return h


def notes_box(svg: Svg, x, y, w, h, title, bullets):
    svg.rect(x, y, w, h, "#fffdf5", "#8a7a33", 1.8)
    svg.text(x + 14, y + 26, title, 14, weight="bold", fill="#5d5210")
    yy = y + 48
    for b in bullets:
        lines = [b]
        # simple manual wrapping at ~150 chars for full-width note box
        if len(b) > 155:
            words = b.split()
            lines, cur = [], ""
            for word in words:
                if len(cur) + len(word) + 1 > 150:
                    lines.append(cur)
                    cur = word
                else:
                    cur = (cur + " " + word).strip()
            if cur:
                lines.append(cur)
        for j, line in enumerate(lines):
            if j == 0:
                svg.text(x + 18, yy, "\u2022", 12, weight="bold")
            svg.text(x + 34, yy, line, 11.6, fill="#3b3412")
            yy += 18
        yy += 4


def finish(name: str, svg: Svg, title: str, bullets):
    # consistent footer/notes area (panels occupy y=140..760)
    notes_box(svg, 40, 815, W - 80, 300, "WIRING NOTES / SAFETY", bullets)
    svg.text(40, H - 34, f"ATmegaProg fork \u00b7 docs/hardware/schematics/{name}.svg",
             10.5, fill="#666666")
    svg.text(W - 40, H - 34, "Reference only; verify against bring-up checklist before power-on",
             10.5, fill="#666666", anchor="end")
    out = Path(__file__).resolve().parent
    svg.save(out / f"{name}.svg")


def find_chrome():
    """Locate a Chrome/Chromium/Edge executable for headless rendering."""
    candidates = []
    for var in ("CHROME", "CHROME_PATH", "BROWSER"):
        value = os.environ.get(var)
        if value:
            candidates.append(Path(value))
    for exe in ("chrome", "google-chrome", "google-chrome-stable",
                "chromium", "chromium-browser", "chrome.exe",
                "msedge", "msedge.exe"):
        found = shutil.which(exe)
        if found:
            candidates.append(Path(found))
    if os.name == "nt":
        roots = [os.environ.get("PROGRAMFILES"),
                 os.environ.get("PROGRAMFILES(X86)"),
                 os.environ.get("LOCALAPPDATA")]
        rels = (Path("Google") / "Chrome" / "Application" / "chrome.exe",
                Path("Chromium") / "Application" / "chrome.exe",
                Path("Microsoft") / "Edge" / "Application" / "msedge.exe")
        for root in roots:
            if root:
                for rel in rels:
                    candidates.append(Path(root) / rel)
    else:
        candidates.extend([
            Path("/usr/bin/google-chrome"),
            Path("/usr/bin/google-chrome-stable"),
            Path("/usr/bin/chromium"),
            Path("/usr/bin/chromium-browser"),
            Path("/snap/bin/chromium"),
            Path("/Applications/Google Chrome.app/Contents/MacOS/Google Chrome"),
            Path("/Applications/Chromium.app/Contents/MacOS/Chromium"),
        ])
    seen = set()
    for cand in candidates:
        key = str(cand)
        if key in seen:
            continue
        seen.add(key)
        if cand.is_file():
            return cand
    return None


def render(name: str, chrome: Path):
    svg = Path(__file__).resolve().parent / f"{name}.svg"
    png = svg.with_suffix(".png")
    pdf = svg.with_suffix(".pdf")
    if chrome is None or not Path(chrome).is_file():
        raise RuntimeError("Chrome/Chromium executable not found "
                           "(set CHROME, add it to PATH, or use --no-render)")
    svg_text = svg.read_text(encoding="utf-8")
    html_txt = (
        "<!doctype html><html><head><meta charset='utf-8'>"
        f"<style>@page{{size:{W}px {H}px;margin:0}}html,body{{margin:0;padding:0;"
        f"background:#fff}}svg{{display:block;width:{W}px;height:{H}px}}</style>"
        f"</head><body>{svg_text}</body></html>"
    )
    with tempfile.TemporaryDirectory() as td:
        html_path = Path(td) / "page.html"
        html_path.write_text(html_txt, encoding="utf-8")
        url = html_path.as_uri()
        for old in (png, pdf):
            if old.exists():
                old.unlink()
        try:
            subprocess.run(
                [str(chrome), "--headless=new", "--disable-gpu",
                 "--hide-scrollbars", "--no-sandbox", f"--screenshot={png}",
                 f"--window-size={W},{H}", url],
                check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                text=True,
            )
            subprocess.run(
                [str(chrome), "--headless=new", "--disable-gpu",
                 "--no-pdf-header-footer", "--no-sandbox",
                 f"--print-to-pdf={pdf}", url],
                check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                text=True,
            )
        except (OSError, subprocess.CalledProcessError) as exc:
            detail = getattr(exc, "stderr", "") or str(exc)
            raise RuntimeError(f"headless render failed for {name}: {detail.strip()}") from exc
    for out in (png, pdf):
        if not out.is_file() or out.stat().st_size == 0:
            raise RuntimeError(f"headless render produced no/empty file output: {out}")
    return True


def draw_isp():
    svg = Svg("ISP wiring \u2014 STK500v2 / AVR ISP",
              "Bare Mega 2560 direct header D50-D53 + external target VDD, or shield IDC06 6-pin header")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 ISP CONNECTIONS", ["Mega pin", "Signal / net", "Shield equivalent"], [
        ("D50 (PB3)", "ISP_MISO", "IDC06 pin 1 MISO (logical 43, via R16)"),
        ("D51 (PB2)", "ISP_MOSI", "IDC06 pin 4 MOSI (logical 42, via R15)"),
        ("D52 (PB1)", "ISP_SCK", "IDC06 pin 3 SCK (logical 41, via R14)"),
        ("D53 (PB0)", "ISP_RESET (bare direct)", "shield: IDC06 pin 5 RSTH via 4053 U2 Z1 from PB4/D10 (logical 44)"),
        ("\u2014", "VDD_5V (external target)", "shield IDC06 pin 2 VTG from J10 +3V3/+5V selector"),
        ("GND", "GND (common)", "IDC06 pin 6 GND"),
    ], [0.25, 0.38, 0.37])
    connector(svg, 1035, 140, 520, "TARGET \u2014 6-PIN ISP / AVR TARGET", ["Target signal", "Net / connect", "Notes"], [
        ("MISO / PDO", "ISP_MISO", "target MISO"),
        ("MOSI / PDI", "ISP_MOSI", "target MOSI"),
        ("SCK / SCLK", "ISP_SCK", "target SCK"),
        ("RESET", "ISP_RESET", "10 k\u03a9 pull-up to VDD"),
        ("VCC / AVCC", "VDD_5V", "external 5.00 V (bare)"),
        ("GND", "GND", "common ground"),
    ], [0.29, 0.29, 0.42])
    # middle circuit
    block(svg, 610, 150, 380, "6-PIN AVR ISP HEADER (IDC06 style)", [
        "1  MISO        2  VCC (target VDD)",
        "3  SCK         4  MOSI",
        "5  RESET       6  GND",
        "Bare: wire D50-D53 + external VDD/GND",
        "Shield: built-in IDC06 connector (same pins)",
    ])
    resistor(svg, 760, 370, 540, "10 k\u03a9 pull-up")
    svg.line(700, 370, 760, 370, "#111111", 2)
    net_tag(svg, 620, 370, "ISP_RESET")
    svg.line(700, 540, 760, 540, "#111111", 2)
    net_tag(svg, 620, 540, "VDD_5V")
    cap(svg, 940, 370, 540, "100 nF")
    svg.line(880, 370, 940, 370, "#111111", 2)
    net_tag(svg, 800, 370, "VDD_5V")
    svg.line(880, 540, 940, 540, "#111111", 2)
    net_tag(svg, 800, 540, "GND")
    ground(svg, 940, 540)
    supply(svg, 610, 610, 380, 100, "+5.0 V", "Bare: external target VDD supply. Shield: switched 5 V VCC.")
    finish("isp_wiring", svg, "ISP", [
        "Bare: connect D50-D53 directly to the target 6-pin ISP header plus external target VDD (+5.00 V) and common ground; the Mega never drives target VCC.",
        "Shield: the stock IDC06 6-pin connector carries MISO/SCK/MOSI from PB3/PB1/PB2 (D50/D52/D51); reset pin 5 (RSTH) comes from PB4/D10 (logical 44) through 4053 U2 Z1 (RST), not from D53. Pin 2 VTG is selected on J10 between +3V3 and +5V.",
        "Optional 33-100 \u03a9 series resistors on SCK/MOSI/MISO and a 100 nF decoupling capacitor at the target improve signal integrity; keep leads short.",
        "ISP is 5 V logic on the bare direct header. For lower-voltage targets use a level-safe adapter; never connect target VCC to a Mega GPIO.",
        "Full pinout and ATmega644 example: docs/hardware/bare_all_protocols_wiring.md \u00a72. Safety/stop rules: docs/hardware/bringup_checklist.md.",
    ])


def draw_tpi():
    svg = Svg("TPI wiring \u2014 reduced-core tinyAVR via XPROG",
              "Bare XPROG header D41/D42/D43 + external target VDD, or shield XPROG adapter logical pins 2/3/4/40")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 TPI / XPROG CONNECTIONS", ["Mega pin", "Signal / net", "Shield equivalent"], [
        ("D41 (PG0, logical 21)", "TPI_CLK", "XPROG adapter pin 2"),
        ("D42 (PL7, logical 22)", "TPI_DATA", "XPROG adapter pin 3"),
        ("D43 (PL6, logical 23)", "TPI_RESET", "XPROG adapter pin 4"),
        ("\u2014", "VDD_TPI (external)", "XPROG adapter pin 1 (shield drives 5 V)"),
        ("GND", "GND (common)", "XPROG adapter pin 40"),
    ], [0.29, 0.30, 0.41])
    connector(svg, 1035, 140, 520, "TARGET \u2014 TPI tinyAVR", ["Target pin", "Net / connect", "Notes"], [
        ("TPICLK", "TPI_CLK", "programming clock"),
        ("TPIDATA", "TPI_DATA", "half-duplex data; pull-up 10 k\u03a9"),
        ("RESET", "TPI_RESET", "target RESET"),
        ("VCC / AVCC", "VDD_TPI", "external 1.8-5.5 V (5 V typical)"),
        ("GND", "GND", "common ground"),
    ], [0.25, 0.30, 0.45])
    block(svg, 610, 150, 380, "TPI 6-PIN HEADER (bare direct wiring)", [
        "TPICLK  \u2192  D41  (logical 21, PG0)",
        "TPIDATA \u2192  D42  (logical 22, PL7)",
        "RESET   \u2192  D43  (logical 23, PL6)",
        "VCC     \u2192  external target VDD supply",
        "GND     \u2192  common ground",
    ])
    resistor(svg, 690, 405, 540, "10 k\u03a9 pull-up (optional)")
    svg.line(690, 405, 710, 405, "#111111", 2)
    svg.line(690, 540, 710, 540, "#111111", 2)
    net_tag(svg, 710, 405, "VDD_TPI")
    net_tag(svg, 710, 540, "TPI_DATA")
    supply(svg, 610, 560, 380, 112, "1.8-5.5 V", "Bare: external target VDD. Shield TPI adapter pin 1 drives 5 V.")
    finish("tpi_wiring", svg, "TPI", [
        "Bare: connect D41=TPICLK, D42=TPIDATA, D43=target RESET, external target VDD and common ground; add a 4.7-10 k\u03a9 pull-up from TPIDATA to target VDD.",
        "Shield: wire the XPROG adapter to logical ZIF pins 2 (CLK), 3 (DATA), 4 (RESET), 40 (GND); shield pin 1 provides 5 V for 5 V TPI tinyAVRs.",
        "TPI tinyAVRs accept 1.8-5.5 V. For targets below 5 V use a level-safe adapter because a bare Mega 2560 outputs 5 V logic; never power the target from a Mega GPIO.",
        "TPI default transport is software bit-banged (~333 kbit/s nominal default, 1 us phase delay selectable via XPRG_PARAM_TPI_DELAY_US 0xE4 1..20 us); optional ATmega2560 USART3 sync fast path (XPRG_PARAM_TPI_USART 0xE5=1, baud 50..2000 kHz via XPRG_PARAM_TPI_USART_BAUD_KHZ 0xE6) is shown in tpi_usart_fast_path.svg. Supports ATtiny4/5/9/10/20/40/102/104; see docs/protocol-reference.md.",
        "Target VCC must be present before TPI ENTER; reference docs/hardware/bare_all_protocols_wiring.md \u00a73 and docs/hardware/xprog_adapter.md.",
    ])


def draw_tpi_usart():
    svg = Svg("TPI hardware-USART3 fast path \u2014 optional sync transport (1 MHz default, max 2 MHz)",
              "ATmega2560 USART3 synchronous master: D14/TXD3 and D15/RXD3 via 220 \u03a9 to TPIDATA; XCK3 (TQFP-100 pin 65) to TPICLK; normal RESET/VCC wiring kept")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 USART3 TPI FAST PATH", ["Mega pin", "Signal / net", "Notes"], [
        ("D14 (PJ1, TXD3)", "USART_TXD3", "220 \u03a9 to TPIDATA; shield: shared with OK key SW4"),
        ("D15 (PJ0, RXD3)", "USART_RXD3", "220 \u03a9 to TPIDATA"),
        ("PJ2 (TQFP pin 65)", "USART_XCK3", "NOT on headers; solder wire"),
        ("D43 / shield ZIF4", "TPI_RESET", "target RESET (still used)"),
        ("GND", "GND (common)", "board ground"),
        ("XPROG CLK/DATA", "inputs / high-Z", "D41/D42 unused in this mode"),
        ("VCC", "5 V target VDD", "external; shield pin 1 may drive 5 V"),
    ], [0.29, 0.29, 0.42])
    connector(svg, 1035, 140, 520, "TARGET \u2014 TPI tinyAVR", ["Target pin", "Net / connect", "Notes"], [
        ("TPIDATA", "TPI_DATA_TGT", "single half-duplex data line"),
        ("TPICLK", "TPI_CLK_TGT", "clock input, max 2 MHz"),
        ("RESET", "TPI_RESET", "driven by TPI engine"),
        ("VCC / AVCC", "VDD_TPI", "5 V for NVM programming"),
        ("GND", "GND", "common ground"),
    ], [0.29, 0.29, 0.42])
    net_tag(svg, 610, 290, "USART_TXD3 (D14)")
    svg.line(770, 290, 790, 290, "#111111", 2)
    hres(svg, 790, 890, 290, "220 \u03a9")
    svg.line(890, 290, 950, 290, "#111111", 2)
    net_tag(svg, 610, 390, "USART_RXD3 (D15)")
    svg.line(770, 390, 790, 390, "#111111", 2)
    hres(svg, 790, 890, 390, "220 \u03a9")
    svg.line(890, 390, 950, 390, "#111111", 2)
    svg.line(950, 280, 950, 420, "#111111", 2)
    svg.circle(950, 340, 3.5, "#111111", "#111111", 1)
    net_tag(svg, 755, 340, "TPI_DATA_TGT")
    svg.line(869, 340, 950, 340, "#111111", 2)
    net_tag(svg, 610, 490, "XCK3 (PJ2/TQFP 65)")
    svg.line(790, 490, 1010, 490, "#111111", 2)
    svg.text(900, 478, "\u2192 TPI_CLK_TGT", 11.5, fill="#1d4e89", weight="bold", anchor="middle")
    block(svg, 610, 540, 380, "TPI FAST-PATH NOTES", [
        "D43 (bare) / ZIF pin 4 (shield) still drives",
        "target RESET; shield pin 1 can supply 5 V.",
        "Keep 4.7-10 k\u03a9 TPIDATA pull-up to target VDD.",
        "Add 100 nF decoupling at the target.",
        "For <5 V targets use a level-safe adapter.",
        "Shield D14/PJ1 = KEY_O (OK button to GND):",
        "do not press OK during the fast path.",
    ])
    supply(svg, 610, 705, 380, 86, "+5 V", "External target VDD (TPI NVM needs 5 V); common ground.")
    finish("tpi_usart_fast_path", svg, "TPI USART", [
        "Enable with XPROG SET_PARAM XPRG_PARAM_TPI_USART (0xE5) = 1 before TPI ENTER; default 0 keeps the D41/D42/D43 bit-bang wiring.",
        "Wiring: D14 (TXD3/PJ1) through 220 \u03a9 to TPIDATA, D15 (RXD3/PJ0) through a second 220 \u03a9 to TPIDATA, and XCK3 (PJ2 = ATmega2560 TQFP-100 pin 65) to TPICLK; RESET stays on D43 (bare) / XPROG pin 4 (shield); common GND.",
        "XCK3 is NOT on the Arduino Mega headers: this option requires a solder wire to the ATmega2560 TQFP pin 65 (or an equivalent direct connection to that MCU pad).",
        "The firmware runs USART3 synchronous master at a runtime-selectable baud (XPRG_PARAM_TPI_USART_BAUD_KHZ 0xE6, 50..2000 kHz, default 1000 kHz = 1 MHz), 8 data bits, even parity, 2 stop bits, UCPOL=1. 2000 kHz is the TPI target limit (ATtiny4/5/9/10 DS40002060A Table 17-9).",
        "ENTER keeps the normal VCC/RESET sequencing and generates >= 32 TPICLK cycles with TPIDATA high through USART3; XPROG DATA/CLK pins stay inputs. LEAVE tristates TXD3/RXD3/XCK3 and drives RESET high.",
        "Shield pin sharing: D14/PJ1 is the OK button net KEY_O (SW4 to GND) on the Rev2 schematic, so do not press OK while the fast path drives TXD3; D15/PJ0 is free. Bare D14/D15 are free of keys. Use the default bit-bang path if the OK key must remain usable.",
        "Host-tested with a byte-level TPI responder; real-chip USART/XCK timing remains bench-validation work (docs/hardware/xprog_adapter.md).",
    ])


def draw_pdi():
    svg = Svg("PDI wiring \u2014 XMEGA programming/debug interface",
              "Default software bit-bang on XPROG header D41/D42 (shield logical pins 2/3/40) + external 3.3 V XMEGA VCC")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 PDI / XPROG CONNECTIONS", ["Mega pin", "Signal / net", "Shield equivalent"], [
        ("D41 (PG0, logical 21)", "PDI_CLK", "XPROG adapter pin 2"),
        ("D42 (PL7, logical 22)", "PDI_DATA", "XPROG adapter pin 3"),
        ("\u2014", "VCC_XMEGA (3.3 V ext.)", "XPROG pin 1 HIGH-Z (never driven)"),
        ("GND", "GND (common)", "XPROG adapter pin 40"),
        ("D43 (logical 23)", "unused", "XPROG adapter pin 4 (unused)"),
    ], [0.31, 0.30, 0.39])
    connector(svg, 1035, 140, 520, "TARGET \u2014 XMEGA PDI", ["Target pin", "Net / connect", "Notes"], [
        ("PDI_CLK / RESET", "PDI_CLK_TGT", "through 3.3 V level-safe adapter"),
        ("PDI_DATA", "PDI_DATA_TGT", "bidirectional half-duplex"),
        ("VCC / AVCC", "VCC_XMEGA", "external 3.30 V only"),
        ("GND", "GND", "common ground"),
    ], [0.29, 0.29, 0.42])
    block(svg, 610, 145, 380, "LEVEL-SAFE ADAPTER (mandatory for 3.3 V)", [
        "PDI_CLK: Mega 5 V output \u2192 1 k\u03a9 series +",
        "  2 k\u03a9 to GND (3.2 V divider) or 3.3 V buffer.",
        "PDI_DATA: bidirectional BSS138 pass-MOSFET",
        "  shifter or 74LVC1T45; 10 k\u03a9 pull-ups on both sides",
        "  (target side to 3.3 V; Mega side to 5 V).",
        "Never connect 5 V Mega pins directly to XMEGA.",
    ])
    # series divider: Mega PDI_CLK -> 1k -> PDI_CLK_TGT -> 2k -> GND
    net_tag(svg, 620, 340, "PDI_CLK (Mega 5V)")
    svg.line(774, 340, 800, 340, "#111111", 2)
    resistor(svg, 800, 340, 470, "1 k\u03a9 series")
    net_tag(svg, 630, 470, "PDI_CLK_TGT (3.3V)")
    resistor(svg, 800, 470, 600, "2 k\u03a9 to GND")
    ground(svg, 800, 600)
    net_tag(svg, 620, 690, "PDI_DATA (Mega 5V)")
    svg.text(812, 694, "\u2192 low side of bidirectional adapter", 11.3,
             fill="#1d4e89", weight="bold")
    block(svg, 1035, 360, 520, "BSS138 / 74LVC1T45 (bidirectional DATA)", [
        "Low side (Mega/5 V) \u2194 high side (XMEGA/3.3 V);",
        "10 k\u03a9 pull-ups to 5 V and 3.3 V; GND common.",
    ], fill="#f5f5ff", stroke="#444488")
    supply(svg, 1035, 465, 520, 105, "+3.30 V", "External XMEGA VCC only; shield pin 1 never drives it.")
    finish("pdi_wiring", svg, "PDI", [
        "Default PDI transport is bit-banged on D41=PDI_CLK, D42=PDI_DATA, common GND (~500 kHz nominal default half-bit 1 us; selectable 1..50 us via XPRG_PARAM_PDI_BIT_US 0xE1); shield uses XPROG adapter logical pins 2/3/40.",
        "XMEGA VCC is 3.3 V class and must be supplied externally; shield XPROG pin 1 is kept high-Z/input and the bare Mega never drives target VCC. Never connect XMEGA VCC to 5 V.",
        "Mega 2560 I/O is 5 V: PDI_CLK needs a series divider/buffer to 3.3 V and bidirectional PDI_DATA needs a level-safe adapter (recommended BSS138 pass-MOSFET with pull-ups or 74LVC1T45).",
        "Add 100 nF decoupling at XMEGA VCC/GND. Keep PDI_CLK/PDI_DATA short and verify target-side signals stay within 0-3.6 V before connecting.",
        "Optional faster USART3 PDI transport is shown separately in pdi_usart_fast_path.svg; it is opt-in via XPRG_PARAM_PDI_USART=1 with selectable baud XPRG_PARAM_PDI_USART_BAUD_KHZ 0xE2 (default 2 MHz).",
        "Reference: docs/hardware/xprog_adapter.md and docs/hardware/bare_all_protocols_wiring.md \u00a73; host tests only, hardware bring-up pending.",
    ])


def draw_pdi_usart():
    svg = Svg("PDI hardware-USART3 fast path \u2014 optional sync transport (2 MHz default)",
              "ATmega2560 USART3 synchronous master: D14/TXD3 and D15/RXD3 via 220 \u03a9 to PDI_DATA; XCK3 (TQFP-100 pin 65) to PDI_CLK")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 USART3 PDI FAST PATH", ["Mega pin", "Signal / net", "Notes"], [
        ("D14 (PJ1, TXD3)", "USART_TXD3", "220 \u03a9 to PDI_DATA; shield: shared with OK key SW4"),
        ("D15 (PJ0, RXD3)", "USART_RXD3", "220 \u03a9 to PDI_DATA"),
        ("PJ2 (TQFP pin 65)", "USART_XCK3", "NOT on headers; solder wire"),
        ("GND", "GND (common)", "board ground"),
        ("\u2014", "VCC_XMEGA 3.3 V", "external; never driven by Mega"),
        ("XPROG header", "inputs / high-Z", "D41/D42/D43 unused"),
    ], [0.29, 0.29, 0.42])
    connector(svg, 1035, 140, 520, "TARGET \u2014 XMEGA PDI", ["Target pin", "Net / connect", "Notes"], [
        ("PDI_DATA", "PDI_DATA_TGT", "single half-duplex data line"),
        ("PDI_CLK / RESET", "PDI_CLK_TGT", "clock input"),
        ("VCC / AVCC", "VCC_XMEGA", "external 3.30 V"),
        ("GND", "GND", "common ground"),
    ], [0.29, 0.29, 0.42])
    # TXD3/RXD3 each through 220 ohm to common PDI_DATA node
    net_tag(svg, 610, 290, "USART_TXD3 (D14)")
    svg.line(770, 290, 790, 290, "#111111", 2)
    hres(svg, 790, 890, 290, "220 \u03a9")
    svg.line(890, 290, 950, 290, "#111111", 2)
    net_tag(svg, 610, 390, "USART_RXD3 (D15)")
    svg.line(770, 390, 790, 390, "#111111", 2)
    hres(svg, 790, 890, 390, "220 \u03a9")
    svg.line(890, 390, 950, 390, "#111111", 2)
    svg.line(950, 280, 950, 420, "#111111", 2)
    svg.circle(950, 340, 3.5, "#111111", "#111111", 1)
    net_tag(svg, 755, 340, "PDI_DATA_TGT")
    svg.line(869, 340, 950, 340, "#111111", 2)
    # XCK3 -> PDI_CLK_TGT
    net_tag(svg, 610, 490, "XCK3 (PJ2/TQFP 65)")
    svg.line(790, 490, 1010, 490, "#111111", 2)
    svg.text(900, 478, "\u2192 PDI_CLK_TGT", 11.5, fill="#1d4e89", weight="bold", anchor="middle")
    # 3.3V level-safe adapter block
    block(svg, 610, 540, 380, "LEVEL-SAFE ADAPTER (mandatory for 3.3 V)", [
        "TXD3/XCK3 are 5 V outputs: add a 3.3 V",
        "buffer/level shifter (or divider on XCK3);",
        "RXD3/PDI_DATA must be protected for 3.3 V.",
        "Tie TXD3 and RXD3 through separate 220 \u03a9",
        "resistors to the target PDI_DATA node.",
        "Shield D14/PJ1 = OK key SW4 to GND:",
        "do not press OK during the fast path.",
    ])
    supply(svg, 610, 705, 380, 86, "+3.30 V", "External XMEGA VCC; common ground.")
    finish("pdi_usart_fast_path", svg, "PDI USART", [
        "Enable with XPROG SET_PARAM XPRG_PARAM_PDI_USART (0xE0) = 1 before PDI ENTER; default 0 keeps the standard bit-bang XPROG-adapter wiring.",
        "Wiring: D14 (TXD3/PJ1) through 220 \u03a9 to PDI_DATA, D15 (RXD3/PJ0) through a second 220 \u03a9 to PDI_DATA, and XCK3 (PJ2 = ATmega2560 TQFP-100 pin 65) to PDI_CLK; common GND.",
        "XCK3 is NOT on the Arduino Mega headers: this option requires a solder wire to the ATmega2560 TQFP pin 65 (or an equivalent direct connection to that MCU pad).",
        "The firmware runs USART3 synchronous master at a runtime-selectable baud (XPRG_PARAM_PDI_USART_BAUD_KHZ 0xE2, 50..8000 kHz, default 2 MHz), 8 data bits, even parity, 2 stop bits, UCPOL=1; target VCC must still be external 3.30 V and XMEGA 3.3 V pins require level-safe wiring (Mega outputs are 5 V).",
        "In this mode all XPROG header pins remain inputs/high-Z; use the normal bit-bang schematic for the standard adapter wiring.",
        "Shield pin sharing: D14/PJ1 is the OK button net KEY_O (SW4 to GND) on the Rev2 schematic, so do not press OK while the fast path drives TXD3; D15/PJ0 is free. Bare D14/D15 are free of keys. Use the default bit-bang path if the OK key must remain usable.",
        "Host-tested with a byte-level PDI responder; real-chip USART/XCK timing and level shifting remain bench-validation items (docs/hardware/xprog_adapter.md).",
    ])


def draw_updi():
    svg = Svg("UPDI wiring \u2014 tinyAVR/megaAVR/AVR-Dx single-wire UPDI",
              "XPROG DATA only (bare D42 / shield logical pin 3) + external target VCC and external DATA pull-up")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 UPDI / XPROG CONNECTIONS", ["Mega pin", "Signal / net", "Shield equivalent"], [
        ("D42 (PL7, logical 22)", "UPDI_DATA", "XPROG adapter pin 3"),
        ("\u2014", "VCC_TGT (5 V or 3.3 V)", "XPROG adapter pin 1 HIGH-Z / never driven"),
        ("GND", "GND (common)", "XPROG adapter pin 40"),
        ("D41 / D43", "unused (inputs)", "XPROG adapter pins 2 / 4 unused"),
    ], [0.29, 0.30, 0.41])
    connector(svg, 1035, 140, 520, "TARGET \u2014 UPDI DEVICE", ["Target pin", "Net / connect", "Notes"], [
        ("UPDI (often shared RESET)", "UPDI_DATA", "single-wire open-drain half-duplex"),
        ("VCC / AVCC", "VCC_TGT", "external 5 V or 3.3 V per part"),
        ("GND", "GND", "common ground"),
    ], [0.33, 0.26, 0.41])
    block(svg, 610, 150, 380, "UPDI DATA LINE (open-drain)", [
        "Mega drives LOW or releases to input pull-up;",
        "target drives responses/ACK on the same wire.",
        "Add external pull-up 4.7-10 k\u03a9 to target VDD.",
        "Firmware internal pull-up is on the Mega 5 V rail:",
        "3.3 V targets need a level-safe adapter.",
        "HV-UPDI 12 V pulse uses a separate HV route/adapter (see updi_hv_wiring);",
    ])
    resistor(svg, 700, 370, 500, "4.7-10 k\u03a9 pull-up")
    svg.line(700, 370, 720, 370, "#111111", 2)
    svg.line(700, 500, 720, 500, "#111111", 2)
    net_tag(svg, 720, 370, "VCC_TGT")
    net_tag(svg, 720, 500, "UPDI_DATA")
    block(svg, 610, 540, 380, "3.3 V TARGET LEVEL-SAFE ADAPTER", [
        "Gate = 3.3 V; source = target UPDI side;",
        "drain = Mega DATA side; pull-ups to 3.3 V",
        "and 5 V (BSS138 bidirectional open-drain",
        "shifter) or an equivalent isolated adapter.",
        "Never connect a 5 V push-pull driver to UPDI.",
    ], fill="#f5f5ff", stroke="#444488")
    supply(svg, 610, 690, 380, 80, "5 V / 3.3 V", "External target VDD only; Mega never drives VCC.")
    finish("updi_wiring", svg, "UPDI", [
        "Bare: connect D42 (XPROG DATA) to target UPDI/RESET, add an external 4.7-10 k\u03a9 pull-up to target VDD, and supply target VCC externally (5 V or 3.3 V per part) with common ground; D41/D43 stay inputs.",
        "Shield: wire XPROG adapter DATA pin 3 and GND pin 40; pin 1 (VCC) is kept input/high-Z and is never driven for UPDI. CLK/RESET pins are unused. Use the same external 4.7-10 k\u03a9 pull-up to target VDD.",
        "UPDI is open-drain single-wire. Use a bidirectional level-safe adapter (e.g. TXS0108E or BSS138 pass-MOSFET shifter) for 3.3 V-class parts because Mega 2560 I/O is 5 V only. Caveat: the firmware releases DATA with the Mega internal pull-up enabled (HAL_INPUT_PULLUP), which pulls toward the Mega 5 V rail; the adapter/external pull-up arrangement must protect 3.3 V targets from that current. Never drive the UPDI line high push-pull.",
        "The firmware uses an 8E2 UPDI PHY defaulting to ~100 kbaud (10 us bit time, selectable 4..100 us via XPRG_PARAM_UPDI_BIT_US 0xE3) and supports SIB NVM versions 0 and 2-6 (flash/EEPROM/user row/fuses/lockbits, DATA/SIB reads, chip/page/EEPROM/user-row erase, software chip-erase-to-enter unlock).",
        "Built-in 131-signature/140-part table auto-identifies the UPDI part at ENTER from the SIB NVM version + 3-byte signature and populates NVM base/page sizes and APP/BOOT/FLASH section geometry with zero per-device SET_PARAM calls (host SET_PARAM overrides win; unknown/SIB-mismatched parts fall back to host-supplied geometry XPRG 0x18..0x1D).",
        "Native UPDI NVMCTRL has no CRC or section-erase command; the firmware emulates CRC (CRC-16/CCITT-FALSE over UPDI reads) and APP/BOOT section erase (per-page NVM erases) over the table-populated or host-supplied section geometry. CONFIG erase remains unsupported (no UPDI CONFIG section). 12 V HV-UPDI activation is implemented via XPRG_PARAM_12V_UPDI_ACTIVATION (0x07) = 1 and an external protection adapter shown in updi_hv_wiring.svg; never connect 12 V directly to D42.",
        "Reference: docs/hardware/xprog_adapter.md, docs/hardware/bare_all_protocols_wiring.md \u00a73, docs/protocol-reference.md. Host-tested only; hardware bring-up pending.",
    ])


def draw_updi_hv():
    svg = Svg("UPDI 12 V HV activation \u2014 external pulse/protection adapter",
              "Shield 4053 route to ZIF pin 4 (XPROG_RESET) or bare D39/D40 HVPP_Reset driver -> R_HV -> target UPDI/RESET; UPDI DATA through R_DATA + 5.1 V clamp")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 HV-UPDI PULSE SOURCE", ["Mega pin", "Signal / net", "Notes"], [
        ("ZIF pin 4 / PF4 (shield)", "HV_PULSE", "4053 12 V route (HV_apply(4)); max 1 ms"),
        ("D39/D40 driver (bare)", "HV_PULSE", "HVPP_Reset output; sink off -> 12 V -> high-Z"),
        ("D42 / ZIF pin 3", "UPDI_DATA", "normal open-drain UPDI data"),
        ("VPP_CSENSE D2 (shield)", "fault sense", "aborts pulse on fault; bare none"),
        ("GND", "GND (common)", "board + target ground"),
    ], [0.30, 0.28, 0.42])
    connector(svg, 1035, 140, 520, "TARGET \u2014 UPDI DEVICE", ["Target pin", "Net / connect", "Notes"], [
        ("UPDI (often shared RESET)", "UPDI_NODE", "12 V override pulse then UPDI"),
        ("VCC / AVCC", "VDD_TGT", "external 5 V or 3.3 V per part"),
        ("GND", "GND", "common ground"),
    ], [0.33, 0.26, 0.41])
    # HV path: HV_PULSE -> R_HV -> UPDI_NODE
    net_tag(svg, 610, 270, "HV_PULSE (12 V)")
    svg.line(770, 270, 790, 270, "#111111", 2)
    hres(svg, 790, 890, 270, "R_HV 100 \u03a9")
    svg.line(890, 270, 960, 270, "#111111", 2)
    svg.line(960, 260, 960, 520, "#111111", 2)
    # pull-up R_PU from UPDI_NODE to VDD_TGT
    resistor(svg, 760, 320, 430, "4.7-10 k\u03a9 pull-up")
    svg.line(760, 430, 760, 520, "#111111", 2)
    net_tag(svg, 700, 310, "VDD_TGT")
    # DATA path: UPDI_DATA -> R_DATA -> node with 5.1V zener to GND -> UPDI_NODE
    net_tag(svg, 610, 470, "UPDI_DATA (Mega)")
    svg.line(770, 470, 790, 470, "#111111", 2)
    hres(svg, 790, 890, 470, "R_DATA 1 k\u03a9")
    svg.line(890, 470, 960, 470, "#111111", 2)
    svg.circle(960, 470, 3.5, "#111111", "#111111", 1)
    # clamp at Mega side of R_DATA
    svg.circle(800, 470, 3.5, "#1d4e89", "#1d4e89", 1)
    svg.line(800, 470, 800, 590, "#1d4e89", 2)
    svg.text(812, 585, "D_Z 5.1 V clamp (cathode to line, anode GND)", 10.5, fill="#1d4e89")
    svg.line(800, 590, 960, 590, "#1d4e89", 1)
    ground(svg, 800, 600, "GND")
    net_tag(svg, 760, 520, "UPDI_NODE")
    block(svg, 610, 640, 380, "3.3 V TARGET LEVEL SHIFT (user wiring)", [
        "Mega 2560 I/O is 5 V only. For 3.3 V-class",
        "UPDI parts use a TXS0108E (or equivalent",
        "auto-direction/level-safe adapter) between",
        "Mega side and target; power it from target",
        "3.3 V VDD and keep the HV pulse path rated.",
        "Level-safe adapter required for 3.3 V targets.",
    ], fill="#f5f5ff", stroke="#444488")
    supply(svg, 610, 760, 380, 40, "+5 V / +3.3 V", "External target VDD; POR must be released before the 12 V pulse.")
    finish("updi_hv_wiring", svg, "UPDI HV", [
        "Software: SET_PARAM XPRG_PARAM_12V_UPDI_ACTIVATION (0x07)=1 arms a one-shot HV pulse for the next UPDI ENTER (0 clears, >1 ILLEGAL_PARAM); XPRG_PARAM_UPDI_HV_PULSE_US (0x1E, 2-byte BE, 100..1000 us, default 500).",
        "Microchip UPDI 12 V override: reset recommended, target VDD present and POR released before the pulse; pulse 100 us..1 ms, then tri-state; UPDI stays in reset until the line is driven low (normal BREAK/SYNCH flow follows).",
        "Shield: 12 V is routed by the stock 4053 only to ZIF logical pin 4 (XPROG_RESET) and checked against VPP_CSENSE. Adapter: pin 4 -> R_HV 100 \u03a9 -> target UPDI node; pin 3 -> R_DATA 1 k\u03a9 -> node; 5.1 V clamp at pin 3; pull-up 4.7-10 k\u03a9 to target VDD. Never apply 12 V directly to pin 3.",
        "Bare: reuse the all-MOSFET D39/D40 reset driver output (HVPP_Reset, R4=100 \u03a9). Firmware turns sink off, applies 12 V for the pulse, then leaves D39=D40=0 (high-Z); connect output -> R_HV 100 \u03a9 -> UPDI node, D42 -> R_DATA 1 k\u03a9 -> node, 5.1 V clamp at D42, pull-up 4.7-10 k\u03a9. Never connect 12 V to D42.",
        "3.3 V-class targets: Mega 2560 is 5 V-only; add a TXS0108E-like level-safe adapter (or BSS138/74LVC1T45 equivalent) powered from target VDD; verify clamp/level protection before power-on.",
        "Host-tested only (virtual-time pulse width, 4053 route, D39/D40 dead-time/high-Z, fault abort, one-shot flag); hardware bring-up pending. See docs/hardware/xprog_adapter.md and docs/hardware/bare_all_protocols_wiring.md.",
    ])


def draw_jtag():
    svg = Svg("JTAG wiring \u2014 classic AVR and XMEGA JTAG header",
              "Bare direct header D4/D5/D6/D7 = TCK/TMS/TDI/TDO, or shield passive header logical ZIF pins 5/6/7/8/40")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 JTAG CONNECTIONS", ["Mega pin", "Signal / net", "Shield equivalent"], [
        ("D4 (PG5, logical 41)", "JTAG_TCK", "ZIF logical pin 5 (PF5)"),
        ("D5 (PE3, logical 42)", "JTAG_TMS", "ZIF logical pin 6 (PF6)"),
        ("D6 (PH3, logical 43)", "JTAG_TDI", "ZIF logical pin 7 (PF7)"),
        ("D7 (PH4, logical 44)", "JTAG_TDO (input)", "ZIF logical pin 8 (PK0, input)"),
        ("\u2014", "VCC_TGT (external)", "ZIF logical pin 1 input/high-Z"),
        ("GND", "GND (common)", "ZIF logical pin 40"),
    ], [0.31, 0.29, 0.40])
    connector(svg, 1035, 140, 520, "TARGET \u2014 JTAG DEVICE", ["Target pin", "Net / connect", "Notes"], [
        ("TCK", "JTAG_TCK", "clock input; opt. 10 k\u03a9 pull-down"),
        ("TMS", "JTAG_TMS", "mode select; opt. 10 k\u03a9 pull-up"),
        ("TDI", "JTAG_TDI", "data in; opt. 10 k\u03a9 pull-up"),
        ("TDO", "JTAG_TDO", "data out; 10 k\u03a9 pull-up required"),
        ("VCC / AVCC", "VCC_TGT", "5 V classic / 3.3 V XMEGA external"),
        ("GND", "GND", "common ground"),
    ], [0.25, 0.29, 0.46])
    block(svg, 610, 150, 380, "TAP BIAS / SERIES / LEVEL-SAFE ADAPTER", [
        "TDO: 10 k\u03a9 pull-up to target VDD",
        "  REQUIRED (tri-stated outside shift states).",
        "TMS/TDI: optional 10 k\u03a9 pull-up to VDD;",
        "TCK: optional 10 k\u03a9 pull-down to GND.",
        "Classic 5 V AVR: optional 33-100 \u03a9 series",
        "  R on TCK/TMS/TDI; XMEGA is 3.3 V: use",
        "  a level shifter on TCK/TMS/TDI + TDO.",
    ], line_h=18)
    for nm, yy, arrow in [("JTAG_TCK", 350, "to target"), ("JTAG_TMS", 410, "to target"),
                          ("JTAG_TDI", 470, "to target"), ("JTAG_TDO", 530, "from target (input)")]:
        tw = net_tag(svg, 635, yy, nm)
        svg.line(635 + tw, yy, 770, yy, "#111111", 2)
        hres(svg, 770, 860, yy, "100 \u03a9 (opt)")
        svg.line(860, yy, 930, yy, "#111111", 2)
        svg.circle(930, yy, 4, "#ffffff", "#111111", 1.6)
        svg.text(940, yy + 4, arrow, 11, fill="#555555")
    supply(svg, 610, 625, 380, 105, "5 V / 3.3 V", "External target VDD; XMEGA requires 3.3 V + level-safe adapter.")
    finish("jtag_wiring", svg, "JTAG", [
        "Bare: wire D4=TCK, D5=TMS, D6=TDI, D7=TDO (Mega input) and common GND; target VCC is always external and never driven by the Mega. Shield: passive header on logical ZIF pins 5/6/7/8/40, with VCC pin 1 input-only.",
        "MANDATORY BIAS: 10 k\u03a9 pull-up from TDO (target pin / Mega D7) to target VDD. TDO is tri-stated outside Shift-IR/Shift-DR and has no internal pull-up (ATmega64A DS8160 \u00a714.8.7/\u00a729.3); without it standalone Mega JTAG IDCODE entry fails. Optional 10 k\u03a9 pull-ups on TMS/TDI to target VDD; optional 10 k\u03a9 pull-down on TCK to GND (NOT a pull-up). Do not fit pull-downs on TDO/TMS/TDI. For XMEGA pull TDO up to 3.3 V / the level-shifter 3.3 V side, never 5 V.",
        "Classic 5 V AVR JTAG can be wired directly (optional 33-100 \u03a9 series resistors on TCK/TMS/TDI; ATmega64A pins: 57 TCK, 56 TMS, 54 TDI, 55 TDO, RESET 20 unconnected). XMEGA JTAG is 3.3 V: use a 3.3 V buffer/level shifter on TCK/TMS/TDI and level-safe TDO wiring; never apply 5 V or 12 V to JTAG pins.",
        "Runtime TCK half-period JTAG_HALF_US (1..50 us, default 2 us ~ 250 kHz) and multi-device scan chains 1..16 (JTAG_CHAIN_LEN/JTAG_CHAIN_POS, others BYPASS). XPROG mode 1 defaults to XMEGA variant 2 (PDICOM 9-bit frames); classic AVR hosts set XPRG_PARAM_JTAG_VARIANT=1.",
        "XMEGA JTAG requires Fuse Byte 4 JTAGEN programmed and MCUCR.JTAGD clear. Classic AVR JTAG auto-applies its IDCODE-matched row from the built-in 55-signature/81-part table (flash page size and page mode 1 virtual page registers or 2 8-bit Flash Data Byte Register, EEPROM page size, OCDR/SREG/SP/SPMCSR/RAMPZ/EEPROM addresses, SPM PC, BSDL BSR/IR/opcodes for 54 rows/80 parts; ATmega406 stores bsBsrBits=0 and needs a host BSR length) with zero per-device SET_PARAM; host overrides win and unknown parts keep host parameters.",
        "Classic AVR JTAG also implements full IEEE 1149.1 boundary scan (BS_* 0x30-0x34), the classic AVR JTAG OCD debugger (OCD_* 0x40-0x4F) and the GDB RSP stub tools/avr_jtag_gdbstub.py. XMEGA JTAG IDCODE auto-selects the shared XMEGA table (16 JTAG rows / 21 parts). Classic AVR JTAG hardware-validated on ATmega64A (read/write/boundary scan, standalone with the TDO pull-up); XMEGA JTAG, multi-device chains, OCD and shield frontend still pending.",
        "Use short leads, common ground and 100 nF decoupling at target VCC. One target at a time. Reference: docs/hardware/jtag_adapter.md, docs/hardware/bare_all_protocols_wiring.md, docs/hardware/atmega64a_jtag_validation.md and docs/protocol-reference.md.",
    ])



TXS0108E_SUPPLY_LINES = [
    "VCCA (A-side) = XM64 3.3 V rail (JP7.3-5 / SV1.2);",
    "  never Mega 5 V. VCCB (B-side) = Mega 5V pin only",
    "  (not XM64). A side must be \u2264 B side (3.3 V \u2264 5 V).",
    "OE \u2192 VCCA 3.3 V via 10 k\u03a9 pull-up or module pull-up;",
    "  hold low until both rails stable if power sequencing.",
    "GND common: Mega GND \u2194 XM64 GND (JP7.6-8 / SV1.6).",
    "100 nF at VCCA + 100 nF at VCCB (if bare chip/module).",
    "Auto-direction (no DIR pin). Labels A1..A8 / B1..B8 /",
    "VCCA / VCCB / OE / GND on the module are authoritative;",
    "chip pin numbers vary by package.",
]


def txs0108e_chip(svg: Svg, x, y, w, rows, footer_lines):
    """Compact TXS0108E block: B-side (Mega 5 V) left, A-side (XM64 3.3 V) right."""
    top_h, row_h, foot_h = 32, 24, 14
    h = top_h + len(rows) * row_h + len(footer_lines) * foot_h + 10
    svg.rect(x, y, w, h, "#eef5ff", "#334466", 2.0)
    svg.rect(x, y, w, top_h, "#dfe7fa", "#334466", 2.0)
    svg.text(x + w / 2, y + 21, "TXS0108E", 13.5, weight="bold",
             fill="#1d2f4d", anchor="middle")
    svg.text(x + w - 8, y + 21, "auto-dir", 10.2, fill="#445577",
             anchor="end")
    ry = y + top_h
    for b_lbl, a_lbl, sym, b_tag, a_tag in rows:
        cy = ry + row_h / 2
        bw = max(58, 8 * len(b_tag) + 18)
        net_tag(svg, x - 14 - bw, cy, b_tag)
        svg.line(x - 14, cy, x, cy, "#111111", 2)
        svg.line(x + w, cy, x + w + 14, cy, "#111111", 2)
        net_tag(svg, x + w + 14, cy, a_tag)
        svg.text(x + 9, cy + 4, b_lbl, 11.5, weight="bold", fill="#223355")
        svg.text(x + w / 2, cy + 4, sym, 13, weight="bold", fill="#1d4e89",
                 anchor="middle")
        svg.text(x + w - 9, cy + 4, a_lbl, 11.5, weight="bold",
                 fill="#223355", anchor="end")
        ry += row_h
    for i, line in enumerate(footer_lines):
        svg.text(x + w / 2, ry + 13 + i * foot_h, line, 10.4,
                 fill="#3b3412", anchor="middle")
    return h


def draw_xm64_pdi():
    svg = Svg("XM64 PDI wiring \u2014 Barion XM64 (ATxmega128A3U) SV1 2x3 via BSS138/2N7002 DATA shifter",
              "Bare Mega 2560 XPROG header D41=PDI_CLK (3.3 V-safe shifter), D42=PDI_DATA (BSS138/2N7002 pass-MOSFET + 10 k\u03a9 pull-ups), GND + XM64 3.3 V rail")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 BARE XPROG / PDI SIGNALS", ["Mega pin", "Signal / net", "Notes"], [
        ("D41 (PG0, logical 21)", "PDI_CLK (5 V output)", "1k/2k or 74LVC125 (or TXS Ch1) \u2192 SV1.5"),
        ("D42 (PL7, logical 22)", "PDI_DATA (5 V bidir)", "BSS138 drain + 10k to 5V \u2194 SV1.1"),
        ("D43 (PL6, logical 23)", "unused", "leave unconnected"),
        ("GND", "GND (common)", "Mega/adapter/XM64 GND (JP7.6-8/SV1.6)"),
        ("Mega 5V pin", "5 V reference only", "BSS138 drain pull-up / TXS VCCB (not XM64)"),
    ], [0.27, 0.27, 0.46])
    connector(svg, 1035, 140, 520, "BARION XM64 \u2014 SV1 PDI HEADER (2x3)", ["SV1 pin", "Net / target", "XM64 / notes"], [
        ("SV1 pin 1", "PDI_DATA \u2192 ATxmega pin 56", "BSS138 source + 10k to 3.3 V rail"),
        ("SV1 pin 2", "VCC 3.3 V rail", "Gate / 10k / TXS VCCA ref; Mega never drives"),
        ("SV1 pin 3", "NC", "no connection"),
        ("SV1 pin 4", "NC", "no connection"),
        ("SV1 pin 5", "RESET/PDI_CLK \u2192 pin 57", "R2 10k + S1; PDI_CLK shifter output"),
        ("SV1 pin 6", "GND (common)", "continuity to JP7 GND (6-8) / USB shell"),
    ], [0.18, 0.37, 0.45])
    block(svg, 610, 140, 380, "PDI_DATA SHIFTER \u2014 BSS138 / 2N7002 (REQUIRED)", [
        "Gate \u2192 XM64 3.3 V rail (JP7.3-5 / SV1.2).",
        "Source \u2192 SV1 pin 1 (PDI_DATA, MCU pin 56).",
        "  + 10 k\u03a9 from SV1.1 / source to 3.3 V rail.",
        "Drain \u2192 Mega D42 (PL7, logical 22).",
        "  + 10 k\u03a9 from D42 / drain to Mega 5 V pin.",
        "Common GND: Mega \u2194 SV1.6 / JP7.6-8.",
        "Bidirectional pass-MOSFET shifter; keep leads short.",
        "Never direct-wire PDI_DATA to 5 V; never use TXS.",
    ], fill="#eef5ff", stroke="#334466", line_h=17, title_fill="#1d2f4d",
       line_fill="#1b2a3f")
    block(svg, 610, 342, 380, "PDI_CLK \u2014 D41 \u2192 SV1 pin 5 (3.3 V-safe)", [
        "Option A: 1 k\u03a9 series from D41 + 2 k\u03a9 to GND",
        "  (\u22483.3 V) \u2192 SV1.5; verify \u22643.3 V (max 3.6 V).",
        "Option B: 74LVC125 / 74LVC1T45 on XM64 3.3 V rail",
        "  (5 V-tolerant input) \u2192 SV1.5.",
        "Option C: TXS0108E Ch1 B1\u2194D41 / A1\u2194SV1.5",
        "  (unidirectional CLK ONLY; never Ch2 for DATA).",
        "SV1.5 = RESET/PDI_CLK, MCU pin 57 (R2 10k + S1).",
    ], fill="#eef5ff", stroke="#334466", line_h=17, title_fill="#1d2f4d",
       line_fill="#1b2a3f")
    block(svg, 610, 540, 380, "TXS0108E \u2014 NOT FOR PDI_DATA", [
        "Evidence: direct mkII PDI works (Vtarget 3.3 V,",
        "  signature 1E 97 42); ATmegaProg with TXS on DATA",
        "  failed (RSP_FAILED / timeout), even at 3.3/3.3 V",
        "  and after OE/channel checks.",
        "Datasheet: internal smart pull-ups \u22484 k\u03a9 high /",
        "  40 k\u03a9 low active whenever OE=1; edge",
        "  accelerators (~30 ns); auto-direction translator.",
        "Always-on 4 k\u03a9 pull-up fights the XMEGA PDI_DATA",
        "  bus keeper; unsuitable for half-duplex PDI_DATA.",
        "TXS0108E only for JTAG (Ch3-6) or optional PDI_CLK",
        "  (Ch1). If used: VCCA=3.3 V rail, VCCB=Mega 5 V,",
        "  OE\u2192VCCA, 100 nF at VCCA + VCCB, GND common.",
    ], fill="#fff1f1", stroke="#8a1a1a", line_h=16, title_fill="#5a1515",
       line_fill="#3b1111")
    block(svg, 45, 360, 520, "SV1 DMM CONTINUITY VERIFICATION (board unpowered)", [
        "1. Board unpowered; DMM in continuity / buzzer mode.",
        "2. SV1 pin 6 \u2194 JP7 GND (pins 6-8) / USB shell: continuity.",
        "3. SV1 pin 2 \u2194 JP7 pins 3-5 (VCC 3.3 V rail) / JP8.2.",
        "4. SV1 pin 5 \u2194 RESET button S1 / 10 k\u03a9 R2 / MCU pin 57.",
        "5. SV1 pin 1 = remaining connected pin (PDI_DATA, MCU pin 56).",
        "6. SV1 pins 3 and 4 = NC (no continuity to anything).",
        "7. Authority: vendor PDF/crop + XM64/docs/programming/README.md \u00a72.3;",
        "   old XM64_pinmap.md was right. Local KiCad netlist (hardware_schematics/",
        "   Barion_XM64) swaps SV1 pin 2/6 \u2014 do NOT use for physical wiring.",
        "8. Vendor PDF 2x3 orientation: left col top\u2192bottom = 6 (GND),",
        "   4 (NC), 2 (3V3 VCC); right col = 5 (RESET/PDI_CLK), 3 (NC), 1 (DATA).",
        "9. PDI_DATA: Q1 gate \u2194 SV1.2/3.3 V rail; source \u2194 SV1.1;",
        "   drain \u2194 Mega D42; 10 k\u03a9 to 3.3 V (source) and Mega 5 V (drain).",
        "10. PDI_CLK: D41 \u2192 divider/74LVC125/TXS Ch1 \u2192 SV1.5 (3.3 V-safe).",
    ], fill="#fff7f0", stroke="#8a4a1a", line_h=18)
    block(svg, 45, 706, 520, "TEST ORDER / STOP RULES (docs/hardware/xm64_wiring.md)", [
        "1. PDI read-only smoke first; back up firmware before any write.",
        "2. Optional full PDI write/erase/CRC only on spare with recovery.",
        "3. Then JTAG IDCODE/read-only; only one interface at a time.",
        "4. Keep leads short; common GND; no fuse/lock writes without recovery.",
        "5. Stop on overcurrent, heat, signal >3.6 V or identity mismatch.",
    ], fill="#f5f5ff", stroke="#444488", line_h=18)
    block(svg, 1035, 386, 520, "XM64 POWER / GROUND \u2014 JP7 (8-pin) / JP8 (2-pin)", [
        "JP7.1-2 = +5 V (USB VBUS/1117 in); JP7.3-5 = VCC 3.3 V rail",
        "JP7.6-8 = GND (common); JP8.1 = 1117 out \u2192 JP8.2 = VCC rail",
        "Recommended: XM64 Mini-USB power (5 V \u2192 onboard 1117 \u2192 3.3 V),",
        "keep JP8 fitted. OR external current-limited 3.3 V on JP7.3-5/GND",
        "with JP8 removed (no backfeed). Never connect USB 5 V and",
        "external 3.3 V together; never connect Mega 5 V/VCC to XM64.",
    ], fill="#fff7f0", stroke="#8a4a1a")
    supply(svg, 1035, 556, 520, 118, "+3.3 V (XM64 VCC rail)",
           "XM64 Mini-USB power (5 V \u2192 onboard 1117 LDO \u2192 3.3 V, JP8 fitted) or external current-limited 3.3 V on JP7 pins 3-5/GND with JP8 removed. Feeds BSS138 gate/3.3 V pull-up and optional TXS0108E VCCA/OE; common GND; never Mega 5 V on VCCA.")
    finish("xm64_pdi_wiring", svg, "XM64 PDI", [
        "Target: Barion XM64, ATxmega128A3U (3.3 V). IDs: sig 1E 97 42, avrdude -p x128a3u, JTAG part 0x9742. Direct mkII PDI verified (Vtarget 3.3 V, sig 1E 97 42); ATmegaProg PDI pending BSS138/2N7002 DATA shifter.",
        "PDI_DATA PRIMARY: BSS138/2N7002 pass-MOSFET; gate = XM64 3.3 V rail (JP7.3-5 / SV1.2), source = SV1 pin 1 (PDI_DATA, MCU 56) + 10 k\u03a9 to 3.3 V, drain = Mega D42 + 10 k\u03a9 to Mega 5 V, common GND. Verify target side \u22643.3 V (max 3.6 V).",
        "PDI_CLK (D41 \u2192 SV1 pin 5, MCU 57): 1 k\u03a9 + 2 k\u03a9 divider to GND (~3.3 V), or 74LVC125/74LVC1T45 on XM64 3.3 V rail, or TXS0108E Ch1 ONLY (B1\u2194D41, A1\u2194SV1.5; VCCA=3.3 V, VCCB=Mega 5 V, OE\u2192VCCA, 100 nF each).",
        "NEVER use TXS0108E on PDI_DATA: hardware PDI via TXS on DATA failed (RSP_FAILED/timeout) even at 3.3/3.3 V and after OE/channel checks; direct mkII works. TXS smart pull-up (\u22484 k\u03a9 high while OE=1) + edge accelerators fight the XMEGA bus keeper. TXS only for JTAG or PDI_CLK.",
        "SV1 verified vs vendor PDF + XM64/docs/programming/README.md \u00a72.3 (local KiCad netlist hardware_schematics/Barion_XM64 swaps 2/6 \u2014 do not use): 1=PDI_DATA, 2=VCC 3.3 V, 3/4=NC, 5=RESET/PDI_CLK, 6=GND; left col top\u2192bottom 6,4,2; right 5,3,1. Bit-bang ~500 kHz; smoke: python tools\\xprog_pdi_smoke.py --port COMx --baud <BAUD> --allow-pdi-read; sig read --address 0x01000090 --length 3 = 1e9742. Back up before writes; never 12 V. Ref: docs/hardware/xm64_wiring.md.",
    ])


def draw_xm64_jtag():
    svg = Svg("XM64 JTAG wiring \u2014 Barion XM64 (ATxmega128A3U) JP3 Port B header via TXS0108E",
              "Bare Mega 2560 JTAG header D4=TCK, D5=TMS, D6=TDI, D7=TDO + TXS0108E level shifter for JTAG (VCCA=XM64 3.3 V, VCCB=Mega 5 V; NEVER PDI_DATA) + XM64 3.3 V rail")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 BARE JTAG HEADER D4-D7", ["Mega pin", "Signal / net", "Notes"], [
        ("D4 (PG5, logical 41)", "JTAG_TCK (5 V output)", "B3 in; A3 \u2192 JP3.7 PB6 (MCU pin 12)"),
        ("D5 (PE3, logical 42)", "JTAG_TMS (5 V output)", "B4 in; A4 \u2192 JP3.5 PB4 (MCU pin 10)"),
        ("D6 (PH3, logical 43)", "JTAG_TDI (5 V output)", "B5 in; A5 \u2192 JP3.6 PB5 (MCU pin 11)"),
        ("D7 (PH4, logical 44)", "JTAG_TDO (Mega input)", "B6 out; A6 \u2190 JP3.8 PB7 (MCU pin 13)"),
        ("GND", "GND (common)", "Mega/TXS0108E/XM64 GND (JP7.6-8)"),
        ("Mega 5V pin", "5 V reference", "TXS0108E VCCB only (not XM64)"),
    ], [0.26, 0.27, 0.47])
    connector(svg, 1035, 140, 520, "BARION XM64 \u2014 JP3 PORT B (bottom edge, rightmost 8-pin)", ["JP3 pin", "Port pin", "JTAG signal / ATxmega128A3U pin"], [
        ("JP3 pin 1", "PB0", "not used for JTAG \u2014 leave unconnected"),
        ("JP3 pin 2", "PB1", "not used for JTAG \u2014 leave unconnected"),
        ("JP3 pin 3", "PB2", "not used for JTAG \u2014 leave unconnected"),
        ("JP3 pin 4", "PB3", "not used for JTAG \u2014 leave unconnected"),
        ("JP3 pin 5", "PB4", "JTAG TMS (A4) \u2192 ATxmega pin 10"),
        ("JP3 pin 6", "PB5", "JTAG TDI (A5) \u2192 ATxmega pin 11"),
        ("JP3 pin 7", "PB6", "JTAG TCK (A3) \u2192 ATxmega pin 12"),
        ("JP3 pin 8", "PB7", "JTAG TDO (A6) \u2192 ATxmega pin 13"),
    ], [0.18, 0.16, 0.66])
    block(svg, 610, 140, 380, "TXS0108E \u2014 SUPPLY / REFERENCE / OE", [
        "VCCA (A-side) = XM64 3.3 V rail (JP7.3-5 / SV1.2);",
        "  never Mega 5 V. VCCB (B-side) = Mega 5V pin only",
        "  (not XM64). A side must be \u2264 B side (3.3 V \u2264 5 V).",
        "OE \u2192 VCCA 3.3 V via 10 k\u03a9 pull-up or module pull-up;",
        "  hold low until both rails stable if power sequencing.",
        "GND common: Mega GND \u2194 XM64 GND (JP7.6-8 / SV1.6).",
        "100 nF at VCCA + 100 nF at VCCB (if bare chip/module).",
        "TXS0108E is for JTAG (and optional PDI_CLK Ch1) ONLY;",
        "  NEVER use TXS0108E on PDI_DATA (use BSS138/2N7002).",
    ], fill="#eef5ff", stroke="#334466", line_h=17, title_fill="#1d2f4d",
       line_fill="#1b2a3f")
    block(svg, 610, 364, 380, "TXS0108E \u2014 JTAG CHANNEL MAP", [
        "Ch3: B3 \u2194 Mega D4 (TCK 5 V) \u2192 A3 \u2192 JP3.7 PB6/MCU 12",
        "Ch4: B4 \u2194 Mega D5 (TMS 5 V) \u2192 A4 \u2192 JP3.5 PB4/MCU 10",
        "Ch5: B5 \u2194 Mega D6 (TDI 5 V) \u2192 A5 \u2192 JP3.6 PB5/MCU 11",
        "Ch6: A6 \u2194 JP3.8 PB7/TDO (MCU 13, 3.3 V out) \u2194 B6",
        "  \u2194 Mega D7 (TDO input, shifted to 5 V).",
        "JP3 pins 1-4 (PB0-PB3) unused; GND common.",
        "Ch1 optional PDI_CLK; Ch2 NEVER PDI_DATA (BSS138).",
    ], fill="#eef5ff", stroke="#334466", line_h=17, title_fill="#1d2f4d",
       line_fill="#1b2a3f")
    block(svg, 610, 537, 380, "FALLBACK ONLY \u2014 DISCRETE SHIFTERS", [
        "JTAG: 74LVC125/74LVC244 on XM64 3.3 V (5 V-tol.",
        "inputs); TDO direct or 74AHCT125 (5 V); clamp alt.",
        "Valid fallback only; TXS0108E above is recommended.",
        "PDI_DATA is separate: BSS138/2N7002 (see PDI sheet).",
    ], fill="#f5f5ff", stroke="#444488", line_h=17)
    txs0108e_chip(svg, 710, 642, 190, [
        ("B3", "A3", "\u2192", "D4 TCK 5V", "JP3.7 TCK"),
        ("B4", "A4", "\u2192", "D5 TMS 5V", "JP3.5 TMS"),
        ("B5", "A5", "\u2192", "D6 TDI 5V", "JP3.6 TDI"),
        ("B6", "A6", "\u2190", "D7 TDO in", "JP3.8 TDO"),
    ], ["Ch1 optional PDI_CLK; Ch2 NEVER PDI_DATA; Ch7-8 spare"])
    block(svg, 45, 386, 520, "MEGA 2560 \u2014 JTAG ROLES / ENABLE CONDITION", [
        "D4 (PG5) TCK output \u2192 B3 \u2192 A3 \u2192 JP3.7 / PB6 (ATxmega pin 12)",
        "D5 (PE3) TMS output \u2192 B4 \u2192 A4 \u2192 JP3.5 / PB4 (ATxmega pin 10)",
        "D6 (PH3) TDI output \u2192 B5 \u2192 A5 \u2192 JP3.6 / PB5 (ATxmega pin 11)",
        "D7 (PH4) TDO input  \u2190 B6 \u2190 A6 \u2190 JP3.8 / PB7 (ATxmega pin 13)",
        "Mega I/O 5 V \u2192 XM64 3.3 V: TXS0108E for JTAG; NEVER PDI_DATA.",
        "JTAGEN (Fuse Byte 4) programmed + MCUCR.JTAGD clear (factory default).",
        "If JTAG is disabled use PDI; do not casually change fuses.",
    ])
    block(svg, 45, 575, 520, "JP3 PHYSICAL ORIENTATION + CHECKS", [
        "JP3 = bottom edge, rightmost 8-pin header.",
        "Silkscreen 0 at left, 7 at right; left\u2192right PB0..PB7 = JP3 pins 1..8.",
        "JTAG uses pins 5-8 only (PB4=TMS, PB5=TDI, PB6=TCK, PB7=TDO).",
        "Pins 1-4 (PB0..PB3) unused for JTAG \u2014 leave unconnected.",
        "DMM (unpowered): JP3.5-8 \u2194 MCU pins 10-13 / PB4-PB7; JP7.3-5 =",
        "3.3 V rail; JP7.6-8 = GND; verify orientation before plugging.",
        "Default JTAG half-period 2 us (~250 kHz); XMEGA variant 2 (PDICOM).",
    ], fill="#fff7f0", stroke="#8a4a1a")
    block(svg, 1035, 440, 520, "XM64 POWER / GROUND \u2014 JP7 (8-pin) / JP8 (2-pin)", [
        "JP7.1-2 = +5 V (USB VBUS/1117 in); JP7.3-5 = VCC 3.3 V rail",
        "JP7.6-8 = GND (common); JP8.1 = 1117 out \u2192 JP8.2 = VCC rail",
        "Recommended: XM64 Mini-USB power (5 V \u2192 onboard 1117 \u2192 3.3 V),",
        "keep JP8 fitted. OR external current-limited 3.3 V on JP7.3-5/GND",
        "with JP8 removed (no backfeed). Never connect USB 5 V and",
        "external 3.3 V together; never connect Mega 5 V/VCC to XM64.",
    ], fill="#fff7f0", stroke="#8a4a1a")
    supply(svg, 1035, 610, 520, 118, "+3.3 V (XM64 VCC rail)",
           "XM64 Mini-USB power (5 V \u2192 onboard 1117 LDO \u2192 3.3 V, JP8 fitted) or external current-limited 3.3 V on JP7 pins 3-5/GND with JP8 removed. Feeds TXS0108E VCCA/OE (JTAG only); common GND; never Mega 5 V on VCCA.")
    finish("xm64_jtag_wiring", svg, "XM64 JTAG", [
        "Target: Barion XM64, ATxmega128A3U (3.3 V). IDs: sig 1E 97 42, avrdude -p x128a3u, JTAG part 0x9742, IDCODE 0x?974203F. XMEGA JTAG programming/read + IDCODE only; no classic OCD/boundary scan; ATmegaProg target validation pending.",
        "TXS0108E (JTAG / optional PDI_CLK ONLY): VCCA = XM64 3.3 V rail (JP7.3-5 / SV1.2); VCCB = Mega 5V pin only; OE \u2192 VCCA 3.3 V (10 k\u03a9 pull-up); GND common; 100 nF at VCCA + VCCB; module labels authoritative. NEVER use TXS0108E on PDI_DATA; PDI_DATA uses BSS138/2N7002 (xm64_pdi_wiring).",
        "JTAG channels: Ch3 B3\u2194D4 (TCK)/A3\u2194JP3.7 PB6 (MCU 12); Ch4 B4\u2194D5 (TMS)/A4\u2194JP3.5 PB4 (MCU 10); Ch5 B5\u2194D6 (TDI)/A5\u2194JP3.6 PB5 (MCU 11); Ch6 A6\u2194JP3.8 PB7 (TDO, MCU 13)/B6\u2194D7 (TDO in, 5 V). JP3 = bottom-edge rightmost 8-pin header, silkscreen 0\u21927 = PB0..PB7 = pins 1..8; pins 1-4 unused.",
        "Power: XM64 Mini-USB (JP8 fitted, 1117\u21923.3 V) OR external current-limited 3.3 V on JP7.3-5/GND with JP8 removed; never both; never Mega 5 V/VCC to XM64; never 12 V; common GND. Enable: Fuse Byte 4 JTAGEN programmed + MCUCR.JTAGD clear (factory default; else use PDI).",
        "~250 kHz default (2 us), variant 2 (PDICOM). Custom client (SETMODE JTAG(1), ENTER, GET_IDCODE 0x50 0x10, READ_MEM, LEAVE) or verified AVRDUDE PR #2260 -c stk600jtag -p x128a3u; back up first; no fuse/lock writes without recovery. TXS serves JTAG Ch3-6 + optional PDI_CLK Ch1 (5/8); Ch2 NEVER PDI_DATA; test PDI first, one protocol at a time. Ref: docs/hardware/xm64_wiring.md.",
    ])


def draw_debugwire():
    svg = Svg("debugWIRE wiring \u2014 single-wire RESET/dW programming",
              "Bare dedicated D2/PE4 or shield IDC06 RESET J9 pin 5 (logical 44, PB4 via 4053) + external target VCC and 10-20 k\u03a9 pull-up")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 debugWIRE CONNECTIONS", ["Mega pin", "Signal / net", "Shield equivalent"], [
        ("D2 (PE4, logical 39)", "DW_DATA", "IDC06 RESET J9 pin 5 = logical 44 (PB4/D10 via 4053)"),
        ("\u2014", "VCC_TGT (external)", "external target VCC only (IDC06 pin 2 VTG is J10-selected +3V3/+5V; verify/isolate)"),
        ("GND", "GND (common)", "IDC06 GND pin 6"),
    ], [0.29, 0.28, 0.43])
    connector(svg, 1035, 140, 520, "TARGET \u2014 debugWIRE DEVICE", ["Target pin / net", "Connect", "Notes"], [
        ("RESET / dW", "DW_DATA", "single-wire open-drain, never driven high"),
        ("VCC / AVCC", "VCC_TGT", "external 3.3 V or 5 V per part"),
        ("GND", "GND", "common ground"),
    ], [0.30, 0.24, 0.46])
    block(svg, 610, 150, 380, "REQUIRED EXTERNAL COMPONENTS", [
        "10-20 k\u03a9 pull-up from RESET/dW to target VDD",
        "(datasheet requires >=10 k\u03a9; firmware uses no",
        "internal pull-up and never drives the line high).",
        "Remove any capacitor on RESET and disconnect",
        "all external reset sources/drivers.",
        "Do not tie RESET directly to VCC.",
    ])
    resistor(svg, 700, 370, 500, "10-20 k\u03a9 pull-up")
    svg.line(700, 370, 720, 370, "#111111", 2)
    svg.line(700, 500, 720, 500, "#111111", 2)
    net_tag(svg, 720, 370, "VCC_TGT")
    net_tag(svg, 720, 500, "DW_DATA")
    cap(svg, 860, 370, 500, "100 nF decoupling")
    svg.line(860, 370, 880, 370, "#111111", 2)
    net_tag(svg, 880, 370, "VCC_TGT")
    ground(svg, 860, 500)
    supply(svg, 610, 555, 380, 115, "3.3 V / 5 V", "External target VDD only; Mega never drives target VCC.")
    finish("debugwire_wiring", svg, "debugWIRE", [
        "Bare: connect dedicated D2/PE4 to target RESET/dW, add an external 10-20 k\u03a9 pull-up to target VDD, and supply target VCC externally (3.3 V or 5 V per part) with common ground. Shield uses IDC06 RESET J9 pin 5 = logical 44 (PB4/D10 through 4053 U2 Z1 RST->RSTH; not connector pin 1).",
        "Single-wire open-drain: the Mega only sinks the line low or releases it to input (no internal pull-up, never drives high), so the wiring is level-safe for 3.3 V parts when target VDD is 3.3 V.",
        "Target must have the DWEN fuse programmed and lock bits clear; remove any RESET capacitor and external reset source. The target clock must run (debugWIRE default baud = target clock/128).",
        "Built-in 54-signature/87-part table auto-identifies the part at ENTER from the 0xF3 signature and populates FLPAGESIZE, DW_DWDR_ADDR, DW_SPMCSR_ADDR, DW_EEPROM_REGS, DW_SPM_PC, DW_RAMPZ_ADDR and EEPROM page size/mode with zero per-device SET_PARAM calls (host SET_PARAM overrides win; unknown parts keep host-supplied values; ATtiny2313/ATtiny2313A probe DWDR 0x1F/0x27).",
        "debugWIRE supports signature/ID, CPU registers/SREG/SP/PC, SRAM, full debugger/OCD extension v1 (DW_* 0x20-0x2B: halt/continue/step/reset, PC read/write, run-to comparator, EXEC_INSTR, WAIT_STOP, software BREAK breakpoints) and GDB RSP stub tools/avr_dw_gdbstub.py. Flash page erase/program/readback via LPM/ELPM+SPM/DWDR supports >64 KiB with DW_RAMPZ_ADDR=0x14 and full 16-bit DW_SPM_PC; partial/unaligned page writes use read-modify-write. EEPROM implements EEPM 00/01/10, page grouping, bounded EEPE ready polling/timeout and legacy delay. It cannot program fuses/lock bits/user signature and has no chip erase: LEAVE sends 0x06 to restore RESET/ISP, then use ISP/HVSP/HVPP and power-cycle after clearing DWEN.",
        "Host supplies timings/flags (DW_SPM_DELAY_MS 0x15, DW_EEPROM_DELAY_MS 0x16 0..50 ms default 5; DW_EEPROM_PAGE_SIZE 0x17, DW_EEPROM_MODE 0x1F, DW_EEPROM_READY_TIMEOUT_MS 0xE7) and overrides/unknown-part values; stock avrdude has no serial STK500v2 debugWIRE programmer type. Reference: docs/hardware/xprog_adapter.md and docs/protocol-reference.md; host-tested only, hardware bring-up pending.",
    ])


def draw_hvpp():
    svg = Svg("HVPP wiring \u2014 target-independent bare fixture D22-D40 + optional VCC switch",
              "Fixed-signal parallel fixture for any HVPP-capable AVR via a user-built passive adapter + external all-MOSFET RESET driver + optional D3/PE5 Q5/Q4 target-VCC switch")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 BARE HVPP FIXTURE SIGNALS", ["Mega pin", "Fixture signal / net", "Shield equivalent"], [
        ("D22-D29 (PA0-PA7)", "DATA0-DATA7", "ZIF profiles 1/3/6/7 via 4053"),
        ("D36 (PC1)", "PAGEL", "same"),
        ("D35 (PC2)", "XA1", "same"),
        ("D34 (PC3)", "XA0", "same"),
        ("D33 (PC4)", "BS1", "same"),
        ("D37 (PC0)", "BS2", "same"),
        ("D31 (PC6)", "OE", "same"),
        ("D32 (PC5)", "WR", "same"),
        ("D30 (PC7)", "RDY/BSY (input)", "same"),
        ("D38 (PD7)", "XTAL1", "same"),
        ("D3 (PE5, Arduino D3)", "VCC_SWITCH_EN (optional)", "\u2192 Q5/Q4 load switch (see right)"),
        ("D39 (PG2)", "RESET_12V_EN", "\u2192 reset driver Q2/Q1"),
        ("D40 (PG1)", "RESET_SINK_EN", "\u2192 reset driver Q3"),
        ("\u2014", "VDD_5V (external target)", "direct or via Q5/Q4 switch"),
        ("GND", "GND (common)", "shield common ground"),
    ], [0.29, 0.33, 0.38])
    connector(svg, 1035, 140, 520, "TARGET ADAPTER \u2014 HVPP TARGET", ["Adapter net", "Target DIP / package pin", "Notes"], [
        ("DATA0-7", "target D0-D7", "passive adapter mapping"),
        ("PAGEL / XA1 / XA0", "target control pins", "profiles 1/2/3/6/7 tables"),
        ("BS1 / BS2 / OE / WR", "target control pins", "shared pins on 20-pin parts"),
        ("RDY/BSY", "target RDY/BSY", "Mega input"),
        ("XTAL1", "target XTAL1", "pulsed during entry"),
        ("RESET \u2192 HVPP_Reset", "target RESET", "from D39/D40 reset driver ONLY"),
        ("VCC / AVCC", "target VCC / AVCC", "external 5 V or Q4 drain"),
        ("GND", "target GND", "common ground"),
    ], [0.30, 0.30, 0.40])
    block(svg, 610, 145, 380, "ALL-MOSFET RESET DRIVER (external)", [
        "Q1 IRF9540N/IRF4905 P-MOSFET high-side:",
        "  S -> external +12 V reset rail, D -> R4 100 \u03a9",
        "  -> HVPP_Reset; Q2 IRLZ44N drives Q1 gate",
        "  from D39 (R1/R2 gate bias).",
        "Q3 IRLZ44N low-side sink from D40 via R7/R8:",
        "  D -> R6 330 \u03a9 0.5 W -> HVPP_Reset.",
        "R5 10 k\u03a9 pull-up to target +5 V VDD.",
        "Reference: docs/hardware/bare_reset_driver.svg/.pdf",
    ], line_h=18)
    block(svg, 610, 410, 380, "PASSIVE PACKAGE ADAPTER (user-built)", [
        "Profile 1: DIP28 (ATmega48/88/168/328 family)",
        "Profile 2/3: DIP20 (ATtiny2313/4313, ATtiny26/261/461/861;",
        "  shared PAGEL/BS1 and XA1/BS2 pads)",
        "Profile 6/7: DIP40 (ATmega16/32/8535/164/324/644/1284,",
        "  ATmega162/8515); ATmega64A/64 64-lead pins in left block.",
        "Host must upload the part-specific 32-byte pp_controlstack.",
    ], fill="#f7f2ff", stroke="#5a3a88", line_h=18)
    supply(svg, 610, 595, 380, 105, "+5 V / +12 V", "External target VDD (+5 V, direct or via Q5/Q4 switch) + separate +12 V reset rail (max 0.10 A).")
    block(svg, 45, 630, 520, "ATmega64A 64-LEAD HVPP ADAPTER EXAMPLE (DS8160)", [
        "DATA0..7: pins 10-17 (PB0..PB7); PAGEL 32, XA1 31, XA0 30",
        "BS1 29, BS2 51, OE 27, WR 28, RDY/BSY 26 (input), XTAL1 24",
        "RESET 20 \u2192 HVPP_Reset ONLY; VCC 21,52 + AVCC 64 \u2192 target VDD",
        "GND 22,53,63 common; 100 nF at VCC/AVCC; PEN 1 unconnected",
        "Generic alt entry (RSTDISBL or External Crystal/RC fuses, DS8160",
        "  31.6.1): D3/PE5 VCC switch + PARAM_HVPP_ENTRY_ALT=1; or set",
        "  External Clock CKSEL=0000 via ISP/JTAG before normal HVPP entry.",
    ], fill="#f7f2ff", stroke="#5a3a88", line_h=18)
    block(svg, 1035, 445, 520, "OPTIONAL TARGET-VCC SWITCH (D3/PE5, HVPP/HVSP toggleVtg)", [
        "Q5 N-MOSFET (2N7002/BSS138/IRLZ44N): G \u2190 D3 via R13 1 k\u03a9;",
        "  R14 100 k\u03a9 pull-down; S \u2192 GND; D \u2192 R16 100 \u03a9 \u2192 Q4 gate.",
        "Q4 P-MOSFET (AO3401A/IRLML6402/IRF9540N/IRF4905):",
        "  S \u2192 external target VDD (+5 V typ.); R15 10 k\u03a9 S-G;",
        "  D \u2192 switched target VCC/AVCC (example: ATmega64A 21,52,64).",
        "Build: -DATMEGAPROG_BARE_VCC_SWITCH=1 (reference is active-high:",
        "  D3 HIGH = VCC ON); active-low switch adds",
        "  -DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1 (D3 LOW = ON).",
        "C1 100 nF at target VCC/AVCC; full schematic: bare_vcc_switch.svg",
    ], line_h=18)
    finish("hvpp_wiring", svg, "HVPP", [
        "Bare HVPP is target-independent: D22-D40 carry fixed fixture signals; optional D3/PE5 drives the external Q5/Q4 target-VCC switch (bare_vcc_switch.svg; active-high reference; ACTIVE_LOW macro for active-low boards). 64-lead example: block above.",
        "Target RESET connects only to HVPP_Reset from the external D39/D40 all-MOSFET reset driver; never connect 12 V, HVPP_Reset or D39/D40 to a Mega GPIO or target logic pin.",
        "External target VDD (+5.00 V) is required and never driven by the Mega; with the optional Q5/Q4 switch fitted it feeds target VCC/AVCC through Q4 drain. The reset driver needs a separate +12 V rail (current limit ~0.10 A). Common ground is mandatory.",
        "Generic HVPP alternate entry: RSTDISBL or External Crystal/RC fuses (DS8160 31.6.1) need the D3/PE5 VCC switch + PARAM_HVPP_ENTRY_ALT=1, or External Clock CKSEL=0000. Bench example: ATmega64A lfuse=0xBF PASS 2026-12-31 on stock 115200 + custom 1 Mbaud (Q2.3/Q2.4/Q2.5-HVPP/Q2.10).",
        "Shield HVPP uses its built-in ZIF40 socket, 4053 HV routing, 12 V switch and VCC switching (package profiles 1/2/3/6/7); no external adapter is needed for DIP targets. The shield has no 64-pin ZIF for ATmega64A/64; use the bare fixture or generic ISP wiring.",
        "Host supplies the part-specific 32-byte pp_controlstack (avrdude stk500pp); one target on HVPP_Reset at a time; scope-check D39/D40/HVPP_Reset first. Refs: bare_reset_driver.md, bare_all_protocols_wiring.md 1, atmega64a_hvpp_validation.md, bringup_checklist.md.",
    ])


def draw_hvsp():
    svg = Svg("HVSP wiring \u2014 direct HVSP header D44-D49/A8 + reset driver",
              "Bare direct header for 8-pin (profile 12) and 14-pin (profile 13) HVSP parts via a passive adapter + external target VDD")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 BARE HVSP HEADER", ["Mega pin", "Signal / net", "Shield equivalent"], [
        ("D44 (PL5, logical 31)", "HVSP_SCI", "ZIF profiles 4/5 via 4053"),
        ("D45 (PL4, logical 32)", "HVSP_SDI / PEN0", "same"),
        ("D46 (PL3, logical 33)", "HVSP_SII / PEN1", "same"),
        ("D47 (PL2, logical 34)", "HVSP_SDO / PEN2 (input)", "same"),
        ("D48 (PL1, logical 35)", "HVSP_PEN0 (14-pin)", "profile 13"),
        ("D49 (PL0, logical 36)", "HVSP_PEN1 (14-pin)", "profile 13"),
        ("A8/D62 (PK0, logical 37)", "HVSP_PEN2 (14-pin)", "profile 13"),
        ("A9/D63 (PK1, logical 38)", "HVSP_PEN3 (reserved, input)", "\u2014"),
        ("D39/D40", "12V_EN / SINK_EN", "\u2192 reset driver HVPP_Reset"),
        ("\u2014", "VDD_5V (external target)", "shield switched 5 V"),
        ("GND", "GND (common)", "shield common ground"),
    ], [0.30, 0.31, 0.39])
    connector(svg, 1035, 140, 520, "TARGET \u2014 HVSP DIP8 / DIP14 ADAPTER", ["Signal", "DIP8 profile 12", "DIP14 profile 13"], [
        ("RESET / dW", "pin 1 \u2192 HVPP_Reset", "pin 4 \u2192 HVPP_Reset"),
        ("SCI", "pin 2 \u2190 D44", "pin 2 \u2190 D44"),
        ("SDI", "pin 5 \u2194 D45", "pin 7 \u2194 D45"),
        ("SII", "pin 6 \u2194 D46", "pin 8 \u2194 D46"),
        ("SDO", "pin 7 \u2190 D47 (input)", "pin 9 \u2190 D47 (input)"),
        ("PEN0", "pin 5 = D45", "pin 13 \u2190 D48"),
        ("PEN1", "pin 6 = D46", "pin 12 \u2190 D49"),
        ("PEN2", "pin 7 = D47", "pin 11 \u2190 A8/D62"),
        ("VCC", "pin 8 external +5 V", "pin 1 external +5 V"),
        ("GND", "pin 4 common", "pin 14 common"),
        ("unused", "pin 3 XTAL2 NC", "pins 3,5,6,10 NC"),
    ], [0.25, 0.37, 0.38])
    block(svg, 610, 145, 380, "RESET DRIVER + PROFILE SELECTION", [
        "Target RESET connects to HVPP_Reset from the",
        "external D39/D40 all-MOSFET reset driver",
        "(Q1 IRF9540N/IRF4905 high-side, Q2/Q3 IRLZ44N).",
        "Profile 12 (default, 8-pin wiring): D44 SCI,",
        "D45 SDI, D46 SII, D47 SDO; D48/D49/A8 inputs.",
        "Profile 13 (build -DATMEGAPROG_BARE_HVSP_PACKAGE=13):",
        "adds PEN0=D48, PEN1=D49, PEN2=A8; D47 SDO.",
        "ATtiny15L 16-pulse SCI mode is auto-selected",
        "by HVSP ENTER latchCycles >= 16 (host t15).",
    ], line_h=18)
    supply(svg, 610, 560, 380, 110, "+5 V / +12 V", "External target VDD (+5 V) + +12 V reset rail; common ground.")
    finish("hvsp_wiring", svg, "HVSP", [
        "Bare HVSP uses the direct header D44-D49/A8 plus the shared HVPP_Reset output from the external D39/D40 reset driver; target VCC must be external +5.00 V and RESET must never connect to a Mega GPIO.",
        "Profile 12 (default) maps an 8-pin DIP/SOIC HVSP part: SCI=D44(pin2), SDI=D45(pin5), SII=D46(pin6), SDO=D47(pin7), RESET=HVPP_Reset(pin1), VCC=pin8, GND=pin4.",
        "Profile 13 (built with -DATMEGAPROG_BARE_HVSP_PACKAGE=13) maps a 14-pin part: SCI=D44(pin2), SDI=D45(pin7), SII=D46(pin8), SDO=D47(pin9), PEN0=D48(pin13), PEN1=D49(pin12), PEN2=A8/D62(pin11), RESET=HVPP_Reset(pin4), VCC=pin1, GND=pin14.",
        "Any HVSP-capable part can be wired to either direct header preset through a passive adapter; the presets are fixture pin positions, not target restrictions. ATtiny15L uses the profile-12 pins with 16-pulse SCI mode selected by the host ENTER latchCycles.",
        "Shield uses ZIF40 profiles 4/5 with built-in 4053 HV routing; no external header wiring is needed. Add a 100 nF decoupling capacitor at target VCC/GND; keep the reset driver connected to one target at a time.",
        "Reference: docs/hardware/bare_reset_driver.md, docs/hardware/bare_all_protocols_wiring.md \u00a74, docs/protocol-reference.md. Host-tested only; hardware bring-up pending.",
    ])


def draw_bare_vcc_switch():
    svg = Svg("Bare optional target-VCC load switch \u2014 D3/PE5 (HVPP/HVSP toggleVtg)",
              "External all-MOSFET high-side switch gating the external target VDD supply; -DATMEGAPROG_BARE_VCC_SWITCH=1 (active-high reference; ACTIVE_LOW macro for active-low switch)")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 CONTROL AND SUPPLY NETS", ["Mega pin", "Signal / net", "Notes"], [
        ("D3 (PE5)", "VCC_SWITCH_EN", "Arduino D3; optional; polarity via ACTIVE_LOW"),
        ("GND", "GND (common)", "Mega GND, Q5 source, external VDD supply GND"),
        ("\u2014", "VDDU_EXT", "External target VDD (+5 V); limit ~0.10 A"),
        ("\u2014", "VCC_TGT_SW", "Switched VCC/AVCC (Q4 drain) + 100 nF C1"),
    ], [0.24, 0.24, 0.52])
    connector(svg, 1035, 140, 520, "LOAD SWITCH \u2014 REFDES / CONNECTIONS", ["Ref", "Part / value", "Connections"], [
        ("Q5", "2N7002 / BSS138 / IRLZ44N", "N-MOSFET: G\u2190R13/D3; S\u2192GND; D\u2192R16"),
        ("Q4", "AO3401A/IRLML6402/IRF9540N", "P-MOS: S\u2192VDDU_EXT; G\u2190R15/R16; D\u2192VCC"),
        ("R13", "1 k\u03a9", "D3 (PE5) \u2192 Q5 gate"),
        ("R14", "100 k\u03a9", "Q5 gate pull-down (off when D3 Hi-Z)"),
        ("R15", "10 k\u03a9", "Q4 gate-source pull-up to VDDU_EXT"),
        ("R16", "100 \u03a9", "Q5 drain \u2192 Q4 gate"),
        ("C1", "100 nF ceramic", "VCC_TGT_SW\u2192GND near target VCC/AVCC"),
    ], [0.11, 0.33, 0.56])
    block(svg, 610, 145, 380, "OPERATION (FIRMWARE + HARDWARE)", [
        "Default build: hasVccSwitch=false, D3 untouched,",
        "logical VCC 19 stays a no-op placeholder.",
        "Reference build -DATMEGAPROG_BARE_VCC_SWITCH=1",
        "  is active-high: frontendInit() D3 HIGH -> Q5/Q4 on.",
        "  HVPP/HVSP ENTER toggleVtg != 0:",
        "    D3 LOW (VCC off) -> powerOffDelay ms -> D3 HIGH (on).",
        "  toggleVtg == 0: VCC stays on (no off pulse).",
        "Active-low external switch: add",
        "  -DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1",
        "  (init/ON = D3 LOW; OFF = D3 HIGH; do NOT use with",
        "  the active-high Q5/Q4 circuit above).",
        "D3 off/Hi-Z -> Q4 off; Mega never drives VCC directly.",
    ], line_h=18)
    block(svg, 610, 435, 380, "SAFETY / LIMITS", [
        "External target VDD remains the ONLY target power source;",
        "the Mega only switches Q5/Q4 gate drive on D3/PE5.",
        "Choose Q4 logic-level with VGS >= max target VDD and",
        "VDS >= external target VDD; verify pinout before use.",
        "Do NOT route this switch output to 12 V RESET/HVPP_Reset.",
        "For 3.3 V targets use a level-safe P-MOSFET/load switch",
        "and keep common ground; never connect target VCC to D3.",
        "Active-high: off when D3 Hi-Z (R14/R15); init turns it on.",
        "Logical XPROG/TPI/PDI/UPDI/JTAG VCC 19 remains a no-op.",
    ], fill="#fff7f0", stroke="#8a4a1a", line_h=18)
    supply(svg, 610, 670, 380, 115, "+5 V ext. target VDD",
           "Switched to VCC_TGT_SW by Q4 (drain); use level-safe parts for 3.3 V targets.")
    finish("bare_vcc_switch", svg, "VCC switch (optional)", [
        "Optional circuit: external target-VCC load switch on free D3/PE5 so HVPP/HVSP ENTER honors AVR068 toggleVtg/powerOffDelay and enables generic HVPP alternate entry (PARAM_HVPP_ENTRY_ALT=1, DS8160 31.6.1) for any HVPP AVR with RSTDISBL or External Crystal/RC clock fuses.",
        "Build: add -DATMEGAPROG_BARE_VCC_SWITCH=1 to bare_mega2560_stock / bare_mega2560_custom build_flags (default 0 leaves D3 untouched, hasVccSwitch=false, target VDD permanently on). Reference circuit above (Q5 N-MOSFET + Q4 P-MOSFET) is active-high: D3 HIGH = target VCC ON.",
        "Active-low external switch: also add -DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1 (firmware D3 LOW = ON, HIGH = OFF); use it only with an active-low switch, never with the active-high Q5/Q4 circuit above. The Mega never drives target VCC directly.",
        "Behavior: frontendInit() turns the switch ON (transparent for ISP/TPI/PDI/UPDI/JTAG and HVPP/HVSP toggleVtg=0). ENTER with toggleVtg!=0: VCC off, powerOffDelay ms, VCC on; alternate entry applies VCC and +12 V RESET together via D39/D40.",
        "Shield uses ZIF VCC1/VCC2 (drivesVcc=true), not D3. Pin maps: bare_all_protocols_wiring.md 1.2. Host-tested (test_frontend_bare_vcc.cpp) and bench-validated for generic HVPP alternate entry on an ATmega64A example (2026-12-31, P2 stock 115200 + P1 custom 1 Mbaud).",
    ])


def draw_discharge_sink():
    svg = Svg("PARAM_DISCHARGEDELAY external switched 510 \u03a9 reset discharge sink \u2014 D17/PH0",
              "AVR079 11.8: switch 510 \u03a9 from target RESET/TPI RESET to GND for PARAM_DISCHARGEDELAY ms on each RESET toggle (same D17/PH0 on shield and bare)")
    connector(svg, 45, 140, 520, "MEGA 2560 \u2014 DISCHARGE CONTROL", ["Mega pin", "Signal / net", "Notes"], [
        ("D17 (PH0, both frontends)", "DISCHARGE_EN", "Free pin (not ZIF/IDC06/4053/keys/LED/D13/PB7/VTG/I2C/XPROG/JTAG/ISP/HVSP); init input low = sink OFF"),
        ("GND", "GND (common)", "Mega GND, Q1 emitter/source, target GND"),
        ("\u2014", "RESET_TGT", "TPI RESET only: shield XPROG_PIN_RESET = ZIF pin 4/PF4 (logical 4); bare D43. Not IDC06 reset and never 12 V HVPP_Reset"),
    ], [0.28, 0.24, 0.48])
    connector(svg, 1035, 140, 520, "EXTERNAL SWITCH \u2014 REFDES / CONNECTIONS", ["Ref", "Part / value", "Connections"], [
        ("Q1", "2N3904 / BC547 NPN or BSS138/2N7002 N-MOSFET", "NPN: B \u2190 R1, C \u2192 R2, E \u2192 GND; NMOS: G \u2190 R1, D \u2192 R2, S \u2192 GND"),
        ("R1", "1 k\u03a9 (series base/gate)", "D17/PH0 \u2192 Q1 base (or 100 \u03a9 gate for logic-level NMOS if fitted)"),
        ("R2", "510 \u03a9 0.5 W", "Q1 collector/drain \u2192 target RESET/TPI RESET line"),
        ("R3", "100 k\u03a9 pull-down", "D17/PH0 \u2192 GND (keeps Q1 OFF while D17 is input/Hi-Z)"),
        ("R4", "optional 100 nF", "Reset capacitor to ground (the C the 510 \u03a9 discharges; t > 510 \u03a9 \u00d7 C)"),
    ], [0.13, 0.37, 0.50])
    block(svg, 610, 145, 380, "OPERATION (FIRMWARE + HARDWARE)", [
        "frontendInit()/Disconnect(): D17 input LOW -> Q1 OFF.",
        "TPI RESET toggle (PARAM_DISCHARGEDELAY != 0):",
        "  1. release RESET pin drive (input high-Z)",
        "  2. frontendDischarge(true): D17 output HIGH,",
        "     Q1 ON -> 510 \u03a9 pre-discharges C_reset to GND",
        "  3. halDelayMs(PARAM_DISCHARGEDELAY)",
        "  4. frontendDischarge(false): D17 input low, Q1 OFF",
        "  5. drive new RESET level push-pull (no series R)",
        "DISCHARGE-ONLY: the 510 \u03a9 sink is a shunt to GND",
        "while RESET is released; it is NOT in series with",
        "the push-pull RESET driver, so the recharge edge",
        "current is not limited (AVR079 11.8 higher-resistance",
        "toggle interval is only partially emulated).",
        "PARAM_DISCHARGEDELAY = 0: sink never turned on, no delay.",
        "Use t > 510 \u03a9 \u00d7 C_reset (AVR079 11.8).",
    ], line_h=18)
    block(svg, 610, 405, 380, "SAFETY / WIRING LIMITS", [
        "D17 is a 5 V logic output only; never connect D17",
        "directly to target RESET or to 12 V HVPP_Reset.",
        "The 510 \u03a9 resistor is in the target line to GND",
        "through Q1 (pre-discharge current limited); do not omit R2.",
        "Shield TPI reset node = XPROG_PIN_RESET = ZIF pin 4 (PF4, logical 4);",
        "bare TPI reset = D43 (logical 23). IDC06 reset (J9 pin 5) is ISP/",
        "debugWIRE, not TPI. TPI target line must be high-Z when sink is on:",
        "firmware releases its RESET drive first.",
        "Do not use the HVPP/HVSP 12 V reset driver node.",
    ], fill="#fff7f0", stroke="#8a4a1a", line_h=18)
    resistor(svg, 700, 700, 840, "R2 510 \u03a9")
    ground(svg, 700, 840, "GND")
    net_tag(svg, 590, 700, "Q1 collector/drain")
    net_tag(svg, 815, 700, "RESET_TGT (target RESET / TPI RESET)")
    finish("discharge_sink", svg, "RESET discharge sink (optional external circuit)", [
        "AVR069 3.4.10 / AVR079 11.8 PARAM_DISCHARGEDELAY describes a reset line with higher resistance for each toggle (a 510 \u03a9 resistor switched in; t > 510 \u03a9 \u00d7 C) to limit discharge/recharge current. This firmware/circuit implements the discharge phase only: a switched 510 \u03a9 SHUNT to GND that pre-discharges the reset capacitor while the RESET driver is released; it is NOT a 510 \u03a9 series resistor in the push-pull RESET path, so the subsequent active recharge edge is driven directly without current limiting. Firmware drives D17/PH0 via frontendDischarge() on both frontends; D17 is free of all protocol/UI pins and starts input/low.",
        "Circuit: D17/PH0 -> R1 1 k\u03a9 -> NPN base (2N3904/BC547) or logic-level N-MOSFET gate (BSS138/2N7002); emitter/source -> GND; collector/drain -> R2 510 \u03a9 0.5 W -> target TPI RESET line. R3 100 k\u03a9 from D17 to GND keeps Q1 off when D17 is input/Hi-Z. Optional target reset capacitor C discharges through R2 (t ~ 510 \u03a9 \u00d7 C) during the delay.",
        "Sequence per TPI RESET toggle with PARAM_DISCHARGEDELAY != 0: release RESET drive (high-Z), D17 high (Q1 on) for the programmed milliseconds so the 510 \u03a9 shunt pre-discharges the reset node, D17 released (Q1 off), then drive the new RESET level push-pull. Delay 0 bypasses the sink; frontendInit/frontendDisconnect leave D17 input low.",
        "Shield TPI reset node: XPROG_PIN_RESET = ZIF socket pin 4 (PF4, logical 4, via 4053 U3 Z channel) - wire the sink there. IDC06 RESET (J9 pin 5, logical 44/PB4 via 4053 U2) is the ISP/debugWIRE reset, not the TPI reset. Bare TPI RESET is D43 (logical 23). Never use the 12 V HVPP/HVSP HVPP_Reset node. This is an external add-on circuit; without it the firmware still toggles RESET normally and PARAM_DISCHARGEDELAY=0 does no delay.",
        "Host tests: test_frontend_shield.cpp / test_frontend_bare.cpp assert D17/PH0 init low, glitch-free on/off sequence and release; test_stk500v2_completeness.cpp asserts sink-on -> DelayMs -> sink-off -> RESET write ordering for TPI ENTER/LEAVE and delay-0 bypass. Hardware bring-up pending.",
    ])


def main():
    draws = [
        ("isp_wiring", draw_isp),
        ("hvpp_wiring", draw_hvpp),
        ("hvsp_wiring", draw_hvsp),
        ("bare_vcc_switch", draw_bare_vcc_switch),
        ("tpi_wiring", draw_tpi),
        ("tpi_usart_fast_path", draw_tpi_usart),
        ("pdi_wiring", draw_pdi),
        ("pdi_usart_fast_path", draw_pdi_usart),
        ("updi_wiring", draw_updi),
        ("updi_hv_wiring", draw_updi_hv),
        ("jtag_wiring", draw_jtag),
        ("xm64_pdi_wiring", draw_xm64_pdi),
        ("xm64_jtag_wiring", draw_xm64_jtag),
        ("debugwire_wiring", draw_debugwire),
        ("discharge_sink", draw_discharge_sink),
    ]
    render_enabled = "--no-render" not in sys.argv
    chrome = find_chrome() if render_enabled else None
    failures = []
    for i, (name, fn) in enumerate(draws, 1):
        fn()
        if not render_enabled:
            print(f"[{i}/{len(draws)}] {name}.svg (SVG only; --no-render)")
            continue
        if chrome is None:
            print(f"[{i}/{len(draws)}] {name}.svg (rendered: SKIPPED, Chrome not found)",
                  file=sys.stderr)
            continue
        try:
            render(name, chrome)
            print(f"[{i}/{len(draws)}] {name}.svg + .png + .pdf")
        except Exception as exc:
            failures.append((name, str(exc)))
            print(f"[{i}/{len(draws)}] {name}.svg ERROR: {exc}", file=sys.stderr)
    if not render_enabled:
        print("SVG generation complete (PNG/PDF rendering skipped by --no-render).")
        return 0
    if chrome is None:
        print("ERROR: PNG/PDF rendering requested but Chrome/Chromium was not found. "
              "Set CHROME to the browser executable, add Chrome/Chromium to PATH, "
              "or pass --no-render to write SVG sources only.", file=sys.stderr)
        return 1
    if failures:
        print(f"ERROR: {len(failures)} render(s) failed: " +
              ", ".join(n for n, _ in failures), file=sys.stderr)
        return 1
    print(f"PNG/PDF renders complete ({len(draws)} diagrams).")
    return 0


if __name__ == "__main__":
    sys.exit(main() or 0)
