/*
  diode_tester.ino  -  IC diode tester, Arduino Uno firmware

  PWM -> 2-stage RC filter -> LM358 (U1) + 2N3904 current sink through the DUT.
  LM358 (U2) difference amp outputs Vf across the DUT -> A0.

  Wiring (see hardware/breadboard_annotated.jpg)
    D9   -> R2 (PWM in)              Timer1, 12-bit, 3.9 kHz
    A0   <- LM358 pin 7 (Vf out)
    A1   <- T1 emitter / top of R1   optional: set HAS_I_SENSE to 1
    A2   -- debug test lead          optional: a loose jumper; `debug` reads each point through it
    GND  -- breadboard GND (must be common)
    5V   -- breadboard +5V

  Serial 115200 baud, one command per line (LF, CR or CRLF). Type `help`.
  Data lines are CSV, comment/status lines start with '#', every command ends with "# done".
*/
#include <EEPROM.h>
#include <ctype.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>

// ---------------- hardware ----------------
#define PWM_PIN      9        // OC1A
#define VF_PIN       A0
#define IE_PIN       A1
#define HAS_I_SENSE  0        // 1 once T1's emitter (top of R1) is wired to A1
#define LEAD_PIN     A2       // `debug` test lead: a loose jumper, its free end touches each point
#define NOINL __attribute__((noinline))   // up here: the IDE's generated prototypes may carry it

const uint16_t PWM_FS    = 4096;                 // 12-bit: duty = n / 4096, 16 MHz / 4096 = 3.9 kHz
const float    KDIV      = 2222.0f / 22222.0f;   // (R4+R5) / (R2+R3+R4+R5) = 0.1
const uint16_t SETTLE_MS = 30;                   // filter tau ~2.7 ms -> 30 ms is ~11 tau
const uint8_t  NAVG      = 64;                   // ADC samples averaged per reading
const float    R8_OHM    = 100000.0f;            // diff-amp R8: also pulls ~20 uA through the DUT
const float    VF_OPEN   = 3.00;                 // LM358 output tops out ~3.3-3.5 V
const float    VF_SHORT  = 0.10;
const float    PROBE_LO  = 0.05f;                // mA: contact detect + >Voc floor
const float    METER_VOC = 2.28f;                // V: multimeter diode-mode Voc (from 7402 sweep)
const char     VERSION[] = "1.18";

// ---------------- part test vectors ----------------
// {current mA, Vmin V, Vmax V}. Room-temperature sanity bands at 0.1 and 1 mA, inside this board's
// 1.56 mA ceiling (R1 = 324 ohm). Tune with known-good parts.
struct TestPt { float i, vmin, vmax; };
struct Part   { const char *name; uint8_t n; TestPt pt[3]; };
struct Meas   { float i, im, vraw, vf; };   // DUT mA (from setpoint), mA via A1, V raw, V calibrated

const Part PARTS[] = {
  { "1n4148",   2, { {0.1, 0.40, 0.62}, {1.0, 0.50, 0.75} } },
  { "si",       2, { {0.1, 0.35, 0.65}, {1.0, 0.45, 0.80} } },
  { "schottky", 2, { {0.1, 0.05, 0.35}, {1.0, 0.10, 0.45} } },
  { "led-red",  2, { {0.1, 1.35, 1.90}, {1.0, 1.50, 2.00} } },
};
const uint8_t NPARTS = sizeof(PARTS) / sizeof(PARTS[0]);

// ---------------- config (EEPROM) ----------------
struct Cfg {
  uint16_t magic;
  float r1;     // ohm  - R1 on this board: a 330 ohm part, measured 324 ohm (2026-12-03)
  float vcc;    // mV   - measure the 5V rail (ADC ref + PWM amplitude)
  float imax;   // mA   - software current limit
  float ig, io; // current cal: i_true = ig * i_cmd + io
  float vg, vo; // Vf cal:      v_true = vg * v_raw + vo
  float probe;  // mA   - test current for live / scan; set it to your multimeter's diode-test current
};
const uint16_t MAGIC = 0xD10F;                    // bump when Cfg or DEFAULTS change (old EEPROM -> defaults)
// This board: R1 324 ohm, USB 5V ~5.10 V, probe 0.65 mA = the team meter's diode-mode current at ~0.63 V.
const Cfg DEFAULTS = { MAGIC, 324.0, 5100.0, 20.0, 1.0, 0.0, 1.0, 0.0, 0.65 };
Cfg cfg;

struct CalPt { float raw, tru; bool ok; };

// Reference vector for `scan` (one known-good chip), stored after Cfg in EEPROM.
const uint8_t  SCAN_MAX  = 40;          // max pins (DIP-40); RefVec = 163 B at 64..226
const uint16_t REF_ADDR  = 64;
const uint16_t REF_MAGIC = 0x5EC7;
struct RefVec { uint16_t magic; uint8_t n; float v[SCAN_MAX]; };

// Chip library for `scan <part>` and chip identification: pin vectors from the team's multimeter
// (diode mode, one probe on GND). mV per pin, 0 = GND, -1 = OL (NC pin). Source files: data/*_multimeter.csv
const uint8_t LIB_PINS = 16;
struct Chip { char name[7]; uint8_t n; int16_t mv[LIB_PINS]; };
const Chip CHIPS[] PROGMEM = {
  { "74191", 16, { 628,  682,  681, 628,  627, 680, 681,   0, 626,  628, 629,  680, 682, 630, 627, 562 } },
  { "7421",  14, { 590,  591,   -1, 590,  589, 671,   0, 670, 589,  591,  -1,  590, 589, 602 } },
  { "4013",  14, { 864,  862,  730, 730,  730, 729,   0, 730, 730,  731, 730,  836, 845, 607 } },
  { "7404",  14, { 631,  684,  631, 684,  631, 685,   0, 685, 631,  685, 631,  685, 631, 573 } },
  { "7402",  14, { 644, 1736, 1730, 644, 1739, 754,   0, 753, 1744, 645, 1730, 1735, 645, 587 } },  // 6, 8 suspect
  { "7495",  14, { 626,  626,  625, 625,  623, 630,   0, 619, 624,  663, 660,  657, 662, 570 } },  // noted as 74195
};
const uint8_t NCHIPS = sizeof(CHIPS) / sizeof(CHIPS[0]);
CalPt cpI = {0, 0, false}, cpV = {0, 0, false};

uint16_t code = 0;        // present duty numerator n (0..PWM_FS)
uint8_t  clampWhy = 0;    // 0 none, 1 imax, 2 hardware max

NOINL void saveCfg() { EEPROM.put(0, cfg); }
void loadCfg() {
  EEPROM.get(0, cfg);
  if (cfg.magic != MAGIC || isnan(cfg.r1) || cfg.r1 <= 0 || !(cfg.probe > 0)) { cfg = DEFAULTS; saveCfg(); }
}

// ---------------- PWM ----------------
void pwmInit() {
  pinMode(PWM_PIN, OUTPUT);
  digitalWrite(PWM_PIN, LOW);
  TCCR1A = 0; TCCR1B = 0; TCNT1 = 0;
  ICR1  = PWM_FS - 1;                             // TOP
  OCR1A = 0;
  TCCR1A = _BV(WGM11);                            // mode 14: fast PWM, TOP = ICR1
  TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS10);   // clk/1
}

// Fast PWM is high for OCR1A+1 ticks of 4096, so duty = n/4096 with OCR1A = n-1.
// n = 0 disconnects the pin and drives it low for a true 0.
NOINL void pwmWrite(uint16_t n) {
  if (n > PWM_FS) n = PWM_FS;
  code = n;
  if (n == 0) {
    TCCR1A &= ~_BV(COM1A1);
    digitalWrite(PWM_PIN, LOW);
  } else {
    OCR1A = n - 1;
    TCCR1A |= _BV(COM1A1);
  }
}

// ---------------- current math ----------------
float iFull()             { return cfg.vcc * KDIV / cfg.r1; }               // mA @ 100% duty, uncal
NOINL float iCmd(uint16_t n)  { return (float)n / PWM_FS * iFull(); }           // uncalibrated
NOINL float iTrue(uint16_t n) { return n ? cfg.ig * iCmd(n) + cfg.io : 0.0f; }  // calibrated
float iHwMax()                { return iTrue(PWM_FS); }
// R8 sits between the DUT cathode (VCC - Vf) and U2's inverting input (~VCC/2),
// so the DUT carries an extra (VCC/2 - Vf)/R8 on top of T1's current.
NOINL float iR8(float vf)     { return (cfg.vcc * 0.5f - vf * 1000.0f) / R8_OHM; }  // mA

