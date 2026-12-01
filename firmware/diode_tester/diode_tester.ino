/*
  diode_tester.ino  -  IC diode tester, Arduino Uno firmware

  PWM -> 2-stage RC filter -> LM358 (U1) + 2N3904 current sink through the DUT.
  LM358 (U2) difference amp outputs Vf across the DUT -> A0.

  Wiring (see hardware/breadboard_annotated.jpg)
    D9   -> R2 (PWM in)              Timer1, 12-bit, 3.9 kHz
    A0   <- LM358 pin 7 (Vf out)
    A1   <- T1 emitter / top of R1   optional: set HAS_I_SENSE to 1
    GND  -- breadboard GND (must be common)
    5V   -- breadboard +5V

  Serial 115200 baud, one command per line. Type `help`.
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

const uint16_t PWM_FS    = 4096;                 // 12-bit: duty = n / 4096, 16 MHz / 4096 = 3.9 kHz
const float    KDIV      = 2222.0f / 22222.0f;   // (R4+R5) / (R2+R3+R4+R5) = 0.1
const uint16_t SETTLE_MS = 30;                   // filter tau ~2.7 ms -> 30 ms is ~11 tau
const uint8_t  NAVG      = 64;                   // ADC samples averaged per reading
const float    R8_OHM    = 100000.0f;            // diff-amp R8: also pulls ~20 uA through the DUT
const float    VF_OPEN   = 3.00;                 // LM358 output tops out ~3.3-3.5 V
const float    VF_SHORT  = 0.10;
const char     VERSION[] = "1.0";

// ---------------- part test vectors ----------------
// {current mA, Vmin V, Vmax V}. Room-temperature sanity bands; the 1N4148
// 1.00 V @ 10 mA limit is the datasheet max. Tune with known-good parts.
struct TestPt { float i, vmin, vmax; };
struct Part   { const char *name; uint8_t n; TestPt pt[3]; };
struct Meas   { float i, im, vraw, vf; };   // DUT mA (from setpoint), mA via A1, V raw, V calibrated

const Part PARTS[] = {
  { "1n4148",   2, { {1.0, 0.50, 0.75}, {10.0, 0.60, 1.00} } },
  { "si",       2, { {1.0, 0.45, 0.80}, {10.0, 0.55, 1.00} } },
  { "schottky", 2, { {1.0, 0.10, 0.45}, {10.0, 0.20, 0.60} } },
  { "led-red",  2, { {1.0, 1.50, 2.00}, {10.0, 1.60, 2.30} } },
};
const uint8_t NPARTS = sizeof(PARTS) / sizeof(PARTS[0]);

// ---------------- config (EEPROM) ----------------
struct Cfg {
  uint16_t magic;
  float r1;     // ohm  - measure R1 with a multimeter
  float vcc;    // mV   - measure the 5V rail (ADC ref + PWM amplitude)
  float imax;   // mA   - software current limit
  float ig, io; // current cal: i_true = ig * i_cmd + io
  float vg, vo; // Vf cal:      v_true = vg * v_raw + vo
};
const uint16_t MAGIC = 0xD10D;
const Cfg DEFAULTS = { MAGIC, 10.0, 5000.0, 20.0, 1.0, 0.0, 1.0, 0.0 };
Cfg cfg;

struct CalPt { float raw, tru; bool ok; };
CalPt cpI = {0, 0, false}, cpV = {0, 0, false};

uint16_t code = 0;        // present duty numerator n (0..PWM_FS)
uint8_t  clampWhy = 0;    // 0 none, 1 imax, 2 hardware max

void saveCfg() { EEPROM.put(0, cfg); }
void loadCfg() {
  EEPROM.get(0, cfg);
  if (cfg.magic != MAGIC || isnan(cfg.r1) || cfg.r1 <= 0) { cfg = DEFAULTS; saveCfg(); }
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
void pwmWrite(uint16_t n) {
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
float iCmd(uint16_t n)    { return (float)n / PWM_FS * iFull(); }           // uncalibrated
float iTrue(uint16_t n)   { return n ? cfg.ig * iCmd(n) + cfg.io : 0.0f; }  // calibrated
float iHwMax()            { return iTrue(PWM_FS); }
// R8 sits between the DUT cathode (VCC - Vf) and U2's inverting input (~VCC/2),
// so the DUT carries an extra (VCC/2 - Vf)/R8 on top of T1's current.
float iR8(float vf)       { return (cfg.vcc * 0.5f - vf * 1000.0f) / R8_OHM; }  // mA

float setCurrent(float target) {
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
float readV(uint8_t pin) {                        // volts, uncalibrated
  analogRead(pin);                                // discard first sample after mux switch
  uint32_t acc = 0;
  for (uint8_t k = 0; k < NAVG; k++) acc += analogRead(pin);
  return acc * (cfg.vcc / 1000.0f) / (1024.0f * NAVG);
}

Meas measure() {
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

Meas stepTo(float target) { setCurrent(target); delay(SETTLE_MS); return measure(); }

void printHeader() { Serial.println(F("i_set_mA,i_meas_mA,vf_V")); }
void printRow(const Meas &m) {
  Serial.print(m.i, 4);  Serial.print(',');
  Serial.print(m.im, 4); Serial.print(',');
  Serial.println(m.vf, 4);
}
void done() { Serial.println(F("# done")); }

void noteClamp() {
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
void cmdSweep(float a, float b, int n, bool lg) {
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

void cmdVec(char *first) {                       // continues the caller's strtok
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

void cmdParts() {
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

void cmdTest(const char *name) {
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

void cmdSet(float mA) {
  setCurrent(mA);
  noteClamp();
  delay(SETTLE_MS);
  Meas m = measure();
  printHeader();
  printRow(m);
  if (code) { Serial.print(F("# holding ")); Serial.print(m.i, 3); Serial.println(F(" mA - `off` to stop")); }
  done();
}

// Calibration: one point = gain-only (current) / offset-only (Vf); two points = gain + offset.
void addCal(CalPt &p, float raw, float tru, float &g, float &o, bool offsetOnly, float minSpan) {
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
             Serial.println(F("# 1-point cal saved (add a 2nd point at a different current for gain+offset)")); }
  saveCfg();
}

void printCfg() {
  Serial.print(F("# diode_tester v")); Serial.println(VERSION);
  Serial.print(F("# r1="));    Serial.print(cfg.r1, 3);    Serial.print(F(" ohm  vcc="));
  Serial.print(cfg.vcc, 0);    Serial.print(F(" mV  imax=")); Serial.print(cfg.imax, 2);
  Serial.print(F(" mA  hwmax=")); Serial.print(iHwMax(), 2); Serial.println(F(" mA"));
  Serial.print(F("# cal: i = ")); Serial.print(cfg.ig, 4); Serial.print(F("*i_cmd + ")); Serial.print(cfg.io, 4);
  Serial.print(F(" mA | vf = ")); Serial.print(cfg.vg, 4); Serial.print(F("*v_raw + ")); Serial.print(cfg.vo, 4);
  Serial.println(F(" V"));
  Serial.print(F("# i_sense(A1): ")); Serial.println(HAS_I_SENSE ? F("on") : F("off"));
}

void printHelp() {
  Serial.println(F("# commands (mA / V):"));
  Serial.println(F("#  sweep <start> <stop> <n> [log|lin]  I-V sweep -> CSV (default log)"));
  Serial.println(F("#  vec <i1> <i2> ...                   run a current vector -> CSV"));
  Serial.println(F("#  test [part]                         pass/fail vs part vector (default 1n4148)"));
  Serial.println(F("#  parts                               list part vectors"));
  Serial.println(F("#  set <mA> | off | meas               hold a current / stop / read once"));
  Serial.println(F("#  cali <mA>   meter reading of the real current at the present `set`"));
  Serial.println(F("#  calv <V>    meter reading across the DUT at the present `set`"));
  Serial.println(F("#  calclear | r1 <ohm> | vcc <mV> | imax <mA> | cfg | reset"));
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
  else if (!strcmp(cmd, "test"))  cmdTest(a1);
  else if (!strcmp(cmd, "parts")) cmdParts();
  else if (!strcmp(cmd, "set"))   { if (a1) cmdSet(atof(a1)); else { Serial.println(F("# usage: set <mA>")); done(); } }
  else if (!strcmp(cmd, "off"))   { pwmWrite(0); Serial.println(F("# off")); done(); }
  else if (!strcmp(cmd, "meas"))  { printHeader(); printRow(measure()); done(); }
  else if (!strcmp(cmd, "cali")) {
    if (!a1 || !code) { Serial.println(F("# usage: `set <mA>`, read the meter, then `cali <mA>`")); done(); return; }
    float vf = cfg.vg * readV(VF_PIN) + cfg.vo;      // meter is in series with the DUT
    addCal(cpI, iCmd(code), atof(a1) - iR8(vf), cfg.ig, cfg.io, false, 0.2f * iCmd(code));
    printCfg(); done();
  }
  else if (!strcmp(cmd, "calv")) {
    if (!a1 || !code) { Serial.println(F("# usage: `set <mA>`, read Vf with the meter, then `calv <V>`")); done(); return; }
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
    if (!a1 || atof(a1) < 3000 || atof(a1) > 5500) { Serial.println(F("# usage: vcc <mV>  (e.g. vcc 4970)")); done(); return; }
    cfg.vcc = atof(a1); cfg.ig = 1; cfg.io = 0; cfg.vg = 1; cfg.vo = 0; cpI.ok = cpV.ok = false; saveCfg();
    Serial.println(F("# cal cleared (re-run cali/calv)")); printCfg(); done();
  }
  else if (!strcmp(cmd, "imax")) {
    if (!a1 || atof(a1) <= 0) { Serial.println(F("# usage: imax <mA>")); done(); return; }
    cfg.imax = atof(a1); saveCfg(); printCfg(); done();
  }
  else if (!strcmp(cmd, "reset")) { cfg = DEFAULTS; cpI.ok = cpV.ok = false; saveCfg(); printCfg(); done(); }
  else { Serial.print(F("# err: unknown command '")); Serial.print(cmd); Serial.println(F("' - try `help`")); done(); }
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
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\r') continue;
    if (c == '\n') { buf[len] = 0; if (len) handle(buf); len = 0; }
    else if (len < sizeof(buf) - 1) buf[len++] = c;
  }
}
