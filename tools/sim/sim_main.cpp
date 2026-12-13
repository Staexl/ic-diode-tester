// PC simulator: runs the real firmware (.ino) against a DC model of the whole board.
// Every breadboard node is solved by Newton-Raphson on node voltages: Uno D9 -> R2/C1/R3/C2 -> R4+R5
// divider -> LM358 U1 + 2N3904 current sink -> DUT; LM358 U2 difference amp + 1k pull-down -> A0.
// Op-amps are high-gain amps with an LM358-like output range (0 .. VCC-1.15 V); T1 is Ebers-Moll
// with the 2N3904 SPICE values. The filter's dynamics are skipped (the firmware waits >= 11 tau).
//
// Env vars set the "real" hardware the firmware doesn't know about:
//   DUT=1n4148|led|schottky|open|short|reverse|r<ohm>    R1_ACT (ohm)   VCC_ACT (V)   VOS (U1 offset, V)
//   R6E..R9E (resistor scale factors, 1.00 = exact 100k)   FAULT=<wiring fault, see buildNet()>
// stdin: firmware input, one line each. Sim-only lines start with '!':
//   !truth              true DUT current (mA) and Vf (V)
//   !dut <type>         swap the part in the DUT spot (same names as DUT=)
//   !probe air|rail|gnd where the orange probe's free end is
//   !lead <node>        what the A2 test lead touches (node names in NODE_NAMES, AIR = nothing)
//   !v <node>           print that node's voltage to GND, as a meter would show it
#include "Arduino.h"
#include "EEPROM.h"
#include <random>
#include <vector>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
SimSerial Serial; EEPROMClass EEPROM;
volatile uint8_t TCCR1A, TCCR1B; volatile uint16_t TCNT1, ICR1, OCR1A;
void setup(); void loop();

static double now_s = 0;                       // sim clock
static uint8_t pin9 = 0;
static std::mt19937 rng(42);
static double env(const char *k, double d) { const char *v = getenv(k); return v ? atof(v) : d; }
static const char *envs(const char *k, const char *d) { const char *v = getenv(k); return v ? v : d; }
// actual hardware (what the firmware doesn't know)
static double VCC = env("VCC_ACT", 5.10), R1 = env("R1_ACT", 324.0), VOS = env("VOS", 0.002);
static double R6 = 100e3 * env("R6E", 1.00), R7 = 100e3 * env("R7E", 1.00),
              R8 = 100e3 * env("R8E", 1.00), R9 = 100e3 * env("R9E", 1.00);
static const double KDIV_ACT = 2222.0 / 22222.0;
static std::string DUT = envs("DUT", "1n4148"), PROBE = "air", FAULT = envs("FAULT", "none");
static int leadNode = -1;                      // -1 = lead touching nothing

void pinMode(uint8_t, uint8_t) {}
void digitalWrite(uint8_t p, uint8_t v) { if (p == 9) { TCCR1A &= ~_BV(COM1A1); pin9 = v; } }
unsigned long millis() { return (unsigned long)(now_s * 1000); }
void delay(unsigned long ms) { now_s += ms / 1000.0; }

static double dutyNow() {
  bool mode14 = (TCCR1A & 3) == 2 && (TCCR1B & 0x18) == 0x18 && (TCCR1B & 7) == 1;
  if (!mode14) { fprintf(stderr, "SIM: Timer1 not in mode 14 clk/1!\n"); exit(2); }
  if (TCCR1A & _BV(COM1A1)) return (OCR1A + 1.0) / (ICR1 + 1.0);
  return pin9 ? 1.0 : 0.0;
}

// ---------------- circuit ----------------
// Node 0..2 are sources: GND, the 5 V rail, and the D9 pin's PWM average.
enum { G, VP, D9S, D9, N1, N2, N3, PIN2, E, B, PIN1, C, KROW, R8K, P5, P6, OUT, PROBEN, AROW, DM, NNODE };
static const char *NODE_NAMES[NNODE] = { "G", "VP", "D9S", "D9", "N1", "N2", "N3", "PIN2", "E", "B", "PIN1",
                                         "C", "KROW", "R8K", "P5", "P6", "OUT", "PROBE", "AROW", "DM" };