NOINL float setCurrent(float target) {
  clampWhy = 0;
  if (target <= 0) { pwmWrite(0); return 0; }
  float t = target;
  if (t > cfg.imax) { t = cfg.imax; clampWhy = 1; }
  float cmd = (t - cfg.io) / cfg.ig;
  long n = lround(cmd / iFull() * PWM_FS);
  if (n < 1) n = 1;
  if (n > PWM_FS) { n = PWM_FS; if (!clampWhy) clampWhy = 2; }
  pwmWrite((uint16_t)n);
  return iTrue(n);
}

// ---------------- measurement ----------------
NOINL float readV(uint8_t pin) {                        // volts, uncalibrated
  analogRead(pin);                                // discard first sample after mux switch
  uint32_t acc = 0;
  for (uint8_t k = 0; k < NAVG; k++) acc += analogRead(pin);
  return acc * (cfg.vcc / 1000.0f) / (1024.0f * NAVG);
}

NOINL Meas measure() {
  Meas m;
  m.vraw = readV(VF_PIN);
  m.vf   = cfg.vg * m.vraw + cfg.vo;
  m.i    = code ? iTrue(code) + iR8(m.vf) : 0.0f;   // DUT current
#if HAS_I_SENSE
  m.im   = readV(IE_PIN) * 1000.0f / cfg.r1;     // emitter current, mA
#else
  m.im   = NAN;
#endif
  return m;
}

NOINL Meas stepTo(float target) { setCurrent(target); delay(SETTLE_MS); return measure(); }

NOINL void printHeader() { Serial.println(F("i_set_mA,i_meas_mA,vf_V")); }
NOINL void printRow(const Meas &m) {
  Serial.print(m.i, 4);  Serial.print(',');
  Serial.print(m.im, 4); Serial.print(',');
  Serial.println(m.vf, 4);
}
NOINL void done() { Serial.println(F("# done")); }

// Next serial char with line endings folded: LF, CR and CRLF all arrive as one '\n'. -1 = nothing yet.
// (The Arduino Serial Monitor sends LF; PuTTY and Proteus' Virtual Terminal send CR.)
NOINL int serialChar() {
  static bool cr = false;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' && cr) { cr = false; continue; }
    cr = c == '\r';
    return cr ? '\n' : c;
  }
  return -1;
}

NOINL void noteClamp() {
  if (clampWhy == 1) { Serial.print(F("# clamped to imax ")); Serial.print(cfg.imax, 2); Serial.println(F(" mA")); }
  if (clampWhy == 2) { Serial.print(F("# clamped to hardware max ")); Serial.print(iHwMax(), 2);
                       Serial.println(F(" mA (set by R1)")); }
}

const char *classify(float vf) {
  if (vf < VF_SHORT) return "SHORT";
  if (vf < 0.45)     return "schottky/germanium";
  if (vf < 0.85)     return "silicon diode";
  if (vf < 1.50)     return "unknown (2 junctions?)";
  if (vf < VF_OPEN)  return "LED";
  return "OPEN / REVERSED / out of range";
}

// ---------------- commands ----------------
NOINL void cmdSweep(float a, float b, int n, bool lg) {
  if (n < 2) n = 2;
  if (n > 500) n = 500;
  if (lg && (a <= 0 || b <= 0)) { Serial.println(F("# err: log sweep needs start > 0")); done(); return; }
  Serial.print(F("# sweep ")); Serial.print(a, 4); Serial.print(F(" -> ")); Serial.print(b, 4);
  Serial.print(F(" mA, ")); Serial.print(n); Serial.println(lg ? F(" pts, log") : F(" pts, lin"));
  printHeader();
  bool noted = false;
  for (int k = 0; k < n; k++) {
    float f = (float)k / (n - 1);
    float t = lg ? a * pow(b / a, f) : a + (b - a) * f;
    Meas m = stepTo(t);
    if (clampWhy && !noted) { noteClamp(); noted = true; }
    printRow(m);
    if (m.vf >= VF_OPEN) { Serial.println(F("# open / reversed / out of range - stopped")); break; }
  }
  pwmWrite(0);
  done();
}

NOINL void cmdVec(char *first) {                 // continues the caller's strtok
  Serial.println(F("# vector"));
  printHeader();
  for (char *tok = first; tok; tok = strtok(NULL, " ,\t")) {
    Meas m = stepTo(atof(tok));
    noteClamp();
    printRow(m);
    if (m.vf >= VF_OPEN) { Serial.println(F("# open / reversed / out of range - stopped")); break; }
  }
  pwmWrite(0);
  done();
}

const Part *findPart(const char *name) {
  for (uint8_t k = 0; k < NPARTS; k++) if (!strcmp(PARTS[k].name, name)) return &PARTS[k];
  return NULL;
}

NOINL void cmdParts() {
  for (uint8_t k = 0; k < NPARTS; k++) {
    Serial.print(F("# ")); Serial.print(PARTS[k].name); Serial.print(F(":"));
    for (uint8_t j = 0; j < PARTS[k].n; j++) {
      const TestPt &p = PARTS[k].pt[j];
      Serial.print(F("  ")); Serial.print(p.i, 1); Serial.print(F("mA->"));
      Serial.print(p.vmin, 2); Serial.print('-'); Serial.print(p.vmax, 2); Serial.print('V');
    }
    Serial.println();
  }
  done();
}

NOINL void cmdTest(const char *name) {
  const Part *p = findPart(name ? name : "1n4148");
  if (!p) { Serial.println(F("# err: unknown part, see `parts`")); done(); return; }
  Serial.print(F("# test ")); Serial.println(p->name);

  Meas m0 = stepTo(1.0);                           // presence / type probe
  const char *type = classify(m0.vf);
  Serial.print(F("# probe ")); Serial.print(m0.i, 3); Serial.print(F(" mA: vf="));
  Serial.print(m0.vf, 4); Serial.print(F(" V -> ")); Serial.println(type);

  uint8_t fails = 0, skipped = 0, tested = 0;
  if (m0.vf < VF_SHORT || m0.vf >= VF_OPEN) {
    fails = 1;
  } else {
    Serial.println(F("pt,i_set_mA,vf_V,min_V,max_V,result"));
    for (uint8_t j = 0; j < p->n; j++) {
      const TestPt &tp = p->pt[j];
      Serial.print(j + 1); Serial.print(',');
      if (tp.i > cfg.imax || tp.i > iHwMax() * 1.001f) {
        skipped++;
        Serial.print(tp.i, 4); Serial.print(F(",nan,"));
        Serial.print(tp.vmin, 2); Serial.print(','); Serial.print(tp.vmax, 2); Serial.println(F(",SKIP"));
        continue;
      }
      Meas m = stepTo(tp.i);
      bool ok = m.vf >= tp.vmin && m.vf <= tp.vmax;
      tested++;
      if (!ok) fails++;
      Serial.print(m.i, 4); Serial.print(','); Serial.print(m.vf, 4); Serial.print(',');
      Serial.print(tp.vmin, 2); Serial.print(','); Serial.print(tp.vmax, 2); Serial.print(',');
      Serial.println(ok ? F("PASS") : F("FAIL"));
    }
  }
  pwmWrite(0);

  Serial.print(F("# type: ")); Serial.println(type);
  if (skipped) { Serial.print(F("# ")); Serial.print(skipped);
                 Serial.println(F(" point(s) skipped: above imax or hardware max (check R1)")); }
  Serial.print(F("# RESULT: "));
  if (fails)         Serial.println(F("FAIL"));
  else if (!tested)  Serial.println(F("INCOMPLETE"));
  else if (skipped)  Serial.println(F("PASS (partial)"));
  else               Serial.println(F("PASS"));
  done();
}

NOINL void cmdSet(float mA) {
  setCurrent(mA);
  noteClamp();
  delay(SETTLE_MS);
  Meas m = measure();
  printHeader();
  printRow(m);
  if (code) { Serial.print(F("# holding ")); Serial.print(m.i, 3); Serial.println(F(" mA - `off` to stop")); }
  done();
}

// ---------------- live / scan: multimeter-style probing ----------------
const float   SCAN_TOL  = 0.05;         // V, allowed difference from the reference
const float   SCAN_GND  = 0.25;         // V, a chip pin below this is the GND pin itself (or shorted to it)
const uint8_t STABLE_N  = 3;            // readings in a row within STABLE_DV = probe is on a pin
const float   STABLE_DV = 0.010;

