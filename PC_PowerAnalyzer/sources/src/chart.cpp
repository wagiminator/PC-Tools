#include "chart.h"
#include "app.h"
#include "num.h"
#include <cmath>
#include <algorithm>
#include <utility>

namespace pa {

const unsigned PALETTE[8] = { 0x1f6fb2, 0xc8323b, 0x2e8b57, 0x8a4fd6, 0xd9822b, 0x00838f, 0xa33d74, 0x5d6470 };
ImU32 rgb(unsigned c, float a) { return IM_COL32((c >> 16) & 255, (c >> 8) & 255, c & 255, (int)(a * 255)); }
unsigned seriesColor(unsigned c, bool dark) {
  if (!dark) return c;
  // lighter on a dark background
  int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
  r = r + (255 - r) * 35 / 100; g = g + (255 - g) * 35 / 100; b = b + (255 - b) * 35 / 100;
  return (unsigned)(r << 16 | g << 8 | b);
}

struct Nice { double lo, hi, step; std::vector<double> ticks; };
static Nice nice(double lo, double hi, int count) {
  if (!(hi > lo)) hi = lo + 1;
  double span = hi - lo, raw = span / (count ? count : 5), p = std::pow(10, std::floor(std::log10(raw))), step = p;
  for (double m : { 1.0, 2.0, 2.5, 5.0, 10.0 }) if (m * p >= raw) { step = m * p; break; }
  double a = std::floor(lo / step + 1e-9) * step, b = std::ceil(hi / step - 1e-9) * step;
  Nice n{ a, b, step, {} };
  for (double v = a; v <= b + step * 1e-6; v += step) n.ticks.push_back(std::round(v * 1e10) / 1e10);
  return n;
}
static S fmtTick(double v, double step) {
  int d = std::max(0, (int)-std::floor(std::log10(step) + 1e-9));
  if (std::fabs(step * std::pow(10, d) - std::round(step * std::pow(10, d))) > 1e-6) d++;
  return num::fixed(v, std::min(d, 4));
}

ChartHover drawChart(ImDrawList* dl, ImVec2 o, ImVec2 size, const ChartStyle& st, const Test& t, const std::vector<ChartSet>& sets, float hoverX) {
  ChartHover hv;
  float k = st.scale, w = size.x, h = size.y;
  ImFont* fr = app::fontReg; ImFont* fb = app::fontBold; float fs = 12 * k;
  auto text = [&](ImFont* f, float x, float y, const S& s, ImU32 c, int ha, int va) {
    ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, s.c_str());
    if (ha == 1) x -= ts.x / 2; else if (ha == 2) x -= ts.x;
    if (va == 1) y -= ts.y / 2;
    dl->AddText(f, fs, ImVec2(o.x + x, o.y + y), c, s.c_str());
  };
  dl->AddRectFilled(o, ImVec2(o.x + w, o.y + h), st.bg);
  bool any = false; for (auto& s : sets) if (!s.rows->empty()) any = true;
  if (!any) {
    float d = 6 * k;
    for (float x = 10 * k; x < w - 10 * k; x += 2 * d) {
      dl->AddLine(ImVec2(o.x + x, o.y + 10 * k), ImVec2(o.x + std::min(x + d, w - 10 * k), o.y + 10 * k), st.grid);
      dl->AddLine(ImVec2(o.x + x, o.y + h - 10 * k), ImVec2(o.x + std::min(x + d, w - 10 * k), o.y + h - 10 * k), st.grid);
    }
    for (float y = 10 * k; y < h - 10 * k; y += 2 * d) {
      dl->AddLine(ImVec2(o.x + 10 * k, o.y + y), ImVec2(o.x + 10 * k, o.y + std::min(y + d, h - 10 * k)), st.grid);
      dl->AddLine(ImVec2(o.x + w - 10 * k, o.y + y), ImVec2(o.x + w - 10 * k, o.y + std::min(y + d, h - 10 * k)), st.grid);
    }
    S msg;
    if (!sets.empty()) msg = "Waiting for the first readings \xE2\x80\xA6";
    else {
      msg = "The readings of the test appear here: ";
      for (size_t i = 0; i < t.y.size(); i++) { S l = t.y[i].label; for (auto& c : l) c = (char)tolower((unsigned char)c); msg += (i ? " and " : "") + l; }
      S xl = t.x.label; for (auto& c : xl) c = (char)tolower((unsigned char)c);
      msg += " over " + xl + ".";
    }
    text(fr, w / 2, h / 2, msg, st.soft, 1, 1);
    return hv;
  }
  bool two = t.y.size() > 1;
  float L = 60 * k, R = (two ? 62 : 18) * k, T = 14 * k, B = 42 * k, pw = w - L - R, ph = h - T - B;
  if (pw < 40 * k || ph < 40 * k) return hv;
  auto xv = [&](const Row& r, size_t i) { return t.x.c < 0 ? (double)i : r[t.x.c] * t.x.scale; };
  // domains
  double xs0 = INFINITY, xs1 = -INFINITY; std::vector<std::pair<double, double>> ys(t.y.size(), { INFINITY, -INFINITY });
  for (auto& d : sets) for (size_t i = 0; i < d.rows->size(); i++) {
    auto& r = (*d.rows)[i]; double x = xv(r, i);
    xs0 = std::min(xs0, x); xs1 = std::max(xs1, x);
    for (size_t q = 0; q < t.y.size(); q++) { double v = r[t.y[q].c] * t.y[q].scale; ys[q].first = std::min(ys[q].first, v); ys[q].second = std::max(ys[q].second, v); }
  }
  if (!std::isfinite(xs0)) { xs0 = 0; xs1 = 1; }
  if (t.x.c >= 0 && !t.x.time && S(t.x.unit) == "mA") xs0 = 0;
  if (t.x.time) xs0 = std::min(xs0, 0.0);
  for (size_t q = 0; q < ys.size(); q++) {
    auto& r = ys[q]; auto& s = t.y[q];
    if (!std::isfinite(r.first)) r = { 0, 1 };
    if (s.zero) r.first = std::min(0.0, r.first);
    double span = r.second - r.first, minSpan = S(s.unit) == "V" ? 0.05 : S(s.unit) == "%" ? 5 : 2;
    if (span < minSpan) { double m = (r.first + r.second) / 2; r = { m - minSpan / 2, m + minSpan / 2 }; if (s.zero && r.first < 0) r = { 0, minSpan }; }
    else if (!s.zero) r = { r.first - span * 0.08, r.second + span * 0.08 };
    else r.second += span * 0.05;
    if (!std::isnan(s.max) && r.second > s.max) r.second = s.max;
  }
  double xf = 1; S xu = t.x.unit;
  if (t.x.time) { if (xs1 >= 7200) { xf = 1.0 / 3600; xu = "h"; } else if (xs1 >= 180) { xf = 1.0 / 60; xu = "min"; } else { xf = 1; xu = "s"; } }
  hv.xf = xf; hv.xu = xu;
  Nice xn = nice(xs0 * xf, xs1 * xf, std::max(3, (int)std::floor(pw / (90 * k))));
  std::vector<Nice> yn;
  for (auto& r : ys) yn.push_back(nice(r.first, r.second, std::max(3, (int)std::floor(ph / (55 * k)))));
  if (two) {   // the second axis gets the same number of lines as the first
    int n0 = (int)yn[0].ticks.size() - 1; auto r1 = ys[1];
    double stp = (r1.second - r1.first) / n0, p = std::pow(10, std::floor(std::log10(stp))), step = p;
    for (double m : { 1.0, 2.0, 2.5, 5.0, 10.0 }) if (m * p >= stp) { step = m * p; break; }
    double lo = std::floor(r1.first / step) * step;
    if (t.y[1].zero && r1.first >= 0) lo = std::max(0.0, lo);
    Nice n{ lo, lo + step * n0, step, {} };
    for (int i = 0; i <= n0; i++) n.ticks.push_back(std::round((lo + i * step) * 1e10) / 1e10);
    yn[1] = n;
  }
  auto X = [&](double v) { return (float)(L + (v * xf - xn.lo) / (xn.hi - xn.lo) * pw); };
  auto Y = [&](size_t q, double v) { return (float)(T + ph - (v - yn[q].lo) / (yn[q].hi - yn[q].lo) * ph); };
  // grid and axes
  for (double v : yn[0].ticks) { float y = std::round(Y(0, v)) + 0.5f; dl->AddLine(ImVec2(o.x + L, o.y + y), ImVec2(o.x + L + pw, o.y + y), st.grid, k); }
  for (double v : xn.ticks) { float x = std::round((float)(L + (v - xn.lo) / (xn.hi - xn.lo) * pw)) + 0.5f; dl->AddLine(ImVec2(o.x + x, o.y + T), ImVec2(o.x + x, o.y + T + ph), st.grid, k); }
  dl->AddRect(ImVec2(o.x + L, o.y + T), ImVec2(o.x + L + pw, o.y + T + ph), st.frame, 0, 0, k);
  bool multi = sets.size() > 1;
  for (size_t q = 0; q < yn.size(); q++) {
    ImU32 c = multi ? st.ink : rgb(seriesColor(t.y[q].color, st.dark));
    for (double v : yn[q].ticks) text(fr, q ? L + pw + 7 * k : L - 7 * k, Y(q, v), fmtTick(v, yn[q].step), c, q ? 0 : 2, 1);
  }
  for (double v : xn.ticks) text(fr, (float)(L + (v - xn.lo) / (xn.hi - xn.lo) * pw), T + ph + 6 * k, fmtTick(v, xn.step), st.soft, 1, 0);
  text(fr, L + pw, T + ph + 23 * k, S(t.x.label) + " [" + xu + "]", st.soft, 2, 0);
  for (size_t q = 0; q < t.y.size(); q++) {
    auto& s = t.y[q]; ImU32 c = multi ? st.ink : rgb(seriesColor(s.color, st.dark));
    S lbl = S(s.label) + " [" + s.unit + "]";
    if (q) text(fb, L + pw - 6 * k, T + 5 * k, lbl, c, 2, 0); else text(fb, L + 6 * k, T + 5 * k, lbl, c, 0, 0);
  }
  // data
  dl->PushClipRect(ImVec2(o.x + L, o.y + T), ImVec2(o.x + L + pw, o.y + T + ph), true);
  std::vector<ImVec2> pts;
  for (size_t di = 0; di < sets.size(); di++) {
    auto& d = sets[di]; const auto& rows = *d.rows;
    for (size_t q = 0; q < t.y.size(); q++) {
      auto& s = t.y[q];
      ImU32 col = rgb(seriesColor(multi ? PALETTE[di % 8] : s.color, st.dark));
      float lw = (d.main ? 2 : 1.6f) * k;
      size_t step = std::max<size_t>(1, (size_t)std::floor(rows.size() / (pw * 2)));
      pts.clear();
      for (size_t i = 0; i < rows.size(); i += step) pts.push_back(ImVec2(o.x + X(xv(rows[i], i)), o.y + Y(q, rows[i][s.c] * s.scale)));
      if (multi && q) {   // dashed: the second value of compared runs
        float dash = 6 * k, gap = 4 * k, acc = 0; bool on = true;
        for (size_t i = 1; i < pts.size(); i++) {
          ImVec2 a = pts[i - 1], b = pts[i]; float len = std::hypot(b.x - a.x, b.y - a.y), pos = 0;
          while (pos < len) {
            float seg = std::min((on ? dash : gap) - acc, len - pos);
            if (on) dl->AddLine(ImVec2(a.x + (b.x - a.x) * pos / len, a.y + (b.y - a.y) * pos / len), ImVec2(a.x + (b.x - a.x) * (pos + seg) / len, a.y + (b.y - a.y) * (pos + seg) / len), col, lw);
            pos += seg; acc += seg;
            if (acc >= (on ? dash : gap) - 1e-3f) { acc = 0; on = !on; }
          }
        }
      } else if (pts.size() > 1) dl->AddPolyline(pts.data(), (int)pts.size(), col, 0, lw);
      else if (pts.size() == 1) dl->AddCircleFilled(pts[0], lw, col);
    }
  }
  // crosshair on the main run
  const ChartSet* main = nullptr; size_t mi = 0;
  for (size_t i = 0; i < sets.size(); i++) if (sets[i].main) { main = &sets[i]; mi = i; break; }
  if (!main && !sets.empty()) { main = &sets[0]; mi = 0; }
  if (hoverX >= 0 && main && !main->rows->empty()) {
    int best = -1; float bd = INFINITY;
    for (size_t i = 0; i < main->rows->size(); i++) { float dx = std::fabs(X(xv((*main->rows)[i], i)) - hoverX); if (dx < bd) { bd = dx; best = (int)i; } }
    if (best >= 0 && bd < 40 * k) {
      auto& row = (*main->rows)[best]; float hx = X(xv(row, best));
      dl->AddLine(ImVec2(o.x + std::round(hx) + 0.5f, o.y + T), ImVec2(o.x + std::round(hx) + 0.5f, o.y + T + ph), st.cross, k);
      for (size_t q = 0; q < t.y.size(); q++) {
        ImU32 c = rgb(seriesColor(multi ? PALETTE[mi % 8] : t.y[q].color, st.dark));
        dl->AddCircleFilled(ImVec2(o.x + hx, o.y + Y(q, row[t.y[q].c] * t.y[q].scale)), 4 * k, c);
      }
      hv.row = best;
    }
  }
  dl->PopClipRect();
  return hv;
}

}  // namespace pa
