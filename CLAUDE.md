# CLAUDE.md

Graduation project, 2026–27: **IC diode tester**. An Arduino Uno and an LM358
analog front end apply a vector of test currents to the DUT and read Vf back.
The output is I–V curves, a Shockley fit (n, Is), and pass/fail results against
per-part test vectors.

## Layout
- `firmware/diode_tester/diode_tester.ino`: Uno firmware, single file
- `host/tester.py`: PC tool (pyserial, matplotlib): sweep → CSV/PNG, test, shell
- `tools/sim/`: PC simulator that runs the **real .ino** against a circuit model; `test_sim.py` is the regression suite
- `hardware/`: schematic + annotated breadboard photo (build state 2026-12-01)
- `docs/decisions/`: ADRs. Add one for each non-obvious design choice
- `data/`: real measurements only. Never commit simulated data here.

## Commands
- Compile: `arduino-cli compile --fqbn arduino:avr:uno firmware/diode_tester`
- Upload: `arduino-cli upload -p <PORT> --fqbn arduino:avr:uno firmware/diode_tester`
- Regression (needs g++): `python3 tools/sim/test_sim.py`. **Run it after every firmware change.**
- Host tool against the sim, no hardware (Unix): `python3 tools/sim/relay.py &`, then `python3 host/tester.py --port <pty> ...`

## Serial protocol (host/tester.py depends on it, keep it stable)
- 115200 baud, one command per line
- Data is CSV with header `i_set_mA,i_meas_mA,vf_V`. Status lines start with `#`. Every command ends with `# done`.
- `test` ends with `# RESULT: PASS | FAIL | INCOMPLETE | PASS (partial)`

## Circuit facts the code depends on
- D9 = Timer1 OC1A, 12-bit fast PWM (mode 14, TOP 4095), duty = n/4096. n = 0 disconnects the pin.
- Filter + divider: V3 = duty × VCC × 0.1, and I = V3 / R1. R1 = 10 Ω gives 0–50 mA.
- Diff amp R6–R9 = 100 kΩ, unity gain, output → A0. The LM358 output tops out at ~3.3–3.5 V on 5 V.
- R8 pulls (VCC/2 − Vf)/100 kΩ ≈ 20 µA through the DUT. The firmware adds it to the reported current.
- Calibration is 2-point linear and stored in EEPROM. Do `calv` before `cali`, because `cali` uses Vf for the R8 term.
- The Uno has 2 KB of RAM (897 B static in v1.13). Use `F()` for string literals.
- **Flash is 99.97 % full** (v1.17: 32,246 of 32,256 B, 10 B free). Before adding anything, win the bytes back.
  What worked: integer mV instead of float, one `NOINL` function per debug part (one giant function
  bloats every stack access), and '\0'-joined PROGMEM string blobs instead of pointer tables.
  `NOINL` is defined at the top because the IDE's generated prototypes may carry it.
- If a function's signature uses a struct type, define the struct before the first function,
  because the Arduino IDE inserts auto-prototypes there.

## Hardware status (2026-12-01)
- A teammate built the breadboard. It matches the schematic except:
  - R1 on the board is a **330 Ω** part, measured 324 Ω on 2026-12-03 (schematic: 10 Ω).
  - There is an extra ~1 kΩ from LM358 pin 7 to GND (probably an intentional pull-down).
  - The LM358 notch orientation could not be checked from the photo.
- Not wired yet: DUT, D9 → R2, pin 7 → A0, common GND. The optional A1 current-sense wire is not added.
- **The firmware has only been verified in the simulator, not on real hardware yet.**

## Firmware status (2026-12-03)
- v1.12 (the team's version: `debug`, `live`, `scan`, chip library) only existed outside this repo.
  v1.13 = v1.12 + a new `debug` that checks 23 points to GND (A2 test lead or meter), names the
  wiring fault, then calibrates. Commands also accept CR / CRLF line endings.
- v1.14: a loose A0 wire keeps the ADC sample capacitor's charge, so in A2-lead mode it copied the last
  lead reading and hid itself. `a0Floats()` parks that capacitor at the bandgap and at GND before A0
  samples: a wired A0 reads the same both ways. The sim models the sample-and-hold (FAULT=a0_open).
- v1.15: part 3 can only see that U2 doesn't follow the collector. Its fault now says "part 4 finds the
  wire", and part 4 drops it from the summary once it names the cause (A0 on GND, R6, R8, R9...).
- v1.16: R6's far leg in the K row (pin 5 = K/2) balanced U2 at 0 V and part 4 said "part ok". Pin 5 must
  now sit within 45-55 % of 5 V (else R6 / R7 is named). R9 is checked by superposition: R8 + R9 alone
  hold pin 6 halfway between R8's leg and pin 7, so pin 6 > that + 0.3 V means R9 isn't there.
  `FAULT=a,b` moves several wires; `typed={...}` in `run_debug` replays a real board's meter values.
- v1.17: part 4 reads A0 right after R8's leg. If U2 already reads the resistor's drop (within 0.25 V, drop
  > 0.3 V, A0 not floating), R6-R9 are proven right and pins 5-7 are skipped. Reason: on the real board the
  hand-held A2 lead misread those 100k points by up to 0.75 V while A0 was right (1.040 V for 0.993 V).
- The board's 2026-12-03 `debug` readings (0.621 V with the probe on +, OL with 970 ohm at 1 mA,
  K leg ~0.98 V to GND) match a K row wired to T1's base instead of its collector. `test_sim.py`
  reproduces that with FAULT=k_on_base. Not yet confirmed on the board.
- `tools/sim`: DC Newton solver over every node (gain stepping for the op-amps), FAULT=<name> moves
  one wire, and sim-only stdin lines `!dut`, `!probe`, `!lead`, `!v`, `!truth` (see sim_main.cpp).
- `tools/proteus`: v1.12/v1.13 hex files and a partial, unverified Proteus 8 project.

## Open items
- Measure R1. Decide between 10 Ω (0–50 mA) and 100 Ω (better low-current floor, 0–5 mA).
- Replace R6–R9 with 1 % parts.
- First real run: flash, then `test`, `sweep`, calibrate, and compare against the simulator.
- Scope: if "IC tester" includes logic ICs (74xx with test vectors), that needs a ZIF socket,
  GPIO/MCP23017 and a vector table. Not started.