// Non-blocking line check: 0 = nothing yet, 1 = Enter (empty line) or "ol", 2 = q / quit,
// 3 = end / done, 4 = any other text, 5 = b / back.
NOINL uint8_t pollLine() {
  static char w[6];
  static uint8_t len = 0;
  int c;
  while ((c = serialChar()) >= 0) {
    c = tolower(c);
    if (c == ' ' || c == '\t') continue;
    if (c != '\n') { if (len < 5) w[len++] = c; continue; }
    w[len] = 0;
    uint8_t r = (!len || !strcmp(w, "ol"))                ? 1
              : (!strcmp(w, "q") || !strcmp(w, "quit"))   ? 2
              : (!strcmp(w, "end") || !strcmp(w, "done")) ? 3
              : (!strcmp(w, "b") || !strcmp(w, "back"))   ? 5 : 4;
    len = 0;
    return r;
  }
  return 0;
}

// pollLine for scan: other text gets a hint and is ignored.
uint8_t scanKey() {
  uint8_t k = pollLine();
  if (k == 4) { Serial.println(F("# Enter = dead pin | b = redo last pin | end = finish | q = quit")); k = 0; }
  return k;
}

float probeV() { return measure().vf; }

// Auto-range current along the meter's load line V + I*Rm = METER_VOC so high-Vf resistive pins
// (e.g. 7402 inputs) don't clip to OL. Caller already measured v0 at PROBE_LO.
NOINL float meterRead(float v0) {
  if (v0 >= VF_OPEN || v0 < SCAN_GND) return v0;
  float hi = cfg.probe, lo = PROBE_LO;
  if (lo >= hi) return v0;
  Meas m = stepTo(hi);
  if (m.vf < 0.75f) return m.vf;                // fast path: normal diode <= 0.75 V
  float rm = (METER_VOC - 0.63f) / (hi + iR8(0.63f));
  for (uint8_t k = 0; k < 6; k++) {
    float mid = 0.5f * (lo + hi);
    m = stepTo(mid);
    if (m.vf >= VF_OPEN || m.vf + m.i * rm > METER_VOC) hi = mid;
    else lo = mid;
  }
  return stepTo(lo).vf;
}

NOINL void printVolts(float v) {                // multimeter style: OL when open
  if (v >= VF_OPEN) { Serial.print(F("OL")); return; }
  Serial.print(v, 3); Serial.print(F(" V"));
  if (v < VF_SHORT) Serial.print(F("  SHORT"));
}

NOINL void cmdLive(float mA) {
  bool aut = mA <= 0;
  setCurrent(aut ? PROBE_LO : mA);
  noteClamp();
  delay(SETTLE_MS);
  Serial.print(F("# live "));
  if (aut) Serial.print(F("auto")); else { Serial.print(iTrue(code), 3); Serial.print(F(" mA")); }
  Serial.println(F(" - air = OL | Enter stops"));
  bool shown = false, ranged = false; float last = 0; unsigned long tLast = 0;
  while (!pollLine()) {
    float v = probeV();
    if (aut) {
      if (v >= VF_OPEN && ranged) { ranged = false; v = stepTo(PROBE_LO).vf; }
      if (v < VF_OPEN && (!ranged || fabs(v - last) > 0.08f)) { v = meterRead(v); ranged = v < VF_OPEN; }
    }
    bool open = v >= VF_OPEN;
    if (!shown || open != (last >= VF_OPEN) || (!open && fabs(v - last) > 0.005) || millis() - tLast > 2000) {
      Serial.print(F("> ")); printVolts(v); Serial.println();
      shown = true; last = v; tLast = millis();
    }
    delay(80);
  }
  pwmWrite(0);
  done();
}

// Wait until the probe sits on something (STABLE_N steady readings, not open).
// Returns 0 = contact, 1 = user pressed Enter (records whatever is there), 2 = quit, 3 = end, 5 = back.
NOINL uint8_t waitContact(float &out) {
  float prev = 99, sum = 0; uint8_t same = 0;
  for (;;) {
    uint8_t k = scanKey();
    if (k >= 2) return k;
    float v = probeV();
    if (k == 1) { out = v; return 1; }
    if (v >= VF_OPEN)                   { same = 0; sum = 0; }
    else if (fabs(v - prev) < STABLE_DV) { same++; sum += v; }
    else                                { same = 1; sum = v; }
    prev = v;
    if (same >= STABLE_N) { out = sum / same; return 0; }
    delay(40);
  }
}

// Wait until the probe is lifted (open twice in a row). 0 = lifted (or Enter), 2 = quit, 3 = end, 5 = back.
// atStart: if it never reads open, something is wired between A and K - say so once after 3 s.
NOINL uint8_t waitRelease(bool atStart) {
  uint8_t n = 0;
  bool warned = !atStart;
  unsigned long t0 = millis();
  for (;;) {
    uint8_t k = scanKey();
    if (k >= 2) return k;
    if (k == 1) return 0;
    float v = probeV();
    if (v >= VF_OPEN) { if (++n >= 2) return 0; } else n = 0;
    if (!warned && millis() - t0 > 3000) {
      Serial.print(F("# air reads ")); Serial.print(v, 3);
      Serial.println(F(" V - something on A-K? | Enter = go"));
      warned = true;
    }
    delay(40);
  }
}

void scanAbort() { pwmWrite(0); Serial.println(F("# scan aborted")); done(); }

// Same pin on two chips? Both OL, both GND/short, or within tol (wider on >1 V resistive library pins).
NOINL bool libPinMatch(float x, float r, float off) {
  if (x >= VF_OPEN || r >= VF_OPEN) return x >= VF_OPEN && r >= VF_OPEN;
  if (x < SCAN_GND || r < SCAN_GND) return x < SCAN_GND && r < SCAN_GND;
  return fabs(x - off - r) <= (r > 1.0f ? 0.15f : SCAN_TOL);
}
bool pinMatch(float x, float r) { return libPinMatch(x, r, 0.0f); }

NOINL void printPinV(float x) {         // meter style: OL / GND / volts
  if (x >= VF_OPEN) { Serial.print(F("OL")); return; }
  if (x < SCAN_GND) { Serial.print(F("0 V  (GND / short)")); return; }   // exact value is in the CSV
  Serial.print(x, 3); Serial.print(F(" V"));
}

// ---- chip library ----
float libV(const Chip &c, uint8_t p) { return c.mv[p] < 0 ? 9.99f : c.mv[p] / 1000.0f; }   // V, OL = 9.99

NOINL void loadChip(uint8_t i, Chip &c) { memcpy_P(&c, &CHIPS[i], sizeof(Chip)); }

int8_t findChip(const char *name) {
  Chip c;
  for (uint8_t i = 0; i < NCHIPS; i++) { loadChip(i, c); if (!strcmp(name, c.name)) return i; }
  return -1;
}

// Compare a scan with a library chip. Offset uses <=1 V diode pins so resistive pins don't skew it.
// Returns how many pins match; off = tester minus meter, V.
NOINL uint8_t libCompare(const float *x, uint8_t n, const Chip &c, float &off) {
  int16_t d[LIB_PINS]; uint8_t k = 0;
  for (uint8_t p = 0; p < n && p < c.n; p++) {
    float r = libV(c, p);
    if (x[p] >= VF_OPEN || x[p] < SCAN_GND || r > 1.0f || r < SCAN_GND) continue;
    float e = (x[p] - r) * 1000.0f;
    int16_t v = (int16_t)(e + (e > 0 ? 0.5f : -0.5f));
    uint8_t j = k++;
    while (j && d[j - 1] > v) { d[j] = d[j - 1]; j--; }      // insertion sort
    d[j] = v;
  }
  off = !k ? 0.0f : (k & 1 ? d[k / 2] : (d[k / 2 - 1] + d[k / 2]) / 2) / 1000.0f;
  uint8_t m = 0;
  for (uint8_t p = 0; p < n && p < c.n; p++) if (libPinMatch(x[p], libV(c, p), off)) m++;
  return m;
}

// After a scan with no part named: which library chip does it look like?
NOINL void identify(const float *v, uint8_t n) {
  Chip c; int8_t best = -1; uint8_t bm = 0; float boff = 0;
  for (uint8_t i = 0; i < NCHIPS; i++) {
    loadChip(i, c);
    if (c.n != n) continue;
    float off; uint8_t m = libCompare(v, n, c, off);
    if (best < 0 || m > bm) { best = i; bm = m; boff = off; }
  }
  if (best < 0) {
    if (n >= 8) { Serial.print(F("# no ")); Serial.print(n); Serial.println(F("-pin chip in library (`chips`)")); }
    return;
  }
  loadChip(best, c);
  if (bm * 2 < n) { Serial.println(F("# unknown chip")); return; }
  Serial.print(bm == n ? F("# ID: ") : F("# closest: ")); Serial.print(c.name);
  Serial.print(F(" (")); Serial.print(bm); Serial.print('/'); Serial.print(n);
  Serial.print(F(", off ")); Serial.print(boff, 3); Serial.print(F(" V)"));
  if (bm < n) {
    Serial.print(F(" diff:"));
    for (uint8_t p = 0; p < n; p++) if (!libPinMatch(v[p], libV(c, p), boff)) { Serial.print(' '); Serial.print(p + 1); }
  }
  Serial.println();
}

