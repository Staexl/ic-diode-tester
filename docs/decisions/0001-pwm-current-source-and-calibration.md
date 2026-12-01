# 0001: PWM current setpoint and 2-point calibration

**Status:** accepted, 2026-12-01

## Context
The Uno has no DAC. The analog front end (schematic in `hardware/`) takes a PWM
signal, filters it twice (10 kΩ/470 nF ×2), divides it by 10 (R4+R5) and uses that
as the setpoint for an LM358 + 2N3904 current sink: I = V3 / R1 → 0–50 mA at 10 Ω.
A second LM358 section is a unity-gain difference amp that outputs Vf.

## Decision
- **Timer1, 12-bit fast PWM at 3.9 kHz on D9** (mode 14, TOP = 4095). Steps are
  12 µA at R1 = 10 Ω. The filter's slow pole is τ ≈ 2.7 ms, so the firmware waits
  30 ms per step and ripple at 3.9 kHz is below 0.1 %.
- **n = 0 disconnects the timer** (pin low), because OCR1A = 0 still outputs a 1-tick pulse.
- **2-point linear calibration** for Vf and for current, stored in EEPROM:
  - Vf: diff-amp resistor mismatch × 5 V common mode gives an offset of up to
    ~0.2 V with 5 % parts, plus a gain error.
  - Current: LM358 Vos / R1 gives an offset, and R1/VCC/divider/β tolerance gives a gain error.
- **R8 leakage correction:** R8 pulls (VCC/2 − Vf)/100 kΩ ≈ 20 µA through the DUT.
  It is added to the reported current.

## Consequences
- About 45 ms per sweep point, so 60 points take ~3 s.
- Calibrate Vf **before** current, because the current calibration uses Vf for the R8 term.
- The low-current floor is set by the LM358 offset. Fix it with a larger R1 or a
  lower-offset op-amp (e.g. MCP6002, which is also rail-to-rail on its output).
