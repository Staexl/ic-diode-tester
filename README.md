# IC Diode Tester

Graduation project. An Arduino Uno drives an LM358 current sink through the
device under test (DUT), runs a vector of test currents and reads Vf back. The
output is I–V curves, a Shockley fit (n, Is), and pass/fail results against
per-part test vectors.

**[Try the interactive Arduino and breadboard simulator](simulator/)**.
Download the single HTML file and open it in a browser to move ICs, edit
jumpers, scan pins and sweep diodes offline. The [CD74HC4067 wiring guide and Uno sketch](simulator/#use-the-arduino-uno-sketch) automate the measurement of one pin at a time.

```
firmware/diode_tester/diode_tester.ino   Uno firmware (Arduino IDE)
host/tester.py                           PC tool: sweep -> CSV/PNG, test, shell
tools/sim/                               PC simulator + regression tests (no hardware needed)
hardware/                                schematic + annotated breadboard
data/                                    measurements (CSV + PNG)
docs/decisions/                          design decisions
CLAUDE.md                                context for Claude Code
```

Check firmware changes without hardware: `python3 tools/sim/test_sim.py` (needs g++). The simulator
solves every node of the board, moves one wire at a time (17 wiring faults), and checks that `debug`
names each one.

## Wiring

| Uno | Board |
|-----|-------|
| D9  | R2 free end (PWM in) |
| A0  | LM358 pin 7 (Vf out) |
| A1  | T1 emitter / top of R1. Optional: set `HAS_I_SENSE 1` |
| A2  | Optional `debug` test lead: a loose jumper whose free end you touch to each test point |
| GND | − rail (must be common) |
| 5V  | + rail |

DUT: anode → +5 V row, cathode (band) → T1 collector row.

**Before the first power-up**
- The LM358 notch faces the transistor (pin 8 = +5 V, pin 4 = GND).
- R1 is 10 Ω in the schematic. Whatever is fitted, tell the firmware with `r1`.
- R6–R9 should be 1 % or measured and matched. 5 % parts can put ~0.2 V of
  error on Vf (5 V common mode × mismatch). Calibration fixes it, and matching
  keeps it stable.

## Flash

Arduino IDE → open `firmware/diode_tester/diode_tester.ino` → Board: *Arduino Uno* → Upload.
Serial Monitor: 115200 baud, *Newline*. Type `help`.

## Find wiring faults: `debug`

`debug` walks the whole board in 5 parts: power, PWM filter, current loop, DUT path, and probe. It
asks for 23 test points, one at a time, each with the voltage it must show. It then names the wiring
fault behind any mismatch, for example "K row is on T1's MIDDLE leg (base): move it to the RIGHT leg".
Every reading is to GND:

- `a`: plug a jumper into the Uno's A2, touch its free end to each point and press Enter. The tester
  reads the point itself.
- `m`: multimeter on DC V with the black probe on GND the whole time. Type the red probe's reading.

You need a ~1k resistor (part 4) and a 1N4148 (calibration). With no faults found, `debug` also
calibrates the current gain, a 2-point Vf, and (meter users) the meter's diode-test current for
`live` / `scan`. Faults are listed in fix order; fix the first one, then run `debug` again.

## Calibrate by hand (multimeter, ~5 min)

Do the steps in this order. Values are saved in EEPROM.

1. Measure the Uno's 5V pin → `vcc 4970` (mV)
2. Measure R1 with the power off → `r1 10.1`
3. **Vf:** 1N4148 in. `set 1`, read the meter across the diode, then `calv 0.612`. Repeat with `set 15` → `calv 0.735`.
4. **Current:** meter (mA) in series with the diode, between the +5 V row and the anode.
   `set 1` → `cali 1.03`, then `set 15` → `cali 14.9`.
5. `off`, then `cfg` to check.

## Use

```
pip install -r host/requirements.txt
python host/tester.py sweep 0.05 20 60 --label 1n4148 --plot   # -> data/*.csv + .png
python host/tester.py test 1n4148                              # exit code 0 = PASS
python host/tester.py vec 0.1 1 5 10
python host/tester.py plot data/*.csv                          # overlay curves
python host/tester.py shell                                    # raw commands
```

## Firmware commands

| Command | |
|---|---|
| `debug` | check every point of the board, name the wiring fault, then calibrate |
| `live [mA]` / `scan [save \| part \| pins]` | meter-style probing of chip pins (`chips`, `ref` for references) |
| `sweep <start> <stop> <n> [log\|lin]` | I–V sweep in mA, CSV out |
| `vec <i1> <i2> ...` | run a current vector |
| `test [part]` | pass/fail against the part's vector (default `1n4148`) |
| `parts` | list part vectors |
| `set <mA>` / `off` / `meas` | hold a current / stop / read once |
| `calv <V>` / `cali <mA>` / `calclear` | calibration |
| `r1 <ohm>` / `vcc <mV>` / `imax <mA>` / `cfg` / `reset` | config |

Output: CSV `i_set_mA,i_meas_mA,vf_V`. `#` lines are status, and every command ends with `# done`.
Lines may end in LF, CR or CRLF (Serial Monitor, PuTTY and Proteus' Virtual Terminal all work).

**Add a part:** edit `PARTS[]` in the firmware: `{ "name", n, { {mA, Vmin, Vmax}, ... } }`, up to 3 points.

## Limits of this hardware

- Max current = 0.5 V / R1 (50 mA at 10 Ω). Software limit `imax`, default 20 mA.
- Vf ceiling is ~3.0 V (LM358 output on 5 V). Blue/white LEDs sit at the edge.
- Low-current floor: the LM358 offset (a few mV) / R1 gives ~0.1–0.5 mA at 10 Ω.
  For µA-range curves, use R1 = 100 Ω (max 5 mA) and `r1 100`.
- Open and reversed look the same, because current only flows one way.
- With the A1 wire, the measured current is coarse at low currents
  (1 ADC step ≈ 0.5 mA at 10 Ω). `i_set` (calibrated) is the better number there.