NOINL void cmdChips() {
  Chip c;
  Serial.println(F("# chips (`scan <name>`):"));
  for (uint8_t i = 0; i < NCHIPS; i++) {
    loadChip(i, c);
    Serial.print(F("#  ")); Serial.print(c.name); Serial.print(F("  ")); Serial.print(c.n); Serial.println(F(" pins"));
  }
  done();
}

// One meter line per pin: "> pin 3   0.612 V   ok" (saved reference) or "...   meter 0.631 V" (library)
NOINL void printPinLine(uint8_t p, float x, bool cmp, const RefVec &ref, int8_t part, const Chip &c) {
  Serial.print(F("> pin ")); Serial.print(p); Serial.print(p < 10 ? F("   ") : F("  "));
  printPinV(x);
  if (part >= 0) {
    if (p > c.n) Serial.print(F("   - not in the library chip"));
    else {
      int16_t r = c.mv[p - 1];
      Serial.print(F("   meter "));
      if (r < 0) Serial.print(F("OL")); else if (!r) Serial.print(F("0 V")); else { Serial.print(r / 1000.0f, 3); Serial.print(F(" V")); }
    }
  } else if (cmp) {
    if (p > ref.n)                     Serial.print(F("   - not in the reference"));
    else if (pinMatch(x, ref.v[p - 1])) Serial.print(F("   ok"));
    else { Serial.print(F("   DIFFERENT, good chip: ")); printPinV(ref.v[p - 1]); }
  }
  Serial.println();
}

// Reference for the result: the library chip (`scan 7404`) or the saved good chip.
bool refMatch(int8_t part, const Chip &c, const RefVec &ref, float x, uint8_t p, float off) {
  return part >= 0 ? libPinMatch(x, libV(c, p), off) : pinMatch(x, ref.v[p]);
}

void redoPin(uint8_t &count) {
  if (count) count--;
  Serial.print(F("# redo pin ")); Serial.println(count + 1);
}

// Pin-by-pin chip scan, shown like a meter: "> pin N  value" as each pin is touched.
// n = 0: count pins 1, 2, 3... until the user types `end` (max SCAN_MAX). n > 0: stop after n pins.
// part >= 0: compare with that library chip and stop after its pin count.
// After `end` the whole vector is printed as CSV for the host tool.
NOINL void cmdScan(uint8_t n, bool save, int8_t part) {
  RefVec ref;
  EEPROM.get(REF_ADDR, ref);
  Chip c;
  if (part >= 0) loadChip(part, c); else c.n = 0;
  bool cmp = part < 0 && !save && ref.magic == REF_MAGIC && ref.n >= 1 && ref.n <= SCAN_MAX;
  uint8_t lim = n ? n : part >= 0 ? c.n : SCAN_MAX;
  float v[SCAN_MAX];

  setCurrent(PROBE_LO);
  noteClamp();
  delay(SETTLE_MS);
  Serial.print(F("# scan auto (")); Serial.print(PROBE_LO, 2); Serial.print('-'); Serial.print(cfg.probe, 2); Serial.print(F(" mA)"));
  if (n) { Serial.print(F(", ")); Serial.print(n); Serial.print(F(" pins")); }
  Serial.println();
  if (part >= 0) { Serial.print(F("# vs ")); Serial.print(c.name); Serial.print(F(" (")); Serial.print(c.n); Serial.println(F(" pins)")); }
  else if (save) Serial.println(F("# saving reference"));
  else if (cmp)  { Serial.print(F("# vs saved ref (")); Serial.print(ref.n); Serial.println(F(" pins)")); }
  else           Serial.println(F("# auto-ID mode: type `end` after last pin"));
  Serial.println(F("# touch 1,2,3... | Enter=OL | b=redo | end | q"));
  if (probeV() < VF_OPEN) Serial.println(F("# lift probe to start"));
  uint8_t k = waitRelease(true);
  if (k == 2) { scanAbort(); return; }

  uint8_t count = 0;
  while (k != 3 && count < lim) {
    float x;
    k = waitContact(x);
    if (k == 2) { scanAbort(); return; }
    if (k == 3) break;
    if (k == 5) { redoPin(count); continue; }
    if (k == 0) {
      x = meterRead(x);
      setCurrent(PROBE_LO);
      delay(SETTLE_MS);
      if (x >= VF_OPEN) continue;                   // probe slipped off mid-read
    }
    v[count++] = x;
    printPinLine(count, x, cmp, ref, part, c);
    if (!n && part < 0 && ((cmp && count == ref.n) || (!cmp && (count == 14 || count == 16))))
      Serial.println(F("# type `end` to ID, or keep scanning"));
    if (count >= lim || x >= VF_OPEN) continue;    // done, or a dead pin (already reads open)
    while ((k = waitRelease(false)) == 5) redoPin(count); // b while still on the pin: lift, touch it again
    if (k == 2) { scanAbort(); return; }
  }
  pwmWrite(0);

  if (!count) { Serial.println(F("# nothing scanned")); done(); return; }
  uint8_t rn = part >= 0 ? c.n : cmp ? ref.n : 0;      // reference pin count, 0 = none
  float off = 0;
  if (part >= 0) libCompare(v, count, c, off);
  Serial.println(F("pin,vf_V,state,ref_V,match"));
  uint8_t diff = 0;
  for (uint8_t p = 0; p < count; p++) {
    Serial.print(p + 1); Serial.print(','); Serial.print(v[p], 4); Serial.print(',');
    Serial.print(v[p] >= VF_OPEN ? F("OL") : v[p] < SCAN_GND ? F("SHORT") : F("OK"));
    if (p < rn) {
      bool m = refMatch(part, c, ref, v[p], p, off);
      if (!m) diff++;
      Serial.print(','); Serial.print(part >= 0 ? libV(c, p) : ref.v[p], 4);
      Serial.print(','); Serial.println(m ? F("yes") : F("NO"));
    } else {
      Serial.println(F(",nan,-"));
    }
  }
  Serial.print(F("# ")); Serial.print(count); Serial.println(F(" pins scanned"));

  if (save) {
    ref.magic = REF_MAGIC; ref.n = count;
    for (uint8_t p = 0; p < count; p++) ref.v[p] = v[p];
    EEPROM.put(REF_ADDR, ref);
    Serial.print(F("# saved as reference (")); Serial.print(count); Serial.println(F(" pins)"));
  }
  if (rn) {
    if (part >= 0 && fabs(off) > 0.03) {
      Serial.print(F("# offset vs meter: ")); Serial.print(off, 3); Serial.println(F(" V (removed)"));
    }
    if (count != rn) { Serial.print(F("# pin count differs: the reference has ")); Serial.println(rn); }
    uint8_t miss = count > rn ? count - rn : rn - count;   // missing / extra pins count too
    Serial.print(F("# RESULT: "));
    if (!diff && !miss) Serial.println(F("PASS"));
    else {
      Serial.print(F("FAIL (")); Serial.print(diff + miss); Serial.print(F(" pin(s) differ"));
      char sep = ':';
      for (uint8_t p = 0; p < count && p < rn; p++)
        if (!refMatch(part, c, ref, v[p], p, off)) { Serial.print(sep); Serial.print(' '); Serial.print(p + 1); sep = ','; }
      Serial.println(')');
    }
  }
  if (part < 0) identify(v, count);
  done();
}

NOINL void cmdRef(bool clear) {
  RefVec ref;
  EEPROM.get(REF_ADDR, ref);
  if (clear) { ref.magic = 0; EEPROM.put(REF_ADDR, ref); Serial.println(F("# reference cleared")); done(); return; }
  if (ref.magic != REF_MAGIC || ref.n < 1 || ref.n > SCAN_MAX) { Serial.println(F("# no reference saved")); done(); return; }
  Serial.println(F("pin,ref_V"));
  for (uint8_t p = 0; p < ref.n; p++) { Serial.print(p + 1); Serial.print(','); Serial.println(ref.v[p], 4); }
  done();
}

