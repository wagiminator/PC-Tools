#include "scope.h"
#include "app.h"
#include <chrono>
#include <random>
#include <algorithm>
#include <cstring>
#include <cstdio>
#include <utility>
#include <cstdlib>

namespace osc {

const std::vector<Profile> PROFILES = {
  { "6022be", "Hantek 6022BE", { { 0x04B4, 0x6022 }, { 0x04B5, 0x6022 } }, { 0x04B5, 0x6022 }, "dso6022be-firmware.hex", true, false },
  { "2020", "Voltcraft DSO-2020", { { 0x04B4, 0x2020 } }, { 0x04B5, 0x6022 }, "dso6022be-firmware.hex", true, false },
  { "6022bl", "Hantek 6022BL", { { 0x04B4, 0x602A }, { 0x04B5, 0x602A } }, { 0x04B5, 0x602A }, "dso6022bl-firmware.hex", true, false },
  { "6021", "Hantek DSO-6021", { { 0x04B4, 0x6021 } }, { 0x04B5, 0x6021 }, "dso6021-firmware.hex", true, false },
  { "dds120", "SainSmart DDS120", { { 0x8102, 0x8102 } }, { 0x04B5, 0x0120 }, "dds120-firmware.hex", false, true } };
const double VDIV[8] = { 0.02, 0.05, 0.1, 0.2, 0.5, 1, 2, 5 };
const int GAIN[2][8] = { { 10, 10, 10, 5, 2, 1, 1, 1 }, { 20, 20, 10, 5, 2, 1, 1, 1 } };
const double SCALE[2][8] = { { 250, 250, 250, 126.25, 49.5, 24.75, 24.75, 24.75 }, { 400, 400, 200, 96, 43, 21, 21, 21 } };
const std::vector<RateCode> RATES = { { 48e6, 48 }, { 30e6, 30 }, { 24e6, 24 }, { 16e6, 16 }, { 15e6, 15 }, { 12e6, 12 }, { 10e6, 10 }, { 8e6, 8 }, { 6e6, 6 }, { 5e6, 5 },
  { 4e6, 4 }, { 3e6, 3 }, { 2e6, 2 }, { 1e6, 1 }, { 640e3, 164 }, { 500e3, 150 }, { 400e3, 140 }, { 200e3, 120 }, { 128e3, 113 }, { 100e3, 110 }, { 64e3, 106 },
  { 50e3, 105 }, { 40e3, 104 }, { 32e3, 103 }, { 20e3, 102 } };
double maxRate(int channels) { return channels == 1 ? 30e6 : 15e6; }
const std::vector<int> CAL_FREQS = { 50, 60, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000 };
int calCode(int f) {
  if (f < 1000) return std::max(103, std::min(200, 100 + (int)std::lround(f / 10.0)));
  if (f <= 5500 && f % 1000) return 200 + (int)std::lround(f / 100.0);
  return std::max(1, std::min(100, (int)std::lround(f / 1000.0)));
}
static std::vector<double> makeTdiv() {
  std::vector<double> t;
  for (double d : { 1e-6, 1e-5, 1e-4, 1e-3, 1e-2, 1e-1 }) for (double m : { 1.0, 2.0, 5.0 }) { char b[32]; snprintf(b, sizeof b, "%.3g", d * m); t.push_back(atof(b)); }
  t.push_back(1);
  return t;
}
std::vector<double> TDIV = makeTdiv();
static const int FRAME_MAX = 20000, FIXED_MAX = 1000000;

double rateFor(double tdiv, int channels, double fixed) {
  double mx = maxRate(channels), want = fixed ? std::min(fixed, FIXED_MAX / (10 * tdiv)) : FRAME_MAX / (10 * tdiv);
  std::vector<double> list; for (auto& r : RATES) if (r.rate <= mx) list.push_back(r.rate);
  for (double r : list) if (r <= want * 1.0001) return r;
  return list.back();
}
Plan plan(const Settings& s) {
  Plan p; p.channels = s.ch[1].on ? 2 : 1; p.rate = rateFor(s.tdiv, p.channels, s.rate);
  p.n = std::max(16, (int)std::lround(10 * s.tdiv * p.rate)); p.roll = s.tdiv >= ROLL_FROM;
  p.range[0] = s.ch[0].range; p.range[1] = s.ch[1].range; p.ac[0] = s.ch[0].ac; p.ac[1] = s.ch[1].ac; p.calFreq = s.calFreq;
  return p;
}

// ================================================================ the real scope
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static std::vector<std::pair<int, int>> allIds() {
  std::vector<std::pair<int, int>> v;
  for (auto& p : PROFILES) { for (auto& c : p.cold) v.push_back(c); v.push_back(p.hot); }
  std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end());
  return v;
}
static bool loaded(const usb::Device& d) { return d.manufacturer == "OpenHantek" && (d.bcd >> 8) == 2 && ((d.bcd >> 4) & 15) == 1; }
static const Profile* profileOf(const usb::Device& d) {
  for (auto& p : PROFILES) {
    if (d.vid == p.hot.first && d.pid == p.hot.second && d.manufacturer == "OpenHantek") return &p;
    for (auto& c : p.cold) if (d.vid == c.first && d.pid == c.second) return &p;
  }
  return nullptr;
}
bool Hantek::connect(const S& fwDir, std::function<void(const S&)> status, S& info, S& err) {
  if (!usb::init(err)) return false;
  auto list = usb::find(allIds(), true);
  const usb::Device* pick = nullptr;
  for (auto& d : list) if (loaded(d) && profileOf(d)) { pick = &d; break; }
  if (!pick) for (auto& d : list) if (profileOf(d)) { pick = &d; break; }
  if (!pick) { usb::freeList(list); err = "No supported oscilloscope found. Plug in the scope (Hantek 6022BE/BL, DSO-6021, Voltcraft DSO-2020, SainSmart DDS120)."; return false; }
  prof = profileOf(*pick);
  if (!h.open(*pick, err)) { usb::freeList(list); return false; }
  if (!loaded(*pick)) {
    status(S("Loading the firmware into the ") + prof->name + " \xE2\x80\xA6");
    S hex;
    if (!app::readText(fwDir + prof->fw, hex)) { usb::freeList(list); err = S("The firmware file ") + prof->fw + " is missing."; h.close(); return false; }
    S e2; h.claim(0, e2);
    bool ok = usb::fx2Load(h, usb::parseHex(hex), err);
    h.close(); usb::freeList(list);
    if (!ok) return false;
    status("Firmware loaded. Waiting for the oscilloscope \xE2\x80\xA6");
    const Profile* want = prof; bool found = false;
    for (int t = 0; t < 40 && !found; t++) {
      sleepMs(150);
      list = usb::find({ want->hot }, true);
      for (auto& d : list) if (loaded(d) && profileOf(d) == want) { if (h.open(d, err)) found = true; break; }
      usb::freeList(list);
    }
    if (!found) { if (err.empty()) err = "The oscilloscope did not come back after loading the firmware. Plug it in again."; return false; }
  } else usb::freeList(list);
  if (!h.claim(0, err)) { h.close(); return false; }
  knd = prof->dds ? 1 : 0;
  if (prof->eeprom) readCalibration();
  info = S(prof->name) + (calib ? ", calibration from the EEPROM" : "");
  return true;
}
bool Hantek::vendor(int req, int val, S& err) {
  uint8_t b = (uint8_t)val;
  if (!h.vendorOut(req, 0, 0, &b, 1)) { err = usb::errorText(h.lastError); return false; }
  return true;
}
void Hantek::readCalibration() {
  uint8_t b[80];
  int n = h.vendorIn(0xA2, 8, 0, b, 80);
  if (n < 48) return;
  auto c = std::make_unique<Cal>(); bool any = false;
  auto off = [](int raw, int fine, double& v) { if (!raw || raw == 255) return false; v = raw + (fine && fine != 255 ? (fine - 128) / 250.0 : 0); return true; };
  for (int g = 0; g < 8; g++) for (int ch = 0; ch < 2; ch++) {
    int i = g * 2 + ch;
    c->hasLs[ch][g] = off(b[i], n >= 64 ? b[48 + i] : 0, c->ls[ch][g]);
    c->hasHs[ch][g] = off(b[16 + i], n >= 80 ? b[64 + i] : 0, c->hs[ch][g]);
    int gn = b[32 + i]; c->gain[ch][g] = gn && gn != 255 ? 1 + (gn - 128) / 500.0 : 1;
    if (c->hasLs[ch][g]) any = true;
  }
  if (any) calib = std::move(c);
}
bool Hantek::configure(const Plan& p, S& err) {
  int code = 1; for (auto& r : RATES) if (r.rate == p.rate) code = r.code;
  return vendor(0xE4, p.channels, err) && vendor(0xE0, GAIN[knd][p.range[0]], err) && vendor(0xE1, GAIN[knd][p.range[1]], err) && vendor(0xE2, code, err) &&
         vendor(0xE5, (p.ac[0] ? 0 : 0x01) | (p.ac[1] ? 0 : 0x10), err) && vendor(0xE6, calCode(p.calFreq ? p.calFreq : 1000), err);
}
bool Hantek::capture(int nBytes, std::vector<uint8_t>& out, S& err) {
  const int skip = 4096;
  int total = ((nBytes + skip + 511) / 512) * 512, size = std::min(1 << 18, total), nt = std::max(1, std::min(6, (total + size - 1) / size));
  std::vector<uint8_t> all; all.reserve(total + size);
  int r = h.stream(6, size, nt, [&](const uint8_t* d, int n) { all.insert(all.end(), d, d + n); return (int)all.size() < total; },
                   [&]() { S e; vendor(0xE3, 1, e); });
  S e; vendor(0xE3, 0, e);
  if (r) { err = usb::errorText(r); return false; }
  size_t a = std::min<size_t>(skip, all.size()), b = std::min<size_t>(all.size(), skip + nBytes);
  out.assign(all.begin() + a, all.begin() + b);
  return true;
}
bool Hantek::stream(int chunkBytes, std::function<bool(const uint8_t*, int)> onData, S& err) {
  int size = std::max(512, ((chunkBytes + 511) / 512) * 512); bool first = true;
  int r = h.stream(6, size, 4, [&](const uint8_t* d, int n) {
    if (first) { first = false; int k = std::min(n, 4096); d += k; n -= k; if (n <= 0) return true; }
    return onData(d, n);
  }, [&]() { S e; vendor(0xE3, 1, e); });
  S e; vendor(0xE3, 0, e);
  if (r) { err = usb::errorText(r); return false; }
  return true;
}

