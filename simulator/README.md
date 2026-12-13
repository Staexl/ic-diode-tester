# Automatic IC pin scanner with a CD74HC4067

[Download the standalone HTML file](https://github.com/Staexl/ic-diode-tester/raw/refs/heads/main/simulator/submission/IC_Diode_Tester.html) and open it in a browser. It runs offline without an Arduino, a server or additional libraries. If GitHub shows the source, use **Download raw file**.

![Arduino Uno, LM358 circuit and 16-channel analog multiplexer](verification/screens/desktop.png)

## Try a test

1. Select **Run scan**. The multiplexer connects one LM393 pin at a time. Orange marks the active path. All eight should match.
2. Select **Open circuit** on pin 2 and run the scan again. Seven pins should match, and pin 2 should read **OL**.
3. Drag the yellow D9 jumper to a different breadboard column. The tester pauses until you repair the connection. Use **Undo** or **Wiring → Restore wiring**.
4. Switch to **Diode test** and choose **Run sweep**. Select a point to inspect its voltage or use **Export CSV** to save the samples.

## Use the Arduino Uno sketch

The standalone [MuxTester sketch](submission/MuxTester/MuxTester.ino) uses the original LM358 probe circuit with a CD74HC4067 breakout. It targets a **5.10 V supply and 324 Ω sense resistor**. Check the installed parts and adjust the sketch constants before use. Uploading a new sketch replaces the program on the Uno. The original firmware file is separate.

| CD74HC4067 breakout | Connection |
| --- | --- |
| VCC and GND | Tester 5V rail and common return, with a 100 nF local bypass |
| S0, S1, S2, S3 | Uno D2, D3, D4, D5 respectively. S0 is the least significant bit. |
| EN (active low) | Uno D6, plus a 10 kΩ pull-up to VCC to keep channels off during reset |
| SIG or COM | K at H18, the collector and R8 node |
| C0 through C15 | DUT pins 1 through 16 in order. Leave channels beyond the package size open. |

Use the labels on your module. The drawing shows a schematic breakout layout. D9 continues to drive the filter and A0 reads the LM358 output. Use an isolated, unpowered test IC. Keep the positive reference on the DUT common pin for the entire scan. **Do not connect that DUT pin to Arduino GND or a separate supply.** The common pin also has its normal channel wire.

| Profile | Red reference | Channels |
| --- | --- | --- |
| LM351, LM393 | Pin 4 | C0–C7 |
| 4013, 7402, 7404, 7421, 7495 | Pin 7 | C0–C13 |
| 74191 | Pin 8 | C0–C15 |

1. With the tester off, connect the package and reference lead. Open MuxTester.ino in Arduino IDE and select Arduino Uno.
2. After uploading, open Serial Monitor at 115200 baud with a newline. Send `scan lm393` or use the matching profile from the table.
3. The Uno disables EN, turns off PWM and waits 30 ms before each address change. It then enables one channel, sets the current and averages 64 ADC samples per measurement step. It disconnects the channel before the next address change.
4. Send `q` to interrupt a scan. Send `scan` to repeat it, or momentarily connect D7 to GND with an optional button after selecting a profile. Disconnect power before changing the package or reference wire.
5. Read the raw and corrected voltages in the serial CSV. The switch resistance is an estimate. Use `ron 70` to set 70 Ω for this session or `ron 0` to disable correction. Validate the estimate with a known part before interpreting small differences.

The browser simulates ideal channel selection using the saved signatures. It runs independently of the board. The physical sketch estimates the switch drop from current and on-resistance. At 0.65 mA, 70 Ω adds about 45.5 mV before accounting for R8. TI lists 70 Ω as typical at 4.5 V. Actual resistance depends on voltage, signal level and temperature. See the [TI CD74HC4067 datasheet](https://www.ti.com/lit/ds/symlink/cd74hc4067.pdf) and [Uno R3 pinout](https://docs.arduino.cc/resources/pinouts/A000066-full-pinout.pdf).

The sketch was compiled for the Uno and exercised with synthetic GPIO and ADC signals. Hardware performance remains unverified. The browser's wiring checks do not run on the physical Uno.

## What the readings mean

The workbench checks connectivity against the Uno and LM358 circuit. It uses 217 precomputed DC operating points from the project's v1.19 firmware simulation at 5.10 V with a 324 Ω sense resistor. Other wiring arrangements can trigger a warning rather than a new circuit solution.

LM351 and LM393 scans use saved meter readings. The 4013, 7402, 7404, 7421, 7495 and 74191 profiles replay firmware reference values. A match describes the pin voltage signature only. It cannot establish that a physical chip functions correctly.

## Rebuild or test

From the repository root, run `python simulator/support/assemble.py` to rebuild the HTML from the included JavaScript, styles and data snapshot. Updating that snapshot with `build_data.py` separately requires the matching v1.19 firmware, simulation sources, meter CSV files and g++.

With Playwright and Chromium installed, run `node simulator/verification/test.cjs` for the browser tests. Set `CHROME_PATH` to use an existing Chromium executable.

To run the sketch checks without a board, use `python simulator/verification/test_mux.py` with g++ available. To compile for the Uno, use `arduino-cli compile --fqbn arduino:avr:uno simulator/submission/MuxTester`.