static int nodeByName(const char *s) {
  for (int i = 0; i < NNODE; i++) if (!strcmp(s, NODE_NAMES[i])) return i;
  return -1;
}
struct Res { int a, b; double g; };
struct Dio { int a, k; double is, n; };
struct OpAmp { int p, n, out; double vos; };
struct Bjt { int c, b, e; };
static std::vector<Res> res; static std::vector<Dio> dio; static std::vector<OpAmp> amps; static std::vector<Bjt> bjts;
static int dutRes = -1, dutDio = -1;           // index of the DUT element (for !truth)
static double V[NNODE];                        // node voltages, warm start for the next solve
static const double VT = 0.025852, WIRE = 0.01;

static void R(int a, int b, double ohm) { res.push_back({a, b, 1.0 / ohm}); }
static bool fault(const char *f) { return ("," + FAULT + ",").find("," + std::string(f) + ",") != std::string::npos; }   // FAULT=a,b moves several wires

// The breadboard as built, with FAULT applied. Wires are 10 mohm resistors, so a fault is a wire moved.
static void buildNet(double duty) {
  res.clear(); dio.clear(); amps.clear(); bjts.clear(); dutRes = dutDio = -1;
  V[G] = 0; V[VP] = VCC; V[D9S] = duty * VCC;
  if (!fault("d9_open")) R(D9S, D9, 25);                       // ATmega pin driver ~25 ohm
  R(D9, N1, 10e3);                                             // R2
  if (!fault("r3_open")) R(N1, N2, 10e3);                      // R3
  R(N2, N3, 2200);                                             // R4
  if (!fault("r5_open")) R(N3, G, 22);                         // R5
  R(E, G, fault("r1_short") ? WIRE : R1);                      // R1
  if (!fault("pin1_open")) R(PIN1, B, WIRE);                   // U1 out -> T1 base
  if (!fault("fb_open")) R(PIN2, E, WIRE);                     // U1 -in <- T1 emitter
  if (!fault("arow_open")) R(AROW, VP, WIRE);                  // DUT anode row on the + rail
  // where the K row, R8's K end and the probe really go
  bool c5v = fault("c_5v");                                    // a 5 V wire in T1's right leg line, K row loose
  int kTo = fault("k_on_base") ? B : fault("k_on_emitter") ? E : fault("k_open") || c5v ? -1 : C;
  if (kTo >= 0) R(KROW, kTo, WIRE);
  if (!fault("r8_off")) R(R8K, kTo == C || c5v ? KROW : C, WIRE);   // R8 stays on the collector if K moved
  if (c5v) R(C, VP, WIRE);
  if (fault("probe_on_base")) R(PROBEN, B, WIRE);
  else if (!fault("probe_open")) R(PROBEN, KROW, WIRE);
  if (PROBE == "rail") R(PROBEN, VP, 0.05);
  if (PROBE == "gnd") R(PROBEN, G, 0.05);
  if (!fault("r6_open")) R(fault("r6_on_k") ? KROW : AROW, P5, R6);   // r6_on_k: R6's far leg in the K row
  if (!fault("r7_open")) R(fault("r7_on_p6") ? P6 : P5, G, R7);   // r7_on_p6: R7 one row low, in pin 6's line
  R(R8K, P6, R8);
  if (!fault("r9_open")) R(P6, OUT, R9);
  R(OUT, G, 1000);                                             // the extra 1k on pin 7
  amps.push_back({N2, PIN2, PIN1, VOS});                       // U1
  amps.push_back({P5, P6, OUT, 0});                            // U2
  for (int i : {N2, PIN2, P5, P6}) R(i, VP, 1e9);              // input bias: a floating input drifts up
  if (fault("t1_reversed")) bjts.push_back({E, B, C}); else bjts.push_back({C, B, E});
  // the DUT: anode on the A row (via its series resistance), cathode on the K row
  const char *d = DUT.c_str();
  double is = 0, n = 1, rs = 0;
  if (!strcmp(d, "1n4148"))        { is = 2.52e-9; n = 1.752; rs = 0.568; }
  else if (!strcmp(d, "led"))      { is = 9.4e-15; n = 2.5;   rs = 2.0; }
  else if (!strcmp(d, "schottky")) { is = 1e-6;    n = 1.1;   rs = 0.5; }
  else if (!strcmp(d, "7402in"))   { is = 2.2e-16; n = 1.0;   rs = 4780; }   // 7402 input: ~1.00V@65uA, ~1.73V@0.21mA, OL@0.65mA
  else if (!strcmp(d, "si65"))     { is = 1.5e-11; n = 1.45;  rs = 0.5; }    // ~0.65 V @ 0.65 mA
  else if (!strcmp(d, "si76"))     { is = 3.0e-13; n = 1.45;  rs = 0.5; }    // ~0.76 V @ 0.65 mA
  if (is > 0) { R(AROW, DM, rs); dutDio = dio.size(); dio.push_back({DM, KROW, is, n}); }
  else if (!strcmp(d, "reverse"))  { R(AROW, DM, 0.568); dutDio = dio.size(); dio.push_back({KROW, DM, 2.52e-9, 1.752}); }
  else if (!strcmp(d, "short"))    { dutRes = res.size(); R(AROW, KROW, WIRE); }
  else if (d[0] == 'r')            { dutRes = res.size(); R(AROW, KROW, atof(d + 1)); }
  else if (strcmp(d, "open"))      { fprintf(stderr, "SIM: bad DUT %s\n", d); exit(2); }
}

