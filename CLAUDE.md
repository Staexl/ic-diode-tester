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
- The Uno has 2 KB of RAM (currently 775 B static). Use `F()` for string literals.
- If a function's signature uses a struct type, define the struct before the first function,
  because the Arduino IDE inserts auto-prototypes there.

## Hardware status (2026-12-01)
- A teammate built the breadboard. It matches the schematic except:
  - R1 on the board reads like **330 Ω** (schematic: 10 Ω). Unconfirmed, needs measuring.
  - There is an extra ~1 kΩ from LM358 pin 7 to GND (probably an intentional pull-down).
  - The LM358 notch orientation could not be checked from the photo.
- Not wired yet: DUT, D9 → R2, pin 7 → A0, common GND. The optional A1 current-sense wire is not added.
- **The firmware has only been verified in the simulator, not on real hardware yet.**

## Open items
- Measure R1. Decide between 10 Ω (0–50 mA) and 100 Ω (better low-current floor, 0–5 mA).
- Replace R6–R9 with 1 % parts.
- First real run: flash, then `test`, `sweep`, calibrate, and compare against the simulator.
- Scope: if "IC tester" includes logic ICs (74xx with test vectors), that needs a ZIF socket,
  GPIO/MCP23017 and a vector table. Not started.
