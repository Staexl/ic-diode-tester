#!/usr/bin/env python3
"""Build the PC simulator from the real firmware and run regression scenarios.

    python3 tools/sim/test_sim.py        # needs g++ (Linux / macOS / WSL / MinGW)

Exit code 0 = all scenarios pass. Run after every firmware change.
"""
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
INO = HERE.parent.parent / "firmware" / "diode_tester" / "diode_tester.ino"
BIN = HERE / ("sim.exe" if os.name == "nt" else "sim")


def build():
    srcs = [INO, HERE / "sim_main.cpp", HERE / "mock" / "Arduino.h", HERE / "mock" / "EEPROM.h"]
    if BIN.exists() and BIN.stat().st_mtime > max(s.stat().st_mtime for s in srcs):
        return
    cmd = ["g++", "-std=gnu++11", "-O1", "-w", f"-I{HERE / 'mock'}", "-include", "Arduino.h",
           "-x", "c++", str(INO), "-x", "none", str(HERE / "sim_main.cpp"), "-o", str(BIN)]
    subprocess.run(cmd, check=True)


class Sim:
    def __init__(self, **env):
        e = dict(os.environ, **{k: str(v) for k, v in env.items()})
        self.p = subprocess.Popen([str(BIN)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                  text=True, env=e, bufsize=1)
        while not self.p.stdout.readline().startswith("# ready"):
            pass

    def cmd(self, text):
        self.p.stdin.write(text + "\n")
        self.p.stdin.flush()
        out = []
        while True:
            line = self.p.stdout.readline().rstrip("\r\n")
            if line == "# done" or line.startswith("!truth"):
                return out + ([line] if line.startswith("!truth") else [])
            out.append(line)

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


def main():
    build()

    s = Sim(VOS=0, VCC_ACT=5.0)
    out = s.cmd("sweep 0.1 20 10")
    r = rows(out)
    check("sweep: header + 10 rows", "i_set_mA,i_meas_mA,vf_V" in out and len(r) == 10)
    vf = [float(x[2]) for x in r]
    check("sweep: Vf rises with current", all(b > a for a, b in zip(vf, vf[1:])))
    check("test 1n4148 (ideal board)", result(s.cmd("test")) == "PASS")
    s.close()

    for dut, part, want in [("open", "1n4148", "FAIL"), ("reverse", "1n4148", "FAIL"),
                            ("short", "1n4148", "FAIL"), ("led", "led-red", "PASS"),
                            ("schottky", "schottky", "PASS")]:
        s = Sim(DUT=dut)
        got = result(s.cmd(f"test {part}"))
        check(f"test {part} with DUT={dut}", got == want, got)
        s.close()

    s = Sim(R1_ACT=330)
    s.cmd("r1 330")
    got = result(s.cmd("test"))
    check("R1=330: 10 mA point skipped", got == "PASS (partial)", got)
    s.close()

    # 5 % diff-amp mismatch, 4 mV op-amp offset, 4.90 V rail -> uncalibrated is wrong, calibrated is right
    bad = dict(R6E=1.03, R7E=0.98, R8E=0.97, R9E=1.02, VOS=0.004, VCC_ACT=4.90)
    s = Sim(**bad)
    check("mismatched board fails before cal", result(s.cmd("test")) == "FAIL")
    for c in ("1", "15"):                      # Vf first ...
        s.cmd(f"set {c}")
        s.cmd(f"calv {s.truth()[1]:.4f}")
    for c in ("1", "15"):                      # ... then current
        s.cmd(f"set {c}")
        s.cmd(f"cali {s.truth()[0]:.4f}")
    worst_i = worst_v = 0.0
    for c in (0.5, 2, 5, 10, 20):
        row = rows(s.cmd(f"set {c}"))[0]
        ti, tv = s.truth()
        worst_i = max(worst_i, abs(float(row[0]) - ti) / ti)
        worst_v = max(worst_v, abs(float(row[2]) - tv))
    s.cmd("off")
    check("calibrated current within 1 %", worst_i < 0.01, f"worst {worst_i * 100:.2f} %")
    check("calibrated Vf within 3 mV", worst_v < 0.003, f"worst {worst_v * 1000:.1f} mV")
    check("mismatched board passes after cal", result(s.cmd("test")) == "PASS")
    s.close()

    print(f"\n{'ALL PASS' if not FAILS else f'{len(FAILS)} FAILED'}")
    sys.exit(1 if FAILS else 0)


if __name__ == "__main__":
    main()