// Calibration: one point = gain-only (current) / offset-only (Vf); two points = gain + offset.
NOINL void addCal(CalPt &p, float raw, float tru, float &g, float &o, bool offsetOnly, float minSpan) {
  bool two = p.ok && fabs(raw - p.raw) >= minSpan;
  float ng, no;
  if (two)             { ng = (tru - p.tru) / (raw - p.raw); no = tru - ng * raw; }
  else if (offsetOnly) { ng = 1.0; no = tru - raw; }
  else                 { ng = tru / raw; no = 0.0; }
  if (!(ng > 0.5 && ng < 2.0)) {                    // also catches NaN
    Serial.print(F("# cal rejected: gain ")); Serial.print(ng, 3);
    Serial.println(F(" - check the reading (and r1 / vcc first)"));
    p.ok = false;
    return;
  }
  g = ng; o = no;
  if (two) { p.ok = false; Serial.println(F("# 2-point cal saved")); }
  else     { p.raw = raw; p.tru = tru; p.ok = true;
             Serial.println(F("# 1-point cal saved (2nd point = gain + offset)")); }
  saveCfg();
}

NOINL void printCfg() {
  Serial.print(F("# diode_tester v")); Serial.println(VERSION);
  Serial.print(F("# r1="));    Serial.print(cfg.r1, 3);    Serial.print(F(" ohm  vcc="));
  Serial.print(cfg.vcc, 0);    Serial.print(F(" mV  imax=")); Serial.print(cfg.imax, 2);
  Serial.print(F(" mA  hwmax=")); Serial.print(iHwMax(), 2); Serial.print(F(" mA  probe="));
  Serial.print(cfg.probe, 2); Serial.println(F(" mA"));
  Serial.print(F("# cal: i = ")); Serial.print(cfg.ig, 4); Serial.print(F("*i_cmd + ")); Serial.print(cfg.io, 4);
  Serial.print(F(" mA | vf = ")); Serial.print(cfg.vg, 4); Serial.print(F("*v_raw + ")); Serial.print(cfg.vo, 4);
  Serial.println(F(" V"));
  Serial.print(F("# i_sense(A1): ")); Serial.println(HAS_I_SENSE ? F("on") : F("off"));
}

// ---------------- debug: check every point of the board ----------------
// The tester puts the circuit in a known state (PWM off, D9 held at 5 V, or 1 mA through a resistor)
// and asks for the voltage at one point at a time. It reads each point itself through a jumper in A2
// (the test lead), or takes a typed meter reading with the meter's black probe on GND. All readings are
// to GND, so nothing depends on where a second probe sits. Each reading is compared with what that
// point must show, and each part ends with the wiring fault that explains its readings. A board with
// no faults gets calibrated: current gain and Vf offset from the resistor, Vf gain from a 1N4148,
// and (meter users) the meter's diode-test current for live / scan.
// Readings are mV (int16) and each part is its own NOINL function: both keep this inside the Uno's flash.

// Test points, in the order they are asked.
enum { P_GND, P_RAIL, P_PIN8, P_PIN4, P_AROW,                        // 1 power, PWM off
       P_D9, P_N1, P_PIN3,                                           // 2 PWM filter, D9 at 5 V
       P_PIN2, P_E0, P_B0, P_PIN1, P_C0,                             // 3 current loop, DUT spot empty
       P_RA, P_RK, P_C1, P_E1, P_B1, P_R8, P_PIN5, P_PIN6, P_PIN7,   // 4 resistor in A-K, 1 mA
       P_PROBE, NPT };                                               // 5 probe
// Point names: one string each, '\0'-separated; PNI maps a point to its name (T1's legs are asked twice).
const char PNAMES[] PROGMEM =
  "- rail (blue)\0+ rail (red)\0LM358 pin 8\0LM358 pin 4\0DUT spot's A row\0"
  "R2's D9 end\0R2-R3 joint (C1)\0LM358 pin 3\0LM358 pin 2\0T1 LEFT leg (emitter)\0"
  "T1 MIDDLE leg (base)\0LM358 pin 1\0T1 RIGHT leg (collector)\0resistor's A leg\0resistor's K leg\0"
  "R8's leg on the K side\0LM358 pin 5\0LM358 pin 6\0LM358 pin 7\0probe's metal tip";
const uint8_t PNI[NPT] PROGMEM = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12,
                                   13, 14, 12, 9, 10, 15, 16, 17, 18, 19 };

// Faults the readings can point to, in the order to fix them; FMSGS holds their messages in that order.
enum { F_GND, F_RAIL, F_PIN8, F_PIN4, F_CHIP, F_AROW, F_D9, F_R2, F_R3, F_C2, F_R4, F_RVAL,
       F_PIN1, F_FB, F_R1, F_T1, F_CHIGH, F_R8C, F_RESA, F_KGND, F_KBASE, F_KEMIT, F_KOPEN,
       F_KSPLIT, F_RBIG, F_T1REV, F_IHIGH, F_R8ROW, F_R6, F_R7, F_R9, F_GAIN, F_U2, F_A0,
       F_PBASE, F_PA, F_PNC, F_PSHORT, F_AK, NF };
const char FMSGS[] PROGMEM =
  "- rail isn't Uno GND: wire Uno GND to it\0"
  "+ rail has no 5 V: 5V wire, or split rail\0"
  "LM358 pin 8 not on the + rail\0"
  "LM358 pin 4 not on the - rail\0"
  "LM358 in backwards (dot/notch = pin 1)\0"
  "A row has no 5 V: jumper it to the + rail\0"
  "no 5 V on R2: Uno D9 wire not in R2's row\0"
  "R2 open or in the wrong row, or C1 shorted\0"
  "R3 doesn't reach pin 3's row\0"
  "pin 3's row shorted to GND (C2/stray wire)\0"
  "R4/R5 don't reach GND\0"
  "wrong R2-R5 values (10k 10k 2.2k 22)\0"
  "LM358 pin 1 not on T1's MIDDLE leg\0"
  "LM358 pin 2 not on T1's LEFT leg (or 2/3 swapped)\0"
  "R1 shorted or too small\0"
  "T1 legs wrong (flat side to you: E B C) or dead\0"
  "RIGHT leg line has ~5 V: a 5V wire or a part on it\0"
  "tester's amp doesn't follow T1: part 4 finds the wire\0"
  "resistor's A leg not in the A row\0"
  "K row shorted to GND\0"
  "K row is on T1's MIDDLE leg (base): move it to the RIGHT leg\0"
  "K row is on T1's LEFT leg (emitter): move it to the RIGHT leg\0"
  "no DUT current: K row not joined to T1's RIGHT leg\0"
  "K row and T1's collector are apart: fix that jumper\0"
  "resistor too big for 1 mA (use ~1k)\0"
  "DUT current low: T1's E/C swapped, or r1 wrong\0"
  "DUT current high: something else pulls on K\0"
  "R8's leg not in the K row\0"
  "pin 5 low: R6's far leg isn't in the A row\0"
  "pin 5 high: R7 doesn't reach GND\0"
  "R9 (pin 6 to 7) missing or in a wrong row\0"
  "amp gain off: R8 or R9 isn't 100k\0"
  "pin 6 off pin 5: check R6-R9 and the LM358\0"
  "Uno A0 wire loose, or not in LM358 pin 7's line\0"
  "probe on T1's base: plug it into the K row\0"
  "probe on the + side: plug it into the K row\0"
  "probe not connected: plug it into the K row\0"
  "probe on + doesn't zero: bad probe contact\0"
  "A-K empty, probe up, not OL: A and K still joined";

const int16_t SKIP = -32000;            // pv[] value of a skipped point
int16_t  pv[NPT];                       // debug readings, mV
uint8_t  dbgF[(NF + 7) / 8];            // faults found, one bit per F_ code
bool     dbgLead;                       // true: A2 test lead, false: typed meter readings
int16_t  dV;                            // 5 V rail, mV
float    dR;                            // the part-4 resistor, ohm
uint16_t dN;                            // PWM code that gives 1 mA
int16_t  dA0;                           // tester reading with the resistor in, mV (raw)
bool     dKok;                          // the K row checked out as T1's collector

NOINL void printNth(const char *s, uint8_t i) {    // i-th '\0'-separated string of a PROGMEM blob
  while (i--) s += strlen_P(s) + 1;
  Serial.print((const __FlashStringHelper *)s);
}

// Wait for a typed line: -1 = q, 0 = Enter, 1 = number in x, else its first letter (lowercase).
int8_t readLine(float &x) {
  char b[16]; uint8_t n = 0;
  for (;;) {
    int c = serialChar();
    if (c < 0) { delay(10); continue; }
    if (c != '\n') { if (n < sizeof(b) - 1) b[n++] = c; continue; }
    b[n] = 0;
    char *t = b;
    while (*t == ' ' || *t == '\t') t++;
    char c0 = tolower(*t);
    if (!c0) return 0;
    if (c0 == 'q') return -1;
    if (isdigit(c0) || c0 == '.' || c0 == '-') { x = atof(t); return 1; }
    return c0;
  }
}
NOINL int8_t ask(const __FlashStringHelper *s, float &x) { Serial.println(s); return readLine(x); }
NOINL bool askEnter(const __FlashStringHelper *s) { Serial.print(s); float x; return ask(F(" - Enter (q = quit)"), x) >= 0; }