// ================================================================ simulator
static std::mt19937 rng(99);
static double rnd() { return std::uniform_real_distribution<double>(0, 1)(rng); }
void Sim::gen(int n, std::vector<uint8_t>& out) {
  int ch = p.channels; out.resize(n);
  double dt = 1 / p.rate, k1 = SCALE[0][p.range[0]], k2 = SCALE[0][p.range[1]]; double f = p.calFreq ? p.calFreq : 1000;
  for (int i = 0; i < n / ch; i++) {
    double tt = t; t += dt;
    // a square wave of 0 … 2 V with edges of about 40 ns and a little ringing
    double te = std::fmod(tt * f, 0.5) / f; bool hi = std::fmod(tt * f, 1) < 0.5;
    double v1 = hi ? 2.0 * (1 - std::exp(-te / 4e-8)) + 0.08 * std::exp(-te / 3e-7) * std::sin(te * 6e7) : 2.0 * std::exp(-te / 4e-8);
    if (p.ac[0]) v1 -= 1.0;
    double v2 = 1.5 * std::sin(2 * M_PI * 3300 * tt) + 0.2 * std::sin(2 * M_PI * 9900 * tt + 0.4) + (rnd() - 0.5) * 0.03;
    int r1 = (int)std::lround(128 + v1 * k1 + (rnd() - 0.5) * 1.6), r2 = (int)std::lround(128 + v2 * k2 + (rnd() - 0.5) * 1.6);
    if (ch == 1) out[i] = (uint8_t)std::max(0, std::min(255, r1));
    else { out[2 * i] = (uint8_t)std::max(0, std::min(255, r1)); out[2 * i + 1] = (uint8_t)std::max(0, std::min(255, r2)); }
  }
}
bool Sim::capture(int nBytes, std::vector<uint8_t>& out, S&) {
  sleepMs(std::max(8, (int)(nBytes / p.channels / p.rate * 1000)));
  t += rnd() * 0.01;
  gen(nBytes, out);
  return true;
}
bool Sim::stream(int, std::function<bool(const uint8_t*, int)> onData, S&) {
  double last = app::now(); std::vector<uint8_t> buf;
  for (;;) {
    sleepMs(30);
    double now = app::now(); int n = (int)std::lround((now - last) * p.rate) * p.channels;
    last = now;
    if (n > 0) { gen(std::min(n, 4000000), buf); if (!onData(buf.data(), (int)buf.size())) return true; }
    else if (!onData(nullptr, 0)) return true;
  }
}