static double lexp(double x) { return x < 50 ? exp(x) : exp(50.0) * (1 + x - 50); }   // linear past e^50
static double lexpd(double x) { return x < 50 ? exp(x) : exp(50.0); }                  // its derivative
static double dioI(const Dio &d, const double *v) { return d.is * (lexp((v[d.a] - v[d.k]) / (d.n * VT)) - 1); }

// KCL residual f (current leaving each node into the elements) and its exact Jacobian J = df/dv.
static double J[NNODE][NNODE + 1];
static double gA = 2e4;                        // op-amp open-loop gain; solve() steps it up to 2e4
static void stamp(const double *v, double *f, double gmin) {
  memset(J, 0, sizeof J);
  for (int i = 0; i < NNODE; i++) { f[i] = gmin * v[i]; J[i][i] = gmin; }
  auto add = [&](int r, int c, double g) { J[r][c] += g; };
  for (auto &r : res) {
    double i = (v[r.a] - v[r.b]) * r.g;
    f[r.a] += i; f[r.b] -= i;
    add(r.a, r.a, r.g); add(r.a, r.b, -r.g); add(r.b, r.a, -r.g); add(r.b, r.b, r.g);
  }
  for (auto &d : dio) {
    double x = (v[d.a] - v[d.k]) / (d.n * VT), i = d.is * (lexp(x) - 1), g = d.is * lexpd(x) / (d.n * VT);
    f[d.a] += i; f[d.k] -= i;
    add(d.a, d.a, g); add(d.a, d.k, -g); add(d.k, d.a, -g); add(d.k, d.k, g);
  }
  for (auto &q : bjts) {                                       // Ebers-Moll, 2N3904: IS 6.734f BF 416 BR 0.737
    const double is = 6.734e-15, bf = 416.4, br = 0.7371;
    double xf = (v[q.b] - v[q.e]) / VT, xr = (v[q.b] - v[q.c]) / VT;
    double fi = is * (lexp(xf) - 1), ri = is * (lexp(xr) - 1), gf = is * lexpd(xf) / VT, gr = is * lexpd(xr) / VT;
    double ic = fi - ri * (1 + 1 / br), ib = fi / bf + ri / br;
    f[q.c] += ic; f[q.b] += ib; f[q.e] -= ic + ib;
    double dc[3] = { gr * (1 + 1 / br), gf - gr * (1 + 1 / br), -gf };   // d ic / d (vc, vb, ve)
    double db[3] = { -gr / br, gf / bf + gr / br, -gf / bf };           // d ib / d (vc, vb, ve)
    int node[3] = { q.c, q.b, q.e };
    for (int k = 0; k < 3; k++) { add(q.c, node[k], dc[k]); add(q.b, node[k], db[k]); add(q.e, node[k], -dc[k] - db[k]); }
  }
  for (auto &a : amps) {                                       // gain gA, output 0 .. VCC-1.15 V, 5 ohm
    const double A = gA, ro = 5, lo = 0, hi = VCC - 1.15;
    double u = 4 * (A * (v[a.p] - v[a.n] + a.vos) - (lo + hi) / 2) / (hi - lo);
    double s = u > 0 ? 1 / (1 + exp(-u)) : exp(u) / (1 + exp(u));
    double e = lo + (hi - lo) * s, de = 4 * s * (1 - s) * A;   // d e / d (vp - vn)
    f[a.out] += (v[a.out] - e) / ro;
    add(a.out, a.out, 1 / ro); add(a.out, a.p, -de / ro); add(a.out, a.n, de / ro);
  }
}