int16_t toMv(float v) { return (int16_t)(v * 1000 + 0.5f); }
bool ok(int16_t v) { return v != SKIP; }
NOINL bool lt(int16_t v, int16_t lim) { return v != SKIP && v < lim; }       // SKIP never passes
NOINL bool approx(int16_t a, int16_t b, int16_t t) { return a != SKIP && b != SKIP && abs(a - b) <= t; }
NOINL bool has(uint8_t f) { return dbgF[f >> 3] & (1 << (f & 7)); }

// A loose A0 wire keeps the charge the ADC's sample capacitor brought from the last pin read, so it can
// copy the A2 lead. Park that capacitor at the 1.1 V bandgap (ADC channel 14) or GND (15) before each A0
// sample: a wired A0 reads the same both ways, a loose one follows the parking level.
NOINL uint16_t a0Parked(uint8_t ch) {
  uint16_t acc = 0;
  for (uint8_t i = 0; i < 16; i++) {
    ADMUX = _BV(REFS0) | ch;
    ADCSRA |= _BV(ADSC);
    while (ADCSRA & _BV(ADSC)) {}
    acc += analogRead(VF_PIN);
  }
  return acc;
}
NOINL bool a0Floats() { return abs((int16_t)(a0Parked(14) - a0Parked(15))) > 16 * 60; }   // > ~0.3 V apart
NOINL uint8_t nFaults() { uint8_t n = 0; for (uint8_t f = 0; f < NF; f++) n += has(f); return n; }
NOINL void fault(uint8_t f) {
  if (has(f)) return;
  dbgF[f >> 3] |= 1 << (f & 7);
  Serial.print(F("# PROBLEM: ")); printNth(FMSGS, f); Serial.println();
}
NOINL void printMv(int16_t mv) {        // 4120 -> "4.120 V"
  if (mv < 0) { Serial.print('-'); mv = -mv; }
  Serial.print(mv / 1000); Serial.print('.');
  mv %= 1000;
  if (mv < 100) Serial.print('0');
  if (mv < 10) Serial.print('0');
  Serial.print(mv); Serial.print(F(" V"));
}

NOINL void dbgTitle(uint8_t n, const __FlashStringHelper *t) {
  Serial.print(F("# === part ")); Serial.print(n); Serial.print(F("/5: ")); Serial.println(t);
}

// A part after a faulty one: its readings are shown, but what they mean depends on the fault above.
NOINL bool dbgSkip() { Serial.println(F("# skipped: fix the above first")); return true; }

// End of a part: "part ok", or offer to stop - later parts build on this one.
NOINL bool dbgGate(uint8_t before) {
  if (nFaults() == before) { Serial.println(F("# part ok")); return true; }
  return askEnter(F("# later parts need this: go on anyway"));
}

// One point: name + expected mV, then the reading (A2 lead on Enter, or a typed meter value).
// pv[p] = mV, SKIP if skipped. false = quit.
NOINL bool dbgPt(uint8_t p, int16_t e, int16_t t) {
  Serial.print(F("# ")); Serial.print(p + 1); Serial.print(F(". ")); printNth(PNAMES, pgm_read_byte(&PNI[p]));
  Serial.print(F(": expect ")); printMv(e); Serial.println();
  float x; int8_t k = readLine(x);
  if (k < 0) return false;
  pv[p] = SKIP;
  if (!k && dbgLead) { x = readV(LEAD_PIN); k = 1; }
  if (k == 1) {
    if (x > 20) x /= 1000;                                  // typed in mV
    pv[p] = toMv(x);
    Serial.print(F("#    ")); printMv(pv[p]); Serial.println(approx(pv[p], e, t) ? F("  ok") : F("  OFF"));
  } else Serial.println(F("#    skipped"));
  return true;
}

// The tester's own reading (U2 -> A0) in mV, shown against what it should be (e >= 3000: OL).
NOINL int16_t dbgA0(int16_t e) {
  int16_t v = toMv(readV(VF_PIN));
  Serial.print(F("#    tester (A0) reads ")); printMv(v); Serial.print(F(", should be "));
  if (e >= 3000) Serial.println(F("OL")); else { printMv(e); Serial.println(); }
  return v;
}

// ---- 1. power: rails and the LM358 supply, PWM off
NOINL bool dbgPower() {
  const int16_t V = dV;
  dbgTitle(1, F("power (PWM off, DUT spot empty)"));
  pwmWrite(0); delay(100);
  if (!dbgPt(P_GND, 0, 100) || !dbgPt(P_RAIL, V, 150) || !dbgPt(P_PIN8, V, 150) ||
      !dbgPt(P_PIN4, 0, 100) || !dbgPt(P_AROW, V, 150)) return false;
  bool railOk = !lt(pv[P_RAIL], V - 150);
  if (pv[P_GND] > 100) fault(F_GND);
  if (!railOk) fault(F_RAIL);
  if (lt(pv[P_PIN8], 500) && pv[P_PIN4] > V - 500) fault(F_CHIP);
  else {
    if (railOk && lt(pv[P_PIN8], V - 150)) fault(F_PIN8);
    if (pv[P_PIN4] > 100) fault(F_PIN4);
  }
  if (railOk && lt(pv[P_AROW], V - 150)) fault(F_AROW);
  return dbgGate(0);
}

// ---- 2. PWM filter: D9 held at 5 V -> R2-R3 joint = 0.55 * 5 V, pin 3 = 0.1 * 5 V
NOINL bool dbgFilter() {
  const int16_t V = dV;
  dbgTitle(2, F("PWM filter (D9 held at 5 V)"));
  pwmWrite(PWM_FS); delay(100);
  uint8_t nb = nFaults();
  if (!dbgPt(P_D9, V, 150) || !dbgPt(P_N1, V * 11L / 20, V / 16) || !dbgPt(P_PIN3, V / 10, V / 100)) return false;
  int16_t n1 = pv[P_N1], p3 = pv[P_PIN3];
  if (lt(pv[P_D9], V - 150)) fault(F_D9);
  else if (lt(p3, V / 33)) fault(lt(n1, V / 7) ? F_R2 : n1 > V * 9L / 10 ? F_R3 : F_C2);
  else if (p3 > V * 9L / 10) fault(F_R4);
  else if (ok(p3) && !approx(p3, V / 10, V / 100)) fault(F_RVAL);
  return dbgGate(nb);
}

// ---- 3. current loop: U1 copies pin 3 onto T1's emitter. With the DUT spot empty nothing feeds the
// collector, so the base supplies the current and T1 saturates (collector just above the emitter).
NOINL bool dbgLoop() {
  dbgTitle(3, F("current loop (DUT spot empty)"));
  uint8_t nb = nFaults();
  int16_t es = ok(pv[P_PIN3]) ? pv[P_PIN3] : dV / 10, et = 20 + es / 20;   // emitter set point, tolerance
  if (!dbgPt(P_PIN2, es, et) || !dbgPt(P_E0, es, et)) return false;
  int16_t e0 = pv[P_E0], eb = ok(e0) ? e0 : es;
  if (!dbgPt(P_B0, eb + 720, 200)) return false;
  int16_t b0 = pv[P_B0];
  if (!dbgPt(P_PIN1, ok(b0) ? b0 : eb + 720, 50) || !dbgPt(P_C0, eb + 100, 250)) return false;
  int16_t p2 = pv[P_PIN2], p1 = pv[P_PIN1];
  int16_t a0 = dbgA0(9990);                                  // U2 sees the low collector: OL
  if (nb) return dbgSkip();
  bool low = lt(e0, es - et);                                // the emitter can't reach the set point
  if (e0 > es + et) fault(F_FB);                             // U1 stuck high
  else if (low) {
    if (p1 > 2500 && lt(b0, 300)) fault(F_PIN1);
    else if (lt(p1, 300) || p2 > es + et) fault(F_FB);
    else if (b0 > eb + 1000) fault(F_T1);
    else fault(F_R1);
  } else {
    if (ok(p2) && !approx(p2, es, et)) fault(F_FB);
    if (ok(b0) && !approx(b0 - eb, 720, 200)) fault(F_T1);
    if (ok(p1) && !approx(p1, b0, 50)) fault(F_PIN1);
  }
  if (!low) {                                                // T1 sinks: the collector must sit low
    if (pv[P_C0] > eb + 400) fault(F_CHIGH);
    else if (a0 < 3000) fault(a0Floats() ? F_A0 : F_R8C);
  }
  return dbgGate(nb);
}