// ================================================================ acquisition
std::vector<float> Engine::volts(const std::vector<uint8_t>& raw, const Plan& p, int c, const Settings& s, bool& clip, size_t from, size_t len) {
  int kind = dev->kind(), g = p.range[c]; double k = SCALE[kind][g], probe = s.ch[c].probe ? s.ch[c].probe : 1;
  double off = 128, gain = 1; const Cal* cal = dev->cal();
  if (cal) {
    bool hs = p.rate >= 30e6;
    if (hs ? cal->hasHs[c][g] : cal->hasLs[c][g]) off = hs ? cal->hs[c][g] : cal->ls[c][g];
    gain = cal->gain[c][g] ? cal->gain[c][g] : 1;
  }
  auto z = zero.find(dev->id() + ":" + std::to_string(c) + ":" + std::to_string(g));
  if (z != zero.end()) off = z->second;
  int ch = p.channels; size_t n = raw.size() / ch;
  if (from > n) from = n;
  if (len > n - from) len = n - from;
  std::vector<float> out(len); clip = false; double f = gain * probe / k;
  for (size_t i = 0, j = (from * ch) + c; i < len; i++, j += ch) { uint8_t b = raw[j]; if (b == 0 || b == 255) clip = true; out[i] = (float)((b - off) * f); }
  return out;
}
void Engine::start() {
  if (running) return;
  if (th.joinable()) th.join();
  running = true; single = settings().trigMode == "single";
  th = std::thread([this]() { loop(); });
}
void Engine::loop() {
  S err;
  while (running) {
    Settings s = settings(); Plan p = plan(s);
    if (dirty || !havePlan || !(p == cfg)) {
      dirty = false; cfg = p; havePlan = true;
      if (!dev->configure(p, err)) break;
    }
    if (p.roll ? !roll(p, s, err) : !frame(p, s, err)) break;
  }
  bool failed = !err.empty();
  running = false;
  if (failed && onError) onError(err);
  if (onState) onState("stopped");
}
double Engine::findTrigger(const std::vector<float>& d, int a, int b, const Plan& p, const Settings& s) {
  double lvl = s.trigLevel; bool rise = s.trigRise; int g = p.range[s.trigSrc];
  double vdiv = VDIV[g] * (s.ch[s.trigSrc].probe ? s.ch[s.trigSrc].probe : 1), hyst = std::max(vdiv * 0.08, 1e-4); bool armed = false;
  for (int i = std::max(1, a - 200); i <= b && i < (int)d.size(); i++) {
    double x = d[i];
    if (rise) { if (x < lvl - hyst) armed = true; else if (armed && x >= lvl && d[i - 1] < lvl && i >= a) return i - 1 + (lvl - d[i - 1]) / ((x - d[i - 1]) ? (x - d[i - 1]) : 1); }
    else { if (x > lvl + hyst) armed = true; else if (armed && x <= lvl && d[i - 1] > lvl && i >= a) return i - 1 + (d[i - 1] - lvl) / ((d[i - 1] - x) ? (d[i - 1] - x) : 1); }
  }
  return -1;
}
bool Engine::frame(const Plan& p, const Settings& s, S& err) {
  int n = p.n, pre = (int)std::lround(n * s.hpos / 100.0), post = n - pre;
  int len = std::max(2 * n + 64, 8192 / p.channels);
  std::vector<uint8_t> raw;
  if (!dev->capture(len * p.channels, raw, err)) return false;
  if (!running) return true;
  bool clip[2] = { false, false };
  std::vector<float> v[2];
  v[0] = volts(raw, p, 0, s, clip[0]);
  if (p.channels > 1) v[1] = volts(raw, p, 1, s, clip[1]);
  int src = std::min(s.trigSrc, p.channels - 1); const auto& d = v[src]; int N = (int)d.size();
  double at = findTrigger(d, std::max(pre, 1), N - post - 1, p, s);
  if (at < 0 && s.trigMode != "auto") { if (onState) onState("waiting"); return true; }
  int s0 = at < 0 ? std::max(0, N - n) : (int)std::floor(at) - pre;
  auto f = std::make_shared<Frame>();
  f->rate = p.rate; f->n = n; f->pre = pre; f->frac = at < 0 ? 0 : at - std::floor(at); f->triggered = at >= 0; f->roll = false; f->channels = p.channels;
  for (int c = 0; c < 2; c++) {
    if (v[c].empty() || !s.ch[c].on) continue;
    int a = std::max(0, s0), b = std::min((int)v[c].size(), s0 + n);
    f->ch[c].assign(v[c].begin() + a, v[c].begin() + std::max(a, b)); f->has[c] = true; f->clip[c] = clip[c];
  }
  if (onFrame) onFrame(f);
  if (single && at >= 0) { running = false; if (onState) onState("single"); }
  return true;
}
bool Engine::roll(const Plan& p, const Settings& s, S& err) {
  int n = p.n; std::vector<float> ring[2] = { std::vector<float>(n), std::vector<float>(n) }; int fill = 0, head = 0; double last = 0;
  std::vector<uint8_t> raw;
  auto onData = [&](const uint8_t* d, int len) -> bool {
    if (!running || dirty) return false;
    Settings now = settings(); if (!(plan(now) == p)) return false;
    if (d && len > 0) {
      raw.assign(d, d + len); bool c0, c1;
      auto a = volts(raw, p, 0, now, c0); std::vector<float> b; if (p.channels > 1) b = volts(raw, p, 1, now, c1);
      for (size_t i = 0; i < a.size(); i++) { ring[0][head] = a[i]; if (!b.empty()) ring[1][head] = b[i]; head = (head + 1) % n; if (fill < n) fill++; }
    }
    double t = app::now();
    if (t - last > 0.04) {
      last = t;
      auto f = std::make_shared<Frame>();
      f->rate = p.rate; f->n = n; f->roll = true; f->fill = fill; f->channels = p.channels;
      for (int c = 0; c < 2; c++) {
        if (!now.ch[c].on || (c == 1 && p.channels < 2)) continue;
        f->ch[c].resize(fill); for (int k = 0; k < fill; k++) f->ch[c][k] = ring[c][(head - fill + k + n) % n];
        f->has[c] = true;
      }
      if (onFrame) onFrame(f);
    }
    return true;
  };
  int size = std::max(512, (int)std::lround(p.rate * p.channels * 0.04));
  (void)s;
  return dev->stream(size, onData, err);
}
bool Engine::grab(const Plan& p, int nBytes, std::vector<uint8_t>& raw, S& err) {
  if (!dev->configure(p, err)) return false;
  havePlan = false;
  return dev->capture(nBytes, raw, err);
}
bool Engine::calibrateZero(std::function<void(int)> progress, std::map<S, double>& out, S& err) {
  Settings s = settings(); S id = dev->id();
  for (int g = 0; g < 8; g++) {
    if (progress) progress(g);
    Plan p{ 2, 1e6, 20000, false, { g, g }, { false, false }, s.calFreq };
    std::vector<uint8_t> raw;
    if (!grab(p, 40000, raw, err)) return false;
    for (int c = 0; c < 2; c++) { double sum = 0; int k = 0; for (size_t i = c; i < raw.size(); i += 2) { sum += raw[i]; k++; } out[id + ":" + std::to_string(c) + ":" + std::to_string(g)] = k ? sum / k : 128; }
  }
  havePlan = false;
  return true;
}

