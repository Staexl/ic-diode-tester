# IC Diode Tester · Virtual workbench

[Download the standalone HTML file](https://github.com/Staexl/ic-diode-tester/raw/refs/heads/main/simulator/submission/IC_Diode_Tester.html) and open it in a browser. It runs offline without an Arduino, a server or additional libraries. If GitHub shows the source, use **Download raw file**.

![Arduino Uno connected to the LM358 tester and an LM393 on a breadboard](verification/screens/desktop.png)

## Try a test

1. Select **Run scan**. The orange probe steps through the LM393 pins. All eight should match.
2. Select **Open circuit** on pin 2 and run the scan again. Seven pins should match, and pin 2 should read **OL**.
3. Drag the yellow D9 jumper to a different breadboard column. The tester pauses until you repair the connection. Use **Undo** or **Wiring → Restore wiring**.
4. Switch to **Diode test** and choose **Run sweep**. Select a point to inspect its voltage or use **Export CSV** to save the samples.

## What the readings mean

The workbench checks connectivity against the Uno and LM358 circuit. It uses 217 precomputed DC operating points from the project's v1.19 firmware simulation at 5.10 V with a 324 Ω sense resistor. Other wiring arrangements can trigger a warning rather than a new circuit solution.

LM351 and LM393 scans use saved meter readings. The 4013, 7402, 7404, 7421, 7495 and 74191 profiles replay firmware reference values. A match describes the pin voltage signature only. It cannot establish that a physical chip functions correctly.

## Rebuild or test

From the repository root, run `python simulator/support/assemble.py` to rebuild the HTML from the included JavaScript, styles and data snapshot. Updating that snapshot with `build_data.py` separately requires the matching v1.19 firmware, simulation sources, meter CSV files and g++.

With Playwright and Chromium installed, run `node simulator/verification/test.cjs` for the browser tests. Set `CHROME_PATH` to use an existing Chromium executable.