// ---- 4. DUT path: 1 mA through a known resistor. Its K leg, T1's collector and R8's leg are one node
// at 5 V - I*R; U2 outputs 2 * pin 5 - K = the drop.
NOINL bool dbgDut() {
  const int16_t V = dV;
  float x;
  dbgTitle(4, F("DUT path (~1k resistor from A to K)"));
  int8_t k = ask(F("# its value in ohm (Enter = 1000):"), x);
  if (k < 0) return false;
  dR = k == 1 && x > 0 ? (x < 20 ? x * 1000 : x) : 1000;
  uint8_t nb = nFaults();
  float ic = setCurrent(1.0); dN = code; delay(SETTLE_MS * 3);
  int16_t v3 = (int32_t)dN * V / PWM_FS / 10;                // what U1 holds on the emitter (KDIV = 0.1)
  int16_t dx = ic * dR * 1.016f;                             // expected drop, mV (+1.6 % through R8)
  int16_t rk = V - dx;
  if (!dbgPt(P_RA, V, 150) || !dbgPt(P_RK, rk, 100 + dx / 7)) return false;
  int16_t rkm = pv[P_RK], kk = ok(rkm) ? rkm : rk;
  if (!dbgPt(P_C1, kk, 100) || !dbgPt(P_E1, v3, 20 + v3 / 20)) return false;
  int16_t e1 = pv[P_E1], e1b = ok(e1) ? e1 : v3;
  if (!dbgPt(P_B1, e1b + 680, 170) || !dbgPt(P_R8, kk, 100)) return false;
  int16_t c1 = pv[P_C1], ra = pv[P_RA], r8 = pv[P_R8], p5e = V / 2;
  int16_t d = ok(ra) && ok(rkm) ? ra - rkm : SKIP;           // drop across the resistor
  // U2 reading that drop proves R6-R9 right, so pins 5-7 (100k points a hand on the lead misreads) are skipped
  dA0 = dbgA0(ok(d) ? d : dx);
  bool fl = a0Floats();
  if (fl || d < 300 || !approx(dA0, d, 250)) {
    if (!dbgPt(P_PIN5, V / 2, V * 3L / 100)) return false;
    if (ok(pv[P_PIN5])) p5e = pv[P_PIN5];
    if (!dbgPt(P_PIN6, p5e, 30)) return false;
    int16_t e7 = 2 * p5e - (ok(r8) ? r8 : kk);              // what U2 must output, up to its ceiling
    if (e7 > V - 1150) e7 = V - 1150;
    if (!dbgPt(P_PIN7, e7, 60)) return false;
  }
  int16_t p5 = pv[P_PIN5], p7 = pv[P_PIN7];
  dKok = false;
  if (nb > has(F_R8C) + has(F_A0)) return dbgSkip();         // the current path upstream is broken
  if (lt(ra, V - 150)) fault(F_RESA);
  if (lt(rkm, 100)) fault(F_KGND);
  else if (approx(rkm, pv[P_B1], 120) && lt(c1, rkm - 300)) fault(F_KBASE);
  else if (approx(rkm, e1, 80) && e1 > v3 + 100) fault(F_KEMIT);
  else if (lt(d, 30)) fault(F_KOPEN);
  else if (ok(c1) && ok(rkm) && !approx(c1, rkm, 100)) fault(F_KSPLIT);
  else if (ok(d)) {
    // T1's share of the DUT current vs what the emitter voltage says it sinks, both x R1: in mV
    int16_t it = (d / dR - iR8(d / 1000.0f)) * cfg.r1;
    if (ok(c1) && c1 - e1b < 300) fault(F_RBIG);
    else if (it < e1b * 9L / 10) fault(F_T1REV);
    else if (it > e1b * 23L / 20) fault(F_IHIGH);
  }
  if (ok(r8) && !approx(r8, kk, 100) && !approx(r8, c1, 100)) fault(F_R8ROW);
  if (lt(p5, V * 9L / 20)) fault(F_R6);                      // R6 + R7 hold pin 5 at half the A row
  else if (p5 > V * 11L / 20) fault(F_R7);
  int16_t p6 = pv[P_PIN6];
  if (ok(p6) && !approx(p6, p5e, 30)) {                      // U2 pinned, not balanced
    // whatever U2 does, R8 + R9 alone hold pin 6 halfway between R8's leg and pin 7
    if (ok(r8) && ok(p7) ? p6 > (r8 + p7) / 2 + 300 : approx(p6, r8, 150) && p6 > p5e + 100) fault(F_R9);
    else if (nFaults() == nb) fault(F_U2);
  } else if (ok(p7) && ok(r8)) {                             // gain R9/R8 = (p7 - p5) / (p5 - r8) = 1
    int16_t in = p5e - r8;
    if (abs(in) > 300 && abs(p7 - p5e - in) > abs(in) / 7) fault(F_GAIN);
  }
  if (fl || (ok(p7) && !approx(dA0, p7, 60))) fault(F_A0);
  bool clean = nFaults() == nb;
  dKok = clean && !has(F_A0);                                // part 4 clean, A0 wired: the probe test can trust A0
  if (!clean && has(F_R8C)) { dbgF[F_R8C >> 3] &= ~(1 << (F_R8C & 7)); nb--; }   // part 4 named the wire
  return dbgGate(nb);
}

// ---- 5. probe: it must sit on the K node, and touching it to + must zero the reading
NOINL bool dbgProbe() {
  dbgTitle(5, F("probe (resistor still in)"));
  uint8_t nb = nFaults();
  int16_t kk = ok(pv[P_RK]) ? pv[P_RK] : dV - 1000;
  if (!dbgPt(P_PROBE, kk, 100)) return false;
  int16_t pr = pv[P_PROBE];
  if (ok(pr) && !approx(pr, kk, 100)) fault(approx(pr, pv[P_B1], 100) ? F_PBASE : pr > dV - 200 ? F_PA : F_PNC);
  if (!askEnter(F("# touch the probe to the + rail and hold it"))) return false;
  int16_t z = 2 * (ok(pv[P_PIN5]) ? pv[P_PIN5] : dV / 2) - dV; if (z < 0) z = 0;   // K at 5 V: zero drop
  if (dbgA0(z) > z + 150 && dKok && nFaults() == nb) fault(F_PSHORT);
  return true;
}

// ---- calibration: current gain + Vf offset from the resistor, Vf gain from a 1N4148
NOINL bool dbgCal() {
  float x;
  Serial.println(F("# === no wiring problems - calibrating"));
  float vt = (pv[P_RA] - pv[P_RK]) / 1000.0f;                // true drop, V
  float it1 = vt * 1000 / dR - iR8(vt);                      // T1's real current, mA
  cfg.ig = it1 / iCmd(dN); cfg.io = 0; cpI.ok = false;
  Serial.print(F("# 1 mA set gives ")); Serial.print(it1, 3); Serial.println(F(" mA: current gain saved"));
  cfg.vg = 1; cfg.vo = 0; cpV.ok = false;
  addCal(cpV, dA0 / 1000.0f, vt, cfg.vg, cfg.vo, true, 0.10f);
  if (!askEnter(F("# lift the probe; 1N4148 instead of the resistor, stripe to K"))) return false;
  setCurrent(1.0); delay(SETTLE_MS * 3);
  float vr = readV(VF_PIN);
  int8_t k = ask(dbgLead ? F("# A2 lead on its stripe leg") : F("# meter ACROSS it: red on the plain end, black on the stripe"), x);
  if (k < 0) return false;
  if (!k && dbgLead) { x = (ok(pv[P_RA]) ? pv[P_RA] : dV) / 1000.0f - readV(LEAD_PIN); k = 1; }
  if (k == 1 && vr < VF_OPEN && fabs(vr - x) < 0.5f) addCal(cpV, vr, x, cfg.vg, cfg.vo, true, 0.10f);
  if (!dbgLead) {                          // a meter's diode mode is a ~constant current: I = V / R
    k = ask(F("# meter in DIODE mode on the loose resistor (Enter = skip)"), x);
    if (k < 0) return false;
    if (k == 1 && x > 0.03f && x < 3) cfg.probe = x * 1000 / dR;
  }
  saveCfg();
  if (!askEnter(F("# empty the DUT spot, probe in the air"))) return false;
  setCurrent(cfg.probe); delay(SETTLE_MS * 3);
  if (dbgA0(9990) < 3000) fault(F_AK);
  return true;
}