// Dense Newton with the exact Jacobian, step limiting and gmin stepping. Sources stay fixed.
static bool newton(double gmin) {
  const int n0 = D9, n = NNODE - n0;
  double f[NNODE], cap = 0.2, lastBig = 1e9;
  for (int it = 0; it < 600; it++) {
    stamp(V, f, gmin);
    for (int i = 0; i < n; i++) {                              // keep the unknowns' block, shifted to 0
      for (int j = 0; j < n; j++) J[i][j] = J[n0 + i][n0 + j];
      J[i][n] = -f[n0 + i];
    }
    for (int c = 0; c < n; c++) {                              // Gaussian elimination, partial pivoting
      int p = c;
      for (int r = c + 1; r < n; r++) if (fabs(J[r][c]) > fabs(J[p][c])) p = r;
      if (fabs(J[p][c]) < 1e-30) return false;
      if (p != c) for (int k = 0; k <= n; k++) { double t = J[c][k]; J[c][k] = J[p][k]; J[p][k] = t; }
      for (int r = c + 1; r < n; r++) {
        double m = J[r][c] / J[c][c];
        if (m != 0) for (int k = c; k <= n; k++) J[r][k] -= m * J[c][k];
      }
    }
    double dx[NNODE], big = 0;
    for (int i = n - 1; i >= 0; i--) {
      double s = J[i][n];
      for (int k = i + 1; k < n; k++) s -= J[i][k] * dx[k];
      dx[i] = s / J[i][i];
      big = fmax(big, fabs(dx[i]));
    }
    if (big < 1e-9) return true;
    // trust radius: the whole step is scaled to at most `cap` volts; shrink it when steps grow
    cap = big > lastBig ? fmax(cap / 2, 1e-5) : fmin(cap * 1.5, 0.5);
    lastBig = big;
    double sc = big > cap ? cap / big : 1;
    for (int i = 0; i < n; i++) V[n0 + i] += sc * dx[i];
    if (getenv("SIMDBG")) fprintf(stderr, "it %d A %g gmin %g big %.3g cap %.3g  E %.4f B %.4f C %.4f OUT %.4f\n",
                                  it, gA, gmin, big, cap, V[E], V[B], V[C], V[OUT]);
  }
  return false;
}

static double solvedKey = -1;                  // duty the last solve used (-1 = re-solve)
static void solve() {
  double duty = dutyNow();
  if (duty == solvedKey) return;
  buildNet(duty);
  // Gain stepping: a saturated high-gain op-amp has ~zero slope, so Newton can't find its way back.
  // Soft op-amps first, then tighter, each start from the last answer (gmin stepping if one stalls).
  bool ok = true;
  for (double a : {10.0, 100.0, 1e3, 2e4}) {
    gA = a;
    if (newton(1e-12)) continue;
    for (int k = 3; k <= 12; k++) ok = newton(pow(10.0, -k));
    if (!ok) break;
  }
  if (!ok) { fprintf(stderr, "SIM: no DC solution (FAULT=%s DUT=%s)\n", FAULT.c_str(), DUT.c_str()); exit(3); }
  solvedKey = duty;
}
static void dirty() { solvedKey = -1; }

