// USB Oscilloscope: the Hantek 6022BE/BL family (and DSO-6021, DSO-2020, DDS120) as a desktop oscilloscope
#include "app.h"
#include "ui.h"
#include "num.h"
#include "scope.h"
#include "imgui_stdlib.h"
#include <memory>
#include <mutex>
#include <ctime>
#include <cmath>
#include <algorithm>
#include <utility>

using namespace osc;

namespace {

ImU32 C(unsigned rgb, float a = 1) { return IM_COL32((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255, (int)std::lround(a * 255)); }
struct ScreenTheme { ImU32 bg, grid, fine, text, dim, ch[2], trig, cur, spec, ok, warn; };
const ScreenTheme& screenTheme(bool light) {
  static ScreenTheme dark = { C(0x0d1117), C(0xffffff, 0.13f), C(0xffffff, 0.28f), C(0xc9d1dc), C(0x7d8899), { C(0xffd23f), C(0x3fd0f0) }, C(0xff6b6b), C(0xc79bff), C(0x7ee787), C(0x2ea043), C(0xe0a000) };
  static ScreenTheme lite = { C(0xffffff), C(0x000000, 0.12f), C(0x000000, 0.3f), C(0x2b2f36), C(0x6b7280), { C(0xb07d00), C(0x0a86a6) }, C(0xd0312d), C(0x7a3fc0), C(0x2a8a3a), C(0x2ea043), C(0xb07d00) };
  return light ? lite : dark;
}
S fmtRate(double r) { return r >= 1e6 ? num::str(r / 1e6) + " MS/s" : num::str(r / 1e3) + " kS/s"; }
double round3(double v) { double a = std::fabs(v); if (a == 0) return 0; char b[32]; snprintf(b, sizeof b, "%.*g", a >= 1 ? 3 : 2, v); return atof(b); }

struct Scope : app::Tool {
  Settings S_; std::mutex sMu;                // the settings (the engine reads a copy)
  std::shared_ptr<Device> dev; std::unique_ptr<Engine> engine;
  std::shared_ptr<Frame> fr; std::mutex fMu; std::shared_ptr<Frame> incoming;
  Spectrum spec; bool haveSpec = false;
  S devStatus = "Not connected."; int devKind = 0;
  S state; ImU32 stateCol = 0; bool connecting = false, busy = false;
  double lastMeas = 0; std::vector<std::pair<int, Meas>> meas;
  // screen layout and dragging
  float ax = 0, ay = 0, aw = 1, ah = 1;
  int drag = 0, dragCh = 0; char dragCur = 'a';   // 1 pos, 2 level, 3 hpos, 4 cursor
  bool zeroArmed = false; double zeroArmT = 0;
  S shotPng;

  Settings get() { std::lock_guard<std::mutex> g(sMu); return S_; }
  void changed(bool cfg = false) { if (cfg && engine) engine->dirty = true; saveS(); }

  // ================================================================ settings
  void init() override {
    auto& s = S_;
    for (int c = 0; c < 2; c++) {
      S p = "ch" + std::to_string(c) + ".";
      s.ch[c].on = app::store::flag(p + "on", true); s.ch[c].range = std::clamp((int)app::store::getNum(p + "range", 6), 0, 7);
      s.ch[c].probe = (int)app::store::getNum(p + "probe", 1) == 10 ? 10 : 1; s.ch[c].pos = app::store::getNum(p + "pos", c ? -2 : 1); s.ch[c].ac = app::store::flag(p + "ac", false);
    }
    double t = app::store::getNum("tdiv", 2e-4); s.tdiv = 2e-4; for (double x : TDIV) if (std::fabs(x - t) < t * 1e-6) s.tdiv = x;
    s.hpos = (int)app::store::getNum("hpos", 50); s.rate = app::store::getNum("rate", 0); s.calFreq = (int)app::store::getNum("calFreq", 1000);
    s.trigMode = app::store::get("trig.mode", "auto"); s.trigSrc = (int)app::store::getNum("trig.src", 0); s.trigRise = app::store::flag("trig.rise", true); s.trigLevel = app::store::getNum("trig.level", 1);
    s.xy = app::store::flag("xy", false); s.curOn = app::store::flag("cur", false); s.curA = app::store::getNum("cur.a", -4e-4); s.curB = app::store::getNum("cur.b", 4e-4);
    s.fft = app::store::flag("fft", false); s.fftCh = (int)app::store::getNum("fft.ch", 0); s.fftSpan = app::store::getNum("fft.span", 1); s.light = app::store::get("bg", "dark") == "light";
  }
  void saveS() {
    Settings s = get();
    for (int c = 0; c < 2; c++) {
      S p = "ch" + std::to_string(c) + ".";
      app::store::setFlag(p + "on", s.ch[c].on); app::store::setNum(p + "range", s.ch[c].range); app::store::setNum(p + "probe", s.ch[c].probe);
      app::store::setNum(p + "pos", s.ch[c].pos); app::store::setFlag(p + "ac", s.ch[c].ac);
    }
    app::store::setNum("tdiv", s.tdiv); app::store::setNum("hpos", s.hpos); app::store::setNum("rate", s.rate); app::store::setNum("calFreq", s.calFreq);
    app::store::set("trig.mode", s.trigMode); app::store::setNum("trig.src", s.trigSrc); app::store::setFlag("trig.rise", s.trigRise); app::store::setNum("trig.level", s.trigLevel);
    app::store::setFlag("xy", s.xy); app::store::setFlag("cur", s.curOn); app::store::setNum("cur.a", s.curA); app::store::setNum("cur.b", s.curB);
    app::store::setFlag("fft", s.fft); app::store::setNum("fft.ch", s.fftCh); app::store::setNum("fft.span", s.fftSpan); app::store::set("bg", s.light ? "light" : "dark");
  }
  bool arg(const S& a, const S& v) override {
    std::lock_guard<std::mutex> g(sMu);
    if (a == "--sim") { simPending = true; return true; }
    if (a == "--tdiv") { S_.tdiv = atof(v.c_str()); return true; }
    if (a == "--fft") { S_.fft = v != "0"; return true; }
    if (a == "--xy") { S_.xy = v != "0"; return true; }
    if (a == "--cursors") { S_.curOn = v != "0"; S_.curA = -2 * S_.tdiv; S_.curB = 2 * S_.tdiv; return true; }
    if (a == "--bg") { S_.light = v == "light"; return true; }
    if (a == "--png") { shotPng = v; return true; }
    return false;
  }
  bool simPending = false;
  void shutdown() override { disconnect(); }
  std::map<S, double> zeroOf(const S& id) {
    std::map<S, double> out;
    for (int c = 0; c < 2; c++) for (int g = 0; g < 8; g++) {
      S k = id + ":" + std::to_string(c) + ":" + std::to_string(g);
      double v = app::store::getNum("zero." + k, NAN);
      if (!std::isnan(v)) out[k] = v;
    }
    return out;
  }

  // ================================================================ device
  void attach(std::shared_ptr<Device> d, const S& text) {
    dev = d;
    engine = std::make_unique<Engine>();
    engine->dev = dev;
    engine->settings = [this]() { return get(); };
    engine->onFrame = [this](std::shared_ptr<Frame> f) { { std::lock_guard<std::mutex> g(fMu); incoming = f; } app::wake(); };
    engine->onState = [this](const S& st) { app::runOnMain([this, st]() {
      if (st == "waiting") { state = "Waiting for trigger"; stateCol = screenTheme(get().light).warn; }
      else if (st == "stopped" || st == "single") { state = "Stopped"; stateCol = 0; }
    }); };
    engine->onError = [this](const S& e) { app::runOnMain([this, e]() {
      devStatus = e; devKind = 2; state = "Stopped";
      if (e.find("unplugged") != S::npos) { engine.reset(); if (dev) dev->close(); dev.reset(); fr.reset(); }
    }); };
    engine->zero = zeroOf(dev->id());
    devStatus = text; devKind = 3;
    run(true);
  }
  void connectSim() {
    if (dev || connecting) return;
    auto s = std::make_shared<Sim>();
    attach(s, "Simulator: calibration output on CH1, a sine wave on CH2");
  }
  void connectScope() {
    if (dev || connecting) return;
    connecting = true; devStatus = "Looking for the oscilloscope \xE2\x80\xA6"; devKind = 0;
    S fwDir = app::dataPath("fw/");
    std::thread([this, fwDir]() {
      auto h = std::make_shared<Hantek>(); S info, err;
      bool ok = h->connect(fwDir, [this](const S& st) { app::runOnMain([this, st]() { devStatus = st; devKind = 0; }); }, info, err);
      app::runOnMain([this, h, ok, info, err]() {
        connecting = false;
        if (!ok) { devStatus = err; devKind = 2; return; }
        attach(h, info);
      });
    }).detach();
  }
  void disconnect() {
    if (engine) engine->halt();
    engine.reset();
    if (dev) dev->close();
    dev.reset(); { std::lock_guard<std::mutex> g(fMu); incoming.reset(); } fr.reset(); haveSpec = false; meas.clear();
    state.clear(); devStatus = "Not connected."; devKind = 0;
  }
  void run(bool on) {
    if (!engine) return;
    if (on) { state = get().trigMode == "single" ? "Waiting for trigger" : "Running"; stateCol = 0; engine->start(); }
    else engine->stop();
  }
  void single() {
    if (!engine) return;
    engine->halt();
    { std::lock_guard<std::mutex> g(sMu); S_.trigMode = "single"; }
    saveS(); run(true);
  }

  // ---------------------------------------------------------------- auto set and zero offsets (in a worker thread, engine halted)
  void autoSet() {
    if (!engine || busy) return;
    busy = true; engine->halt();
    devStatus = "Auto set: measuring the amplitude \xE2\x80\xA6"; devKind = 0;
    std::thread([this]() {
      Settings s = get(); S err;
      std::vector<int> on; for (int c = 0; c < 2; c++) if (s.ch[c].on) on.push_back(c);
      if (on.empty()) { s.ch[0].on = true; on = { 0 }; }
      int chs = s.ch[1].on ? 2 : 1;
      auto grab = [&](double rate, int r0, int r1, int n, std::vector<float> out[2], bool clip[2]) -> bool {
        Plan p{ chs, std::min(rate, maxRate(chs)), n, false, { r0, r1 }, { s.ch[0].ac, s.ch[1].ac }, s.calFreq };
        std::vector<uint8_t> raw;
        if (!engine->grab(p, n * chs, raw, err)) return false;
        for (int c = 0; c < 2; c++) { out[c].clear(); clip[c] = false; if (c < chs && s.ch[c].on) out[c] = engine->volts(raw, p, c, s, clip[c]); }
        return true;
      };
      std::vector<float> a[2]; bool cl[2]; int range[2] = { 7, 7 }; Meas info[2]; bool ok = true;
      double rates[2] = { 1e6, 1e6 };
      ok = grab(1e6, 7, 7, 20000, a, cl);
      if (ok) {
        double fitDiv = on.size() > 1 ? 3.4 : 6.5;
        for (int c : on) { Meas m; measure(a[c], 1e6, 0, m); double probe = s.ch[c].probe, need = std::max(m.pp, 0.01 * probe) / fitDiv; for (int g = 0; g < 8; g++) if (VDIV[g] * probe >= need || g == 7) { range[c] = g; break; } }
        app::runOnMain([this]() { devStatus = "Auto set: measuring the frequency \xE2\x80\xA6"; });
        ok = grab(1e6, range[0], range[1], 20000, a, cl);
      }
      if (ok) {
        for (int c : on) { measure(a[c], 1e6, 0, info[c]); if (cl[c] && range[c] < 7) range[c]++; }
        bool anyF = false; for (int c : on) if (std::isfinite(info[c].freq)) anyF = true;
        if (!anyF && (ok = grab(20e3, range[0], range[1], 20000, a, cl))) for (int c : on) { Meas m; measure(a[c], 20e3, 0, m); if (std::isfinite(m.freq)) { info[c] = m; rates[c] = 20e3; } }
        bool fast = false; for (int c : on) if (info[c].freq > 50e3) fast = true;
        if (ok && fast && (ok = grab(30e6, range[0], range[1], 60000, a, cl))) for (int c : on) { Meas m; measure(a[c], std::min(30e6, maxRate(chs)), 0, m); if (std::isfinite(m.freq)) info[c].freq = m.freq; }
      }
      (void)rates;
      app::runOnMain([this, ok, err, on, range, info]() {
        busy = false;
        if (!ok) { devStatus = err; devKind = 2; run(true); return; }
        { std::lock_guard<std::mutex> g(sMu); Settings& s = S_;
          for (int c : on) {
            const Meas& m = info[c]; double vd = VDIV[range[c]] * s.ch[c].probe, mid = (m.max + m.min) / 2;
            s.ch[c].on = true; s.ch[c].range = range[c];
            double centre = on.size() > 1 ? (c == 0 ? 2 : -2) : 0;
            s.ch[c].pos = std::max(-4.0, std::min(4.0, std::round((centre - mid / vd) * 10) / 10));
          }
          int src = on[0]; for (int c : on) if (std::isfinite(info[c].freq)) { src = c; break; }
          double fq = info[src].freq;
          if (std::isfinite(fq) && fq > 0) { double want = 2.5 / fq / 10, t = TDIV.back(); for (double x : TDIV) if (x >= want) { t = x; break; } s.tdiv = std::min(t, 0.05); }
          s.hpos = 50; s.rate = 0; s.trigSrc = src; s.trigRise = true; s.trigMode = "auto";
          s.trigLevel = round3((info[src].max + info[src].min) / 2);
          s.curA = -2 * s.tdiv; s.curB = 2 * s.tdiv; }
        saveS(); devStatus = "Auto set done."; devKind = 3;
        if (engine) engine->dirty = true;
        run(true);
      });
    }).detach();
  }
  void zeroOffsets() {
    if (!engine || busy) return;
    if (!zeroArmed || app::now() - zeroArmT > 5) { zeroArmed = true; zeroArmT = app::now(); app::wakeAfter(5.1); return; }
    zeroArmed = false; busy = true;
    bool was = engine->running; engine->halt();
    std::thread([this, was]() {
      std::map<S, double> out; S err;
      bool ok = engine->calibrateZero([this](int g) { S t = "Zero offsets: measuring " + fmtV(VDIV[g]) + "/div (" + std::to_string(g + 1) + " of 8) \xE2\x80\xA6"; app::runOnMain([this, t]() { devStatus = t; devKind = 0; }); }, out, err);
      app::runOnMain([this, ok, out, err, was]() {
        busy = false;
        if (ok) { for (auto& kv : out) app::store::setNum("zero." + kv.first, kv.second); engine->zero = zeroOf(dev->id()); devStatus = "Zero offsets measured and kept."; devKind = 3; }
        else { devStatus = err; devKind = 2; }
        if (was) run(true);
      });
    }).detach();
  }
  void forgetZero() {
    if (!dev) return;
    for (int c = 0; c < 2; c++) for (int g = 0; g < 8; g++) app::store::set("zero." + dev->id() + ":" + std::to_string(c) + ":" + std::to_string(g), "");
    if (engine) { engine->zero.clear(); engine->dirty = true; }
  }

  // ================================================================ screen geometry
  float yOf(const Settings& s, int c, double v) const { double vd = VDIV[s.ch[c].range] * s.ch[c].probe; return (float)(ay + ah / 2 - (v / vd + s.ch[c].pos) * ah / 8); }
  double vOf(const Settings& s, int c, float y) const { double vd = VDIV[s.ch[c].range] * s.ch[c].probe; return ((ay + ah / 2 - y) / (ah / 8) - s.ch[c].pos) * vd; }
  float xOfT(const Settings& s, double t) const { return (float)(ax + (t / (10 * s.tdiv) + s.hpos / 100.0) * aw); }
  double tOfX(const Settings& s, float x) const { return ((x - ax) / aw - s.hpos / 100.0) * 10 * s.tdiv; }
  void trace(ImDrawList* dl, const Settings& s, const Frame& f, int ch, ImU32 col, float k) {
    const auto& d = f.ch[ch]; int n = (int)d.size(); if (!n) return;
    double t0 = f.roll ? -(n / f.rate) + (1 - s.hpos / 100.0) * 10 * s.tdiv : -(f.pre + f.frac) / f.rate;
    float x0 = xOfT(s, t0), dx = xOfT(s, t0 + 1 / f.rate) - x0;
    std::vector<ImVec2> pts;
    if (dx >= 0.5f) {
      int a = std::max(0, (int)std::floor((ax - x0) / dx) - 1), b = std::min(n, (int)std::ceil((ax + aw - x0) / dx) + 2);
      for (int i = a; i < b; i++) pts.push_back(ImVec2(x0 + i * dx, yOf(s, ch, d[i])));
      if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.4f * k);
      if (dx >= 6) for (int i = a; i < b; i++) { ImVec2 p(x0 + i * dx, yOf(s, ch, d[i])); dl->AddRectFilled(ImVec2(p.x - 1.5f * k, p.y - 1.5f * k), ImVec2(p.x + 1.5f * k, p.y + 1.5f * k), col); }
    } else {   // more samples than pixels: the lowest and highest value of each pixel column
      double per = 1 / dx; int cols = (int)std::ceil(n * dx) + 1;
      for (int c2 = 0; c2 < cols; c2++) {
        int a = (int)std::floor(c2 * per), b = std::min(n, (int)std::floor((c2 + 1) * per));
        if (b <= a) continue;
        float lo = INFINITY, hi = -INFINITY; for (int q = a; q < b; q++) { lo = std::min(lo, d[q]); hi = std::max(hi, d[q]); }
        float X = x0 + a * dx;
        pts.push_back(ImVec2(X, yOf(s, ch, hi))); pts.push_back(ImVec2(X, yOf(s, ch, lo)));
      }
      if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.4f * k);
    }
  }
  void marker(ImDrawList* dl, float x, float y, bool left, ImU32 col, const char* txt, bool light, float k) {
    float s = left ? -1 : 1;
    ImVec2 p[5] = { ImVec2(x, y), ImVec2(x + s * 10 * k, y - 8 * k), ImVec2(x + s * 22 * k, y - 8 * k), ImVec2(x + s * 22 * k, y + 8 * k), ImVec2(x + s * 10 * k, y + 8 * k) };
    dl->AddConvexPolyFilled(p, 5, col);
    ImVec2 ts = app::fontBold->CalcTextSizeA(11.5f * k, FLT_MAX, 0, txt);
    dl->AddText(app::fontBold, 11.5f * k, ImVec2(x + s * 14 * k - ts.x / 2, y - ts.y / 2), light ? IM_COL32_WHITE : C(0x0d1117), txt);
  }
  void drawScreen(ImDrawList* dl, ImVec2 o, ImVec2 size, const Settings& s, const Frame* f, float k) {
    const ScreenTheme& T = screenTheme(s.light);
    float PL = 26 * k, PR = 26 * k, PT = 18 * k, PB = 18 * k;
    ax = o.x + PL; ay = o.y + PT; aw = size.x - PL - PR; ah = size.y - PT - PB;
    float dx = aw / 10, dy = ah / 8;
    ImFont* mono = app::fontMono; float fs = 11.5f * k;
    auto text = [&](float x, float y, const S& t, ImU32 c, int ha, int va, bool bold = false) {
      ImFont* fnt = bold ? app::fontBold : mono; ImVec2 ts = fnt->CalcTextSizeA(fs, FLT_MAX, 0, t.c_str());
      if (ha == 1) x -= ts.x / 2; else if (ha == 2) x -= ts.x;
      if (va == 1) y -= ts.y / 2; else if (va == 2) y -= ts.y;
      dl->AddText(fnt, fs, ImVec2(x, y), c, t.c_str());
      return ts.x;
    };
    dl->AddRectFilled(o, ImVec2(o.x + size.x, o.y + size.y), T.bg);
    for (int i = 0; i <= 10; i++) { float x = std::round(ax + i * dx) + 0.5f; dl->AddLine(ImVec2(x, ay), ImVec2(x, ay + ah), T.grid); }
    for (int j = 0; j <= 8; j++) { float y = std::round(ay + j * dy) + 0.5f; dl->AddLine(ImVec2(ax, y), ImVec2(ax + aw, y), T.grid); }
    float cx = std::round(ax + aw / 2) + 0.5f, cy = std::round(ay + ah / 2) + 0.5f;
    for (int q = 0; q <= 50; q++) { float x = std::round(ax + q * dx / 5) + 0.5f; dl->AddLine(ImVec2(x, cy - 3 * k), ImVec2(x, cy + 3 * k), T.fine); }
    for (int q = 0; q <= 40; q++) { float y = std::round(ay + q * dy / 5) + 0.5f; dl->AddLine(ImVec2(cx - 3 * k, y), ImVec2(cx + 3 * k, y), T.fine); }
    dl->PushClipRect(ImVec2(ax, ay), ImVec2(ax + aw, ay + ah), true);
    if (f && s.xy && f->has[0] && f->has[1]) {
      const auto& a = f->ch[0]; const auto& b = f->ch[1]; size_t n = std::min(a.size(), b.size());
      double vx = VDIV[s.ch[0].range] * s.ch[0].probe, vy = VDIV[s.ch[1].range] * s.ch[1].probe; size_t step = std::max<size_t>(1, n / 20000);
      ImU32 col = (T.ch[0] & 0x00FFFFFF) | (153u << 24);
      for (size_t i = 0; i < n; i += step) {
        float X = (float)(ax + aw / 2 + (a[i] / vx + s.ch[0].pos) * dx), Y = (float)(ay + ah / 2 - (b[i] / vy + s.ch[1].pos) * dy);
        dl->AddRectFilled(ImVec2(X - k, Y - k), ImVec2(X + k, Y + k), col);
      }
    } else if (f) for (int c = 0; c < 2; c++) if (f->has[c] && s.ch[c].on) trace(dl, s, *f, c, T.ch[c], k);
    if (s.curOn && !s.xy) {
      for (int q = 0; q < 2; q++) {
        float x = xOfT(s, q ? s.curB : s.curA); if (x < ax || x > ax + aw) continue;
        float xx = std::round(x) + 0.5f;
        for (float y = ay; y < ay + ah; y += 9 * k) dl->AddLine(ImVec2(xx, y), ImVec2(xx, std::min(y + 5 * k, ay + ah)), T.cur);
        text(x + 4 * k, ay + 4 * k, q ? "B" : "A", T.cur, 0, 0, true);
      }
    }
    dl->PopClipRect();
    S status = dev ? state : S("Not connected");
    if (!status.empty()) text(ax + 2 * k, ay - 3 * k, status, stateCol ? stateCol : T.text, 0, 2);
    if (dev) {
      Plan p = plan(s);
      S info = fmtRate(f ? f->rate : p.rate) + ", " + num::str(f ? f->n : p.n) + " points";
      text(ax + aw - 2 * k, ay - 3 * k, info, T.dim, 2, 2);
    }
    float x = ax + 2 * k;
    for (int c = 0; c < 2; c++) {
      if (!s.ch[c].on) continue;
      double vd = VDIV[s.ch[c].range] * s.ch[c].probe;
      S t = "CH" + std::to_string(c + 1) + " " + fmtV(vd) + "/div" + (s.ch[c].ac ? " AC" : "") + (f && f->clip[c] ? "  \xE2\x9A\xA0 over range" : "");
      x += text(x, ay + ah + 4 * k, t, T.ch[c], 0, 0) + 18 * k;
    }
    text(ax + aw - 2 * k, ay + ah + 4 * k, fmtT(s.tdiv) + "/div", T.text, 2, 0);
    if (s.xy) return;
    for (int c = 0; c < 2; c++) {
      if (!s.ch[c].on) continue;
      float y = std::max(ay, std::min(ay + ah, yOf(s, c, 0)));
      marker(dl, ax - 2 * k, y, true, T.ch[c], c ? "2" : "1", s.light, k);
    }
    if (!(f && f->roll)) {
      int tc = s.trigSrc; float ty = yOf(s, tc, s.trigLevel);
      marker(dl, ax + aw + 2 * k, std::max(ay, std::min(ay + ah, ty)), false, T.ch[tc], "T", s.light, k);
      float tx = xOfT(s, 0);
      if (tx >= ax && tx <= ax + aw) dl->AddTriangleFilled(ImVec2(tx - 6 * k, ay - 12 * k), ImVec2(tx + 6 * k, ay - 12 * k), ImVec2(tx, ay - 2 * k), T.trig);
    }
  }
  void drawSpec(ImDrawList* dl, ImVec2 o, ImVec2 size, const Settings& s, float k) {
    const ScreenTheme& T = screenTheme(s.light);
    float W = size.x, H = size.y, L = 56 * k, R = 12 * k, Tp = 10 * k, B = 22 * k, w = W - L - R, h = H - Tp - B;
    dl->AddRectFilled(o, ImVec2(o.x + W, o.y + H), T.bg);
    if (!haveSpec) return;
    ImFont* mono = app::fontMono; float fs = 11.5f * k;
    auto text = [&](float x, float y, const S& t, ImU32 c, int ha, int va) {
      ImVec2 ts = mono->CalcTextSizeA(fs, FLT_MAX, 0, t.c_str());
      if (ha == 1) x -= ts.x / 2; else if (ha == 2) x -= ts.x;
      if (va == 1) y -= ts.y / 2;
      dl->AddText(mono, fs, ImVec2(o.x + x, o.y + y), c, t.c_str());
    };
    double top = 20, bot = -100; int nb = std::max(8, (int)std::lround(spec.db.size() * s.fftSpan)); double fmax = spec.df * nb;
    for (double db = top; db >= bot; db -= 20) { float y = std::round((float)(Tp + (top - db) / (top - bot) * h)) + 0.5f; dl->AddLine(ImVec2(o.x + L, o.y + y), ImVec2(o.x + L + w, o.y + y), T.grid); text(L - 4 * k, y, num::str(db) + " dB", T.dim, 2, 1); }
    for (int i = 0; i <= 10; i++) { float x = std::round(L + i * w / 10) + 0.5f; dl->AddLine(ImVec2(o.x + x, o.y + Tp), ImVec2(o.x + x, o.y + Tp + h), T.grid); if (i % 2 == 0) text(x, Tp + h + 4 * k, fmtF(fmax * i / 10), T.dim, i == 10 ? 2 : i == 0 ? 0 : 1, 0); }
    std::vector<ImVec2> pts; double per = nb / w;
    for (int px = 0; px < (int)w; px++) {
      int a = (int)std::floor(px * per), b = std::max(a + 1, (int)std::floor((px + 1) * per)); float mx = -INFINITY;
      for (int q = a; q < b && q < nb && q < (int)spec.db.size(); q++) mx = std::max(mx, spec.db[q]);
      if (mx == -INFINITY) continue;
      pts.push_back(ImVec2(o.x + L + px, o.y + (float)(Tp + (top - std::max(bot, std::min(top, (double)mx))) / (top - bot) * h)));
    }
    if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), T.ch[spec.ch], 0, 1.2f * k);
    text(L + w - 4 * k, Tp + 4 * k, "CH" + std::to_string(spec.ch + 1) + " spectrum, peak " + fmtF(spec.peakF) + " at " + num::fixed(spec.peakDb, 1) + " dBV", T.text, 2, 0);
  }
  // dragging the markers and cursors
  int hit(const Settings& s, ImVec2 p, int& ch, char& cur) {
    float k = ui::s(1);
    if (p.x < ax + 4 * k) {
      float bd = 14 * k; int best = -1;
      for (int c = 0; c < 2; c++) if (s.ch[c].on) { float d = std::fabs(yOf(s, c, 0) - p.y); if (d < bd) { bd = d; best = c; } }
      if (best >= 0) { ch = best; return 1; }
    }
    if (p.x > ax + aw - 4 * k && !s.xy) return 2;
    if (p.y < ay + 2 * k && !s.xy) return 3;
    if (s.curOn && !s.xy) { cur = std::fabs(p.x - xOfT(s, s.curA)) <= std::fabs(p.x - xOfT(s, s.curB)) ? 'a' : 'b'; return 4; }
    return 0;
  }
  void applyDrag(ImVec2 p) {
    std::lock_guard<std::mutex> g(sMu); Settings& s = S_;
    if (drag == 1) { double v = std::round(((ay + ah / 2 - p.y) / (ah / 8)) * 10) / 10; s.ch[dragCh].pos = std::max(-4.0, std::min(4.0, v)); }
    else if (drag == 2) s.trigLevel = round3(vOf(s, s.trigSrc, p.y));
    else if (drag == 3) s.hpos = std::max(0, std::min(100, (int)std::lround((p.x - ax) / aw * 100)));
    else if (drag == 4) { double t = tOfX(s, std::max(ax, std::min(ax + aw, p.x))); if (dragCur == 'a') s.curA = t; else s.curB = t; }
  }

  // ================================================================ export
  S stamp() const { time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "%Y%m%d-%H%M%S", localtime(&t)); return b; }
  void exportCsv() {
    auto f = fr; if (!f) return;
    std::vector<int> chs; for (int c = 0; c < 2; c++) if (f->has[c]) chs.push_back(c);
    size_t n = 0; for (int c : chs) n = std::max(n, f->ch[c].size());
    S o = "time_s"; for (int c : chs) o += ",ch" + std::to_string(c + 1) + "_V";
    o += "\n";
    double t0 = f->roll ? -(double)(n - 1) / f->rate : -(f->pre + f->frac) / f->rate;
    char b[64];
    for (size_t i = 0; i < n; i++) {
      snprintf(b, sizeof b, "%.6e", t0 + i / f->rate); o += b;
      for (int c : chs) { o += ","; if (i < f->ch[c].size()) { snprintf(b, sizeof b, "%.4f", f->ch[c][i]); o += b; } }
      o += "\n";
    }
    app::saveFile({ { "CSV file", "csv" } }, "scope-" + stamp() + ".csv", [this, o](S path) {
      if (path.empty()) return;
      if (app::extLower(path) != "csv") path += ".csv";
      if (app::writeText(path, o)) app::toast("Saved " + app::baseName(path)); else app::toast("The file could not be saved.", true);
    }, "csv");
  }
  void exportPng(const S& direct = "") {
    if (!fr) return;
    auto doIt = [this](S path) {
      if (path.empty()) return;
      if (app::extLower(path) != "png") path += ".png";
      Settings s = get(); auto f = fr; bool withSpec = s.fft && haveSpec;
      float k = 2, W = 1100, H = std::round(W * 0.62f), SH = std::round(std::max(160.0f, H * 0.42f)), gap = withSpec ? 8 : 0;
      int pw = (int)(W * k), ph = (int)((H + (withSpec ? gap + SH : 0)) * k);
      app::renderOffscreen(pw, ph, [this, s, f, k, W, H, SH, gap, withSpec](ImDrawList* dl) {
        float sax = ax, say = ay, saw = aw, sah = ah;
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(W * k, (H + gap + SH) * k), screenTheme(s.light).bg);
        drawScreen(dl, ImVec2(0, 0), ImVec2(W * k, H * k), s, f.get(), k);
        if (withSpec) drawSpec(dl, ImVec2(0, (H + gap) * k), ImVec2(W * k, SH * k), s, k);
        ax = sax; ay = say; aw = saw; ah = sah;
      }, [path](const uint32_t* px, int w, int h) {
        bool ok = px && app::savePng(path, px, w, h, w * 4);
        app::toast(ok ? "Saved " + app::baseName(path) : "The picture could not be saved.", !ok);
      });
    };
    if (!direct.empty()) doIt(direct);
    else app::saveFile({ { "PNG picture", "png" } }, "scope-" + stamp() + ".png", doIt, "png");
  }

  // ================================================================ UI
  void menuFile() override {
    if (ImGui::MenuItem("Save the screen as CSV\xE2\x80\xA6", nullptr, false, fr != nullptr)) exportCsv();
    if (ImGui::MenuItem("Save the screen as picture\xE2\x80\xA6", "Ctrl+S", false, fr != nullptr)) exportPng();
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Scope")) {
      if (ImGui::MenuItem("Connect scope", nullptr, false, !dev && !connecting)) connectScope();
      if (ImGui::MenuItem("Simulator", nullptr, false, !dev && !connecting)) connectSim();
      if (ImGui::MenuItem("Disconnect", nullptr, false, dev != nullptr)) disconnect();
      ImGui::Separator();
      bool running = engine && engine->running;
      if (ImGui::MenuItem(running ? "Stop" : "Run", "Space", false, dev && !busy)) run(!running);
      if (ImGui::MenuItem("Single", nullptr, false, dev && !busy)) single();
      if (ImGui::MenuItem("Auto set", nullptr, false, dev && !busy)) autoSet();
      ImGui::EndMenu();
    }
  }
  static S esc(const S& s) { S o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }
  void channelPanel(int c) {
    Settings s = get(); bool ch = false, cfg = false;
    ImGui::PushID(c);
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImU32 col = screenTheme(false).ch[c];
    ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + ui::s(3)), ImVec2(p.x + ui::s(4), p.y + ui::s(19)), col, ui::s(2));
    ImGui::SetCursorScreenPos(ImVec2(p.x + ui::s(10), p.y));
    bool on = s.ch[c].on;
    if (ImGui::Checkbox(c ? "CH2" : "CH1", &on)) { s.ch[c].on = on; ch = cfg = true; }
    ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ui::s(100) - ImGui::GetStyle().ItemSpacing.x * 0);
    int cp = s.ch[c].ac ? 1 : 0;
    ImGui::SetCursorPosX(ImGui::GetWindowContentRegionMax().x - ui::s(100));
    if (ui::segmented("cpl", cp, { "DC", "AC" }, ui::s(100))) { s.ch[c].ac = cp == 1; ch = cfg = true; }
    ImGui::BeginDisabled(!s.ch[c].on);
    ui::beginFields(ui::s(130));
    ui::nextField();
    std::vector<S> r; for (int g = 0; g < 8; g++) r.push_back(fmtV(VDIV[g] * s.ch[c].probe) + "/div");
    int rg = s.ch[c].range;
    if (ui::combo("Volts / div", rg, r)) { s.ch[c].range = rg; ch = cfg = true; }
    ui::nextField();
    ui::label("Probe");
    int pr = s.ch[c].probe == 10 ? 1 : 0;
    if (ui::segmented("probe", pr, { "1\xC3\x97", "10\xC3\x97" }, ImGui::GetContentRegionAvail().x)) { s.ch[c].probe = pr ? 10 : 1; ch = cfg = true; }
    ui::endFields();
    char lb[64]; snprintf(lb, sizeof lb, "Position %+.1f div", s.ch[c].pos);
    ui::subheading(lb);
    float pos = (float)s.ch[c].pos;
    ImGui::SetNextItemWidth(-1);
    if (ImGui::SliderFloat("##pos", &pos, -4, 4, "")) { s.ch[c].pos = std::round(pos * 10) / 10; ch = true; }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) { s.ch[c].pos = 0; ch = true; }
    ImGui::EndDisabled();
    ImGui::PopID();
    if (ch) { { std::lock_guard<std::mutex> g(sMu); S_.ch[c] = s.ch[c]; } changed(cfg); }
  }
  void sidebar() {
    ui::beginSidebar(330);
    Settings s = get();
    ui::section("Horizontal", true);
    ui::subheading("Time / div");
    {
      int ti = 0; for (size_t i = 0; i < TDIV.size(); i++) if (TDIV[i] == s.tdiv) ti = (int)i;
      std::vector<S> names; for (double t : TDIV) names.push_back(fmtT(t) + "/div" + (t >= ROLL_FROM ? " (roll)" : ""));
      float bw = ui::s(30), aw2 = ImGui::GetContentRegionAvail().x;
      int nt = ti;
      if (ui::button("\xE2\x88\x92", false, bw) && ti > 0) nt = ti - 1;
      ui::tooltip("Faster");
      ImGui::SameLine(0, ui::s(4));
      ui::combo("##tdiv", nt, names, aw2 - 2 * bw - 2 * ui::s(4));
      ImGui::SameLine(0, ui::s(4));
      if (ui::button("+", false, bw) && ti < (int)TDIV.size() - 1) nt = ti + 1;
      ui::tooltip("Slower");
      if (nt != ti) setTdiv(TDIV[nt]);
    }
    {
      char lb[48]; snprintf(lb, sizeof lb, "Trigger point %d %%", s.hpos);
      ui::subheading(lb);
      int hp = s.hpos; ImGui::SetNextItemWidth(-1);
      if (ImGui::SliderInt("##hpos", &hp, 0, 100, "")) { std::lock_guard<std::mutex> g(sMu); S_.hpos = hp; }
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) { std::lock_guard<std::mutex> g(sMu); S_.hpos = 50; }
      if (ImGui::IsItemDeactivatedAfterEdit()) saveS();
    }
    {
      std::vector<S> names = { "Automatic" }; std::vector<double> vals = { 0 };
      for (auto& r : RATES) if (r.rate <= maxRate(1)) { names.push_back(fmtRate(r.rate)); vals.push_back(r.rate); }
      int ri = 0; for (size_t i = 0; i < vals.size(); i++) if (vals[i] == s.rate) ri = (int)i;
      if (ui::combo("Sample rate", ri, names, -1)) { { std::lock_guard<std::mutex> g(sMu); S_.rate = vals[ri]; } changed(true); }
      Plan p = plan(s);
      S txt = fmtRate(p.rate) + ", " + std::to_string(p.channels) + (p.channels > 1 ? " channels" : " channel") + ", " + num::str(p.n) + " samples per screen";
      if (s.rate && p.rate != s.rate) txt += " (" + fmtRate(s.rate) + " " + (s.rate > maxRate(p.channels) ? "is too fast for " + std::to_string(p.channels) + " channels" : S("would need too many samples")) + ")";
      if (p.roll) txt += ". Roll mode.";
      ui::note(txt);
    }
    ui::section("Trigger");
    {
      int m = s.trigMode == "normal" ? 1 : s.trigMode == "single" ? 2 : 0;
      if (ui::segmented("tmode", m, { "Auto", "Normal", "Single" }, ImGui::GetContentRegionAvail().x)) { { std::lock_guard<std::mutex> g(sMu); S_.trigMode = m == 1 ? "normal" : m == 2 ? "single" : "auto"; } changed(); }
      float half = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
      int src = s.trigSrc;
      if (ui::segmented("tsrc", src, { "CH1", "CH2" }, half)) { { std::lock_guard<std::mutex> g(sMu); S_.trigSrc = src; } changed(); }
      ImGui::SameLine(0, ui::s(8));
      int sl = s.trigRise ? 0 : 1;
      if (ui::segmented("tslope", sl, { "\xE2\x86\x91 Rise", "\xE2\x86\x93 Fall" }, half)) { { std::lock_guard<std::mutex> g(sMu); S_.trigRise = sl == 0; } changed(); }
      double lv = s.trigLevel; float bw = ui::s(56);
      if (ui::number("Level", lv, -500, 500, 0, "V", ImGui::GetContentRegionAvail().x - bw - ui::s(8))) { { std::lock_guard<std::mutex> g(sMu); S_.trigLevel = lv; } changed(); }
      ImGui::SameLine(0, ui::s(8));
      ImGui::BeginDisabled(!fr);
      if (ui::button("50 %", false, bw) && fr && fr->has[s.trigSrc]) { Meas mm; if (measure(fr->ch[s.trigSrc], fr->rate, 0, mm)) { { std::lock_guard<std::mutex> g(sMu); S_.trigLevel = round3((mm.max + mm.min) / 2); } changed(); } }
      ImGui::EndDisabled();
      ui::tooltip("Level to the middle of the signal");
    }
    ui::section("Channel 1"); channelPanel(0);
    ui::section("Channel 2"); channelPanel(1);
    s = get();
    ui::section("Display");
    {
      int bg = s.light ? 1 : 0;
      if (ui::segmented("bg", bg, { "Black", "White" }, ui::s(150))) { { std::lock_guard<std::mutex> g(sMu); S_.light = bg == 1; } changed(); }
      bool cur = s.curOn;
      if (ui::check("Time cursors A and B", cur)) {
        std::lock_guard<std::mutex> g(sMu); S_.curOn = cur;
        auto inView = [&](double t) { return t >= -S_.hpos / 100.0 * 10 * S_.tdiv && t <= (1 - S_.hpos / 100.0) * 10 * S_.tdiv; };
        if (cur && (!inView(S_.curA) || !inView(S_.curB))) { S_.curA = -2 * S_.tdiv; S_.curB = 2 * S_.tdiv; }
      }
      bool xy = s.xy;
      if (ui::check("XY mode (CH1 across, CH2 up)", xy)) { std::lock_guard<std::mutex> g(sMu); S_.xy = xy; }
      bool fft = s.fft;
      if (ui::check("Spectrum", fft)) { std::lock_guard<std::mutex> g(sMu); S_.fft = fft; haveSpec = false; }
      ImGui::BeginDisabled(!s.fft);
      ui::beginFields(ui::s(130));
      ui::nextField();
      int fc = s.fftCh; if (ui::combo("Of", fc, { "CH1", "CH2" })) { std::lock_guard<std::mutex> g(sMu); S_.fftCh = fc; haveSpec = false; }
      ui::nextField();
      const double spans[] = { 1, 1.0 / 4, 1.0 / 16, 1.0 / 64 }; double rate = fr ? fr->rate : plan(s).rate;
      std::vector<S> sn; int si = 0; for (int i = 0; i < 4; i++) { sn.push_back(fmtF(rate / 2 * spans[i])); if (spans[i] == s.fftSpan) si = i; }
      if (ui::combo("Up to", si, sn)) { std::lock_guard<std::mutex> g(sMu); S_.fftSpan = spans[si]; }
      ui::endFields();
      ImGui::EndDisabled();
      saveS();
    }
    ui::section("Calibration");
    {
      std::vector<S> fn; int fi = 5; for (size_t i = 0; i < CAL_FREQS.size(); i++) { fn.push_back(fmtF(CAL_FREQS[i])); if (CAL_FREQS[i] == s.calFreq) fi = (int)i; }
      if (ui::combo("Calibration output", fi, fn, -1)) { { std::lock_guard<std::mutex> g(sMu); S_.calFreq = CAL_FREQS[fi]; } changed(true); }
      ui::note("The square wave at the probe-compensation pins of the scope.");
      if (zeroArmed && app::now() - zeroArmT > 5) zeroArmed = false;
      float bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) * 0.62f;
      ImGui::BeginDisabled(!dev || busy);
      if (ui::button(zeroArmed ? "Inputs on ground? Click again" : "Zero offsets", zeroArmed, bw)) zeroOffsets();
      ImGui::EndDisabled();
      ui::tooltip("Connect both inputs to ground first");
      ImGui::SameLine(0, ui::s(8));
      int z = engine ? (int)engine->zero.size() : 0;
      ImGui::BeginDisabled(!dev || busy || !z);
      if (ui::button("Forget", false, -1)) forgetZero();
      ImGui::EndDisabled();
      S t;
      if (dev) {
        t = dev->cal() ? "Offsets and gains from the EEPROM of the scope are used." : dev->id() == "sim" ? "" : "No calibration values in the EEPROM.";
        if (z) t += (t.empty() ? "" : " ") + S("Own zero offsets for ") + std::to_string(z / 2) + " ranges are used.";
      }
      if (!t.empty()) ui::note(t);
    }
    ui::endSidebar();
  }
  void setTdiv(double t) {
    { std::lock_guard<std::mutex> g(sMu); double old = S_.tdiv; S_.tdiv = t; S_.curA *= t / old; S_.curB *= t / old; }
    changed(true);
  }
  void toolbar() {
    const auto& th = app::theme();
    ui::beginToolbar();
    if (!dev) {
      ImGui::BeginDisabled(connecting);
      if (ui::button("Connect scope", true, ui::s(130))) connectScope();
      ImGui::SameLine(0, ui::s(6));
      if (ui::button("Simulator", false, ui::s(96))) connectSim();
      ImGui::EndDisabled();
    } else {
      bool running = engine && engine->running;
      ImGui::BeginDisabled(busy);
      if (running) { ImGui::PushStyleColor(ImGuiCol_Button, app::col4(th.ok)); ImGui::PushStyleColor(ImGuiCol_ButtonHovered, app::col4(ui::mix(th.ok, IM_COL32_WHITE, 0.12f))); ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1)); }
      if (ImGui::Button(running ? "Stop" : "Run", ImVec2(ui::s(70), 0))) run(!running);
      if (running) ImGui::PopStyleColor(3);
      ImGui::SameLine(0, ui::s(6));
      if (ui::button("Single", false, ui::s(70))) single();
      ui::tooltip("Wait for one trigger, then stop");
      ImGui::SameLine(0, ui::s(6));
      if (ui::button("Auto set", false, ui::s(84))) autoSet();
      ui::tooltip("Find V/div, time/div and trigger level for the signals");
      ImGui::EndDisabled();
      ImGui::SameLine(0, ui::s(6));
      if (ui::button("Disconnect", false, ui::s(96))) disconnect();
    }
    ImGui::SameLine(0, ui::s(14));
    if (connecting || busy) { ui::spinner(ui::s(7)); ImGui::SameLine(); }
    const char* tag = devKind == 2 ? "bad" : devKind == 3 ? "ok" : "soft";
    ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ui::s(3));
    ui::rich(S("<") + tag + ">" + esc(devStatus) + "</" + tag + ">", ImGui::GetContentRegionAvail().x - ui::s(150), 13);
    ImGui::SameLine();
    float bx = ImGui::GetWindowContentRegionMax().x - ui::s(64) - ui::s(80) - ui::s(6);
    ImGui::SetCursorPosX(bx); ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ui::s(3));
    ImGui::BeginDisabled(!fr);
    if (ui::button("CSV", false, ui::s(64))) exportCsv();
    ui::tooltip("Save the samples of the screen as CSV");
    ImGui::SameLine(0, ui::s(6));
    if (ui::button("Picture", false, ui::s(80))) exportPng();
    ui::tooltip("Save the screen as PNG picture");
    ImGui::EndDisabled();
    ui::endToolbar();
  }
  void measurements(float w) {
    if (meas.empty()) return;
    const char* cols[] = { "Channel", "Frequency", "Period", "Duty", "Vpp", "Min", "Max", "Mean", "RMS", "AC RMS" };
    if (ImGui::BeginTable("meas", 10, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH, ImVec2(w, 0))) {
      for (auto c : cols) ImGui::TableSetupColumn(c);
      ImGui::TableHeadersRow();
      for (auto& cm : meas) {
        const Meas& m = cm.second; ImGui::TableNextRow();
        auto cell = [&](const S& t) { ImGui::TableNextColumn(); ImGui::TextUnformatted(t.c_str()); };
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_Text, app::col4(screenTheme(!app::theme().dark).ch[cm.first])); ImGui::TextUnformatted(cm.first ? "CH2" : "CH1"); ImGui::PopStyleColor();
        auto f = [](double v, S(*fn)(double)) { return std::isfinite(v) ? fn(v) : S("\xE2\x80\x93"); };
        cell(f(m.freq, fmtF)); cell(f(m.period, fmtT)); cell(std::isfinite(m.duty) ? num::fixed(m.duty * 100, 1) + " %" : "\xE2\x80\x93");
        cell(fmtV(m.pp)); cell(fmtV(m.min)); cell(fmtV(m.max)); cell(fmtV(m.mean)); cell(fmtV(m.rms)); cell(fmtV(m.acrms));
      }
      ImGui::EndTable();
    }
  }
  bool valueAt(int c, double t, double& v) const {
    if (!fr || !fr->has[c] || fr->ch[c].empty()) return false;
    Settings s = const_cast<Scope*>(this)->get(); const auto& d = fr->ch[c];
    long i = fr->roll ? (long)d.size() - 1 - std::lround(((1 - s.hpos / 100.0) * 10 * s.tdiv - t) * fr->rate) : std::lround(t * fr->rate + fr->pre + fr->frac);
    if (i < 0 || i >= (long)d.size()) return false;
    v = d[i]; return true;
  }
  void frame_() {
    // new data from the engine
    { std::lock_guard<std::mutex> g(fMu); if (incoming) { fr = incoming; incoming.reset();
        Settings s = get();
        if (fr->roll) { state = "Roll"; stateCol = 0; }
        else if (!engine || engine->running || fr->triggered) { state = fr->triggered ? "Triggered" : "Auto (no trigger)"; stateCol = fr->triggered ? screenTheme(s.light).ok : screenTheme(s.light).warn; }
        haveSpec = false;
        if (s.fft && fr->has[s.fftCh]) { haveSpec = spectrum(fr->ch[s.fftCh], fr->rate, spec); spec.ch = s.fftCh; }
        if (app::now() - lastMeas > 0.25) {
          lastMeas = app::now(); meas.clear();
          for (int c = 0; c < 2; c++) if (fr->has[c] && s.ch[c].on && !fr->ch[c].empty()) { Meas m; if (measure(fr->ch[c], fr->rate, 0.2 * VDIV[s.ch[c].range] * s.ch[c].probe, m)) meas.push_back({ c, m }); }
        }
      } }
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (simPending) { simPending = false; connectSim(); }
    frame_();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) exportPng();
    if (!io.WantTextInput && !io.KeyCtrl && dev && !busy && ImGui::IsKeyPressed(ImGuiKey_Space, false)) run(!(engine && engine->running));
    if (!shotPng.empty() && fr) { exportPng(shotPng); shotPng.clear(); }
    sidebar();
    ui::beginView();
    toolbar();
    Settings s = get();
    float pad = ui::s(14), W = ImGui::GetContentRegionAvail().x - 2 * pad, avail = ImGui::GetContentRegionAvail().y;
    float measH = meas.empty() ? 0 : ImGui::GetFrameHeightWithSpacing() * (1 + meas.size()) + ui::s(10);
    float readH = s.curOn && !s.xy ? ui::s(24) : 0;
    float rest = avail - measH - readH - 2 * pad;
    float screenH = s.fft ? rest / 1.42f - ui::s(4) : rest, specH = s.fft ? rest - screenH - ui::s(8) : 0;
    ImVec2 o(ImGui::GetCursorScreenPos().x + pad, ImGui::GetCursorScreenPos().y + pad);
    ImGui::SetCursorScreenPos(o);
    ImGui::InvisibleButton("##screen", ImVec2(W, screenH));
    bool hov = ImGui::IsItemHovered();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    drawScreen(dl, o, ImVec2(W, screenH), s, fr.get(), ui::s(1));
    // dragging
    if (ImGui::IsItemActivated()) { drag = hit(s, io.MousePos, dragCh, dragCur); if (drag) applyDrag(io.MousePos); }
    if (ImGui::IsItemActive() && drag) applyDrag(io.MousePos);
    if (ImGui::IsItemDeactivated()) { if (drag) saveS(); drag = 0; }
    if (hov && !ImGui::IsItemActive()) { int c2; char cu; int h = hit(s, io.MousePos, c2, cu); if (h == 3 || h == 4) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW); else if (h) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS); }
    float y = o.y + screenH;
    if (s.fft) { y += ui::s(8); drawSpec(dl, ImVec2(o.x, y), ImVec2(W, specH), s, ui::s(1)); y += specH; }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y + ui::s(6)));
    if (readH > 0) {
      double a = s.curA, b = s.curB, dt = b - a;
      S r = "A " + fmtT(a) + "    B " + fmtT(b) + "    \xCE\x94T " + fmtT(dt);
      if (dt) r += "    1/\xCE\x94T " + fmtF(std::fabs(1 / dt));
      for (int c = 0; c < 2; c++) { double va, vb; if (s.ch[c].on && valueAt(c, a, va) && valueAt(c, b, vb)) r += "    CH" + std::to_string(c + 1) + ": A " + fmtV(va) + ", B " + fmtV(vb) + ", \xCE\x94V " + fmtV(vb - va); }
      ImGui::PushFont(app::fontMono, 13); ImGui::TextUnformatted(r.c_str()); ImGui::PopFont();
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, ImGui::GetCursorScreenPos().y + ui::s(2)));
    measurements(W);
    ui::endView();
  }
  void status() override {
    Settings s = get(); Plan p = plan(s);
    S t = dev ? (dev->id() == "sim" ? S("Simulator") : devStatus) : S("Not connected");
    if (dev) t = (engine && engine->running ? "Running" : "Stopped") + S("  \xC2\xB7  ") + fmtRate(p.rate) + ", " + std::to_string(p.channels) + (p.channels > 1 ? " channels" : " channel");
    ImGui::TextUnformatted(t.c_str());
  }
  void help() override {
    ui::rich("<b>USB Oscilloscope</b> turns the cheap two-channel USB oscilloscopes Hantek 6022BE and 6022BL (and the DSO-6021, Voltcraft DSO-2020 and SainSmart DDS120) "
             "into a desktop oscilloscope: up to 30 million samples per second, trigger, measurements, cursors, spectrum and XY mode. "
             "The open source firmware is loaded into the scope when it is connected.<br><br>"
             "\xE2\x80\xA2 <b>Driver:</b> Windows needs the WinUSB driver for the scope (install it with Zadig, for the device before and after the firmware is loaded). "
             "Linux needs a udev rule for the USB IDs 04b4/04b5 and 8102, for example in <code>/etc/udev/rules.d/60-hantek.rules</code>:<br>"
             "<code>SUBSYSTEM==\"usb\", ATTRS{idVendor}==\"04b4\", MODE=\"0666\"</code><br><code>SUBSYSTEM==\"usb\", ATTRS{idVendor}==\"04b5\", MODE=\"0666\"</code><br>"
             "<code>SUBSYSTEM==\"usb\", ATTRS{idVendor}==\"8102\", MODE=\"0666\"</code><br>macOS needs nothing.<br>"
             "\xE2\x80\xA2 <b>Connecting:</b> the firmware is loaded and the scope comes back as an \xE2\x80\x9COpenHantek\xE2\x80\x9D device. The firmware is the open source firmware of Hantek6022API (GPL), as used by OpenHantek6022.<br>"
             "\xE2\x80\xA2 <b>Ranges:</b> 20 mV to 5 V per division with a 1:1 probe (the input takes \xC2\xB1" "5 V; with the probe at 10:1, \xC2\xB1" "50 V). Set the probe factor to the switch on the probe. Over range shows a warning at the channel.<br>"
             "\xE2\x80\xA2 <b>AC coupling</b> works on the DDS120 and on Hantek scopes with the small AC/DC modification; otherwise the inputs are always DC.<br>"
             "\xE2\x80\xA2 <b>Sample rate:</b> chosen from the time base, up to 30 MS/s with one channel and 15 MS/s with two (USB 2.0 is the limit). The analog bandwidth of the 6022BE is about 20 MHz.<br>"
             "\xE2\x80\xA2 <b>Trigger:</b> Auto shows the signal also without a trigger, Normal waits, Single stops after one trigger. From 100 ms/div the display rolls. "
             "Drag the markers on the screen: zero lines (left), trigger level (right), trigger point (top). Space starts and stops.<br>"
             "\xE2\x80\xA2 <b>Calibration:</b> the 6022BE/BL and DSO-6021 carry offset and gain values in their EEPROM, which are used. <i>Zero offsets</i> measures the offsets of all ranges again with the inputs connected to ground and keeps them.<br>"
             "\xE2\x80\xA2 <b>Measurements</b> use the whole screen: frequency and duty cycle need at least two periods on it.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "oscilloscope"; cfg.exe = "oscilloscope"; cfg.title = "USB Oscilloscope"; cfg.bin = "Oscilloscope"; cfg.version = PT_VERSION;
  cfg.about = "Desktop oscilloscope for the Hantek 6022BE/BL, DSO-6021, Voltcraft DSO-2020 and SainSmart DDS120.";
  cfg.w = 1400; cfg.h = 920;
  static Scope tool;
  return app::run(cfg, tool, argc, argv);
}
