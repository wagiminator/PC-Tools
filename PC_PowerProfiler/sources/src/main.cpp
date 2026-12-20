// Power Profiler: current of a device from nanoamperes to an ampere with the Nordic Power Profiler Kit II
#include "app.h"
#include "ui.h"
#include "num.h"
#include "http.h"
#include "serial.h"
#include "ppk.h"
#include "imgui_stdlib.h"
#include "miniz.h"
#include <memory>
#include <ctime>
#include <cmath>
#include <regex>
#include <algorithm>
#include <utility>

using namespace pp;

namespace {

// ---------------------------------------------------------------- numbers
S amps(double v, int d = -1) {
  if (!std::isfinite(v)) return "\xE2\x80\x93";
  double a = std::fabs(v), f; const char* u;
  if (a >= 1) { f = 1; u = "A"; } else if (a >= 1e-3) { f = 1e-3; u = "mA"; } else if (a >= 1e-6) { f = 1e-6; u = "\xC2\xB5" "A"; } else { f = 1e-9; u = "nA"; }
  double x = v / f; S t;
  if (std::fabs(x) >= 100) t = num::fixed(x, d < 0 ? 0 : std::max(0, d - 2));
  else if (std::fabs(x) >= 10) t = num::fixed(x, d < 0 ? 1 : std::max(0, d - 1));
  else t = num::fixed(x, d < 0 ? 2 : d);
  return t + " " + u;
}
S secs(double t, double step = 0) {
  double a = std::fabs(step ? step : t), f; const char* u;
  if (a >= 1) { f = 1; u = "s"; } else if (a >= 1e-3) { f = 1e-3; u = "ms"; } else { f = 1e-6; u = "\xC2\xB5s"; }
  double x = t / f; int d = step ? std::max(0, std::min(6, (int)std::ceil(-std::log10(step / f) + 0.001))) : 3;
  return num::fixed(x, d) + " " + u;
}
S charge(double c) { double a = std::fabs(c); return a >= 1 ? num::fixed(c, 3) + " C" : a >= 1e-3 ? num::fixed(c * 1e3, 3) + " mC" : a >= 1e-6 ? num::fixed(c * 1e6, 3) + " \xC2\xB5" "C" : num::fixed(c * 1e9, 2) + " nC"; }
S energy(double j) { double a = std::fabs(j); return a >= 1 ? num::fixed(j, 3) + " J" : a >= 1e-3 ? num::fixed(j * 1e3, 3) + " mJ" : a >= 1e-6 ? num::fixed(j * 1e6, 3) + " \xC2\xB5J" : num::fixed(j * 1e9, 2) + " nJ"; }
S mah(double c) { double x = c / 3.6; return x >= 1 ? num::fixed(x, 3) + " mAh" : num::fixed(x * 1000, 3) + " \xC2\xB5" "Ah"; }
S bytesS(double n) { return n >= 1e9 ? num::fixed(n / 1e9, 1) + " GB" : n >= 1e6 ? num::fixed(n / 1e6, 0) + " MB" : num::fixed(n / 1e3, 0) + " kB"; }
S grouped(long long n) { S s = std::to_string(n), o; int k = 0; for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++k % 3 == 0 && i > 0 && s[i - 1] != '-') o.insert(o.begin(), ','); } return o; }
// "1m", "2.5 µA", "10u" → number
double parseNum(S s) {
  size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t"); s = a == S::npos ? "" : s.substr(a, b - a + 1);
  for (auto& c : s) if (c == ',') c = '.';
  if (!s.empty() && (s.back() == 'A' || s.back() == 'a' || s.back() == 'V' || s.back() == 'v')) s.pop_back();
  static std::regex re(R"(^([+-]?(?:\d+\.?\d*|\.\d+)(?:e[+-]?\d+)?)\s*(p|n|u|\xC2\xB5|m|k)?$)");
  std::smatch m; if (!std::regex_match(s, m, re)) return NAN;
  double v = atof(S(m[1]).c_str()); S u = m[2];
  return v * (u == "p" ? 1e-12 : u == "n" ? 1e-9 : u == "u" || u == "\xC2\xB5" ? 1e-6 : u == "m" ? 1e-3 : u == "k" ? 1e3 : 1);
}

// ---------------------------------------------------------------- the chart
struct Theme { ImU32 BG, GRID, TEXT, DIM, LINE, BAND, SEL, SELB, TRIG, HOV, DOT, RULERBG, OVERFILL, WINF, WINS, LOST, SELO, BITS[8]; };
ImU32 C(unsigned rgb, float a = 1) { return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, (int)std::lround(a * 255)); }
const Theme& chartTheme(bool light) {
  static Theme dark = { C(0x0f141b), C(0xffffff, 0.07f), C(0xc9d1dc), C(0x7d8899), C(0x5ce1e6), C(0x5ce1e6, 0.28f), C(0xffd166, 0.16f), C(0xffd166), C(0xff6b6b), C(0xffffff, 0.55f), C(0xffffff),
    C(0x161b24), C(0x5ce1e6, 0.55f), C(0xffffff, 0.12f), C(0xffffff, 0.5f), C(0xff6b6b, 0.35f), C(0xffd166, 0.5f),
    { C(0x9aa4b2), C(0xb5763c), C(0xe5484d), C(0xf08c2e), C(0xf2d03b), C(0x3fb950), C(0x4c9aff), C(0xb48cf2) } };
  static Theme lite = { C(0xffffff), C(0x000000, 0.08f), C(0x2b2f36), C(0x6b7280), C(0x1f6fb2), C(0x1f6fb2, 0.2f), C(0xe0a800, 0.14f), C(0xc08a00), C(0xd0312d), C(0x000000, 0.45f), C(0x0f141b),
    C(0xf0f2f6), C(0x1f6fb2, 0.5f), C(0x000000, 0.07f), C(0x000000, 0.4f), C(0xd0312d, 0.35f), C(0xc08a00, 0.6f),
    { C(0x5a6270), C(0x8a5528), C(0xc62f34), C(0xc96a12), C(0xa88400), C(0x2a8a3a), C(0x2f6fd0), C(0x7f4fc0) } };
  return light ? lite : dark;
}
const unsigned BITC[8] = { 0x6b7480, 0xb5763c, 0xe5484d, 0xf08c2e, 0xc9a400, 0x3fb950, 0x4c9aff, 0xa070e0 };

