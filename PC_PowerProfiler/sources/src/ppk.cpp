#include "ppk.h"
#include "app.h"
#include <regex>
#include <random>
#include <chrono>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <memory>
#include <utility>
#include <cstdlib>

namespace pp {

static const double DEF_R[5] = { 1031.64, 101.65, 10.15, 0.94, 0.043 };
enum { C_META = 0x19, C_MODE = 0x11, C_REG = 0x0D, C_DUT = 0x0C, C_START = 0x06, C_STOP = 0x07 };

std::map<S, S> parseMeta(const S& text) {
  std::map<S, S> out; static std::regex re(R"(^\s*([A-Za-z]+\d?)\s*:\s*(\S+)\s*$)");
  size_t p = 0;
  while (p < text.size()) {
    size_t e = text.find('\n', p); if (e == S::npos) e = text.size();
    S l = text.substr(p, e - p); p = e + 1;
    if (!l.empty() && l.back() == '\r') l.pop_back();
    std::smatch m;
    if (std::regex_match(l, m, re)) { S k = m[1]; for (auto& c : k) c = (char)tolower((unsigned char)c); out[k] = m[2]; }
  }
  return out;
}
static bool numOf(const std::map<S, S>& m, const S& k, double& v) {
  auto it = m.find(k); if (it == m.end()) return false;
  char* e; v = strtod(it->second.c_str(), &e); return e != it->second.c_str() && std::isfinite(v);
}
Mod modifiersOf(const std::map<S, S>& meta) {
  Mod m;
  struct K { const char* k; double* a; double def; } ks[] = { { "r", m.r, 0 }, { "gs", m.gs, 1 }, { "gi", m.gi, 1 }, { "o", m.o, 0 }, { "s", m.s, 0 }, { "i", m.i, 0 }, { "ug", m.ug, 1 } };
  for (auto& k : ks) for (int i = 0; i < 5; i++) {
    double d = S(k.k) == "r" ? DEF_R[i] : k.def, v;
    k.a[i] = numOf(meta, k.k + std::to_string(i), v) && !(S(k.k) == "r" && v == 0) ? v : d;
  }
  return m;
}

// ================================================================ samples → current
void Parser::reset() { expect = -1; lost = 0; haveAvg = false; avg = avg4 = NAN; prevRange = -1; after = 0; inRange = 0; }
double Parser::current(int range, double adc) {
  const Mod& m = mod;
  double x = (adc - m.o[range]) * ADC_MULT / m.r[range];
  double v = m.ug[range] * (x * (m.gs[range] * x + m.gi[range]) + m.s[range] * vdd + m.i[range]);
  // range switches give short spikes: smooth the first samples after a switch with a rolling average
  double a1 = avg, a4 = avg4; bool had = haveAvg;
  avg = !had ? v : 0.18 * v + 0.82 * a1;
  avg4 = !had ? v : 0.06 * v + 0.94 * a4;
  haveAvg = true;
  if (prevRange < 0) prevRange = range;
  if (range != prevRange) { after = 3; inRange = 0; }
  else if (after > 0) inRange++;
  if (after > 0) {
    if (range == 4) {
      if (inRange < 2) { avg = !had ? v : a1; avg4 = !had ? v : a4; }
      v = avg4;
    } else v = avg;
    after--;
  }
  prevRange = range;
  return v;
}
void Parser::feed(const uint8_t* p, size_t n, std::vector<float>& cur, std::vector<uint8_t>& bits) {
  std::vector<uint8_t> buf;
  const uint8_t* b = p; size_t len = n;
  if (!rest.empty()) { buf = rest; buf.insert(buf.end(), p, p + n); b = buf.data(); len = buf.size(); }
  size_t words = len >> 2;
  for (size_t k = 0; k < words; k++) {
    const uint8_t* o = b + (k << 2);
    uint32_t w = (uint32_t)o[0] | ((uint32_t)o[1] << 8) | ((uint32_t)o[2] << 16) | ((uint32_t)o[3] << 24);
    double adc = (w & 0x3FFF) * 4.0; int range = (w >> 14) & 7, c = (w >> 18) & 63; uint8_t bt = (uint8_t)(w >> 24);
    if (range > 4) range = 4;
    if (expect >= 0 && c != expect) {
      int miss = (c - expect + 64) & 63;
      for (int j = 0; j < miss; j++) { cur.push_back(NAN); bits.push_back(0); }
      lost += miss;
    }
    expect = (c + 1) & 63;
    cur.push_back((float)current(range, adc)); bits.push_back(bt);
  }
  rest.assign(b + (words << 2), b + len);
}

// ================================================================ simulator
static std::mt19937 rng(4711);
static double rnd() { return std::uniform_real_distribution<double>(0, 1)(rng); }
SimWire::SimWire() {
  meta = { { "calibrated", 1 }, { "r0", 1003.17 }, { "r1", 101.83 }, { "r2", 10.09 }, { "r3", 0.954 }, { "r4", 0.0436 },
           { "gs0", 0 }, { "gs1", 0 }, { "gs2", 0 }, { "gs3", 0 }, { "gs4", 0 }, { "gi0", 1.0 }, { "gi1", 0.998 }, { "gi2", 1.001 }, { "gi3", 1.0 }, { "gi4", 0.997 },
           { "o0", 52 }, { "o1", 48 }, { "o2", 51 }, { "o3", 47 }, { "o4", 50 }, { "s0", 0 }, { "s1", 0 }, { "s2", 0 }, { "s3", 0 }, { "s4", 0 },
           { "i0", 0 }, { "i1", 0 }, { "i2", 0 }, { "i3", 0 }, { "i4", 0 }, { "ug0", 1 }, { "ug1", 1 }, { "ug2", 1 }, { "ug3", 1 }, { "ug4", 1 },
           { "hw", 9173 }, { "mode", 2 }, { "ia", 56 } };
}
static S numS(double v) { char b[32]; snprintf(b, sizeof b, "%.10g", v); return b; }
bool SimWire::write(const std::vector<uint8_t>& b) {
  if (b.empty() || closed) return !closed;
  std::lock_guard<std::mutex> g(mu);
  switch (b[0]) {
    case C_META: metaAt = app::now() + 0.03; break;
    case C_MODE: if (b.size() > 1) mode = b[1]; break;
    case C_REG: if (b.size() > 2) mv = (b[1] << 8) | b[2]; break;
    case C_DUT: if (b.size() > 1) dut = b[1] != 0; break;
    case C_START: if (!on) { on = true; last = app::now(); } break;
    case C_STOP: on = false; break;
  }
  return true;
}
// the simulated sensor node: sleeps at a few µA, wakes up twice a second, sends a radio packet every second wake-up, blinks, button
void SimWire::model(double tt, double& i, int& bits) const {
  double v = mv / 1000.0; bits = 0;
  if (!dut) { i = 0; return; }
  i = 2.4e-6 + 0.35e-6 * v;
  double tick = std::fmod(tt, 1.0 / 32);
  if (tick < 60e-6) i += 18e-6;
  double w = std::fmod(tt, 0.5); long n = (long)std::floor(tt / 0.5);
  if (w < 0.0024) { i += 2.1e-3 + 0.25e-3 * v; bits |= 1; }
  if (n % 2 == 0 && w >= 0.0006 && w < 0.0021) {
    double p = std::fmod(w - 0.0006, 0.0005);
    if (p < 0.00034) { i += 7.4e-3; bits |= 2; } else i += 1.2e-3;
  }
  double l = std::fmod(tt, 4);
  if (l > 2 && l < 2.08) { i += std::max(0.0, v - 1.9) / 330; bits |= 4; }
  double b7 = std::fmod(tt, 7);
  if (b7 > 5.2 && b7 < 5.6) bits |= 8;
}
void SimWire::generate() {
  if (metaAt >= 0 && app::now() >= metaAt) {
    S txt = "Calibrated: " + numS(meta["calibrated"]) + "\n";
    for (const char* k : { "r", "gs", "gi", "o", "s", "i", "ug" }) for (int i = 0; i < 5; i++) { S u = k; for (auto& c : u) c = (char)toupper((unsigned char)c); txt += u + std::to_string(i) + ": " + numS(meta[k + std::to_string(i)]) + "\n"; }
    txt += "HW: " + numS(meta["hw"]) + "\nmode: " + std::to_string(mode) + "\nIA: " + numS(meta["ia"]) + "\nEND\n";
    out.insert(out.end(), txt.begin(), txt.end());
    metaAt = -1;
  }
  if (!on) return;
  double now = app::now(); long long n = std::min(10000LL, (long long)std::llround((now - last) * RATE));
  if (n <= 0) return;
  last += (double)n / RATE;
  size_t at = out.size(); out.resize(at + n * 4);
  double r[5], gi[5], o[5];
  for (int k = 0; k < 5; k++) { r[k] = meta["r" + std::to_string(k)]; gi[k] = meta["gi" + std::to_string(k)]; o[k] = meta["o" + std::to_string(k)]; }
  for (long long k = 0; k < n; k++) {
    double tt = (double)t / RATE, i; int bt;
    model(tt, i, bt);
    double c = i * (1 + 0.01 * (rnd() - 0.5)) + (rnd() - 0.5) * 4e-8;
    if (c < 0) c = 0;
    int range = 4;
    for (int q = 0; q < 4; q++) if (c < 0.85 * 65532 * ADC_MULT / r[q]) { range = q; break; }
    double x = c / gi[range], adc = x * r[range] / ADC_MULT + o[range];
    int raw = std::max(0, std::min(16383, (int)std::llround(adc / 4)));
    uint32_t w = (uint32_t)raw | ((uint32_t)range << 14) | ((uint32_t)(cnt & 63) << 18) | ((uint32_t)bt << 24);
    memcpy(&out[at + k * 4], &w, 4);
    cnt++; t++;
  }
}
int SimWire::read(uint8_t* buf, int n, int timeoutMs) {
  if (closed) return -1;
  { std::lock_guard<std::mutex> g(mu); generate();
    if (!out.empty()) { int k = std::min<int>(n, (int)out.size()); memcpy(buf, out.data(), k); out.erase(out.begin(), out.begin() + k); return k; } }
  std::this_thread::sleep_for(std::chrono::milliseconds(std::min(timeoutMs, 20)));
  return 0;
}

// ================================================================ the device
bool PPK2::open(std::unique_ptr<Wire> w, S& err) {
  wire = std::move(w);
  send({ C_STOP });
  std::this_thread::sleep_for(std::chrono::milliseconds(120));
  { uint8_t tmp[4096]; while (wire->read(tmp, sizeof tmp, 10) > 0) {} }
  send({ C_META });
  S text; auto t0 = std::chrono::steady_clock::now();
  uint8_t buf[4096];
  while (text.find("END") == S::npos) {
    if (std::chrono::steady_clock::now() - t0 > std::chrono::seconds(3)) { err = "The PPK2 does not send its calibration data. Is it a PPK2 with current firmware?"; wire->close(); return false; }
    int k = wire->read(buf, sizeof buf, 50);
    if (k < 0) { err = "The PPK2 was disconnected."; return false; }
    text.append((const char*)buf, k);
  }
  meta = parseMeta(text.substr(0, text.find("END")));
  mod = modifiersOf(meta); parser.mod = mod; parser.reset();
  double v;
  if (numOf(meta, "mode", v)) { if (v == 1) mode = "ampere"; else if (v == 2) mode = "source"; }
  if (numOf(meta, "vdd", v) && v >= 800 && v <= 5000) mv = (int)v;
  // the reader
  th = std::thread([this]() {
    uint8_t b[16384]; std::vector<float> c; std::vector<uint8_t> bt;
    while (!closed) {
      int k = wire->read(b, sizeof b, 50);
      if (k < 0) { gone = true; app::wake(); break; }
      if (k == 0 || !running) continue;
      c.clear(); bt.clear();
      long l0 = parser.lost;
      { std::lock_guard<std::mutex> g(mu); parser.feed(b, (size_t)k, c, bt); lostNew += parser.lost - l0;
        cur.insert(cur.end(), c.begin(), c.end()); bits.insert(bits.end(), bt.begin(), bt.end()); }
    }
  });
  return true;
}
void PPK2::setMode(const S& m) { mode = m; send({ C_MODE, (uint8_t)(m == "source" ? 2 : 1) }); std::lock_guard<std::mutex> g(mu); parser.vdd = mv / 1000.0; }
void PPK2::setVoltage(int v) {
  v = std::max(800, std::min(5000, v)); mv = v;
  { std::lock_guard<std::mutex> g(mu); parser.vdd = v / 1000.0; }
  send({ C_REG, (uint8_t)(v >> 8), (uint8_t)(v & 255) });
}
void PPK2::setDut(bool on) { dut = on; send({ C_DUT, (uint8_t)(on ? 1 : 0) }); }
void PPK2::start() { { std::lock_guard<std::mutex> g(mu); parser.reset(); parser.vdd = mv / 1000.0; cur.clear(); bits.clear(); lostNew = 0; } running = true; send({ C_START }); }
void PPK2::stop() { running = false; send({ C_STOP }); }
void PPK2::close() {
  if (closed) return;
  if (running && !gone) stop();
  closed = true;
  if (th.joinable()) th.join();
  if (wire) wire->close();
}
void PPK2::take(std::vector<float>& c, std::vector<uint8_t>& b, long& lost) {
  std::lock_guard<std::mutex> g(mu);
  c.swap(cur); b.swap(bits); cur.clear(); bits.clear(); lost = lostNew; lostNew = 0;
}

// ================================================================ the recording
Store::Store(double r, long long m) : rate(r), max(m) { levels.push_back(Level()); levels[0].bs = B0; }
bool Store::push(float v, uint8_t b) {
  if (n >= max) return false;
  size_t c = (size_t)(n >> 16), i = (size_t)(n & (CH - 1));
  if (i == 0) { cur.emplace_back((size_t)CH); bits.emplace_back((size_t)CH); }
  cur[c][i] = v; bits[c][i] = b;
  n++;
  Level& L = levels[0];
  if (v == v) { if (v < L.lo) L.lo = v; if (v > L.hi) L.hi = v; L.s += v; L.c++; L.o |= b; L.a &= b; L.any = true; }
  else lost++;
  if (++L.k == B0) cascade(0);
  return true;
}
void Store::cascade(size_t k) {
  Level& L = levels[k];
  double lo = L.lo, hi = L.hi, s = L.s; uint32_t c = L.c; uint8_t o = L.o, a = L.a; bool any = L.any;
  L.mn.push_back((float)lo); L.mx.push_back((float)hi); L.sum.push_back(s); L.cnt.push_back(c);
  L.orv.push_back(any ? o : 0); L.andv.push_back(any ? a : 0);
  L.reset();
  if (k + 1 >= levels.size()) { Level u; u.bs = levels[k].bs * F; levels.push_back(u); }
  Level& U = levels[k + 1];
  if (lo < U.lo) U.lo = lo;
  if (hi > U.hi) U.hi = hi;
  U.s += s; U.c += c;
  if (any) { U.o |= o; U.a &= a; U.any = true; }
  if (++U.k == F) cascade(k + 1);
}
Store::Range Store::range(long long s0, long long s1) const {
  s0 = std::max(0LL, s0); s1 = std::min(n, s1);
  double lo = INFINITY, hi = -INFINITY, sum = 0; long long cnt = 0; uint8_t orv = 0, andv = 255; bool any = false;
  int top = (int)levels.size() - 1;
  while (top >= 0 && (levels[top].bs > s1 - s0 || levels[top].mn.empty())) top--;
  while (s0 < s1) {
    int k = top;
    for (; k >= 0; k--) { long long bs = levels[k].bs; if (s0 % bs == 0 && s0 + bs <= s1 && s0 / bs < (long long)levels[k].mn.size()) break; }
    if (k < 0) {
      float v = at(s0); uint8_t b = bitsAt(s0);
      if (v == v) { if (v < lo) lo = v; if (v > hi) hi = v; sum += v; cnt++; orv |= b; andv &= b; any = true; }
      s0++;
    } else {
      const Level& lv = levels[k]; size_t j = (size_t)(s0 / lv.bs);
      if (lv.cnt[j]) {
        if (lv.mn[j] < lo) lo = lv.mn[j];
        if (lv.mx[j] > hi) hi = lv.mx[j];
        sum += lv.sum[j]; cnt += lv.cnt[j]; orv |= lv.orv[j]; andv &= lv.andv[j]; any = true;
      }
      s0 += lv.bs;
    }
  }
  return { lo, hi, sum, cnt, (uint8_t)(any ? orv : 0), (uint8_t)(any ? andv : 0), any };
}

}  // namespace pp