NOINL void cmdDebug() {
  float x;
  for (uint8_t i = 0; i < NPT; i++) pv[i] = SKIP;
  memset(dbgF, 0, sizeof dbgF);
  pinMode(LEAD_PIN, INPUT);
  pwmWrite(0);
  Serial.println(F("# debug: points to GND. Enter or a value, s = skip, q = quit"));
  Serial.println(F("#  a = test lead: a jumper in Uno A2, touch each point"));
  int8_t k = ask(F("#  m = meter on DC V, black on GND, type the value"), x);
  if (k >= 0) {
    dbgLead = k != 'm';
    Serial.print(F("# meter on the Uno's 5V pin (Enter = keep ")); printMv((int16_t)cfg.vcc);
    k = ask(F(")"), x);
  }
  if (k == 1) {
    if (x > 100) x /= 1000;                                  // typed in mV
    if (x > 4.5f && x < 5.5f) {
      if (fabs(x * 1000 - cfg.vcc) > 5) { cfg.vcc = x * 1000; cfg.ig = 1; cfg.io = 0; cfg.vg = 1; cfg.vo = 0; saveCfg(); }
    } else Serial.println(F("# not 4.5-5.5 V: weak USB? kept the old value"));
  }
  dV = cfg.vcc;
  bool go = k >= 0 && dbgPower() && dbgFilter() && dbgLoop() && dbgDut() && dbgProbe();
  if (go && !nFaults() && ok(pv[P_RA]) && ok(pv[P_RK]) && dA0 < 3000) go = dbgCal();
  pwmWrite(0);
  if (!go) { Serial.println(F("# debug stopped")); done(); return; }

  uint8_t nf = nFaults();
  Serial.print(F("# === result: "));
  if (!nf) Serial.println(F("no problems found"));
  else {
    Serial.print(nf); Serial.println(F(" problem(s), fix top to bottom, then debug again:"));
    for (uint8_t f = 0; f < NF; f++) if (has(f)) { Serial.print(F("#  - ")); printNth(FMSGS, f); Serial.println(); }
  }
  printCfg();
  done();
}

NOINL void printHelp() {
  Serial.println(F("# cmds (mA/V): debug | live [mA] | scan [save|part|pins] | chips | ref [clear]"));
  Serial.println(F("#  sweep <a> <b> <n> [log|lin] | vec <i...> | test [part] | parts"));
  Serial.println(F("#  set <mA> | off | meas | calv <V> | cali <mA> | calclear"));
  Serial.println(F("#  probe <mA> | r1 <ohm> | vcc <mV> | imax <mA> | cfg | reset"));
  done();
}

void handle(char *line) {
  for (char *c = line; *c; c++) *c = tolower(*c);
  char *cmd = strtok(line, " ,\t");
  if (!cmd) return;
  char *a1 = strtok(NULL, " ,\t");

  if      (!strcmp(cmd, "help") || !strcmp(cmd, "?")) printHelp();
  else if (!strcmp(cmd, "id") || !strcmp(cmd, "cfg")) { printCfg(); done(); }
  else if (!strcmp(cmd, "sweep")) {
    char *a2 = strtok(NULL, " ,\t"), *a3 = strtok(NULL, " ,\t"), *a4 = strtok(NULL, " ,\t");
    if (!a1 || !a2) { Serial.println(F("# usage: sweep <start> <stop> <n> [log|lin]")); done(); return; }
    float s = atof(a1);
    bool lg = a4 ? strcmp(a4, "lin") != 0 : s > 0;   // default log, lin if start = 0
    cmdSweep(s, atof(a2), a3 ? atoi(a3) : 40, lg);
  }
  else if (!strcmp(cmd, "vec")) {
    if (!a1) { Serial.println(F("# usage: vec <i1> <i2> ...")); done(); return; }
    cmdVec(a1);
  }
  else if (!strcmp(cmd, "live"))  cmdLive(a1 ? atof(a1) : 0);
  else if (!strcmp(cmd, "scan")) {                 // scan [save] [part | pins], any order
    int n = 0; int8_t part = -1; bool save = false; char *bad = NULL;
    for (char *a = a1; a; a = strtok(NULL, " ,\t")) {
      int8_t k = findChip(a);
      if (!strcmp(a, "save"))                     save = true;
      else if (k >= 0)                            part = k;
      else if (isdigit(*a) && atoi(a) <= SCAN_MAX) n = atoi(a);
      else                                        bad = a;
    }
    if (bad) { Serial.print(F("# unknown chip '")); Serial.print(bad); Serial.println(F("' (see `chips`)")); done(); }
    else cmdScan(n, save, part);
  }
  else if (!strcmp(cmd, "chips")) cmdChips();
  else if (!strcmp(cmd, "debug")) cmdDebug();
  else if (!strcmp(cmd, "end") || !strcmp(cmd, "q")) { Serial.println(F("# no scan running")); done(); }
  else if (!strcmp(cmd, "ref"))   cmdRef(a1 && !strcmp(a1, "clear"));
  else if (!strcmp(cmd, "test"))  cmdTest(a1);
  else if (!strcmp(cmd, "parts")) cmdParts();
  else if (!strcmp(cmd, "set"))   { if (a1) cmdSet(atof(a1)); else { Serial.println(F("# usage: set <mA>")); done(); } }
  else if (!strcmp(cmd, "off"))   { pwmWrite(0); Serial.println(F("# off")); done(); }
  else if (!strcmp(cmd, "meas"))  { printHeader(); printRow(measure()); done(); }
  else if (!strcmp(cmd, "cali")) {
    if (!a1 || !code) { Serial.println(F("# usage: set <mA>, then cali <mA>")); done(); return; }
    float vf = cfg.vg * readV(VF_PIN) + cfg.vo;      // meter is in series with the DUT
    addCal(cpI, iCmd(code), atof(a1) - iR8(vf), cfg.ig, cfg.io, false, 0.2f * iCmd(code));
    printCfg(); done();
  }
  else if (!strcmp(cmd, "calv")) {
    if (!a1 || !code) { Serial.println(F("# usage: set <mA>, then calv <V>")); done(); return; }
    addCal(cpV, readV(VF_PIN), atof(a1), cfg.vg, cfg.vo, true, 0.10f);
    printCfg(); done();
  }
  else if (!strcmp(cmd, "calclear")) {
    cfg.ig = 1; cfg.io = 0; cfg.vg = 1; cfg.vo = 0; cpI.ok = cpV.ok = false;
    saveCfg(); printCfg(); done();
  }
  else if (!strcmp(cmd, "r1")) {
    if (!a1 || atof(a1) <= 0) { Serial.println(F("# usage: r1 <ohm>")); done(); return; }
    cfg.r1 = atof(a1); cfg.ig = 1; cfg.io = 0; cpI.ok = false; saveCfg();
    Serial.println(F("# current cal cleared (re-run cali)")); printCfg(); done();
  }
  else if (!strcmp(cmd, "vcc")) {
    if (!a1 || atof(a1) < 3000 || atof(a1) > 5500) { Serial.println(F("# usage: vcc <mV>")); done(); return; }
    cfg.vcc = atof(a1); cfg.ig = 1; cfg.io = 0; cfg.vg = 1; cfg.vo = 0; cpI.ok = cpV.ok = false; saveCfg();
    Serial.println(F("# cal cleared (re-run cali/calv)")); printCfg(); done();
  }
  else if (!strcmp(cmd, "probe")) {
    if (!a1 || atof(a1) <= 0 || atof(a1) > 20) { Serial.println(F("# usage: probe <mA>")); done(); return; }
    cfg.probe = atof(a1); saveCfg(); printCfg(); done();
  }
  else if (!strcmp(cmd, "imax")) {
    if (!a1 || atof(a1) <= 0) { Serial.println(F("# usage: imax <mA>")); done(); return; }
    cfg.imax = atof(a1); saveCfg(); printCfg(); done();
  }
  else if (!strcmp(cmd, "reset")) { cfg = DEFAULTS; cpI.ok = cpV.ok = false; saveCfg(); printCfg(); done(); }
  else { Serial.print(F("# err: unknown '")); Serial.print(cmd); Serial.println(F("' (try `help`)")); done(); }
}

// ---------------- main ----------------
char buf[96];
uint8_t len = 0;

void setup() {
  pwmInit();                      // PWM pin low before anything else
  Serial.begin(115200);
  loadCfg();
  printCfg();
  Serial.println(F("# ready - type `help`"));
}

void loop() {
  int c;
  while ((c = serialChar()) >= 0) {
    if (c == '\n') { buf[len] = 0; if (len) handle(buf); len = 0; }
    else if (len < sizeof(buf) - 1) buf[len++] = c;
  }
}