struct Chart {
  Store* store = nullptr;
  double start = 0, spp = 100;
  bool follow = true; double win = 5;
  bool log = false; int mask = 0x0F;
  bool hasSel = false; double sel[2] = { 0, 0 };
  std::vector<long long> marks;
  bool moveMode = false, light = false;
  double hover = -1;
  // layout (screen, set by draw)
  float x0 = 0, y0 = 0, W = 800, H = 400;
  float LW = 66, RULER = 22, LANE = 17;
  struct Over { S key; std::vector<float> col; float mx = 0; } cache;
  // dragging
  bool dragging = false, dragMove = false, dragMoved = false; float dragX = 0; double dragS = 0, dragStart = 0; bool overDrag = false;
  int lanes() const { int n = 0; for (int b = 0; b < 8; b++) if (mask & (1 << b)) n++; return n; }
  float plotW() const { return std::max(10.0f, W - LW - 8); }
  float curH() const { int l = lanes(); return std::max(80.0f, H - RULER - l * LANE - (l ? 8 : 0)); }
  long long n() const { return store ? store->n : 0; }
  double rate() const { return store ? store->rate : 1e5; }
  double sampleAt(float x) const { return start + (x - LW) * spp; }
  float xOf(double s) const { return (float)(LW + (s - start) / spp); }
  double minSpp() const { return 1.0 / 40; }
  double maxSpp() const { return std::max((double)n(), win * rate()) / plotW(); }
  void clamp() {
    spp = std::max(minSpp(), std::min(maxSpp(), spp));
    double vis = plotW() * spp; long long nn = n();
    if (vis >= nn) start = 0; else start = std::max(0.0, std::min(nn - vis, start));
  }
  void applyFollow() { if (!follow || !store) return; spp = win * rate() / plotW(); start = std::max(0.0, n() - win * rate()); }
  void fit() { if (!store) return; follow = false; spp = std::max(minSpp(), n() / (double)plotW()); start = 0; }
  void zoomAt(double f, float x = -1) {
    if (!store) return;
    if (x < 0) x = LW + plotW() / 2;
    double s = sampleAt(x);
    follow = false; spp *= f; spp = std::max(minSpp(), std::min(maxSpp(), spp));
    start = s - (x - LW) * spp; clamp();
  }
  void pan(float px) { if (!store) return; follow = false; start += px * spp; clamp(); }
  void show(double a, double b) { if (!store) return; follow = false; double m = (b - a) * 0.05; spp = std::max(minSpp(), (b - a + 2 * m) / plotW()); start = a - m; clamp(); }
  std::pair<double, double> visible() const { return { std::max(0.0, start), std::min((double)n(), start + plotW() * spp) }; }
  struct Col { double min, max, avg; uint8_t orv, andv; bool any; long long cnt; bool ok; };
  std::vector<Col> columns() const {
    int Wc = (int)std::ceil(plotW()); std::vector<Col> cols(Wc);
    for (int x = 0; x < Wc; x++) {
      double s0 = start + x * spp, s1 = s0 + spp;
      cols[x].ok = false;
      if (s1 <= 0 || s0 >= store->n) continue;
      long long a = (long long)std::floor(std::max(0.0, s0));
      auto o = store->range(a, std::max(a + 1, (long long)std::ceil(s1)));
      if (o.cnt || o.any) cols[x] = { o.min, o.max, o.cnt ? o.sum / o.cnt : NAN, o.orv, o.andv, o.any, o.cnt, true };
    }
    return cols;
  }
  static double nice(double x) { double p = std::pow(10, std::floor(std::log10(x))), m = x / p; return (m <= 1 ? 1 : m <= 2 ? 2 : m <= 5 ? 5 : 10) * p; }
  std::pair<double, double> yRange(const std::vector<Col>& cols) const {
    double lo = INFINITY, hi = -INFINITY, pos = INFINITY;
    for (auto& c : cols) if (c.ok && c.min == c.min && std::isfinite(c.min)) { lo = std::min(lo, c.min); hi = std::max(hi, c.max); if (c.avg > 0 && c.avg < pos) pos = c.avg; if (c.min > 0 && c.min < pos) pos = c.min; }
    if (!std::isfinite(lo)) { lo = 0; hi = 1e-3; }
    if (log) {
      double top = std::pow(10, std::ceil(std::log10(std::max(hi, 1e-8)) + 0.05));
      double bot = std::pow(10, std::floor(std::log10(std::max(std::isfinite(pos) ? pos : top / 1e4, top / 1e8))));
      if (top / bot < 100) bot = top / 100;
      return { bot, top };
    }
    if (lo > 0) lo = 0;
    if (hi - lo < 1e-9) hi = lo + 1e-6;
    double step = nice((hi - lo) / 5);
    return { std::floor(lo / step) * step, std::ceil(hi * 1.05 / step) * step };
  }
  struct Tick { double s; S label; };
  std::vector<Tick> ticks() const {
    double r = rate(), span = plotW() * spp / r, target = span / std::max(2, (int)std::floor(plotW() / (110 * LW / 66)));
    double p = std::pow(10, std::floor(std::log10(target))), step = p;
    for (double m : { 1.0, 2.0, 5.0, 10.0 }) if (m * p >= target) { step = m * p; break; }
    std::vector<Tick> out;
    for (double t = std::ceil(start / r / step) * step; t <= (start + plotW() * spp) / r + 1e-12; t += step) out.push_back({ t * r, secs(t, step) });
    return out;
  }
  struct Value { double avg, min, max; uint8_t bits, mixed; };
  bool valueAt(double s, Value& v) const {
    if (!store || s < 0 || s >= store->n) return false;
    if (spp <= 1) { float x = store->at((long long)s); v = { x, x, x, store->bitsAt((long long)s), 0 }; return true; }
    auto o = store->range((long long)std::floor(s - spp / 2), (long long)std::ceil(s + spp / 2));
    v = { o.cnt ? o.sum / o.cnt : NAN, o.min, o.max, o.andv, (uint8_t)(o.orv ^ o.andv) };
    return true;
  }
  void draw(ImDrawList* dl, float ox, float oy, float w, float h, const char* emptyText) {
    x0 = ox; y0 = oy; W = w; H = h;
    float k = ui::s(1); LW = 66 * k; RULER = 22 * k; LANE = 17 * k;
    const Theme& T = chartTheme(light);
    applyFollow();
    float pw = plotW(), ch = curH();
    auto P = [&](float x, float y) { return ImVec2(x0 + x, y0 + y); };
    ImFont* mono = app::fontMono; float fs = 11.5f * k;
    auto text = [&](float x, float y, const S& s, ImU32 c, int ha) {
      ImVec2 ts = mono->CalcTextSizeA(fs, FLT_MAX, 0, s.c_str());
      if (ha == 1) x -= ts.x / 2; else if (ha == 2) x -= ts.x;
      dl->AddText(mono, fs, P(x, y - ts.y / 2), c, s.c_str());
    };
    dl->AddRectFilled(P(0, 0), P(W, H), T.BG);
    dl->PushClipRect(P(0, 0), P(W, H), true);
    if (!store || !store->n) { text(LW + pw / 2, ch / 2, emptyText, T.DIM, 1); dl->PopClipRect(); return; }
    auto cols = columns(); auto yr = yRange(cols); float top = 8 * k, hh = ch - 14 * k;
    auto Y = [&](double v) -> float {
      if (log) { double l = std::log10(std::max(v, yr.first * 0.5)); return (float)(top + hh - (l - std::log10(yr.first)) / (std::log10(yr.second) - std::log10(yr.first)) * hh); }
      return (float)(top + hh - (v - yr.first) / (yr.second - yr.first) * hh);
    };
    // grid and current axis
    std::vector<double> tk;
    if (log) for (double d = std::log10(yr.first); d <= std::log10(yr.second) + 1e-9; d++) tk.push_back(std::pow(10, std::round(d)));
    else { double st = nice((yr.second - yr.first) / 5); for (double v = yr.first; v <= yr.second + st / 2; v += st) tk.push_back(std::fabs(v) < st / 1e6 ? 0 : v); }
    for (double v : tk) { float y = std::round(Y(v)) + 0.5f; dl->AddLine(P(LW, y), P(LW + pw, y), T.GRID); text(LW - 6 * k, y, v == 0 ? "0" : amps(v, 0), T.DIM, 2); }
    auto tks = ticks();
    for (auto& t : tks) { float x = std::round(xOf(t.s)) + 0.5f; dl->AddLine(P(x, 0), P(x, H - RULER), T.GRID); }
    // selection
    if (hasSel) {
      float xa = xOf(sel[0]), xb = xOf(sel[1]);
      dl->AddRectFilled(P(std::max(LW, xa), 0), P(std::min(LW + pw, xb), H - RULER), T.SEL);
      for (float x : { xa, xb }) if (x >= LW && x <= LW + pw) dl->AddLine(P(std::round(x) + 0.5f, 0), P(std::round(x) + 0.5f, H - RULER), T.SELB);
    }
    // the current
    dl->PushClipRect(P(LW, 0), P(LW + pw, ch), true);
    std::vector<ImVec2> pts;
    auto flush = [&](float lw) { if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), T.LINE, 0, lw); pts.clear(); };
    if (spp >= 1) {
      for (size_t x = 0; x < cols.size(); x++) {
        auto& o = cols[x]; if (!o.ok || o.min != o.min || !std::isfinite(o.min)) continue;
        float ya = Y(o.max), yb = Y(o.min);
        dl->AddRectFilled(P(LW + x, ya), P(LW + x + 1, ya + std::max(1.0f, yb - ya)), T.BAND);
      }
      for (size_t x = 0; x < cols.size(); x++) {
        auto& o = cols[x];
        if (!o.ok || !(o.avg == o.avg)) { flush(1.2f * k); continue; }
        pts.push_back(P(LW + x + 0.5f, Y(o.avg)));
      }
      flush(1.2f * k);
    } else {
      long long s0 = std::max(0LL, (long long)std::floor(start)), s1 = std::min(store->n, (long long)std::ceil(start + pw * spp) + 1);
      for (long long s = s0; s < s1; s++) {
        float v = store->at(s);
        if (v != v) { flush(1.4f * k); continue; }
        float y = Y(v); pts.push_back(P(xOf(s), y)); pts.push_back(P(xOf(s + 1), y));
      }
      flush(1.4f * k);
      if (1 / spp > 8) for (long long s = s0; s < s1; s++) { float v = store->at(s); if (v == v) { ImVec2 c = P(xOf(s), Y(v)); dl->AddRectFilled(ImVec2(c.x - 1.5f * k, c.y - 1.5f * k), ImVec2(c.x + 1.5f * k, c.y + 1.5f * k), T.LINE); } }
    }
    dl->PopClipRect();
    if (store->lost) for (size_t x = 0; x < cols.size(); x++) if (cols[x].ok && cols[x].cnt == 0) dl->AddRectFilled(P(LW + x, 0), P(LW + x + 1, 4 * k), T.LOST);
    // logic lanes
    float ly = ch + 8 * k; int kk = 0;
    dl->PushClipRect(P(0, 0), P(LW + pw, H - RULER), true);
    for (int bit = 0; bit < 8; bit++) {
      if (!(mask & (1 << bit))) continue;
      float yy0 = ly + kk * LANE, hi = yy0 + 3 * k, lo = yy0 + LANE - 4 * k; int m = 1 << bit; ImU32 col = T.BITS[bit];
      kk++;
      text(LW - 6 * k, yy0 + LANE / 2, "D" + std::to_string(bit), T.TEXT, 2);
      std::vector<ImVec2> lp; float lw = 1.3f * k;
      auto lflush = [&]() { if (lp.size() > 1) dl->AddPolyline(lp.data(), (int)lp.size(), col, 0, lw); lp.clear(); };
      if (spp >= 1) {
        float prev = -1;
        for (size_t x = 0; x < cols.size(); x++) {
          auto& o = cols[x];
          if (!o.ok || !o.any) { lflush(); prev = -1; continue; }
          bool h1 = o.andv & m, h0 = !(o.orv & m); float X = LW + x + 0.5f;
          if (h1 || h0) {
            float y = h1 ? hi : lo;
            if (prev >= 0 && prev != y) lp.push_back(P(X, prev));
            lp.push_back(P(X, y)); lp.push_back(P(X + 1, y)); prev = y;
          } else { lflush(); dl->AddRectFilled(P(LW + x, hi), P(LW + x + 1, lo), col); prev = -1; }
        }
        lflush();
      } else {
        long long a0 = std::max(0LL, (long long)std::floor(start)), a1 = std::min(store->n, (long long)std::ceil(start + pw * spp) + 1);
        for (long long s = a0; s < a1; s++) {
          float y = store->bitsAt(s) & m ? hi : lo, xa = std::max(LW, xOf(s)), xb = std::min(LW + pw, xOf(s + 1));
          lp.push_back(P(xa, y)); lp.push_back(P(xb, y));
        }
        lflush();
      }
    }
    dl->PopClipRect();
    // trigger marks
    for (long long s : marks) {
      float x = xOf((double)s);
      if (x >= LW && x <= LW + pw) for (float y = 0; y < H - RULER; y += 7 * k) dl->AddLine(P(std::round(x) + 0.5f, y), P(std::round(x) + 0.5f, std::min(y + 4 * k, H - RULER)), T.TRIG);
    }
    // ruler
    dl->AddRectFilled(P(0, H - RULER), P(W, H), T.RULERBG);
    for (auto& t : tks) { float x = xOf(t.s); if (x > LW + 20 * k && x < W - 20 * k) text(x, H - RULER / 2, t.label, T.DIM, 1); }
    // hover
    if (hover >= 0 && hover < store->n) {
      float hx = std::round(xOf(hover)) + 0.5f; Value v;
      dl->AddLine(P(hx, 0), P(hx, H - RULER), T.HOV);
      if (valueAt(hover, v) && v.avg == v.avg) dl->AddCircleFilled(P(hx, Y(v.avg)), 3 * k, T.DOT);
    }
    dl->PopClipRect();
  }
  void drawOver(ImDrawList* dl, float ox, float oy, float w, float h) {
    const Theme& T = chartTheme(light); float k = ui::s(1);
    dl->AddRectFilled(ImVec2(ox, oy), ImVec2(ox + w, oy + h), T.RULERBG);
    if (!store || !store->n) return;
    float pw = plotW(); long long nn = store->n; double total = (double)nn;
    S key = std::to_string(nn) + ":" + std::to_string((int)pw) + ":" + (log ? "1" : "0");
    if (cache.key != key) {
      cache.col.assign((size_t)pw, -1); cache.mx = 0;
      for (int x = 0; x < (int)pw; x++) {
        long long a = (long long)std::floor(x / pw * total), b = std::max(a + 1, (long long)std::floor((x + 1) / pw * total));
        if (a >= nn) continue;
        auto o = store->range(a, std::min(nn, b));
        if (o.cnt) { cache.col[x] = (float)o.max; cache.mx = std::max(cache.mx, (float)o.max); }
      }
      cache.key = key;
    }
    for (size_t x = 0; x < cache.col.size(); x++) {
      float v = cache.col[x]; if (v < 0 || !(cache.mx > 0)) continue;
      float f = log ? std::max(0.0f, 1 + std::log10(std::max(v, 1e-12f) / cache.mx) / 6) : v / cache.mx;
      float hh = std::max(1.0f, f * (h - 6 * k));
      dl->AddRectFilled(ImVec2(ox + LW + x, oy + h - 3 * k - hh), ImVec2(ox + LW + x + 1, oy + h - 3 * k), T.OVERFILL);
    }
    auto va = visible(); float xa = (float)(LW + va.first / total * pw), xb = (float)(LW + va.second / total * pw);
    dl->AddRectFilled(ImVec2(ox + xa, oy + 1), ImVec2(ox + xa + std::max(2.0f, xb - xa), oy + h - 1), T.WINF);
    dl->AddRect(ImVec2(ox + xa, oy + 1), ImVec2(ox + xa + std::max(2.0f, xb - xa), oy + h - 1), T.WINS);
    if (hasSel) dl->AddRectFilled(ImVec2(ox + LW + (float)(sel[0] / total * pw), oy), ImVec2(ox + LW + (float)(sel[0] / total * pw) + std::max(1.0f, (float)((sel[1] - sel[0]) / total * pw)), oy + 3 * k), T.SELO);
    S d = secs(nn / store->rate); ImVec2 ts = app::fontMono->CalcTextSizeA(11.5f * k, FLT_MAX, 0, d.c_str());
    dl->AddText(app::fontMono, 11.5f * k, ImVec2(ox + LW - 6 * k - ts.x, oy + h / 2 - ts.y / 2), T.DIM, d.c_str());
  }
};