// ================================================================ measurements
bool measure(const std::vector<float>& d, double rate, double minPP, Meas& m) {
  size_t n = d.size(); if (!n) return false;
  double mn = INFINITY, mx = -INFINITY, sum = 0, sq = 0;
  for (float v : d) { mn = std::min(mn, (double)v); mx = std::max(mx, (double)v); sum += v; sq += (double)v * v; }
  double mean = sum / n;
  m = { mn, mx, mx - mn, mean, std::sqrt(sq / n), std::sqrt(std::max(0.0, sq / n - mean * mean)) };
  double pp = mx - mn;
  if (pp > 0 && pp >= minPP) {
    double mid = (mx + mn) / 2, h = pp * 0.1, rise = -1, highSum = 0; bool high = d[0] > mid + h; int highs = 0;
    std::vector<double> rises;
    for (size_t k = 1; k < n; k++) {
      double x = d[k], p0 = d[k - 1];
      if (!high && x > mid + h) { high = true; rise = k - 1 + (mid - p0) / ((x - p0) ? (x - p0) : 1); rises.push_back(rise); }
      else if (high && x < mid - h) { high = false; if (rise >= 0) { highSum += k - 1 + (p0 - mid) / ((p0 - x) ? (p0 - x) : 1) - rise; highs++; } }
    }
    if (rises.size() >= 2) {
      double per = (rises.back() - rises[0]) / (rises.size() - 1);
      m.period = per / rate; m.freq = rate / per;
      if (highs) m.duty = std::min(1.0, std::max(0.0, highSum / highs / per));
    }
  }
  return true;
}
static void fft(std::vector<double>& re, std::vector<double>& im) {
  size_t n = re.size(), j = 0;
  for (size_t i = 1; i < n; i++) { size_t bit = n >> 1; for (; j & bit; bit >>= 1) j ^= bit; j ^= bit; if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); } }
  for (size_t len = 2; len <= n; len <<= 1) {
    double ang = -2 * M_PI / len, wr = std::cos(ang), wi = std::sin(ang);
    for (size_t i = 0; i < n; i += len) {
      double cr = 1, ci = 0;
      for (size_t k = 0; k < len / 2; k++) {
        size_t a = i + k, b = a + len / 2; double xr = re[b] * cr - im[b] * ci, xi = re[b] * ci + im[b] * cr;
        re[b] = re[a] - xr; im[b] = im[a] - xi; re[a] += xr; im[a] += xi;
        double m = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = m;
      }
    }
  }
}
bool spectrum(const std::vector<float>& d, double rate, Spectrum& sp) {
  int n = 1; while (n * 2 <= (int)d.size() && n < 16384) n *= 2;
  if (n < 64) return false;
  std::vector<double> re(n), im(n); double ws = 0, mean = 0; size_t o = d.size() - n;
  for (int i = 0; i < n; i++) mean += d[o + i];
  mean /= n;
  for (int i = 0; i < n; i++) { double w = 0.5 - 0.5 * std::cos(2 * M_PI * i / (n - 1)); ws += w; re[i] = (d[o + i] - mean) * w; }
  fft(re, im);
  int h = n / 2; sp.db.assign(h, 0); sp.peakDb = -INFINITY; sp.peakF = 0; int pi = 0;
  for (int i = 1; i < h; i++) {
    double a = std::sqrt(re[i] * re[i] + im[i] * im[i]) * 2 / ws / M_SQRT2;
    sp.db[i] = (float)(20 * std::log10(std::max(a, 1e-9)));
    if (sp.db[i] > sp.peakDb) { sp.peakDb = sp.db[i]; pi = i; sp.peakF = i * rate / n; }
  }
  if (pi > 1 && pi < h - 1) {
    double y0 = sp.db[pi - 1], y1 = sp.db[pi], y2 = sp.db[pi + 1], den = y0 - 2 * y1 + y2;
    if (den < 0) { double dl = 0.5 * (y0 - y2) / den; sp.peakF = (pi + dl) * rate / n; sp.peakDb = y1 - 0.25 * (y0 - y2) * dl; }
  }
  sp.db[0] = (float)(20 * std::log10(std::max(std::fabs(mean), 1e-9)));
  sp.df = rate / n; sp.n = n;
  return true;
}

// a value with three (frequency: four) significant digits in a fitting unit
static S fmt(double v, const std::vector<std::pair<double, const char*>>& units, int digits) {
  if (v == 0 || !std::isfinite(v)) return S("0 ") + units.back().second;
  for (size_t i = 0; i < units.size(); i++) {
    char b[64]; snprintf(b, sizeof b, "%.*g", digits, v / units[i].first); double r = atof(b);
    if (std::fabs(r) >= 1 || i == units.size() - 1) { snprintf(b, sizeof b, "%.*g", digits + 1, r); S s = b; return s + " " + units[i].second; }
  }
  return "";
}
S fmtV(double v) { return fmt(v, { { 1, "V" }, { 1e-3, "mV" }, { 1e-6, "\xC2\xB5V" } }, 3); }
S fmtT(double t) { return fmt(t, { { 1, "s" }, { 1e-3, "ms" }, { 1e-6, "\xC2\xB5s" }, { 1e-9, "ns" } }, 3); }
S fmtF(double f) { return fmt(f, { { 1e6, "MHz" }, { 1e3, "kHz" }, { 1, "Hz" } }, 4); }

}  // namespace osc
