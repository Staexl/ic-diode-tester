// PC simulator: runs the real firmware (.ino) against a model of the analog front end.
// PWM -> RC filter -> LM358 current sink -> DUT; LM358 diff amp -> A0.
// Env vars set the "real" hardware the firmware doesn't know about:
//   DUT=1n4148|led|schottky|open|short|reverse  R1_ACT (ohm)  VCC_ACT (V)  VOS (op-amp offset, V)
//   R6E..R9E (resistor scale factors, 1.00 = exact 100k)
// stdin: firmware commands, one per line. Sim-only: "!truth" prints the true DUT current and Vf.
#include "Arduino.h"
#include "EEPROM.h"
#include <random>
SimSerial Serial; EEPROMClass EEPROM;
volatile uint8_t TCCR1A, TCCR1B; volatile uint16_t TCNT1, ICR1, OCR1A;
void setup(); void loop();

static double now_s = 0;                       // sim clock
static uint8_t pin9 = 0;
static double v3 = 0;                          // filter output (U1 +in)
static std::mt19937 rng(42);
static double env(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const char *envs(const char *k, const char *d) { const char *v = getenv(k); return v ? v : d; }
// actual hardware (what the firmware doesn't know)
static double VCC = env("VCC_ACT", 4.95), R1 = env("R1_ACT", 10.0), VOS = env("VOS", 0.002);
static double R6 = 100e3 * env("R6E", 1.00), R7 = 100e3 * env("R7E", 1.00),
              R8 = 100e3 * env("R8E", 1.00), R9 = 100e3 * env("R9E", 1.00);
static const double KDIV_ACT = 2222.0 / 22222.0, ALPHA = 0.995, VOH = 3.40, TAU = 2.71e-3;
static const char *DUT = envs("DUT", "1n4148");

void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t p, uint8_t v) { if (p == 9) { TCCR1A &= ~_BV(COM1A1); pin9 = v; } }
unsigned long millis() { return (unsigned long)(now_s * 1000); }

static double dutyNow() {
  bool mode14 = (TCCR1A & 3) == 2 && (TCCR1B & 0x18) == 0x18 && (TCCR1B & 7) == 1;
  if (!mode14) { fprintf(stderr, "SIM: Timer1 not in mode 14 clk/1!\n"); exit(2); }
  if (TCCR1A & _BV(COM1A1)) return (OCR1A + 1.0) / (ICR1 + 1.0);
  return pin9 ? 1.0 : 0.0;
}
static void advance(double dt) {               // 1st-order filter with the slow pole
  double target = dutyNow() * VCC * KDIV_ACT;
  v3 = target + (v3 - target) * exp(-dt / TAU);
  now_s += dt;
}
void delay(unsigned long ms) { advance(ms / 1000.0); }

// DUT: returns Vf for current I (A). params: Is, n, Rs
static bool dutParams(double &Is, double &n, double &Rs) {
  if (!strcmp(DUT, "1n4148"))   { Is = 2.52e-9; n = 1.752; Rs = 0.568; return true; }
  if (!strcmp(DUT, "led"))      { Is = 9.4e-15; n = 2.5;   Rs = 2.0;   return true; }
  if (!strcmp(DUT, "schottky")) { Is = 1e-6;    n = 1.1;   Rs = 0.5;   return true; }
  return false;
}
double g_trueI = 0, g_trueVf = 0;              // exposed for checks
static double frontEnd(double &vR1) {          // returns diff-amp output voltage
  double ve = v3 + VOS; if (ve < 0) ve = 0;    // U1 drives emitter to V3+Vos
  double iE = ve / R1, iC = ALPHA * iE;
  double Va = VCC, vf, iD;
  double Is, n, Rs;
  if (!strcmp(DUT, "open") || !strcmp(DUT, "reverse")) {
    // no DUT path: T1 saturates if any current is commanded, collector ~ emitter
    double vc = iE > 1e-7 ? ve + 0.05 : 2.5;
    vf = Va - vc; iD = 0;
  } else if (!strcmp(DUT, "short")) { vf = 0; iD = iC; }
  else if (dutParams(Is, n, Rs)) {
    vf = 0.5; double Vt = 0.025852;
    for (int k = 0; k < 60; k++) {             // I_D = I_C + I_R8, I_R8 = (Vc - Vm)/R8
      double vm = Va * R7 / (R6 + R7);
      iD = iC + ((Va - vf) - vm) / R8; if (iD < 0) iD = 0;
      double nv = n * Vt * log(iD / Is + 1) + iD * Rs;
      vf = 0.5 * vf + 0.5 * nv;
    }
  } else { fprintf(stderr, "SIM: bad DUT\n"); exit(2); }
  g_trueI = iD * 1000; g_trueVf = vf;
  double vc = Va - vf, vp = Va * R7 / (R6 + R7);
  double out = vp * (1 + R9 / R8) - vc * R9 / R8;
  if (out < 0.003) out = 0.003;
  if (out > VOH) out = VOH;
  vR1 = iE * R1;
  return out;
}
int analogRead(uint8_t pin) {
  advance(112e-6);
  double vR1, out = frontEnd(vR1);
  double v = pin == A0 ? out : pin == A1 ? vR1 : 0;
  std::normal_distribution<double> noise(0, 0.6);   // ~0.6 LSB rms
  int c = (int)floor(v / VCC * 1024 + noise(rng));
  return c < 0 ? 0 : c > 1023 ? 1023 : c;
}
int main() {
  setup();
  char line[256];
  while (fgets(line, sizeof line, stdin)) {
    if (!strncmp(line, "!truth", 6)) {            // sim-only: print true DUT I, Vf
      double vR1; frontEnd(vR1);
      printf("!truth I=%.5f mA Vf=%.5f V\r\n", g_trueI, g_trueVf); fflush(stdout); continue;
    }
    for (char *c = line; *c; c++) Serial.rx.push_back(*c);
    while (Serial.available()) loop();
  }
}
