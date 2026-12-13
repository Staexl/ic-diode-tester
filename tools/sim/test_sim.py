#!/usr/bin/env python3
"""Build the PC simulator from the real firmware and run regression scenarios.

    python3 tools/sim/test_sim.py           # needs g++ (Linux / macOS / WSL / MinGW)
    python3 tools/sim/test_sim.py -v        # also print every debug transcript

Exit code 0 = all scenarios pass. Run after every firmware change.
The sim solves the whole board (see sim_main.cpp); FAULT=... moves one wire, and the `debug` scenarios
check that the firmware names that wire.
"""
import os
import queue
import re
import subprocess
import sys
import threading
from pathlib import Path

HERE = Path(__file__).resolve().parent
INO = HERE.parent.parent / "firmware" / "diode_tester" / "diode_tester.ino"
BIN = HERE / ("sim.exe" if os.name == "nt" else "sim")
VERBOSE = "-v" in sys.argv


def build():
    srcs = [INO, HERE / "sim_main.cpp", HERE / "mock" / "Arduino.h", HERE / "mock" / "EEPROM.h"]
    if BIN.exists() and BIN.stat().st_mtime > max(s.stat().st_mtime for s in srcs):
        return
    cmd = ["g++", "-std=gnu++11", "-O1", "-w", f"-I{HERE / 'mock'}", "-include", "Arduino.h",
           "-x", "c++", str(INO), "-x", "none", str(HERE / "sim_main.cpp"), "-o", str(BIN)]
    subprocess.run(cmd, check=True)


