#include "view.h"
#include "app.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace sa {

ImU32 col32(unsigned c, float a) { return IM_COL32((c >> 16) & 255, (c >> 8) & 255, c & 255, (int)std::lround(a * 255)); }
unsigned hsl(double h, double s, double l) {
  h = std::fmod(h, 360); if (h < 0) h += 360; s /= 100; l /= 100;
  double c = (1 - std::fabs(2 * l - 1)) * s, x = c * (1 - std::fabs(std::fmod(h / 60, 2) - 1)), m = l - c / 2, r, g, b;
  if (h < 60) { r = c; g = x; b = 0; } else if (h < 120) { r = x; g = c; b = 0; } else if (h < 180) { r = 0; g = c; b = x; }
  else if (h < 240) { r = 0; g = x; b = c; } else if (h < 300) { r = x; g = 0; b = c; } else { r = c; g = 0; b = x; }
  auto q = [](double v) { return (unsigned)std::lround(std::max(0.0, std::min(1.0, v)) * 255); };
  return q(r + m) << 16 | q(g + m) << 8 | q(b + m);
}
struct VTheme { unsigned BG, LABEL_BG, TEXT, DIM, CUR[2], TRIG, RULER; ImU32 GRID, OVERFILL; unsigned FG; };
static const VTheme& vt(bool light) {
  static VTheme dark = { 0x10141b, 0x161b24, 0xc9d1dc, 0x7d8899, { 0xffd166, 0x5ce1e6 }, 0xff6b6b, 0x1a2029, IM_COL32(255, 255, 255, 15), IM_COL32(76, 154, 255, 140), 0xffffff };
  static VTheme lite = { 0xffffff, 0xf2f4f8, 0x2b2f36, 0x6b7280, { 0xc08a00, 0x0f8a92 }, 0xd0312d, 0xe9ecf2, IM_COL32(0, 0, 0, 18), IM_COL32(31, 111, 178, 140), 0x000000 };
  return light ? lite : dark;
}
// a channel colour that reads well on the background: on white, light colours are darkened
static unsigned ink(unsigned c, bool light) {
  if (!light) return c;
  int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255; double lum = (0.2126 * r + 0.7152 * g + 0.0722 * b) / 255;
  double f = lum > 0.85 ? 0.32 : lum > 0.6 ? 0.6 : lum > 0.45 ? 0.75 : 0.9;
  return (unsigned)std::lround(r * f) << 16 | (unsigned)std::lround(g * f) << 8 | (unsigned)std::lround(b * f);
}
static unsigned decColour(int hue, int k) {
  if (k == 2) return hsl(2, 62, 42);
  if (k == 1) return hsl((hue + 35) % 360, 55, 40);
  if (k == 3) return hsl((hue + 320) % 360, 42, 36);
  return hsl(hue, 52, 36);
}
static S fmtVr(float v) { float a = std::fabs(v); char b[32]; snprintf(b, sizeof b, "%.*f", a >= 100 ? 0 : a >= 10 ? 1 : 2, v); return b; }

void View::setCapture(Capture* c, bool keepView) {
  Capture* old = cap; cap = c;
  if (!c) return;
  if (!keepView || !old || old->n != c->n || old->rate != c->rate) { cur[0] = cur[1] = -1; fit(); }
  else clampView();
  overCache.cap = nullptr;
}
void View::fit() { if (!cap) return; spp = std::max(cap->n / (double)plotW(), 1.0 / 64); start = 0; }
void View::clampView() {
  if (!cap) return;
  if (spp > maxSpp()) spp = maxSpp();
  if (spp < 1.0 / 64) spp = 1.0 / 64;
  double vis = plotW() * spp, n = (double)cap->n;
  if (vis >= n) start = 0; else start = std::max(0.0, std::min(n - vis, start));
}
void View::zoomAt(double f, float x) {
  if (!cap) return;
  if (x < 0) x = lw + plotW() / 2;
  double s = sampleAt(x);
  spp *= f; if (spp > maxSpp()) spp = maxSpp(); if (spp < 1.0 / 64) spp = 1.0 / 64;
  start = s - (x - lw) * spp; clampView();
}
void View::pan(float px) { if (!cap) return; start += px * spp; clampView(); }
void View::showRange(double a, double b, double m) { if (!cap) return; double w = std::max(b - a, 4.0); spp = w * (1 + 2 * m) / plotW(); start = a - w * m; clampView(); }
void View::center(double s) { start = s - plotW() * spp / 2; clampView(); }