struct Profiler : app::Tool {
  // settings (like the browser version)
  bool bgLight = false; S mode = "source"; double volt = 3.3; int rate = 100000, limit = 60; double win = 5; bool logScale = false; int mask = 0x0F;
  S bat = "220", trig = "off", src = "up", level = "1m", tw = "10", pre = "20"; int bit = 0;
  // device
  std::vector<serial::PortInfo> ports; int portIdx = -1; double portsT = -10;
  std::unique_ptr<PPK2> dev; bool connecting = false;
  S devStatus = "Not connected.", recStatus, trigStatus, fileStatus; int devKind = 0, recKind = 0, fileKind = 0;
  // recording
  std::unique_ptr<Store> store; bool rec = false;
  struct Acc { int k = 1, i = 0; double sum = 0; int cnt = 0; uint8_t bits = 0; } acc;
  struct TrigCfg { S src; double level; int bit; long long post, pre; };
  bool trigOn = false, trigArmed = false, trigDone = false; TrigCfg tc; long long trigAt = -1, trigEnd = 0, hold = 0; double prevV = NAN; int prevB = -1;
  Chart chart;
  double lastStatusT = 0;
  bool busyFile = false;
  std::vector<float> tmpC; std::vector<uint8_t> tmpB;
  S shotOpen;

  // ================================================================ settings
  void init() override {
    bgLight = app::store::get("bg", "dark") == "light"; mode = app::store::get("mode", "source"); volt = app::store::getNum("volt", 3.3);
    rate = (int)app::store::getNum("rate", 100000); limit = (int)app::store::getNum("limit", 60); win = app::store::getNum("win", 5);
    logScale = app::store::flag("log", false); mask = (int)app::store::getNum("mask", 0x0F);
    bat = app::store::get("bat", "220"); trig = app::store::get("trig", "off"); src = app::store::get("src", "up"); level = app::store::get("level", "1m");
    tw = app::store::get("tw", "10"); pre = app::store::get("pre", "20"); bit = (int)app::store::getNum("bit", 0);
    chart.win = win; chart.log = logScale; chart.mask = mask; chart.light = bgLight;
    refreshPorts();
  }
  void saveS() {
    app::store::set("bg", bgLight ? "light" : "dark"); app::store::set("mode", mode); app::store::setNum("volt", volt);
    app::store::setNum("rate", rate); app::store::setNum("limit", limit); app::store::setNum("win", win); app::store::setFlag("log", logScale);
    app::store::setNum("mask", mask); app::store::set("bat", bat); app::store::set("trig", trig); app::store::set("src", src); app::store::set("level", level);
    app::store::set("tw", tw); app::store::set("pre", pre); app::store::setNum("bit", bit);
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--sim") { attach(true); return true; }
    if (a == "--record") { autoRec = atof(v.c_str()); return true; }
    if (a == "--bg") { bgLight = v == "light"; chart.light = bgLight; return true; }
    if (a == "--log") { logScale = v != "0"; chart.log = logScale; return true; }
    if (a == "--open") { openFile(v); return true; }
    if (a == "--select") { double x, y; if (sscanf(v.c_str(), "%lf,%lf", &x, &y) == 2 && store) { chart.hasSel = true; chart.sel[0] = x * store->rate; chart.sel[1] = y * store->rate; } return true; }
    if (a == "--view") { double x, y; if (sscanf(v.c_str(), "%lf,%lf", &x, &y) == 2) { viewArg[0] = x; viewArg[1] = y; } return true; }
    if (a == "--save") { savePath = v; return true; }
    return false;
  }
  double autoRec = 0, recEndAt = 0; double viewArg[2] = { -1, -1 }; S savePath;
  void shutdown() override { if (dev) { if (dev->dut) dev->setDut(false); dev->close(); } }