class Sim:
    """One simulated board. Lines from the firmware are read with a timeout, so a firmware that waits
    for input nobody sends fails the test instead of hanging it."""

    def __init__(self, **env):
        e = dict(os.environ, **{k: str(v) for k, v in env.items()})
        self.p = subprocess.Popen([str(BIN)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, env=e, bufsize=1)
        self.q = queue.Queue()
        threading.Thread(target=self._pump, daemon=True).start()
        while not self.line().startswith("# ready"):
            pass

    def _pump(self):
        for line in self.p.stdout:
            self.q.put(line.rstrip("\r\n"))
        self.q.put(None)

    def line(self, timeout=20):
        try:
            line = self.q.get(timeout=timeout)
        except queue.Empty:
            raise TimeoutError("firmware waits for input the test doesn't give")
        if line is None:
            raise EOFError("sim exited")
        return line

    def send(self, *lines):
        for t in lines:
            self.p.stdin.write(t + "\n")
        self.p.stdin.flush()

    def cmd(self, text):
        self.send(text)
        out = []
        while True:
            line = self.line()
            if line == "# done" or line.startswith("!truth"):
                return out + ([line] if line.startswith("!truth") else [])
            out.append(line)

    def v(self, node):                                  # what a meter shows on that node, to GND
        self.send("!v " + node)
        while True:
            line = self.line()
            if line.startswith("!v "):
                return float(line[3:])

    def truth(self):
        i, v = re.findall(r"[-\d.]+", self.cmd("!truth")[-1].split("I=")[1])[:2]
        return float(i), float(v)

    def close(self):
        self.p.stdin.close()
        self.p.wait()


def result(lines):
    return next((l.split(":", 1)[1].strip() for l in lines if l.startswith("# RESULT")), None)


def rows(lines):
    return [l.split(",") for l in lines if l[:1].isdigit()]


FAILS = []


def check(name, ok, detail=""):
    print(f"{'PASS' if ok else 'FAIL'}  {name}" + (f"  ({detail})" if detail else ""))
    if not ok:
        FAILS.append(name)


# ---------------- debug: a scripted person answering every prompt ----------------
# debug point name -> sim node (what the person touches)
POINTS = [("- rail", "G"), ("+ rail", "VP"), ("LM358 pin 8", "VP"), ("LM358 pin 4", "G"),
          ("A row", "AROW"), ("R2's D9 end", "D9"), ("R2-R3 joint", "N1"), ("LM358 pin 3", "N2"),
          ("LM358 pin 2", "PIN2"), ("LEFT leg", "E"), ("MIDDLE leg", "B"), ("LM358 pin 1", "PIN1"),
          ("RIGHT leg", "C"), ("resistor's A leg", "AROW"), ("resistor's K leg", "KROW"),
          ("R8's leg", "R8K"), ("LM358 pin 5", "P5"), ("LM358 pin 6", "P6"), ("LM358 pin 7", "OUT"),
          ("probe's metal tip", "PROBE")]
PROMPT = re.compile(r"^# \d+\. (.+): expect ")


def run_debug(mode, vcc=5.1, dut="open", typed=None, **env):
    """`debug` start to finish: a = A2 test lead, m = meter typed in. Returns (transcript, problems).
    dut = what sits in the DUT spot at the start (the person is told to empty it; "1n4148" = they forgot).
    typed = {point name: volts} the person types instead of the sim's value (meter mode): real-board replays."""
    typed = typed or {}
    s = Sim(DUT=dut, VCC_ACT=vcc, **env)
    s.send("debug")
    out = []
    while True:
        line = s.line()
        if line.startswith("!v "):
            continue
        out.append(line)
        if line == "# done":
            break
        m = PROMPT.match(line)
        if m:
            key, node = next((key, n) for key, n in POINTS if key in m.group(1))
            if mode == "a":
                s.send("!lead " + node, "")
            else:
                s.send(f"{typed[key] if key in typed else s.v(node):.3f}")
        elif line.startswith("#  m = meter"):
            s.send(mode)
        elif "Uno's 5V pin" in line:
            s.send(f"{vcc}")
        elif line.startswith("# its value in ohm"):
            s.send("!dut r970", "970")
        elif "touch the probe to the + rail" in line:
            s.send("!probe rail", "")
        elif "1N4148 instead of the resistor" in line:
            s.send("!probe air", "!dut 1n4148", "")
        elif line.startswith("# A2 lead on its stripe leg"):
            s.send("!lead KROW", "")
        elif line.startswith("# meter ACROSS it"):
            s.send(f"{s.v('AROW') - s.v('KROW'):.3f}")
        elif line.startswith("# meter in DIODE mode"):
            s.send("0.633")                             # the team meter: 0.653 mA into 970 ohm
        elif "empty the DUT spot, probe in the air" in line:
            s.send("!dut open", "!probe air", "")
        elif "go on anyway" in line:
            s.send("")
    problems = [l[5:] for l in out if l.startswith("#  - ")]
    if any("no problems found" in l for l in out):
        problems = []
    if VERBOSE:
        print("\n".join("    | " + l for l in out))
    return s, out, problems


# FAULT -> words the first problem in the debug result must contain, and `also` words that must appear too.
FAULTS = [
    ("k_on_base", "MIDDLE leg (base): move it"),
    ("k_on_emitter", "LEFT leg (emitter): move it"),
    ("k_open", "no DUT current"),
    ("c_5v", "RIGHT leg line has ~5 V"),
    ("r8_off", "R8's leg not in the K row"),
    ("probe_open", "probe not connected"),
    ("probe_on_base", "probe on T1's base"),
    ("a0_open", "A0 wire loose"),
    ("a0_gnd", "A0 wire loose, or not in LM358 pin 7's line"),
    ("r6_open", "pin 5 low"),
    ("r6_on_k", "pin 5 low: R6's far leg"),                 # U2 balances, pin 7 ~0: v1.15 said "part ok"
    ("r6_on_k,r9_open", "pin 5 low", "R9 (pin 6 to 7)"),
    ("r7_open", "R7 doesn't reach GND"),
    ("r7_on_p6", "R7 doesn't reach GND"),                  # the board's 3rd v1.x run: pin 5 4.91 V, pin 6 2.58 V
    ("r9_open", "R9 (pin 6 to 7)"),
    ("pin1_open", "LM358 pin 1 not on T1's MIDDLE leg"),
    ("fb_open", "LM358 pin 2 not on T1's LEFT leg"),
    ("t1_reversed", "T1's E/C swapped"),
    ("r5_open", "R4/R5 don't reach GND"),
    ("r3_open", "R3 doesn't reach pin 3"),
    ("d9_open", "Uno D9 wire not in R2's row"),
    ("arow_open", "A row has no 5 V"),
    ("r1_short", "R1 shorted or too small"),
]


def main():
    build()

    # ---- measurement commands on this board (R1 324 ohm, 5.1 V: 1.57 mA max)
    s = Sim(VOS=0)
    out = s.cmd("sweep 0.05 1.5 10")
    r = rows(out)
    check("sweep: header + 10 rows", "i_set_mA,i_meas_mA,vf_V" in out and len(r) == 10)
    vf = [float(x[2]) for x in r]
    check("sweep: Vf rises with current", all(b > a for a, b in zip(vf, vf[1:])))
    check("test 1n4148 (ideal board)", result(s.cmd("test")) == "PASS")
    s.cmd("imax 0.5")
    got = result(s.cmd("test"))
    check("imax 0.5: the 1 mA point is skipped", got == "PASS (partial)", got)
    s.close()

    for dut, part, want in [("open", "1n4148", "FAIL"), ("reverse", "1n4148", "FAIL"),
                            ("short", "1n4148", "FAIL"), ("led", "led-red", "PASS"),
                            ("schottky", "schottky", "PASS")]:
        s = Sim(DUT=dut)
        got = result(s.cmd(f"test {part}"))
        check(f"test {part} with DUT={dut}", got == want, got)
        s.close()

    # ---- line endings: Serial Monitor (LF), PuTTY / Proteus terminal (CR), CRLF
    for name, end in (("LF", b"\n"), ("CR", b"\r"), ("CRLF", b"\r\n")):
        s = Sim()
        s.p.stdin.flush()
        s.p.stdin.buffer.write(b"cfg" + end + b"parts" + end + (b"\n" if end == b"\r" else b""))  # sim reads lines
        s.p.stdin.buffer.flush()
        got = [s.line() for _ in range(10)]               # cfg: 4 lines + done, parts: 4 lines + done
        check(f"commands end with {name}", sum(l == "# done" for l in got) == 2 and not any("err" in l for l in got))
        s.close()

    # ---- 5 % diff-amp mismatch, 4 mV offset, 4.90 V rail: wrong before calibration, right after
    bad = dict(R6E=1.03, R7E=0.98, R8E=0.97, R9E=1.02, VOS=0.004, VCC_ACT=4.90)
    s = Sim(**bad)
    check("mismatched board fails before cal", result(s.cmd("test")) == "FAIL")
    s.send("!dut r1000")                         # this mismatch clips the amp below Vf ~0.25 V: cal above it
    for c in ("0.4", "1.4"):                     # Vf first ...
        s.cmd(f"set {c}")
        s.cmd(f"calv {s.truth()[1]:.4f}")
    for c in ("0.4", "1.4"):                     # ... then current
        s.cmd(f"set {c}")
        s.cmd(f"cali {s.truth()[0]:.4f}")
    worst_i = worst_v = 0.0
    for c in (0.5, 0.7, 1.0, 1.3):
        row = rows(s.cmd(f"set {c}"))[0]
        ti, tv = s.truth()
        worst_i = max(worst_i, abs(float(row[0]) - ti) / ti)
        worst_v = max(worst_v, abs(float(row[2]) - tv))
    s.cmd("off")
    check("calibrated current within 1 %", worst_i < 0.01, f"worst {worst_i * 100:.2f} %")
    check("calibrated Vf within 3 mV", worst_v < 0.003, f"worst {worst_v * 1000:.1f} mV")
    s.send("!dut 1n4148")
    check("mismatched board passes after cal", result(s.cmd("test")) == "PASS")
    s.close()

    # ---- the real board's 2026-12-03 readings: which wiring explains them?
    real = {"empty, 0.65 mA": "OL", "probe on +": 0.621, "970 ohm, 1 mA": "OL", "K leg to GND": 0.98}
    for fault in ("none", "k_on_base"):
        s = Sim(DUT="open", FAULT=fault)
        a = float(rows(s.cmd("set 0.65"))[0][2])
        s.send("!probe rail")
        b = float(rows(s.cmd("meas"))[0][2])
        s.send("!probe air", "!dut r970")
        c = float(rows(s.cmd("set 1"))[0][2])
        k = s.v("KROW")
        s.cmd("off")
        s.close()
        print(f"      FAULT={fault:9s} empty 0.65 mA {a:.3f} | probe on + {b:.3f} | 970 ohm 1 mA {c:.3f} | K leg {k:.3f}")
        if fault == "k_on_base":
            check("K-on-base reproduces the real board (OL, 0.4-1.0 V, OL, K leg ~1 V)",
                  a >= 3 and 0.4 < b < 1.0 and c >= 3 and 0.85 < k < 1.15)
        else:
            check("a correctly wired board does not (probe on + ~0, 970 ohm ~0.98 V)", b < 0.15 and abs(c - 0.98) < 0.05)
    print(f"      real board               {real}")

    # ---- debug on a good board: no problems, then a working calibration
    for mode in ("a", "m"):
        s, out, probs = run_debug(mode, vcc=5.1, R1_ACT=330, VOS=0.003, R6E=1.02, R9E=0.98)
        check(f"debug ({'A2 lead' if mode == 'a' else 'meter'}): good board -> no problems",
              not probs and any("no problems found" in l for l in out), "; ".join(probs))
        s.send("!dut 1n4148")
        row = rows(s.cmd("set 1"))[0]
        ti, tv = s.truth()
        check(f"debug ({mode}): calibrated afterwards (1 mA within 2 %, Vf within 10 mV)",
              abs(float(row[0]) - ti) / ti < 0.02 and abs(float(row[2]) - tv) < 0.010,
              f"I {float(row[0]):.3f} vs {ti:.3f} mA, Vf {float(row[2]):.4f} vs {tv:.4f} V")
        s.close()

    # ---- debug names each wiring fault
    for fault, words, *also in FAULTS:
        for mode in ("a", "m"):
            s, out, probs = run_debug(mode, FAULT=fault)
            s.close()
            check(f"debug ({mode}) FAULT={fault}: named first",
                  bool(probs) and words in probs[0] and all(any(a in p for p in probs) for a in also),
                  " | ".join(probs) if probs else "no problems reported")

    # the 2026-12-03 board runs: the diode left in during part 3 (good wiring) is named, not a wiring fault
    for mode in ("a", "m"):
        s, out, probs = run_debug(mode, dut="1n4148")
        s.close()
        check(f"debug ({mode}): diode left in the DUT spot -> 'RIGHT leg line has ~5 V'",
              bool(probs) and "RIGHT leg line has ~5 V" in probs[0], " | ".join(probs))

    # the board's 2026-12-03 v1.15 part 4 (K fixed): pin 5 1.921 V, pin 6 3.872 V, pin 7 0.011 V.
    # v1.15 only said "pin 6 off pin 5"; both wires must be named.
    s, out, probs = run_debug("m", FAULT="r6_on_k,r9_open",
                              typed={"LM358 pin 5": 1.921, "LM358 pin 6": 3.872, "LM358 pin 7": 0.011})
    s.close()
    check("debug (m): the board's pin 5 1.921 / pin 6 3.872 run -> R6 and R9 named",
          any("pin 5 low" in p for p in probs) and any("R9 (pin 6 to 7)" in p for p in probs), " | ".join(probs))

    # the board's 4th run (v1.16, R7 fixed): A0 1.040 V for a 0.993 V drop, so U2 works, but the lead read
    # pin 5 1.820 V / pin 6 3.872 V (100k points, a hand on the lead). v1.17 skips pins 5-7 when A0 reads the drop.
    s, out, probs = run_debug("m", typed={"LM358 pin 5": 1.820, "LM358 pin 6": 3.328, "LM358 pin 7": 1.034})
    s.close()
    asked = any("LM358 pin 5" in l for l in out)
    check("debug (m): U2 reads the drop -> pins 5-7 skipped, no problems, calibrated",
          not asked and not probs and any("calibrating" in l for l in out),
          ("pins 5-7 asked | " if asked else "") + " | ".join(probs))

    # ---- v1.18 auto-ranging live & scan + chip ID (handles 7402 resistive ~1.73 V inputs without false OL)
    def scan_pins(s, cmd, pins):
        s.send(cmd, "!dut open", "!tick", "!tick")      # waitRelease(true): 2 open ticks
        for i, p in enumerate(pins):
            if p == "OL":
                s.send("")                              # Enter logs dead/NC pin (no waitRelease after OL)
            else:
                # waitContact needs 4 ticks (1st sets prev, next 3 match STABLE_N=3); waitRelease needs 2 open ticks
                s.send(f"!dut {p}", "!tick", "!tick", "!tick", "!tick")
                if cmd == "scan" or i + 1 < len(pins):
                    s.send("!dut open", "!tick", "!tick")
        if cmd == "scan":
            s.send("end")
        out = []
        while True:
            l = s.line()
            out.append(l)
            if l == "# done":
                return out

    s = Sim(DUT="open", VOS=0)
    # live (auto): reads 7402in (~1.73 V, NOT OL), normal diode (~0.65 V), LED (~1.6-1.8 V), short (0 V), open (OL)
    s.send("live", "!dut open", "!tick", "!dut 7402in", "!tick", "!dut si65", "!tick",
           "!dut led", "!tick", "!dut short", "!tick", "!dut open", "!tick", "")
    lout = []
    while True:
        l = s.line()
        lout.append(l)
        if l == "# done":
            break
    vals = [float(l.split()[1]) for l in lout if l.startswith("> ") and "OL" not in l]
    check("live (auto): 7402in ~1.73 V, si65 ~0.65 V, led ~1.6-1.8 V, short ~0 V",
          len(vals) >= 4 and 1.65 < vals[0] < 1.82 and 0.60 < vals[1] < 0.70 and 1.55 < vals[2] < 1.85 and vals[3] < 0.05,
          str(vals))

    # scan 14 on a simulated 7402 (outputs si65, resistive inputs 7402in, pins 6/8 si76, pin 7 short, pin 14 1n4148)
    pins_7402 = ["si65", "7402in", "7402in", "si65", "7402in", "si76", "short",
                 "si76", "7402in", "si65", "7402in", "7402in", "si65", "1n4148"]
    sout = scan_pins(s, "scan 14", pins_7402)
    check("scan 14: auto-ranges 7402 resistive inputs and IDs 7402 (14/14)",
          any("# ID: 7402 (14/14" in l for l in sout), " | ".join(l for l in sout if l.startswith("#")))

    # scan (no count, terminated by `end`) on a damaged 7402 (pin 2 shorted) -> identifies 7402 & flags diff pin 2
    pins_bad = list(pins_7402); pins_bad[1] = "short"
    bout = scan_pins(s, "scan", pins_bad)
    check("scan + end: damaged 7402 IDs closest 7402 (13/14) and flags pin 2",
          any("# closest: 7402 (13/14" in l and "diff: 2" in l for l in bout),
          " | ".join(l for l in bout if l.startswith("#")))

    # scan 14 on a simulated 7421 (with true NC/OL pins 3 & 11) -> IDs 7421 (14/14)
    pins_7421 = ["1n4148", "1n4148", "OL", "1n4148", "1n4148", "si65", "short",
                 "si65", "1n4148", "1n4148", "OL", "1n4148", "1n4148", "1n4148"]
    o7421 = scan_pins(s, "scan 14", pins_7421)
    check("scan 14: 7421 with NC/OL pins IDs 7421 (14/14)",
          any("# ID: 7421 (14/14" in l for l in o7421), " | ".join(l for l in o7421 if l.startswith("#")))
    s.close()

    print(f"\n{'ALL PASS' if not FAILS else f'{len(FAILS)} FAILED'}")
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