std::pair<float, float> View::analogRange(const Channel* ch) const {
  if (ch->hasFixed) return { std::min(ch->fixedMin, ch->as->min), std::max(ch->fixedMax, ch->as->max) };
  float lo = ch->as->min, hi = ch->as->max;
  if (!(hi > lo)) { lo -= 1; hi += 1; }
  float p = (hi - lo) * 0.06f;
  return { lo - p, hi + p };
}

void View::drawRows(ImDrawList* dl, ImVec2 o, float vy0, float vy1, const char* emptyText) {
  const VTheme& T = vt(light);
  float H = rowsH();
  ImFont* mono = app::fontMono; ImFont* sans = app::fontReg; float fsM = 11.5f * k, fsS = 12.5f * k;
  dl->AddRectFilled(ImVec2(o.x, std::max(o.y, vy0)), ImVec2(o.x + W, std::min(o.y + H, vy1)), col32(T.BG));
  if (!cap) {
    ImVec2 ts = sans->CalcTextSizeA(fsS, FLT_MAX, 0, emptyText);
    dl->AddText(sans, fsS, ImVec2(o.x + W / 2 - ts.x / 2, o.y + H / 2 - ts.y / 2), col32(T.DIM), emptyText);
    return;
  }
  // time grid
  double rate = cap->rate, tpp = spp / rate, target = 110 * k * tpp, p = std::pow(10, std::floor(std::log10(target))), step = p;
  for (double m : { 1.0, 2.0, 5.0, 10.0 }) if (m * p >= target) { step = m * p; break; }
  double t0 = timeOf(start), t1 = timeOf(start + plotW() * spp);
  for (double t = std::ceil(t0 / step) * step; t <= t1 + step * 0.001; t += step) {
    double s = (cap->trigger >= 0 ? cap->trigger : 0) + t * rate; float x = std::round(xOf(s)) + 0.5f;
    if (x > lw) dl->AddLine(ImVec2(o.x + x, std::max(o.y, vy0)), ImVec2(o.x + x, std::min(o.y + H, vy1)), T.GRID);
  }
  ImU32 fg05 = col32(T.FG, 0.05f), fg10 = col32(T.FG, 0.1f), fg40 = col32(T.FG, 0.4f);
  float y = 0;
  std::vector<ImVec2> pts;
  for (size_t ri = 0; ri < rows.size(); ri++) {
    Row& r = rows[ri]; float ry = o.y + y;
    if (ry + r.h < vy0 || ry > vy1) { y += r.h; continue; }
    dl->PushClipRect(ImVec2(o.x + lw, std::max(ry, vy0)), ImVec2(o.x + W, std::min(ry + r.h, vy1)), true);
    if (r.kind == 'd') {
      Channel* ch = r.ch; auto& st = *ch->ws; int bit = ch->bit; long long n = (long long)cap->n;
      float yH = ry + 6 * k, yL = ry + r.h - 7 * k; ImU32 col = col32(ink(ch->color, light)), fill = col32(ink(ch->color, light), 0.13f);
      double visible = plotW() * spp; pts.clear();
      std::vector<std::pair<float, float>> fills;
      if (visible <= 3 * plotW()) {
        long long s0 = std::max(0LL, (long long)std::floor(start)), s1 = std::min(n, (long long)std::ceil(start + visible) + 1);
        if (s1 > s0) {
          int v = (st.at((size_t)s0) >> bit) & 1; float x = xOf((double)s0), hs = x;
          pts.push_back(ImVec2(o.x + x, v ? yH : yL));
          for (long long s = s0 + 1; s < s1; s++) {
            int nv = (st.at((size_t)s) >> bit) & 1;
            if (nv != v) { x = xOf((double)s); pts.push_back(ImVec2(o.x + x, v ? yH : yL)); pts.push_back(ImVec2(o.x + x, nv ? yH : yL)); if (v) fills.push_back({ hs, x }); else hs = x; v = nv; }
          }
          x = xOf((double)s1); pts.push_back(ImVec2(o.x + x, v ? yH : yL));
          if (v) fills.push_back({ hs, x });
          dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.5f * k);
          if (spp < 1.0 / 6) for (long long s = s0; s < s1; s++) { float xs = o.x + xOf((double)s), yy = (st.at((size_t)s) >> bit) & 1 ? yH : yL; dl->AddRectFilled(ImVec2(xs - k, yy - k), ImVec2(xs + k, yy + k), col); }
        }
      } else {
        int Wc = (int)std::ceil(plotW()); float hstart = -1; bool penUp = true;
        auto flush = [&]() { if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.5f * k); pts.clear(); };
        for (int i = 0; i < Wc; i++) {
          long long a0 = (long long)std::floor(start + i * spp), a1 = (long long)std::floor(start + (i + 1) * spp);
          if (a1 <= a0) a1 = a0 + 1;
          if (a0 >= n || a1 <= 0) { flush(); penUp = true; continue; }
          uint32_t A, O; st.range(std::max(0LL, a0), std::min(n, a1), A, O);
          int a = (A >> bit) & 1, oo = (O >> bit) & 1; float px = o.x + lw + i;
          if (a == oo) {
            float yy = a ? yH : yL;
            pts.push_back(ImVec2(px, yy)); pts.push_back(ImVec2(px + 1, yy)); penUp = false;
            if (a && hstart < 0) hstart = lw + i;
            if (!a && hstart >= 0) { fills.push_back({ hstart, lw + i }); hstart = -1; }
          } else {
            flush(); penUp = true;
            dl->AddLine(ImVec2(px + 0.5f, yH), ImVec2(px + 0.5f, yL), col, 1.5f * k);
            if (hstart >= 0) { fills.push_back({ hstart, lw + i }); hstart = -1; }
          }
        }
        flush(); (void)penUp;
        if (hstart >= 0) fills.push_back({ hstart, lw + plotW() });
      }
      for (auto& f : fills) dl->AddRectFilled(ImVec2(o.x + f.first, yH), ImVec2(o.x + f.second, yL), fill);
    } else if (r.kind == 'a') {
      Channel* ch = r.ch; auto& st = *ch->as; long long n = (long long)cap->n; auto rg = analogRange(ch);
      float top = ry + 5 * k, h = r.h - 10 * k;
      auto ys = [&](float v) { return top + h - (v - rg.first) / (rg.second - rg.first) * h; };
      if (rg.first < 0 && rg.second > 0) dl->AddRectFilled(ImVec2(o.x + lw, std::round(ys(0))), ImVec2(o.x + W, std::round(ys(0)) + 1), fg10);
      for (auto& oc : cap->channels) if (oc.from == ch->id) { float ty = std::round(ys(oc.level)) + 0.5f; for (float x = lw; x < W; x += 9 * k) dl->AddLine(ImVec2(o.x + x, ty), ImVec2(o.x + std::min(x + 5 * k, W), ty), fg40); }
      ImU32 col = col32(ink(ch->color, light)); double visible = plotW() * spp; pts.clear();
      if (visible <= 2 * plotW()) {
        long long s0 = std::max(0LL, (long long)std::floor(start)), s1 = std::min(n, (long long)std::ceil(start + visible) + 2);
        for (long long s = s0; s < s1; s++) pts.push_back(ImVec2(o.x + xOf((double)s), ys(st.data[(size_t)s])));
        if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.3f * k);
        if (spp < 1.0 / 5) for (auto& q : pts) dl->AddRectFilled(ImVec2(q.x - 1.5f * k, q.y - 1.5f * k), ImVec2(q.x + 1.5f * k, q.y + 1.5f * k), col);
      } else {
        for (int i = 0; i < (int)plotW(); i++) {
          long long a = (long long)std::floor(start + i * spp), b = (long long)std::floor(start + (i + 1) * spp);
          if (b <= a) b = a + 1;
          if (a >= n || b <= 0) continue;
          float lo, hi; st.range(std::max(0LL, a), std::min(n, b), lo, hi);
          float y1 = ys(hi), y2 = ys(lo), px = o.x + lw + i + 0.5f;
          pts.push_back(ImVec2(px, y1)); pts.push_back(ImVec2(px, std::max(y2, y1 + 1)));
        }
        if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, 1.3f * k);
      }
    } else if (r.list) {
      const auto& list = *r.list; float X = lw;
      dl->AddRectFilled(ImVec2(o.x + X, ry), ImVec2(o.x + W, ry + r.h - 1), col32(T.FG, 0.025f));
      double vs = start, ve = start + plotW() * spp;
      size_t lo = 0, hi = list.size();
      while (lo < hi) { size_t m = (lo + hi) / 2; if (list[m].s < vs) lo = m + 1; else hi = m; }
      size_t i = lo > 0 ? lo - 1 : 0;
      while (i > 0 && list[i - 1].e > vs && lo - i < 64) i--;
      float top = ry + 2 * k, h = r.h - 5 * k; int lastX = -1; float CW = mono->CalcTextSizeA(fsM, FLT_MAX, 0, "0").x;
      for (; i < list.size(); i++) {
        const Ann& a = list[i];
        if (a.s > ve) break;
        if (a.e < vs) continue;
        float x0 = xOf((double)a.s), x1 = xOf((double)a.e), w = x1 - x0;
        ImU32 c = col32(decColour(r.hue, a.k));
        if (w < 2) {
          if ((int)std::floor(x0) == lastX) continue;
          lastX = (int)std::floor(x0);
          dl->AddRectFilled(ImVec2(o.x + std::floor(x0), top), ImVec2(o.x + std::floor(x0) + std::max(1.0f, std::ceil(w)), top + h), c);
          continue;
        }
        float cx0 = std::max(x0, X - 2), cx1 = std::min(x1, W + 2);
        dl->AddRectFilled(ImVec2(o.x + x0 + 0.5f, top), ImVec2(o.x + x0 + 0.5f + w - 1, top + h), c, std::min(4 * k, w / 3));
        float tx0 = std::max(cx0, X) + 4 * k, avail = std::min(cx1, W) - 4 * k - tx0, sw = 0;
        if (a.col >= 0 && avail > 18 * k) {
          dl->AddRectFilled(ImVec2(o.x + tx0, top + 3 * k), ImVec2(o.x + tx0 + h - 6 * k, top + h - 3 * k), col32((unsigned)a.col));
          dl->AddRect(ImVec2(o.x + tx0, top + 3 * k), ImVec2(o.x + tx0 + h - 6 * k, top + h - 3 * k), IM_COL32(255, 255, 255, 128));
          sw = h - 2 * k; tx0 += sw; avail -= sw;
        }
        if (avail < CW) continue;
        // character counts (UTF-8 aware)
        auto chars = [](const S& s) { size_t n2 = 0; for (unsigned char c2 : s) if ((c2 & 0xC0) != 0x80) n2++; return n2; };
        S txt; size_t tl = chars(a.t), sl = chars(a.sh);
        if (tl * CW <= avail) txt = a.t;
        else if (sl * CW <= avail) txt = a.sh;
        else {
          size_t keep = (size_t)std::max(0.0f, std::floor(avail / CW) - 1), pos = 0, cnt = 0;
          while (pos < a.sh.size() && cnt < keep) { unsigned char c2 = a.sh[pos]; pos += c2 < 0x80 ? 1 : c2 < 0xE0 ? 2 : c2 < 0xF0 ? 3 : 4; cnt++; }
          txt = a.sh.substr(0, pos) + "\xE2\x80\xA6";
        }
        if (chars(txt) < 2 && sl > 1) continue;
        float tw = mono->CalcTextSizeA(fsM, FLT_MAX, 0, txt.c_str()).x, mid = (std::max(x0, X) + std::min(x1, W)) / 2 + sw / 2;
        float tx = std::max(tx0, std::min(mid - tw / 2, tx0 + avail - tw));
        dl->AddText(mono, fsM, ImVec2(o.x + tx, top + h / 2 - fsM / 2), IM_COL32_WHITE, txt.c_str());
      }
    }
    dl->PopClipRect();
    // label
    dl->PushClipRect(ImVec2(o.x, std::max(ry, vy0)), ImVec2(o.x + lw, std::min(ry + r.h, vy1)), true);
    dl->AddRectFilled(ImVec2(o.x, ry), ImVec2(o.x + lw, ry + r.h), col32(T.LABEL_BG));
    dl->AddRectFilled(ImVec2(o.x, ry + 3 * k), ImVec2(o.x + 3 * k, ry + r.h - 3 * k), col32(ink(r.color, light)));
    float fs = r.kind == 'D' ? 11 * k : (r.kind != 'd' && r.kind != 'a' && r.h < 24 * k) ? 11 * k : fsS;
    S name = r.name; float maxw = lw - 14 * k;
    if (sans->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str()).x > maxw) {
      const S ell = "\xE2\x80\xA6";
      while (!name.empty() && sans->CalcTextSizeA(fs, FLT_MAX, 0, (name + ell).c_str()).x > maxw) {
        do name.pop_back(); while (!name.empty() && ((unsigned char)name.back() & 0xC0) == 0x80);
        if (!name.empty() && (unsigned char)name.back() >= 0xC0) name.pop_back();
      }
      name += ell;
    }
    bool isDec = r.kind != 'd' && r.kind != 'a';
    dl->AddText(sans, fs, ImVec2(o.x + 9 * k, ry + r.h / 2 - fs / 2 + (r.kind == 'a' ? -8 * k : 0)), col32(isDec ? T.DIM : T.TEXT), name.c_str());
    if (r.kind == 'a') { auto rg = analogRange(r.ch); S t = fmtVr(rg.second) + " \xE2\x80\xA6 " + fmtVr(rg.first); dl->AddText(mono, fsM, ImVec2(o.x + 9 * k, ry + r.h / 2 + 9 * k - fsM / 2), col32(T.DIM), t.c_str()); }
    if ((int)ri == hoverRow) dl->AddRectFilled(ImVec2(o.x, ry), ImVec2(o.x + lw, ry + r.h), fg05);
    dl->PopClipRect();
    dl->AddRectFilled(ImVec2(o.x, ry + r.h - 1), ImVec2(o.x + W, ry + r.h), fg05);
    y += r.h;
  }
  // trigger, cursors, hover
  auto vline = [&](double s, ImU32 c, bool dashed) {
    float x = std::round(xOf(s)) + 0.5f;
    if (x < lw || x > W) return;
    float a = std::max(o.y, vy0), b = std::min(o.y + H, vy1);
    if (!dashed) dl->AddLine(ImVec2(o.x + x, a), ImVec2(o.x + x, b), c);
    else for (float yy = a; yy < b; yy += 7 * k) dl->AddLine(ImVec2(o.x + x, yy), ImVec2(o.x + x, std::min(yy + 4 * k, b)), c);
  };
  if (cap->trigger >= 0) vline((double)cap->trigger, col32(T.TRIG), true);
  for (int i = 0; i < 2; i++) if (cur[i] >= 0) vline(cur[i], col32(T.CUR[i]), false);
  if (hover >= 0) vline(hover, col32(T.FG, 0.35f), true);
}
void View::drawRuler(ImDrawList* dl, ImVec2 o, float h) {
  const VTheme& T = vt(light); ImFont* mono = app::fontMono; float fs = 11.5f * k;
  dl->AddRectFilled(o, ImVec2(o.x + W, o.y + h), col32(T.RULER));
  dl->AddRectFilled(o, ImVec2(o.x + lw, o.y + h), col32(T.LABEL_BG));
  if (!cap) return;
  dl->AddText(mono, fs, ImVec2(o.x + 9 * k, o.y + h / 2 - fs / 2), col32(T.DIM), cap->trigger >= 0 ? "t = 0: trigger" : "time");
  double rate = cap->rate, tpp = spp / rate, target = 110 * k * tpp, p = std::pow(10, std::floor(std::log10(target))), step = p;
  for (double m : { 1.0, 2.0, 5.0, 10.0 }) if (m * p >= target) { step = m * p; break; }
  double t0 = timeOf(start), t1 = timeOf(start + plotW() * spp);
  dl->PushClipRect(ImVec2(o.x + lw, o.y), ImVec2(o.x + W, o.y + h), true);
  for (double t = std::ceil(t0 / step) * step; t <= t1 + step * 0.001; t += step) {
    double s = (cap->trigger >= 0 ? cap->trigger : 0) + t * rate; float x = std::round(xOf(s)) + 0.5f;
    if (x < lw) continue;
    dl->AddLine(ImVec2(o.x + x, o.y + h - 7 * k), ImVec2(o.x + x, o.y + h), col32(T.FG, 0.25f));
    S txt = fmtTime(std::fabs(t) < step * 1e-6 ? 0 : t); float w = mono->CalcTextSizeA(fs, FLT_MAX, 0, txt.c_str()).x;
    if (x + 4 * k + w < W) dl->AddText(mono, fs, ImVec2(o.x + x + 4 * k, o.y + h / 2 - 2 * k - fs / 2), col32(T.TEXT), txt.c_str());
  }
  auto mark = [&](double s, unsigned c, const char* label) {
    float x = xOf(s);
    if (x < lw - 1 || x > W + 1) return;
    dl->AddTriangleFilled(ImVec2(o.x + x - 6 * k, o.y), ImVec2(o.x + x + 6 * k, o.y), ImVec2(o.x + x, o.y + 8 * k), col32(c));
    dl->AddText(app::fontBold, 10.5f * k, ImVec2(o.x + std::min(x + 6 * k, W - 10 * k), o.y + h - 6 * k - 10.5f * k), col32(c), label);
  };
  if (cap->trigger >= 0) mark((double)cap->trigger, T.TRIG, "T");
  if (cur[0] >= 0) mark(cur[0], T.CUR[0], "A");
  if (cur[1] >= 0) mark(cur[1], T.CUR[1], "B");
  dl->PopClipRect();
}
void View::drawOver(ImDrawList* dl, ImVec2 o, float h) {
  const VTheme& T = vt(light);
  dl->AddRectFilled(o, ImVec2(o.x + W, o.y + h), col32(T.RULER));
  dl->AddRectFilled(o, ImVec2(o.x + lw, o.y + h), col32(T.LABEL_BG));
  float fs = 11.5f * k;
  dl->AddText(app::fontReg, fs, ImVec2(o.x + 9 * k, o.y + h / 2 - fs / 2), col32(T.DIM), "overview");
  if (!cap) return;
  long long n = (long long)cap->n; int pw = (int)plotW(); float X = lw;
  Channel* dch = nullptr; Channel* ach = nullptr;
  for (auto& c : cap->channels) { if (c.visible && c.kind == 'd' && !dch) dch = &c; if (c.visible && c.kind == 'a' && !ach) ach = &c; }
  if (overCache.cap != cap || overCache.w != pw) {
    overCache.act.assign(pw, 0);
    for (int x = 0; x < pw; x++) {
      long long a = (long long)std::floor((double)x * n / pw), b = std::max(a + 1, (long long)std::floor((double)(x + 1) * n / pw));
      if (dch) { uint32_t A, O; dch->ws->range(a, b, A, O); overCache.act[x] = (A ^ O) ? 1.0f : 0.0f; }
      else if (ach) { float lo, hi; ach->as->range(a, b, lo, hi); overCache.act[x] = (hi - lo) / ((ach->as->max - ach->as->min) ? (ach->as->max - ach->as->min) : 1); }
    }
    overCache.cap = cap; overCache.w = pw;
  }
  for (int x = 0; x < pw; x++) if (overCache.act[x] > 0) { float hh = std::max(2 * k, std::min(1.0f, overCache.act[x]) * (h - 6 * k)); dl->AddRectFilled(ImVec2(o.x + X + x, o.y + h / 2 - hh / 2), ImVec2(o.x + X + x + 1, o.y + h / 2 + hh / 2), T.OVERFILL); }
  float v0 = (float)(X + start / n * pw), v1 = (float)(X + (start + pw * spp) / n * pw);
  dl->AddRectFilled(ImVec2(o.x + v0, o.y + 1), ImVec2(o.x + v0 + std::max(2.0f, v1 - v0), o.y + h - 1), col32(T.FG, 0.13f));
  dl->AddRect(ImVec2(o.x + std::round(v0), o.y + 1), ImVec2(o.x + std::round(v0) + std::max(2.0f, std::round(v1 - v0)), o.y + h - 1), col32(T.FG, 0.55f));
}

