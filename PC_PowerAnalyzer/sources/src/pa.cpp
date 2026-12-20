// Power Analyzer: test programs (port of tests.js), line link and simulated analyzer (port of device.js)
#include "pa.h"
#include "num.h"
#include <cmath>
#include <chrono>
#include <random>
#include <algorithm>
#include <utility>

namespace pa {

static const unsigned RED = 0xc8323b, BLUE = 0x1f6fb2;

S fmtV(double mv) { return num::fixed(mv / 1000, 3) + " V"; }
S fmtA(double ma) { return ma >= 1000 ? num::fixed(ma / 1000, 3) + " A" : num::str(num::jsRound(ma)) + " mA"; }
S fmtW(double mw) { return mw >= 1000 ? num::fixed(mw / 1000, 2) + " W" : num::str(num::jsRound(mw)) + " mW"; }
S fmtDur(double s) {
  long t = (long)num::jsRound(s), h = t / 3600, m = (t / 60) % 60, x = t % 60;
  S o = (h ? std::to_string(h) + " h " : "") + (h || m ? std::to_string(m) + " min " : "") + (h ? "" : std::to_string(x) + " s");
  while (!o.empty() && o.back() == ' ') o.pop_back();
  return o;
}
static const Row* maxRow(const std::vector<Row>& r, int c, double& v) { v = -INFINITY; const Row* at = nullptr; for (auto& x : r) if (x[c] > v) { v = x[c]; at = &x; } return at; }
static const Row* minRow(const std::vector<Row>& r, int c, double& v) { v = INFINITY; const Row* at = nullptr; for (auto& x : r) if (x[c] < v) { v = x[c]; at = &x; } return at; }
// internal resistance from the straight part of a load curve (least squares of U over I)
static S resistance(const std::vector<Row>& r) {
  size_t end = std::max<size_t>(3, (size_t)std::floor(r.size() * 0.6));
  double n = 0, sx = 0, sy = 0, sxx = 0, sxy = 0;
  for (size_t i = 1; i < end && i < r.size(); i++) { auto& p = r[i]; n++; sx += p[0]; sy += p[1]; sxx += p[0] * p[0]; sxy += p[0] * p[1]; }
  double d = n * sxx - sx * sx;
  if (!d) return "\xE2\x80\x93";
  double slope = (n * sxy - sx * sy) / d;
  return num::fixed(-slope * 1000, 0) + " m\xCE\xA9";
}
static const S DASH = "\xE2\x80\x93";

const std::vector<Test>& tests() {
  static std::vector<Test> T;
  if (!T.empty()) return T;
  typedef std::vector<std::pair<S, S>> L;
  T.push_back({ "load", 'l', "Load test", "Load", false,
    "Raises the load step by step from 17 mA up to the maximum current and records the voltage: how much a power supply can deliver and where it gives up.",
    { { "a", "Maximum current", "mA", 17, 5000, 1000 }, { "b", "Stop below", "mV", 0, 26000, 2900 } },
    { "Current [mA]", "Voltage [mV]", "Power [mW]" },
    { 0, "Current", "mA", 1 }, { { 1, "Voltage", "V", 1e-3, RED }, { 2, "Power", "W", 1e-3, BLUE, true, true } },
    { "Power supply under test", nullptr, nullptr, false }, "up to 10 s",
    [](const std::vector<Row>& r) -> L {
      double pv; const Row* p = maxRow(r, 2, pv); double u0 = r[0][1]; const Row& ul = r.back();
      return { { "Voltage at 17 mA", fmtV(u0) }, { "Maximum power", fmtW(pv) + " at " + fmtA((*p)[0]) + ", " + fmtV((*p)[1]) },
               { "Last step", fmtA(ul[0]) + " at " + fmtV(ul[1]) + " (" + num::fixed(100 * (u0 - ul[1]) / u0, 1) + " % less)" },
               { "Internal resistance", r.size() > 4 ? resistance(r) : DASH } };
    }, 1 });
  T.push_back({ "reg", 'g', "Voltage regulation", "Regulation", false,
    "Switches the load quickly between 17 mA and the maximum current for one second: how well a regulator holds its voltage when the load jumps.",
    { { "a", "Maximum current", "mA", 17, 5000, 1000 } },
    { "Time [ms]", "Current [mA]", "Voltage [mV]" },
    { 0, "Time", "ms", 1 }, { { 2, "Voltage", "V", 1e-3, RED }, { 1, "Current", "mA", 1, BLUE, true, true } },
    { "Power supply or regulator under test", nullptr, nullptr, false }, "1 s",
    [](const std::vector<Row>& r) -> L {
      double lo, hi, mi; minRow(r, 2, lo); maxRow(r, 2, hi); maxRow(r, 1, mi);
      double s0 = 0, s1 = 0; int n0 = 0, n1 = 0;
      for (auto& x : r) { if (x[1] < mi * 0.1) { s0 += x[2]; n0++; } if (x[1] > mi * 0.9) { s1 += x[2]; n1++; } }
      double a0 = s0 / (n0 ? n0 : 1), a1 = s1 / (n1 ? n1 : 1);
      S span = fmtV(hi - lo); span = span.substr(0, span.size() - 2);
      return { { "Voltage range", fmtV(lo) + " \xE2\x80\xA6 " + fmtV(hi) + " (" + span + " V)" }, { "Average at low load", n0 ? fmtV(a0) : DASH },
               { "Average at full load", n1 ? fmtV(a1) : DASH }, { "Load regulation", n0 && n1 ? num::fixed(100 * (a0 - a1) / a0, 2) + " %" : DASH } };
    }, 3 });
  T.push_back({ "eff", 'e', "Efficiency test", "Efficiency", false,
    "Raises the load on the output of a DC/DC converter while measuring what it takes from its source: the efficiency over the whole load range.",
    { { "a", "Maximum current", "mA", 17, 5000, 1000 }, { "b", "Stop below", "mV", 0, 26000, 2900 } },
    { "Current [mA]", "Voltage [mV]", "Efficiency [\xE2\x80\xB0]" },
    { 0, "Current", "mA", 1 }, { { 1, "Voltage", "V", 1e-3, RED }, { 2, "Efficiency", "%", 0.1, BLUE, true, true, 100 } },
    { "Converter output", "Converter input", "Power source", false }, "up to 10 s",
    [](const std::vector<Row>& r) -> L {
      double ev; const Row* e = maxRow(r, 2, ev); double p = 0; for (auto& x : r) p = std::max(p, x[0] * x[1] / 1000);
      return { { "Maximum efficiency", num::fixed(ev / 10, 1) + " % at " + fmtA((*e)[0]) }, { "Maximum output power", fmtW(p) },
               { "Efficiency at the last step", num::fixed(r.back()[2] / 10, 1) + " %" } };
    }, 0 });
  T.push_back({ "ripple", 'f', "Ripple test", "Ripple", false,
    "Raises the load step by step and takes 255 quick voltage readings at each step: the low frequency ripple (peak to peak) over the load.",
    { { "a", "Maximum current", "mA", 17, 5000, 1000 }, { "b", "Stop below", "mV", 0, 26000, 2900 } },
    { "Current [mA]", "Ripple [mV]" },
    { 0, "Current", "mA", 1 }, { { 1, "Ripple (peak to peak)", "mV", 1, RED, false, true } },
    { "Power supply under test", nullptr, nullptr, false }, "up to 30 s",
    [](const std::vector<Row>& r) -> L {
      double mv; const Row* m = maxRow(r, 1, mv); double s = 0; for (auto& x : r) s += x[1];
      return { { "Maximum ripple", num::str(mv) + " mV at " + fmtA((*m)[0]) }, { "Average ripple", num::fixed(s / r.size(), 0) + " mV" } };
    }, 0 });
  T.push_back({ "bat", 'b', "Battery discharge", "Battery", true,
    "Discharges a battery with a constant current; near the end voltage the current is reduced so the voltage stays there, until the battery is empty. One reading per second.",
    { { "a", "Discharge current", "mA", 17, 3000, 1000 }, { "b", "End voltage", "mV", 0, 26000, 2900 } },
    { "Time [s]", "Current [mA]", "Voltage [mV]", "Capacity [mAh]" },
    { 0, "Time", "s", 1, true }, { { 2, "Voltage", "V", 1e-3, RED }, { 1, "Current", "mA", 1, BLUE, true, true } },
    { "Battery", nullptr, nullptr, false }, "until the battery is empty",
    [](const std::vector<Row>& r) -> L {
      const Row& last = r.back(); double e = 0;
      for (size_t i = 1; i < r.size(); i++) e += r[i][1] * r[i][2] * (r[i][0] - r[i - 1][0]) / 3.6e9;
      return { { "Capacity", num::str(last[3]) + " mAh" }, { "Energy", num::fixed(e, 3) + " Wh" }, { "Duration", fmtDur(last[0]) },
               { "Voltage", fmtV(r[0][2]) + " \xE2\x86\x92 " + fmtV(last[2]) } };
    }, 0 });
  T.push_back({ "meter", 'm', "Long-term multimeter", "Multimeter", true,
    "Measures voltage and current between PWR-IN and PWR-OUT at a fixed interval: what a device draws over time, its energy and capacity use.",
    { { "a", "Interval", "ms", 2, 65535, 100 }, { "b", "Duration", "s", 1, 65535, 60 } },
    { "Time [ms]", "Current [mA]", "Voltage [mV]" },
    { 0, "Time", "ms", 1e-3, true }, { { 2, "Voltage", "V", 1e-3, RED }, { 1, "Current", "mA", 1, BLUE, true, true } },
    { nullptr, "Device under test", "Power source", false }, "as set",
    [](const std::vector<Row>& r) -> L {
      double e = 0, q = 0;
      for (size_t i = 1; i < r.size(); i++) { double dt = (r[i][0] - r[i - 1][0]) / 3.6e6; e += r[i][1] * r[i][2] / 1000 * dt; q += r[i][1] * dt; }
      double t = (r.back()[0] - r[0][0]) / 1000, pm = 0; for (auto& x : r) pm = std::max(pm, x[1] * x[2] / 1000);
      double vmin, vmax, imin, imax; minRow(r, 2, vmin); maxRow(r, 2, vmax); minRow(r, 1, imin); maxRow(r, 1, imax);
      return { { "Voltage", fmtV(vmin) + " \xE2\x80\xA6 " + fmtV(vmax) }, { "Current", fmtA(imin) + " \xE2\x80\xA6 " + fmtA(imax) },
               { "Power", "max " + fmtW(pm) + ", average " + fmtW(t > 0 ? e / (t / 3600) : 0) }, { "Energy and charge", num::fixed(e, 2) + " mWh, " + num::fixed(q, 2) + " mAh" } };
    }, 3 });
  T.push_back({ "cal", 'c', "Calibration", "Calibration", false,
    "Sets a constant load and averages both sensors. Measure current and voltage with a good multimeter at the same time; the program works out the calibration factors for the firmware.",
    { { "a", "Load current", "mA", 17, 5000, 1000 }, { "b", "Duration", "s", 1, 65535, 10 } },
    { "Load current [mA]", "Load voltage [mV]", "Supply current [mA]", "Supply voltage [mV]" },
    { -1, "Reading", "", 1 }, { { 1, "Load voltage", "V", 1e-3, RED }, { 0, "Load current", "mA", 1, BLUE, true, true } },
    { nullptr, nullptr, nullptr, true }, "as set",
    [](const std::vector<Row>& r) -> L {
      const Row& l = r.back();
      return { { "Load side (TEST-IN)", fmtA(l[0]) + ", " + fmtV(l[1]) }, { "Supply side (PWR-IN/OUT)", fmtA(l[2]) + ", " + fmtV(l[3]) } };
    }, 0 });
  return T;
}
const Test* test(const S& id) { for (auto& t : tests()) if (id == t.id || (id.size() == 1 && id[0] == t.cmd)) return &t; return nullptr; }

// ================================================================ line link
void Link::push(const S& l) { { std::lock_guard<std::mutex> g(mu); lines.push_back(l); } cv.notify_all(); }
void Link::feed(const char* p, size_t n) {
  std::vector<S> out;
  { std::lock_guard<std::mutex> g(mu);
    for (size_t i = 0; i < n; i++) {
      if (p[i] == '\n') { S l = part; if (!l.empty() && l.back() == '\r') l.pop_back(); lines.push_back(l); part.clear(); }
      else part += p[i];
    } }
  cv.notify_all();
}
bool Link::line(S& out, int timeoutMs) {
  std::unique_lock<std::mutex> g(mu);
  if (!cv.wait_for(g, std::chrono::milliseconds(timeoutMs), [&] { return !lines.empty() || gone; })) return false;
  if (lines.empty()) return false;
  out = lines.front(); lines.pop_front();
  return true;
}
void Link::flush() { std::lock_guard<std::mutex> g(mu); lines.clear(); part.clear(); }

bool SerialLink::open(const S& path, S& err) {
  if (!port.open(path, 115200, err)) return false;
  run = true;
  th = std::thread([this]() {
    uint8_t buf[512];
    while (run) {
      int n = port.read(buf, sizeof buf, 100);
      if (n < 0) { gone = true; cv.notify_all(); break; }
      if (n > 0) feed((const char*)buf, (size_t)n);
    }
  });
  return true;
}
bool SerialLink::send(const S& s) { std::lock_guard<std::mutex> g(wmu); S l = s + "\n"; if (!port.write(l)) { gone = true; cv.notify_all(); return false; } return true; }
void SerialLink::close() { run = false; if (th.joinable()) th.join(); port.close(); gone = true; cv.notify_all(); }

// ================================================================ simulated analyzer
static const double DACCUR[5] = { 717, 1434, 1956, 3260, 5608 };
static std::mt19937 rng(12345);
static double noise(double a) { return (std::uniform_real_distribution<double>(0, 1)(rng) - 0.5) * 2 * a; }
static double q4(double mv) { return std::max(0.0, std::round(mv / 4) * 4); }
static double supply(double i) { return i <= 2100 ? 5150 - 0.11 * i : std::max(0.0, 5150 - 231 - (i - 2100) * 3.2); }
static const double OCV[][2] = { { 0, 2700 }, { 0.02, 3100 }, { 0.05, 3350 }, { 0.1, 3500 }, { 0.2, 3620 }, { 0.4, 3720 }, { 0.6, 3820 }, { 0.8, 3950 }, { 0.9, 4050 }, { 1, 4180 } };
static double ocv(double s) {
  for (int i = 1; i < 10; i++) if (s <= OCV[i][0]) { auto a = OCV[i - 1], b = OCV[i]; return a[1] + (b[1] - a[1]) * (s - a[0]) / (b[0] - a[0]); }
  return 4180;
}
static void sleepMs(double ms) { std::this_thread::sleep_for(std::chrono::microseconds((long long)(ms * 1000))); }
SimLink::SimLink() { th = std::thread([this]() { loop(); }); }
bool SimLink::send(const S& s) {
  if (!run) return false;
  // like the firmware: while a test runs, "x" stops it and other lines wait
  if (busy && !s.empty() && s[0] == 'x') { stop = true; return true; }
  { std::lock_guard<std::mutex> g(qmu); cmds.push_back(s); }
  qcv.notify_all();
  return true;
}
void SimLink::close() { run = false; stop = true; qcv.notify_all(); if (th.joinable()) th.join(); gone = true; cv.notify_all(); }
void SimLink::loop() {
  while (run) {
    S c;
    { std::unique_lock<std::mutex> g(qmu); qcv.wait(g, [&] { return !cmds.empty() || !run; }); if (!run) break; c = cmds.front(); cmds.pop_front(); }
    if (c.empty()) continue;
    busy = true; stop = false;
    exec(c);
    busy = false;
  }
}
void SimLink::exec(const S& line) {
  char c = line[0]; double a = 0, b = 0;
  { const char* p = line.c_str() + 1; char* e; a = strtod(p, &e); if (e == p) a = 0; p = e; b = strtod(p, &e); if (e == p) b = 0; if (std::isnan(a)) a = 0; if (std::isnan(b)) b = 0; }
  auto row = [&](std::initializer_list<double> v) {
    S s; bool first = true;
    for (double x : v) { if (!first) s += "\t"; first = false; s += std::to_string((long)std::max(0.0, std::min(65535.0, std::round(x)))); }
    out(s);
  };
  auto ref = [](double ma) { int k = 0; ma = std::min(ma, DACCUR[4]); while (ma > DACCUR[k]) k++; return DACCUR[k]; };
  sleepMs(3);
  if (c == 'i') out("Power Analyzer");
  else if (c == 'v') out("1.1 (simulated)");
  else if (c == 't') { double i1 = load ? load + noise(2) : 0; row({ i1, q4(supply(i1) + noise(3)), 0, q4(12000 + noise(4)) }); }
  else if (c == 's') { load = std::max(17.0, std::min(5000.0, a)); out("DONE"); }
  else if (c == 'r') { load = 0; out("DONE"); }
  else if (c == 'l' || c == 'e' || c == 'f') {
    double mx = std::min(a, 4999.0), full = ref(mx);
    for (int d = 0; d < 255 && run; d++) {
      double i = std::max(17.0, d / 255.0 * full) * (1 + noise(0.003)), u = q4(supply(i) + noise(4)), p = u * i / 1000;
      if (p > 25000 || u < b || i > mx) break;
      if (c == 'l') row({ i, u, p });
      else if (c == 'e') { double uo = q4(5000 - 0.06 * i + noise(3)), po = uo * i / 1000, loss = 55 + 0.04 * i + 0.00028 * i * i; row({ i, uo, 1000 * po / (po + loss) + noise(2) }); }
      else row({ i, 4 * std::round((10 + 0.018 * i + std::fabs(noise(4))) / 4) });
      sleepMs(c == 'f' ? 45 : 28);
    }
    out("DONE");
  } else if (c == 'g') {
    const double prof[10] = { 0, 2, 5, 7, 10, 10, 5, 0, 10, 0 };
    double t = 0, il = 17, uu = supply(17), dip = 0; int cnt = 0;
    for (int k = 0; k < 10; k++) {
      double target = std::max(17.0, a * prof[k] / 10);
      if (target != il) { dip -= (target - il) * 0.16; il = target; }
      for (double s = 0; s < 100; s += 1.6) {
        dip *= 0.62; uu = supply(il) + dip;
        row({ t, il + noise(4), q4(uu + noise(3)) });
        t += 1.6;
        if (++cnt % 20 == 0) sleepMs(30);
      }
    }
    out("DONE");
  } else if (c == 'b') {
    double am = std::min(a, 3000.0), cap = 2200 * 3600, q = 0, dac = 255 * am / ref(am), stepI = ref(am) / 255, ts = 0;
    while (dac > 0 && !stop && run) {
      double ib = dac * stepI, soc = std::max(0.0, 1 - q / cap), ub = q4(ocv(soc) - ib * 0.07 + noise(3));
      if (ub < b) dac--;
      row({ ts, ib + noise(2), ub, q / 3600 });
      q += ib; ts++;
      if ((long)ts % 3 == 0) sleepMs(4);
    }
    out("DONE");
  } else if (c == 'm') {
    double tm = 0, end = 1000 * b, real = std::min(a, 25.0);
    while (tm <= end && !stop && run) {
      double ph = std::fmod(tm, 2000) < 700 ? 1 : 0, im = 82 + ph * (240 + noise(30)) + noise(3), um = q4(5020 - im * 0.05 + noise(3));
      row({ tm, im, um });
      tm += a;
      sleepMs(real);
    }
    out("DONE");
  } else if (c == 'c') {
    double n = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0;
    auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds((long)(std::min(b, 20.0) * 1000 / 4));
    while (std::chrono::steady_clock::now() < end && run) {
      n++; double ic = a * 1.012 + noise(2);
      s1 += ic; s2 += q4(supply(a) * 0.996 + noise(4)); s3 += a * 1.004 + noise(2); s4 += q4(supply(a) + 30 + noise(4));
      row({ s1 / n, s2 / n, s3 / n, s4 / n });
      sleepMs(25);
    }
    out("DONE");
  }
}

}  // namespace pa