double g_trueI = 0, g_trueVf = 0;              // exposed for checks
static void truth() {
  solve();
  g_trueVf = V[AROW] - V[KROW];
  if (dutRes >= 0) g_trueI = (V[res[dutRes].a] - V[res[dutRes].b]) * res[dutRes].g * 1000;
  else if (dutDio >= 0) g_trueI = dioI(dio[dutDio], V) * 1000;
  else g_trueI = 0;
}

// ADC sample-and-hold: a driven pin sets the capacitor's voltage; a loose wire (FAULT=a0_open) only shares
// charge with it, so it reads a mix of its own leftover charge and whatever the last channel left behind.
volatile uint8_t ADMUX; SimAdcsra ADCSRA;
static double shCap = 0, a0Wire = 0;
static double drivenV(uint8_t pin) {
  solve();
  return pin == A0 ? (fault("a0_gnd") ? 0.0 : V[OUT])          // a0_gnd: the A0 wire sits in a GND line
       : pin == A1 ? V[E] : pin == A2 ? (leadNode >= 0 ? V[leadNode] : 1.7) : 0;
}
static double sample(uint8_t pin) {
  if (pin == A0 && fault("a0_open")) a0Wire = (shCap + a0Wire) / 2;   // wire and capacitor about equal
  shCap = pin == A0 && fault("a0_open") ? a0Wire : drivenV(pin);
  return shCap;
}
SimAdcsra &SimAdcsra::operator|=(unsigned b) {        // a conversion on ADMUX's channel
  uint8_t ch = ADMUX & 0x0F;
  if (b & _BV(ADSC)) shCap = ch == 14 ? 1.1 : ch == 15 ? 0.0 : sample(A0 + ch);
  return *this;
}
int analogRead(uint8_t pin) {
  now_s += 112e-6;
  double v = sample(pin);
  std::normal_distribution<double> noise(0, 0.6);   // ~0.6 LSB rms
  int c = (int)floor(v / VCC * 1024 + noise(rng));
  return c < 0 ? 0 : c > 1023 ? 1023 : c;
}

// Next input line for the firmware. '!' lines are sim commands, handled here.
bool simFetchLine(std::deque<char> &rx) {
  char line[256];
  while (fgets(line, sizeof line, stdin)) {
    if (line[0] != '!') { for (char *c = line; *c; c++) rx.push_back(*c); return true; }
    char cmd[32] = "", arg[64] = "";
    sscanf(line + 1, "%31s %63s", cmd, arg);
    if (!strcmp(cmd, "truth")) {
      truth();
      printf("!truth I=%.5f mA Vf=%.5f V\r\n", g_trueI, g_trueVf);
    } else if (!strcmp(cmd, "dut")) { DUT = arg; dirty(); }
    else if (!strcmp(cmd, "probe")) { PROBE = arg; dirty(); }
    else if (!strcmp(cmd, "lead")) { leadNode = nodeByName(arg); }
    else if (!strcmp(cmd, "v")) {
      solve();
      int k = nodeByName(arg);
      printf("!v %.4f\r\n", k >= 0 ? V[k] : 0.0);
    } else if (!strcmp(cmd, "tick")) return true;        // let pollLine() see no key yet and run one live/scan tick
    else { fprintf(stderr, "SIM: unknown %s", line); exit(2); }
    fflush(stdout);
  }
  return false;
}

int main() {
#ifdef _WIN32
  _setmode(_fileno(stdin), _O_BINARY);          // keep CR bytes: the firmware's line-ending handling is tested
  _setmode(_fileno(stdout), _O_BINARY);         // and print "\r\n" as is, not "\r\r\n"
#endif
  for (int i = 0; i < NNODE; i++) V[i] = VCC / 2;
  setup();
  for (;;) loop();                              // Serial.available() exits at the end of stdin
}