bool View::measure(Channel* ch, double s, Pulse& p) const {
  const auto& e = ch->ws->edges(ch->bit); long long n = (long long)cap->n;
  if (s < 0 || s >= n) return false;
  size_t i = lowerBound(e, (long long)std::floor(s) + 1);
  long long a = i > 0 ? e[i - 1] : -1, b = i < e.size() ? e[i] : -1; int level = cap->bitAt(*ch, (long long)std::floor(s));
  p = { level, a >= 0 && b >= 0 ? b - a : -1, -1, -1 };
  long long c2 = i + 1 < e.size() ? e[i + 1] : -1, z = i > 1 ? e[i - 2] : -1;
  if (a >= 0 && c2 >= 0) { p.period = c2 - a; p.high = level ? b - a : c2 - b; }
  else if (z >= 0 && b >= 0) { p.period = b - z; p.high = level ? b - a : a - z; }
  return true;
}
int View::rowAt(float y, float* rowY) const {
  float acc = 0;
  for (size_t i = 0; i < rows.size(); i++) { if (y >= acc && y < acc + rows[i].h) { if (rowY) *rowY = acc; return (int)i; } acc += rows[i].h; }
  return -1;
}
const Ann* View::annAt(const Row& r, double s) const {
  if (!r.list) return nullptr;
  const auto& list = *r.list; size_t lo = 0, hi = list.size();
  while (lo < hi) { size_t m = (lo + hi) / 2; if (list[m].s <= s) lo = m + 1; else hi = m; }
  for (long long i = (long long)lo - 1; i >= 0 && i >= (long long)lo - 8; i--) if (list[i].s <= s && list[i].e >= s) return &list[i];
  return nullptr;
}
double View::snap(const Row* r, double s) const {
  if (!r || r->kind != 'd') return s;
  const auto& e = r->ch->ws->edges(r->ch->bit); size_t i = lowerBound(e, (long long)std::ceil(s)); double best = s, bd = 7 * k * spp;
  for (long long q : { (long long)i - 1, (long long)i }) if (q >= 0 && q < (long long)e.size() && std::fabs(e[q] - s) < bd) { bd = std::fabs(e[q] - s); best = e[q]; }
  return best;
}

}  // namespace sa