  // ================================================================ device
  void refreshPorts() {
    S old = portIdx >= 0 && portIdx < (int)ports.size() ? ports[portIdx].path : app::store::get("port");
    ports = serial::list(); portsT = app::now(); portIdx = -1;
    for (size_t i = 0; i < ports.size(); i++) if (ports[i].path == old) portIdx = (int)i;
    if (portIdx < 0) for (size_t i = 0; i < ports.size(); i++) if (ports[i].vid == VID && ports[i].pid == PID) { portIdx = (int)i; break; }
    if (portIdx < 0 && !ports.empty()) portIdx = 0;
  }
  void attach(bool sim) {
    if (dev || connecting) return;
    S path;
    if (!sim) {
      if (portIdx < 0 || portIdx >= (int)ports.size()) { devStatus = "No serial port found. Plug in the PPK2 (connector DATA/POWER) and choose its port."; devKind = 2; return; }
      path = ports[portIdx].path; app::store::set("port", path);
    }
    devStatus = "Connecting \xE2\x80\xA6"; devKind = 0; connecting = true;
    S m = mode; int mv = (int)std::lround(volt * 1000);
    std::thread([this, sim, path, m, mv]() {
      auto d = std::make_unique<PPK2>(); S err;
      std::unique_ptr<Wire> w;
      if (sim) w = std::make_unique<SimWire>();
      else { auto s = std::make_unique<SerialWire>(); if (s->open(path, err)) w = std::move(s); }
      bool ok = w && d->open(std::move(w), err);
      auto shared = std::make_shared<std::unique_ptr<PPK2>>(std::move(d));
      app::runOnMain([this, shared, ok, err, sim]() {
        connecting = false;
        if (!ok) { devStatus = err.empty() ? "The PPK2 cannot be opened." : err; devKind = 2; return; }
        dev = std::move(*shared);
        double mmode; auto it = dev->meta.find("mode");
        if (it != dev->meta.end()) { mmode = atof(it->second.c_str()); if (mmode == 1 || mmode == 2) mode = dev->mode; }
        dev->setMode(mode); dev->setVoltage((int)std::lround(volt * 1000));
        double hw = 0, cal = 0; auto h = dev->meta.find("hw"); if (h != dev->meta.end()) hw = atof(h->second.c_str());
        auto c = dev->meta.find("calibrated"); if (c != dev->meta.end()) cal = atof(c->second.c_str());
        devStatus = S(sim ? "Simulator" : "PPK2") + " connected" + (hw ? ", hardware " + num::str(hw) : "") + (cal == 1 ? ", calibrated" : sim ? "" : ", not calibrated") + ".";
        devKind = 3;
        if (autoRec > 0) { dev->setDut(true); startRec(); recEndAt = app::now() + autoRec; }
      });
    }).detach();
  }
  void detach() {
    stopRec("");
    if (dev) { if (dev->dut) dev->setDut(false); dev->close(); dev.reset(); }
    devStatus = "Disconnected."; devKind = 0;
  }
  void setMode(const S& m) {
    if (dev && dev->dut && m != mode) { devStatus = "Switch the power output off before changing the mode."; devKind = 2; return; }
    mode = m; saveS();
    if (dev) { dev->setMode(m); dev->setVoltage((int)std::lround(volt * 1000)); }
  }

  // ================================================================ recording
  void startRec() {
    if (!dev || rec) return;
    double n = (double)rate * limit;
    if (n * 5.3 > 8e9) { recStatus = "Too long for this number of samples per second."; recKind = 2; return; }
    store = std::make_unique<Store>(rate, (long long)n);
    store->vdd = volt; store->mode = mode; store->date = isoNow();
    acc = Acc(); acc.k = (int)std::lround((double)RATE / rate);
    trigAt = -1; hold = 0; chart.marks.clear(); chart.hasSel = false;
    armTrigger();
    chart.store = store.get(); chart.follow = true; chart.cache.key.clear();
    rec = true; recStatus = "Recording \xE2\x80\xA6"; recKind = 0;
    dev->start();
  }
  void stopRec(const S& why) {
    if (!rec) return;
    rec = false;
    if (dev && !dev->gone) dev->stop();
    if (dev) { std::vector<float> c; std::vector<uint8_t> b; long l; dev->take(c, b, l); }
    showRecStatus(why);
    if (!trigDone) chart.follow = false;
  }
  void showRecStatus(const S& why) {
    if (!store) return;
    recStatus = (why.empty() ? "" : why + " ") + secs(store->duration()) + ", " + grouped(store->n) + " samples" + (store->lost ? ", " + grouped(store->lost) + " lost (USB too slow?)" : "") + ".";
    recKind = !why.empty() && (why.find("disconnected") != S::npos || why.find("limit") != S::npos) ? 2 : 0;
  }
  void tick() override {
    if (dev && dev->gone) {
      bool was = rec;
      stopRec("The PPK2 was disconnected.");
      dev->close(); dev.reset();
      devStatus = "The PPK2 was disconnected."; devKind = 2;
      (void)was;
      return;
    }
    if (!rec || !dev) return;
    long lost; dev->take(tmpC, tmpB, lost);
    bool full = false;
    for (size_t i = 0; i < tmpC.size() && !full; i++) {
      float v = tmpC[i];
      if (acc.k == 1) { if (!store->push(v, tmpB[i])) { full = true; break; } check(store->n - 1); continue; }
      if (v == v) { acc.sum += v; acc.cnt++; }
      acc.bits = tmpB[i];
      if (++acc.i == acc.k) {
        if (!store->push(acc.cnt ? (float)(acc.sum / acc.cnt) : NAN, acc.bits)) { full = true; break; }
        check(store->n - 1);
        acc.i = 0; acc.sum = 0; acc.cnt = 0;
      }
    }
    if (trigAt >= 0 && store->n > trigEnd) finishTrigger();
    if (full) stopRec("Recording limit reached:");
    if (recEndAt > 0 && app::now() >= recEndAt) { recEndAt = 0; stopRec("Stopped."); }
  }
  // ================================================================ trigger
  void armTrigger() {
    trigDone = false; trigAt = -1;
    if (trig == "off") { trigOn = false; trigStatus.clear(); return; }
    trigOn = true;
    tc.src = src; tc.level = parseNum(level); tc.bit = 1 << bit;
    double tws = parseNum(tw); double w = std::max(1e-4, (std::isfinite(tws) && tws ? tws / 1000 : 0.01)) * rate;
    double pr = parseNum(pre); pr = std::max(0.0, std::min(90.0, std::isfinite(pr) ? pr : 0)) / 100;
    tc.pre = std::lround(w * pr); tc.post = std::max(1L, (long)std::lround(w - tc.pre));
    prevV = NAN; prevB = -1;
    trigStatus = "Waiting for the trigger \xE2\x80\xA6";
  }
  void check(long long i) {
    if (!trigOn) return;
    float v = store->at(i); int b = store->bitsAt(i); bool hit = false;
    if (trigAt < 0 && i >= hold && i >= tc.pre) {
      if (tc.src == "up") hit = prevV == prevV && prevV < tc.level && v >= tc.level;
      else if (tc.src == "down") hit = prevV == prevV && prevV > tc.level && v <= tc.level;
      else if (tc.src == "rise") hit = prevB >= 0 && !(prevB & tc.bit) && (b & tc.bit);
      else hit = prevB >= 0 && (prevB & tc.bit) && !(b & tc.bit);
      if (hit) { trigAt = i; trigEnd = i + tc.post; chart.marks.push_back(i); }
    }
    if (v == v) prevV = v;
    prevB = b;
  }
  void finishTrigger() {
    long long at = trigAt; trigAt = -1; hold = trigEnd;
    chart.follow = false;
    chart.show((double)(at - tc.pre), (double)trigEnd);
    chart.hasSel = true; chart.sel[0] = (double)std::max(0LL, at - tc.pre); chart.sel[1] = (double)std::min(store->n, trigEnd);
    trigDone = true;
    trigStatus = "Triggered at " + secs(at / store->rate) + (trig == "repeat" ? " (" + std::to_string(chart.marks.size()) + " so far); waiting for the next \xE2\x80\xA6" : ".");
    if (trig == "single") { trigOn = false; stopRec("Triggered:"); }
  }

