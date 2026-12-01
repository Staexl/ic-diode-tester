#!/usr/bin/env python3
"""Host tool for the diode tester (Arduino Uno firmware in firmware/diode_tester).

  python tester.py sweep 0.05 20 60 --label 1n4148 --plot   I-V sweep -> data/*.csv (+ .png)
  python tester.py test 1n4148                              pass/fail (exit code 0 = PASS)
  python tester.py vec 0.1 1 5 10                           custom current vector
  python tester.py plot data/a.csv data/b.csv               overlay saved curves
  python tester.py raw "cfg"                                any firmware command
  python tester.py shell                                    interactive

Port is auto-detected; override with --port COM5 or --port /dev/ttyACM0.
"""
import argparse
import csv
import math
import sys
import time
from datetime import datetime
from pathlib import Path

DATA = Path(__file__).resolve().parent.parent / "data"
VT = 0.025852  # thermal voltage at 300 K
ARDUINO_VIDS = {0x2341, 0x2A03, 0x1A86, 0x0403, 0x10C4}  # Arduino, CH340, FTDI, CP210x


# ---------------------------------------------------------------- serial link
class Tester:
    def __init__(self, port=None, baud=115200, verbose=False):
        import serial
        from serial.tools import list_ports

        if not port:
            ports = list(list_ports.comports())
            hits = [p for p in ports if p.vid in ARDUINO_VIDS] or (ports if len(ports) == 1 else [])
            if not hits:
                names = ", ".join(p.device for p in ports) or "none"
                sys.exit(f"No Arduino found (ports: {names}). Use --port.")
            port = hits[0].device
        self.verbose = verbose
        self.ser = serial.Serial(port, baud, timeout=0.2)
        self.cfg = []
        self._wait_ready()

    def _wait_ready(self):
        # Opening the port resets the Uno: wait for the banner, else poke it with `id`.
        t0 = time.time()
        while time.time() - t0 < 4:
            line = self._readline()
            if line and line.startswith("#"):
                self.cfg.append(line)
            if line.startswith("# ready"):
                return
        self.cfg = [l for l in self.cmd("id") if l.startswith("#")]
        if not self.cfg:
            sys.exit("Tester not responding - check the port and that the firmware is flashed.")

    def _readline(self):
        return self.ser.readline().decode(errors="replace").strip()

    def cmd(self, text, timeout=10.0):
        """Send one command, return all lines up to '# done'."""
        self.ser.reset_input_buffer()
        self.ser.write((text.strip() + "\n").encode())
        out, t_last = [], time.time()
        while time.time() - t_last < timeout:
            line = self._readline()
            if not line:
                continue
            t_last = time.time()
            if line == "# done":
                return out
            out.append(line)
            if self.verbose:
                print(line, file=sys.stderr)
        raise TimeoutError(f"no '# done' after `{text}` (got {len(out)} lines)")


def parse_rows(lines):
    """CSV data lines (skip comments) -> list of dicts with floats."""
    data = [l for l in lines if l and not l.startswith("#")]
    if not data:
        return []
    rows = []
    for r in csv.DictReader(data):
        rows.append({k: _num(v) for k, v in r.items()})
    return rows


def _num(v):
    try:
        return float(v)
    except (TypeError, ValueError):
        return v


# ---------------------------------------------------------------- analysis
def fit_shockley(rows, imin=0.02, imax=5.0):
    """Fit ln(I) = ln(Is) + V/(n*Vt) on the exponential region. Returns (n, Is_A) or None."""
    pts = [(r["vf_V"], r["i_set_mA"] * 1e-3) for r in rows
           if isinstance(r.get("vf_V"), float) and imin <= r["i_set_mA"] <= imax]
    pts = list({round(i, 9): (v, i) for v, i in pts}.values())  # drop repeated (clamped) steps
    if len(pts) < 3:
        return None
    xs, ys = [v for v, _ in pts], [math.log(i) for _, i in pts]
    mx, my = sum(xs) / len(xs), sum(ys) / len(ys)
    sxx = sum((x - mx) ** 2 for x in xs)
    if sxx == 0:
        return None
    slope = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx
    if slope <= 0:
        return None
    return 1 / (slope * VT), math.exp(my - slope * mx)


def save_csv(rows, lines, label, command):
    DATA.mkdir(exist_ok=True)
    name = f"{datetime.now():%Y%m%d-%H%M%S}_{label or 'dut'}.csv"
    path = DATA / name
    with open(path, "w", newline="") as f:
        f.write(f"# {datetime.now().isoformat(timespec='seconds')} label={label} cmd={command}\n")
        for l in lines:
            if l.startswith("#"):
                f.write(l + "\n")
        w = csv.DictWriter(f, fieldnames=["i_set_mA", "i_meas_mA", "vf_V"])
        w.writeheader()
        w.writerows(rows)
    return path