  // ================================================================ files
  static S isoNow() { time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&t)); return b; }
  S stamp() const {
    S d = store && !store->date.empty() ? store->date : isoNow();
    struct tm tm = {}; int y, mo, dd, h, mi, s = 0;
    if (sscanf(d.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &dd, &h, &mi, &s) >= 5) {
      tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = dd; tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = s;
#ifdef _WIN32
      time_t t = _mkgmtime(&tm);
#else
      time_t t = timegm(&tm);
#endif
      char b[32]; strftime(b, sizeof b, "%Y%m%d_%H%M%S", localtime(&t)); return b;
    }
    return "recording";
  }
  void saveRecording() {
    if (!store || !store->n || rec) return;
    app::saveFile({ { "Power Profiler recording", "pprec" } }, "power_" + stamp() + ".pprec", [this](S path) { if (!path.empty()) writeRecording(path); }, "rec");
  }
  void writeRecording(S path) {
    if (app::extLower(path) != "pprec" && app::extLower(path) != "gz") path += ".pprec";
    S head = "{\"rate\":" + num::str(store->rate) + ",\"n\":" + std::to_string(store->n) + ",\"vdd\":" + num::str(store->vdd) + ",\"mode\":\"" + store->mode + "\",\"date\":\"" + store->date + "\",\"marks\":[";
    for (size_t i = 0; i < chart.marks.size(); i++) head += (i ? "," : "") + std::to_string(chart.marks[i]);
    head += "]}";
    S magic = "PPREC1\n" + head + "\n";
    // copy the data, compress in a worker thread
    auto raw = std::make_shared<std::vector<uint8_t>>(magic.begin(), magic.end());
    long long n = store->n;
    raw->reserve(raw->size() + n * 5);
    for (long long c = 0; c * Store::CH < n; c++) { long long len = std::min<long long>(Store::CH, n - c * Store::CH); const uint8_t* p = (const uint8_t*)store->cur[c].data(); raw->insert(raw->end(), p, p + len * 4); }
    for (long long c = 0; c * Store::CH < n; c++) { long long len = std::min<long long>(Store::CH, n - c * Store::CH); raw->insert(raw->end(), store->bits[c].begin(), store->bits[c].begin() + len); }
    busyFile = true; fileStatus = "Saving \xE2\x80\xA6"; fileKind = 0;
    std::thread([this, raw, path]() {
      std::vector<uint8_t> gz = gzip(*raw);
      bool ok = app::writeFile(path, gz.data(), gz.size());
      size_t sz = gz.size();
      app::runOnMain([this, ok, sz, path]() { busyFile = false; fileStatus = ok ? "Saved " + app::baseName(path) + ", " + bytesS((double)sz) + "." : "The file could not be written."; fileKind = ok ? 3 : 2; });
    }).detach();
  }
  static std::vector<uint8_t> gzip(const std::vector<uint8_t>& in) {
    std::vector<uint8_t> out = { 0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 255 };
    size_t clen = 0;
    void* c = tdefl_compress_mem_to_heap(in.data(), in.size(), &clen, TDEFL_DEFAULT_MAX_PROBES);
    if (c) { out.insert(out.end(), (uint8_t*)c, (uint8_t*)c + clen); mz_free(c); }
    uint32_t crc = (uint32_t)mz_crc32(MZ_CRC32_INIT, in.data(), in.size()), sz = (uint32_t)in.size();
    for (int i = 0; i < 4; i++) out.push_back((uint8_t)(crc >> (8 * i)));
    for (int i = 0; i < 4; i++) out.push_back((uint8_t)(sz >> (8 * i)));
    return out;
  }
  static bool gunzip(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    if (in.size() < 18 || in[0] != 0x1f || in[1] != 0x8b || in[2] != 8) return false;
    size_t p = 10; uint8_t fl = in[3];
    if (fl & 4) { if (p + 2 > in.size()) return false; p += 2 + (in[p] | in[p + 1] << 8); }
    if (fl & 8) { while (p < in.size() && in[p]) p++; p++; }
    if (fl & 16) { while (p < in.size() && in[p]) p++; p++; }
    if (fl & 2) p += 2;
    if (p >= in.size()) return false;
    size_t olen = 0;
    void* d = tinfl_decompress_mem_to_heap(in.data() + p, in.size() - p - 8, &olen, 0);
    if (!d) return false;
    out.assign((uint8_t*)d, (uint8_t*)d + olen); mz_free(d);
    return true;
  }
  void openDialog() {
    if (rec) return;
    app::openFile({ { "Power Profiler recordings", "pprec;gz" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) openFile(p[0]); }, false, "rec");
  }
  void openFile(const S& path) {
    std::vector<uint8_t> gz, buf;
    S name = app::baseName(path);
    auto fail = [&](const S& why) { fileStatus = "Cannot open " + name + ": " + why + "."; fileKind = 2; };
    if (!app::readFile(path, gz)) { fail("the file cannot be read"); return; }
    if (!gunzip(gz, buf)) { fail("not a recording of this program"); return; }
    S magic = "PPREC1\n";
    if (buf.size() < magic.size() || memcmp(buf.data(), magic.data(), magic.size())) { fail("not a recording of this program"); return; }
    size_t nl = magic.size(); while (nl < buf.size() && buf[nl] != '\n') nl++;
    bool ok; json::Value h = json::parse(S(buf.begin() + magic.size(), buf.begin() + nl), &ok);
    if (!ok) { fail("the header cannot be read"); return; }
    long long n = (long long)h["n"].n; double r = h["rate"].n; size_t off = nl + 1;
    if (n <= 0 || r <= 0 || off + (size_t)n * 5 > buf.size()) { fail("the file is incomplete"); return; }
    auto s = std::make_unique<Store>(r, n);
    const uint8_t* cp = buf.data() + off; const uint8_t* bp = cp + n * 4;
    for (long long i = 0; i < n; i++) { float v; memcpy(&v, cp + i * 4, 4); s->push(v, bp[i]); }
    s->vdd = h["vdd"].n; s->mode = h["mode"].str("source"); s->date = h["date"].str();
    store = std::move(s);
    chart.store = store.get(); chart.hasSel = false; chart.marks.clear(); chart.cache.key.clear();
    for (auto& m : h["marks"].a) chart.marks.push_back((long long)m.n);
    chart.fit(); fitPending = true;
    fileStatus = "Opened " + name + ": " + secs(store->duration()) + " at " + grouped((long long)store->rate) + " samples per second, " + (store->mode == "ampere" ? "ampere meter" : "source meter") + " " + num::fixed(store->vdd, 2) + " V.";
    fileKind = 3; recStatus.clear();
  }
  bool fitPending = false;
  void exportCsv() {
    if (!store || !store->n) return;
    double ra, rb; if (chart.hasSel) { ra = chart.sel[0]; rb = chart.sel[1]; } else { auto v = chart.visible(); ra = v.first; rb = v.second; }
    long long a = std::max(0LL, (long long)std::floor(ra)), b = std::min(store->n, (long long)std::ceil(rb));
    if (b - a > 5000000) { fileStatus = "That is " + grouped(b - a) + " lines; select a shorter stretch (up to 5 million)."; fileKind = 2; return; }
    bool selPart = chart.hasSel;
    app::saveFile({ { "CSV file", "csv" } }, "power_" + stamp() + ".csv", [this, a, b, selPart](S path) {
      if (path.empty()) return;
      if (app::extLower(path) != "csv") path += ".csv";
      S o = "Time (s),Current (uA),D0,D1,D2,D3,D4,D5,D6,D7\r\n"; int dec = store->rate >= 100000 ? 5 : store->rate >= 1000 ? 3 : 2;
      o.reserve((size_t)(b - a) * 40);
      char line[128];
      for (long long i = a; i < b; i++) {
        float v = store->at(i); int bt = store->bitsAt(i);
        int k = snprintf(line, sizeof line, "%.*f,", dec, i / store->rate); o.append(line, k);
        if (v == v) { k = snprintf(line, sizeof line, "%.4f", v * 1e6); o.append(line, k); }
        k = snprintf(line, sizeof line, ",%d,%d,%d,%d,%d,%d,%d,%d\r\n", bt & 1, bt >> 1 & 1, bt >> 2 & 1, bt >> 3 & 1, bt >> 4 & 1, bt >> 5 & 1, bt >> 6 & 1, bt >> 7 & 1); o.append(line, k);
      }
      bool ok = app::writeText(path, o);
      fileStatus = ok ? "Exported " + grouped(b - a) + " samples (" + (selPart ? "selection" : "visible part") + ")." : "The file could not be written."; fileKind = ok ? 3 : 2;
    }, "csv");
  }

  // ================================================================ UI
  void menuFile() override {
    if (ImGui::MenuItem("Open recording\xE2\x80\xA6", "Ctrl+O", false, !rec)) openDialog();
    if (ImGui::MenuItem("Save recording\xE2\x80\xA6", "Ctrl+S", false, !rec && store && store->n && !busyFile)) saveRecording();
    if (ImGui::MenuItem("Export CSV\xE2\x80\xA6", nullptr, false, store && store->n)) exportCsv();
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Device")) {
      if (ImGui::MenuItem("Connect PPK2", nullptr, false, !dev && !connecting)) attach(false);
      if (ImGui::MenuItem("Simulator", nullptr, false, !dev && !connecting)) attach(true);
      if (ImGui::MenuItem("Disconnect", nullptr, false, dev != nullptr)) detach();
      ImGui::Separator();
      if (ImGui::MenuItem(dev && dev->dut ? "Power output off" : "Power output on", nullptr, false, dev != nullptr)) dev->setDut(!dev->dut);
      if (ImGui::MenuItem(rec ? "Stop recording" : "Start recording", "F5", false, dev != nullptr)) { if (rec) stopRec("Stopped."); else startRec(); }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Chart")) {
      if (ImGui::MenuItem("Live", nullptr, chart.follow)) chart.follow = true;
      if (ImGui::MenuItem("Zoom in", "+", false, store != nullptr)) chart.zoomAt(0.6);
      if (ImGui::MenuItem("Zoom out", "\xE2\x88\x92", false, store != nullptr)) chart.zoomAt(1 / 0.6);
      if (ImGui::MenuItem("Show everything", "F", false, store != nullptr)) chart.fit();
      if (ImGui::MenuItem("Zoom to the selection", nullptr, false, chart.hasSel)) chart.show(chart.sel[0], chart.sel[1]);
      ImGui::Separator();
      if (ImGui::MenuItem("Log scale", nullptr, logScale)) { logScale = chart.log = !logScale; chart.cache.key.clear(); saveS(); }
      if (ImGui::MenuItem("White background", nullptr, bgLight)) { bgLight = chart.light = !bgLight; saveS(); }
      ImGui::EndMenu();
    }
  }
  static S esc(const S& s) { S o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }
  void statusLine(const S& s, int kind) {
    if (s.empty()) return;
    const char* tag = kind == 2 ? "bad" : kind == 3 ? "ok" : kind == 1 ? "warn" : "soft";
    ui::rich(S("<") + tag + ">" + esc(s) + "</" + tag + ">", 0, 13);
  }
  void sidebar() {
    ui::beginSidebar(330);
    ui::section("Device", true);
    if (!dev) {
      if (app::now() - portsT > 2 && !connecting) refreshPorts();
      std::vector<S> names; for (auto& p : ports) names.push_back(p.label());
      if (names.empty()) names.push_back("No serial port found");
      int idx = std::max(0, portIdx);
      ImGui::BeginDisabled(ports.empty() || connecting);
      if (ui::combo("Serial port", idx, names, -1)) portIdx = idx;
      ImGui::EndDisabled();
      float bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
      ImGui::BeginDisabled(connecting || ports.empty());
      if (ui::button("Connect PPK2", true, bw)) attach(false);
      ImGui::EndDisabled();
      ImGui::SameLine(0, ui::s(8));
      ImGui::BeginDisabled(connecting);
      if (ui::button("Simulator", false, bw)) attach(true);
      ImGui::EndDisabled();
      ui::tooltip("A simulated sensor node: sleeps at a few \xC2\xB5" "A, wakes up twice a second, sends radio packets and blinks an LED");
    } else if (ui::button("Disconnect", false, -1)) detach();
    statusLine(devStatus, devKind);
    ImGui::BeginDisabled(!dev);
    ui::subheading("Mode");
    int mi = mode == "source" ? 0 : 1;
    if (ui::segmented("mode", mi, { "Source meter", "Ampere meter" }, ImGui::GetContentRegionAvail().x)) setMode(mi == 0 ? "source" : "ampere");
    ui::note(mode == "source" ? "The PPK2 supplies the device at VOUT." : "The PPK2 measures in the supply line: supply to VIN, device to VOUT.");
    ui::subheading(mode == "source" ? "Supply voltage" : "Voltage of the supply (for the calibration and the energy)");
    {
      float aw = ImGui::GetContentRegionAvail().x, fw = ui::s(96);
      float v = (float)volt;
      ImGui::SetNextItemWidth(aw - fw - ui::s(8));
      if (ImGui::SliderFloat("##voltr", &v, 0.8f, 5.0f, "")) { volt = std::round(std::round(v / 0.05f) * 0.05f * 1000) / 1000; voltChanged(); }
      ImGui::SameLine(0, ui::s(8));
      double d = volt;
      if (ui::number("##volt", d, 0.8, 5, 3.3, "V", fw)) { volt = std::round(d * 1000) / 1000; voltChanged(); }
    }
    bool on = dev && dev->dut;
    if (on) { ImGui::PushStyleColor(ImGuiCol_Button, app::col4(app::theme().ok)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, app::col4(ui::mix(app::theme().ok, IM_COL32_WHITE, 0.12f))); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1)); }
    if (ImGui::Button(on ? "Power output on" : "Power output off", ImVec2(-1, ui::s(32)))) dev->setDut(!dev->dut);
    if (on) ImGui::PopStyleColor(3);
    ImGui::EndDisabled();

    ui::section("Recording");
    ImGui::BeginDisabled(rec);
    ui::beginFields(ui::s(130));
    const int rates[] = { 100000, 10000, 1000, 100, 10 }; const int limits[] = { 10, 60, 600, 3600, 36000, 360000 };
    int ri = 0, li = 1; for (int i = 0; i < 5; i++) if (rates[i] == rate) ri = i; for (int i = 0; i < 6; i++) if (limits[i] == limit) li = i;
    ui::nextField();
    if (ui::combo("Samples per second", ri, { "100 000", "10 000", "1 000", "100", "10" })) { rate = rates[ri]; saveS(); }
    ui::nextField();
    if (ui::combo("Stop after", li, { "10 s", "1 min", "10 min", "1 hour", "10 hours", "100 hours" })) { limit = limits[li]; saveS(); }
    ui::endFields();
    ImGui::EndDisabled();
    double n = (double)rate * limit, b = n * 5.3;
    S mem = "Up to " + grouped((long long)n) + " samples, " + bytesS(b) + " of memory.";
    if (b > 8e9) ui::rich("<bad>" + mem + " That is too much: choose fewer samples per second.</bad>", 0, 13); else ui::note(mem);
    ImGui::BeginDisabled(!dev);
    if (rec) {
      ImGui::PushStyleColor(ImGuiCol_Button, app::col4(app::theme().bad)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, app::col4(ui::mix(app::theme().bad, IM_COL32_WHITE, 0.12f))); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
      if (ImGui::Button("Stop recording", ImVec2(-1, ui::s(32)))) stopRec("Stopped.");
      ImGui::PopStyleColor(3);
    } else if (ui::button("Start recording", true, -1)) startRec();
    ImGui::EndDisabled();
    if (rec && app::now() - lastStatusT > 0.4) { lastStatusT = app::now(); showRecStatus(""); }
    statusLine(recStatus, recKind);

    ui::section("Trigger");
    ui::beginFields(ui::s(130));
    const char* tv[] = { "off", "single", "repeat" }; const char* sv[] = { "up", "down", "rise", "fall" };
    int t = 0, s = 0; for (int i = 0; i < 3; i++) if (trig == tv[i]) t = i; for (int i = 0; i < 4; i++) if (src == sv[i]) s = i;
    ui::nextField();
    if (ui::combo("Trigger", t, { "Off", "Single", "Repeated" })) { trig = tv[t]; saveS(); if (rec) armTrigger(); }
    ImGui::BeginDisabled(trig == "off");
    ui::nextField();
    if (ui::combo("When", s, { "Current above", "Current below", "Input rises", "Input falls" })) { src = sv[s]; saveS(); if (rec) armTrigger(); }
    bool logic = src == "rise" || src == "fall";
    ui::nextField();
    if (!logic) { if (ui::field("Level", level, "A", 0, !std::isfinite(parseNum(level)))) { saveS(); if (rec) armTrigger(); } }
    else if (ui::combo("Input", bit, { "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7" })) { saveS(); if (rec) armTrigger(); }
    ui::nextField();
    if (ui::field("Window", tw, "ms")) { saveS(); if (rec) armTrigger(); }
    ui::nextField();
    if (ui::field("Before the trigger", pre, "%")) { saveS(); if (rec) armTrigger(); }
    ImGui::EndDisabled();
    ui::endFields();
    ui::note("Single stops the recording after the window; repeated shows each new window.");
    statusLine(trigStatus, 0);

    ui::section("Files");
    float bw3 = (ImGui::GetContentRegionAvail().x - 2 * ui::s(6)) / 3;
    ImGui::BeginDisabled(rec || !store || !store->n || busyFile);
    if (ui::button("Save\xE2\x80\xA6", false, bw3)) saveRecording();
    ImGui::EndDisabled(); ui::tooltip("Save the recording (.pprec, compressed)");
    ImGui::SameLine(0, ui::s(6));
    ImGui::BeginDisabled(rec);
    if (ui::button("Open\xE2\x80\xA6", false, bw3)) openDialog();
    ImGui::EndDisabled(); ui::tooltip("Open a recording of this program or of the browser version");
    ImGui::SameLine(0, ui::s(6));
    ImGui::BeginDisabled(!store || !store->n);
    if (ui::button("CSV\xE2\x80\xA6", false, bw3)) exportCsv();
    ImGui::EndDisabled(); ui::tooltip("Export the selection, or the visible part when nothing is selected, as CSV");
    ui::note("CSV: the selection, or the visible part when nothing is selected.");
    if (busyFile) { ui::spinner(ui::s(7)); ImGui::SameLine(); }
    statusLine(fileStatus, fileKind);
    ui::endSidebar();
  }
  void voltChanged() { saveS(); if (dev) dev->setVoltage((int)std::lround(volt * 1000)); }
  void toolbar() {
    ui::beginToolbar();
    bool live = chart.follow;
    if (ui::button("Live", live, ui::s(52))) chart.follow = true;
    ui::tooltip("Follow the newest samples");
    ImGui::SameLine(0, ui::s(4));
    const double wins[] = { 1, 5, 10, 30, 60 }; int wi = 1; for (int i = 0; i < 5; i++) if (wins[i] == win) wi = i;
    if (ui::combo("##win", wi, { "1 s", "5 s", "10 s", "30 s", "60 s" }, ui::s(70))) { win = chart.win = wins[wi]; chart.follow = true; saveS(); }
    ui::tooltip("Width of the live view");
    ImGui::SameLine(0, ui::s(10));
    if (ui::button("\xE2\x88\x92", false, ui::s(28))) chart.zoomAt(2);
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("+", false, ui::s(28))) chart.zoomAt(0.5);
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("All", false, ui::s(40))) chart.fit();
    ui::tooltip("Show the whole recording (F)");
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(!chart.hasSel);
    if (ui::button("Selection", false, ui::s(80))) chart.show(chart.sel[0], chart.sel[1]);
    ImGui::EndDisabled();
    ui::tooltip("Zoom to the selection (double click)");
    ImGui::SameLine(0, ui::s(10));
    if (ImGui::Checkbox("Log", &logScale)) { chart.log = logScale; chart.cache.key.clear(); saveS(); }
    ImGui::SameLine(0, ui::s(10));
    int bg = bgLight ? 1 : 0;
    if (ui::segmented("bg", bg, { "Black", "White" }, ui::s(116))) { bgLight = chart.light = bg == 1; saveS(); }
    ui::tooltip("Background of the chart (white for printing and screenshots)");
    ImGui::SameLine(0, ui::s(10));
    int dm = chart.moveMode ? 1 : 0;
    if (ui::segmented("drag", dm, { "Select", "Move" }, ui::s(116))) chart.moveMode = dm == 1;
    ui::tooltip("What dragging does");
    ImGui::SameLine(0, ui::s(10));
    // the logic inputs shown
    for (int b = 0; b < 8; b++) {
      bool onb = mask & (1 << b);
      ImGui::PushID(b);
      if (onb) { ImGui::PushStyleColor(ImGuiCol_Button, app::col4(C(BITC[b]))); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, app::col4(ui::mix(C(BITC[b]), IM_COL32_WHITE, 0.15f))); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1)); }
      S l = "D" + std::to_string(b);
      if (ImGui::Button(l.c_str(), ImVec2(ui::s(30), 0))) { mask ^= 1 << b; chart.mask = mask; saveS(); }
      if (onb) ImGui::PopStyleColor(3);
      ui::tooltip(("Show logic input D" + std::to_string(b)).c_str());
      ImGui::PopID();
      if (b < 7) ImGui::SameLine(0, ui::s(2));
    }
    ui::endToolbar();
  }
  struct Sum { double dur, avg, mn, mx, q, e; };
  bool summary(double a, double b, Sum& s) const {
    if (!store || !(b > a)) return false;
    auto o = store->range((long long)std::floor(a), (long long)std::ceil(b));
    if (!o.cnt) return false;
    double dur = (b - a) / store->rate, avg = o.sum / o.cnt, v = store->vdd ? store->vdd : volt;
    s = { dur, avg, o.min, o.max, avg * dur, avg * dur * v };
    return true;
  }
  void statsPanel(float h) {
    const auto& th = app::theme();
    ImVec2 p0 = ImGui::GetCursorScreenPos(); float W = ImGui::GetContentRegionAvail().x, pad = ui::s(16);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, p0.y + ui::s(6)));
    auto vis = chart.visible(); Sum a, b; bool ha = summary(vis.first, vis.second, a), hb = chart.hasSel && summary(chart.sel[0], chart.sel[1], b);
    float tw = std::min(W * 0.58f, ui::s(560));
    if (ImGui::BeginTable("stats", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg, ImVec2(tw, 0))) {
      ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, ui::s(90));
      ImGui::TableSetupColumn("Visible"); ImGui::TableSetupColumn("Selection");
      ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TableNextColumn(); ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted("Visible"); ImGui::TableNextColumn();
      ImGui::PushStyleColor(ImGuiCol_Text, app::col4(chartTheme(true).SELB)); ImGui::TextUnformatted("Selection"); ImGui::PopStyleColor(); ImGui::PopFont();
      auto row = [&](const char* name, std::function<S(const Sum&)> f) {
        ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", name);
        ImGui::TableNextColumn(); ImGui::PushFont(app::fontMono, 13); ImGui::TextUnformatted(ha ? f(a).c_str() : "\xE2\x80\x93");
        ImGui::TableNextColumn(); ImGui::TextUnformatted(hb ? f(b).c_str() : "\xE2\x80\x93"); ImGui::PopFont();
      };
      row("Duration", [](const Sum& x) { return secs(x.dur); });
      row("Average", [](const Sum& x) { return amps(x.avg, 3); });
      row("Minimum", [](const Sum& x) { return amps(x.mn, 2); });
      row("Maximum", [](const Sum& x) { return amps(x.mx, 2); });
      row("Charge", [](const Sum& x) { return charge(x.q) + " \xC2\xB7 " + mah(x.q); });
      row("Energy", [](const Sum& x) { return energy(x.e); });
      ImGui::EndTable();
    }
    // battery life
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad + tw + ui::s(24), p0.y + ui::s(6)));
    ImGui::BeginGroup();
    float bw = W - 2 * pad - tw - ui::s(24);
    ImGui::PushItemWidth(std::min(bw, ui::s(200)));
    double cap = parseNum(bat);
    if (ui::field("Battery capacity", bat, "mAh", std::min(bw, ui::s(200)), !(cap > 0))) saveS();
    ImGui::PopItemWidth();
    const Sum* x = hb ? &b : ha ? &a : nullptr;
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + bw);
    if (x && cap > 0 && x->avg > 0) {
      double hrs = cap / 1000 / x->avg;
      S t = hrs < 48 ? num::fixed(hrs, 1) + " hours" : hrs < 24 * 90 ? num::fixed(hrs / 24, 1) + " days" : num::fixed(hrs / 24 / 365, 2) + " years";
      ui::rich("With the average of the " + S(hb ? "selection" : "visible part") + " (" + amps(x->avg, 2) + ") the battery lasts about<br><big><b>" + t + "</b></big>" +
               (hrs > 24 * 365 ? "<br><soft>(the self-discharge of the battery will come first)</soft>" : ""), bw);
    } else ui::note("Select a stretch that repeats, for example one wake-up cycle, to see how long a battery lasts.");
    ImGui::PopTextWrapPos();
    ImGui::EndGroup();
    (void)h; (void)th;
  }
  void chartArea(float h) {
    ImGuiIO& io = ImGui::GetIO();
    float pad = ui::s(12), overH = ui::s(40), gap = ui::s(6);
    ImVec2 o = ImGui::GetCursorScreenPos(); float W = ImGui::GetContentRegionAvail().x - 2 * pad;
    ImVec2 co(o.x + pad, o.y + pad); float chH = h - overH - gap - pad;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImGui::SetCursorScreenPos(co);
    ImGui::InvisibleButton("##chart", ImVec2(W, chH), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonMiddle);
    bool hov = ImGui::IsItemHovered(), active = ImGui::IsItemActive();
    if (fitPending) { chart.W = W; chart.fit(); fitPending = false; }
    if (viewArg[0] >= 0 && store) { chart.W = W; chart.show(viewArg[0] * store->rate, viewArg[1] * store->rate); viewArg[0] = -1; }
    // input
    float mx = io.MousePos.x - co.x, my = io.MousePos.y - co.y;
    if (store && store->n) {
      if (hov && io.MouseWheel != 0) { if (io.KeyShift) chart.pan(-io.MouseWheel * 80); else chart.zoomAt(std::pow(1.2, -io.MouseWheel), mx); }
      if (hov && io.MouseWheelH != 0) chart.pan(-io.MouseWheelH * 80);
      if (ImGui::IsItemActivated()) {
        chart.dragging = true; chart.dragX = mx; chart.dragS = chart.sampleAt(mx); chart.dragMoved = false; chart.dragStart = chart.start;
        chart.dragMove = chart.moveMode || ImGui::IsMouseDown(ImGuiMouseButton_Middle) || io.KeyAlt;
      }
      if (active && chart.dragging) {
        if (std::fabs(mx - chart.dragX) > 3) chart.dragMoved = true;
        if (chart.dragMoved) {
          if (chart.dragMove) { chart.follow = false; chart.start = chart.dragStart - (mx - chart.dragX) * chart.spp; chart.clamp(); }
          else {
            double s = std::max(0.0, std::min((double)store->n, chart.sampleAt(mx))), a0 = std::max(0.0, std::min((double)store->n, chart.dragS));
            chart.hasSel = true; chart.sel[0] = std::min(a0, s); chart.sel[1] = std::max(a0, s);
          }
        }
      }
      if (ImGui::IsItemDeactivated()) { if (!chart.dragMoved && !chart.dragMove && chart.hasSel) chart.hasSel = false; chart.dragging = false; }
      if (hov && ImGui::IsMouseDoubleClicked(0)) { if (chart.hasSel) chart.show(chart.sel[0], chart.sel[1]); else chart.zoomAt(0.4, mx); }
    }
    chart.hover = hov && mx >= chart.LW && my < chH - chart.RULER && store ? chart.sampleAt(mx) : -1;
    chart.draw(dl, co.x, co.y, W, chH, "Connect the PPK2 or start the simulator, then start recording");
    // overview
    float oy = co.y + chH + gap;
    ImGui::SetCursorScreenPos(ImVec2(co.x, oy));
    ImGui::InvisibleButton("##over", ImVec2(W, overH));
    if (ImGui::IsItemActive() && store && store->n) {
      float f = (io.MousePos.x - co.x - chart.LW) / chart.plotW(); double vis = chart.plotW() * chart.spp;
      chart.follow = false; chart.start = f * store->n - vis / 2; chart.clamp();
    }
    chart.drawOver(dl, co.x, oy, W, overH);
    ImGui::SetCursorScreenPos(ImVec2(o.x, oy + overH + ui::s(4)));
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) saveRecording();
    if (!io.WantTextInput && !io.KeyCtrl) {
      if (ImGui::IsKeyPressed(ImGuiKey_F5, false) && dev) { if (rec) stopRec("Stopped."); else startRec(); }
      if (store && store->n) {
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) chart.pan(-chart.plotW() / 8);
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) chart.pan(chart.plotW() / 8);
        if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) chart.zoomAt(0.6);
        if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) chart.zoomAt(1 / 0.6);
        if (ImGui::IsKeyPressed(ImGuiKey_F, false)) chart.fit();
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && chart.hasSel) chart.hasSel = false;
      }
    }
    if (rec) app::wakeAfter(1.0 / 30);
    sidebar();
    ui::beginView();
    toolbar();
    float avail = ImGui::GetContentRegionAvail().y, statsH = ui::s(190);
    chartArea(std::max(ui::s(280), avail - statsH));
    statsPanel(statsH);
    ui::endView();
    if (!savePath.empty() && store && store->n && !rec) { writeRecording(savePath); savePath.clear(); }
  }
  void status() override {
    Chart::Value v;
    if (chart.hover >= 0 && store && chart.valueAt(chart.hover, v)) {
      S bits;
      for (int b = 0; b < 8; b++) if (mask & (1 << b)) bits += " D" + std::to_string(b) + "=" + (v.mixed & (1 << b) ? S("~") : std::to_string((v.bits >> b) & 1));
      S t = secs(chart.hover / store->rate) + "   " + amps(v.avg, 3) + (v.max > v.min ? "   (" + amps(v.min, 2) + " \xE2\x80\xA6 " + amps(v.max, 2) + ")" : "") + "  " + bits;
      ImGui::TextUnformatted(t.c_str());
      return;
    }
    S s = dev ? (dev->wire && dev->wire->simulated() ? "Simulator" : "PPK2") + S(rec ? ", recording" : "") : "Not connected";
    if (store && store->n) s += "  \xC2\xB7  " + secs(store->duration()) + ", " + grouped(store->n) + " samples";
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>Power Profiler</b> shows the current of a device from nanoamperes to an ampere, 100 000 times a second, with the Nordic Power Profiler Kit II on USB. "
             "Supply the device or measure in its supply line, watch the current live together with up to eight logic signals, and sum up any stretch: average, peak, charge and energy. "
             "Without a PPK2 the simulator shows how it works.<br><br>"
             "\xE2\x80\xA2 <b>Connection:</b> use the USB connector of the PPK2 marked <i>DATA/POWER</i> and choose its serial port. On Linux the user needs access to the serial port (group <code>dialout</code> or a udev rule).<br>"
             "\xE2\x80\xA2 <b>Source meter:</b> the PPK2 supplies the device with 0.8 to 5 V at up to 1 A and measures its current; connect it to <i>VOUT</i> and <i>GND</i>. "
             "<b>Ampere meter:</b> the PPK2 sits in the supply line of the device (<i>VIN</i> from the supply, <i>VOUT</i> to the device); enter the voltage of that supply for the energy.<br>"
             "\xE2\x80\xA2 <b>Logic inputs:</b> D0\xE2\x80\x93" "D7 of the PPK2 show what the firmware is doing, for example a pin set while the radio sends. Connect the logic port's <i>VCC</i> to the logic level of the device.<br>"
             "\xE2\x80\xA2 <b>Chart:</b> black or white background; the light band shows the lowest and highest value of each pixel column, the line the average. "
             "Wheel zooms (Shift+wheel moves), dragging selects a stretch (or moves the view in <i>Move</i> mode, also with the middle button or Alt), double click zooms into the selection, "
             "the bar below moves through the whole recording. Keys: \xE2\x86\x90/\xE2\x86\x92, + and \xE2\x88\x92, F, Esc.<br>"
             "\xE2\x80\xA2 <b>Long recordings:</b> 100 000 samples per second take 0.5 MB per second of memory. For hours, choose fewer samples per second: each sample is then the average of the 10 \xC2\xB5s samples.<br>"
             "\xE2\x80\xA2 <b>Recordings</b> are saved as <code>.pprec</code> (compressed, the same format as the browser version); CSV gives time, current and the logic inputs for spreadsheets.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "power-profiler"; cfg.exe = "powerprofiler"; cfg.title = "Power Profiler"; cfg.bin = "PowerProfiler"; cfg.version = PT_VERSION;
  cfg.about = "Current of a device from nanoamperes to an ampere with the Nordic Power Profiler Kit II, with logic inputs, statistics and battery life.";
  cfg.w = 1400; cfg.h = 900;
  static Profiler tool;
  return app::run(cfg, tool, argc, argv);
}