def load_csv(path):
    with open(path) as f:
        return parse_rows(f.read().splitlines())


def plot(curves, out=None, show=False):
    import matplotlib
    if not show:
        matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    fig, ax = plt.subplots(figsize=(7, 4.5))
    for label, rows in curves:
        rows = [r for r in rows if isinstance(r.get("vf_V"), float) and r["i_set_mA"] > 0]
        fit = fit_shockley(rows)
        tag = f"{label}  (n={fit[0]:.2f}, Is={fit[1]:.2e} A)" if fit else label
        ax.semilogy([r["vf_V"] for r in rows], [r["i_set_mA"] for r in rows], "o-", ms=3, label=tag)
    ax.set_xlabel("Vf (V)")
    ax.set_ylabel("I (mA)")
    ax.set_title("Diode I-V")
    ax.grid(True, which="both", alpha=0.3)
    ax.legend(fontsize=8)
    fig.tight_layout()
    if out:
        fig.savefig(out, dpi=150)
        print(f"plot -> {out}")
    if show:
        plt.show()


# ---------------------------------------------------------------- commands
def do_sweep(t, a):
    command = f"sweep {a.start} {a.stop} {a.points} {'lin' if a.lin else 'log'}"
    lines = t.cmd(command, timeout=10 + 0.2 * a.points)
    for l in lines:
        if l.startswith("#"):
            print(l)
    rows = parse_rows(lines)
    if not rows:
        sys.exit("no data")
    path = save_csv(rows, t.cfg + lines, a.label, command)
    print(f"{len(rows)} points -> {path}")
    fit = fit_shockley(rows)
    if fit:
        print(f"Shockley fit: n = {fit[0]:.3f}, Is = {fit[1]:.3e} A")
    if a.plot or a.show:
        plot([(a.label or "dut", rows)], out=path.with_suffix(".png"), show=a.show)


def do_vec(t, a):
    command = "vec " + " ".join(str(i) for i in a.currents)
    lines = t.cmd(command, timeout=10 + 0.2 * len(a.currents))
    print("\n".join(lines))
    if a.save:
        print(f"-> {save_csv(parse_rows(lines), t.cfg + lines, a.label, command)}")


def do_test(t, a):
    lines = t.cmd(f"test {a.part}" if a.part else "test")
    print("\n".join(lines))
    result = next((l.split(":", 1)[1].strip() for l in lines if l.startswith("# RESULT")), "")
    sys.exit(0 if result.startswith("PASS") else 1)


def do_raw(t, a):
    print("\n".join(t.cmd(a.text, timeout=60)))


def do_shell(t, a):
    print("\n".join(t.cfg))
    print("(Ctrl+C to quit)")
    try:
        while True:
            text = input("> ").strip()
            if text:
                print("\n".join(t.cmd(text, timeout=120)))
    except (KeyboardInterrupt, EOFError):
        t.cmd("off")
        print()


def do_plot(a):
    curves = [(Path(p).stem, load_csv(p)) for p in a.files]
    for name, rows in curves:
        fit = fit_shockley(rows)
        print(f"{name}: {len(rows)} pts" + (f", n={fit[0]:.3f}, Is={fit[1]:.3e} A" if fit else ""))
    plot(curves, out=a.out, show=not a.out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--baud", type=int, default=115200)
    ap.add_argument("-v", "--verbose", action="store_true")
    sub = ap.add_subparsers(dest="cmd", required=True)

    s = sub.add_parser("sweep", help="I-V sweep")
    s.add_argument("start", type=float, help="mA")
    s.add_argument("stop", type=float, help="mA")
    s.add_argument("points", type=int, nargs="?", default=40)
    s.add_argument("--lin", action="store_true", help="linear spacing (default log)")
    s.add_argument("--label", default="dut")
    s.add_argument("--plot", action="store_true", help="save a PNG next to the CSV")
    s.add_argument("--show", action="store_true", help="open the plot window")

    v = sub.add_parser("vec", help="run a current vector")
    v.add_argument("currents", type=float, nargs="+", help="mA")
    v.add_argument("--save", action="store_true")
    v.add_argument("--label", default="vec")

    te = sub.add_parser("test", help="pass/fail against a part vector")
    te.add_argument("part", nargs="?")

    r = sub.add_parser("raw", help="send any firmware command")
    r.add_argument("text")

    sub.add_parser("shell", help="interactive")

    p = sub.add_parser("plot", help="plot saved CSVs (no hardware needed)")
    p.add_argument("files", nargs="+")
    p.add_argument("--out", help="save PNG instead of showing")

    a = ap.parse_args()
    if a.cmd == "plot":
        return do_plot(a)
    t = Tester(a.port, a.baud, a.verbose)
    {"sweep": do_sweep, "vec": do_vec, "test": do_test, "raw": do_raw, "shell": do_shell}[a.cmd](t, a)


if __name__ == "__main__":
    main()
