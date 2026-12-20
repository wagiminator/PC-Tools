// Gerber RS-274X and Excellon (port of gerber.js of the browser tools)
#include "gerber.h"
#include "zipio.h"
#include "app.h"
#include <regex>
#include <set>
#include <algorithm>
#include <functional>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <utility>

namespace gerber {

const std::vector<std::pair<std::string, std::string>> LAYERS = {
  { "top-copper", "Top copper" }, { "top-mask", "Top solder mask" }, { "top-silk", "Top silkscreen" },
  { "bottom-copper", "Bottom copper" }, { "bottom-mask", "Bottom solder mask" }, { "bottom-silk", "Bottom silkscreen" },
  { "outline", "Board outline" }, { "drill", "Drill holes" },
  { "top-paste", "Top paste (not shown)" }, { "bottom-paste", "Bottom paste (not shown)" },
  { "inner", "Inner copper (not shown)" }, { "ignore", "Not used" } };
const char* layerName(const std::string& t) { for (auto& l : LAYERS) if (l.first == t) return l.second.c_str(); return "Not used"; }

const MaskColor MASK_COLORS[7] = {
  { "green", "Green", { 20, 92, 44 }, { 44, 128, 62 }, 0 }, { "purple", "Purple", { 64, 28, 100 }, { 98, 52, 138 }, 0 },
  { "red", "Red", { 160, 24, 24 }, { 196, 52, 44 }, 0 }, { "yellow", "Yellow", { 212, 178, 30 }, { 232, 204, 70 }, 0 },
  { "blue", "Blue", { 18, 54, 132 }, { 40, 88, 168 }, 0 }, { "white", "White", { 236, 236, 232 }, { 246, 246, 242 }, 1 },
  { "black", "Black", { 22, 22, 24 }, { 44, 44, 48 }, 0 } };
const uint8_t SILK_COLORS[2][3] = { { 246, 246, 244 }, { 20, 20, 20 } };
const Finish FINISHES[3] = { { "tin", "HASL (tin)", { 196, 198, 204 } }, { "gold", "ENIG (gold)", { 222, 186, 92 } }, { "copper", "Bare copper", { 200, 118, 70 } } };
const uint8_t SUBSTRATE[3] = { 196, 178, 120 };

// ================================================================ layer identification
static std::string lower(std::string s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static std::string trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
static const std::vector<std::pair<std::string, std::regex>>& nameRules() {
  static std::vector<std::pair<std::string, std::regex>> r;
  if (!r.empty()) return r;
  const char* R[][2] = {
    { "ignore", R"(\.(txt|md|pdf|png|jpg|jpeg|csv|xlsx?|ipc|d356|pos|rpt|gbrjob|html?)$)" },
    { "top-paste", R"(\.gtp$|f[._-]paste|toppaste|top[._-]?paste|paste[._-]?top|\.crc$|\.tsp$|tcream)" },
    { "bottom-paste", R"(\.gbp$|b[._-]paste|bottompaste|bottom[._-]?paste|paste[._-]?bot|\.crs$|\.bsp$|bcream)" },
    { "top-mask", R"(\.gts$|f[._-]mask|topsoldermask|top[._-]?(solder)?mask|(solder)?mask[._-]?top|\.stc$|\.tsm$|\.smt$|stoptop)" },
    { "bottom-mask", R"(\.gbs$|b[._-]mask|bottomsoldermask|bottom[._-]?(solder)?mask|(solder)?mask[._-]?bot|\.sts$|\.bsm$|\.smb$|stopbot)" },
    { "top-silk", R"(\.gto$|f[._-]silk|topsilk|top[._-]?silk|silk(screen)?[._-]?top|\.plc$|\.tsk$|\.sst$|positop)" },
    { "bottom-silk", R"(\.gbo$|b[._-]silk|bottomsilk|bottom[._-]?silk|silk(screen)?[._-]?bot|\.pls$|\.bsk$|\.ssb$|positbot)" },
    { "outline", R"(\.gko$|\.gm\d*$|\.gml$|edge[._-]cuts|outline|boardoutline|profile|\.dim$|\.mil$|\.oln$|\.fab$)" },
    { "drill", R"(\.drl$|\.xln$|\.drd$|\.exc$|\.tap$|\.npt$|\.cnc$|\.ncd$|drill|\.nc$)" },
    { "inner", R"(\.g\d+$|\.gp\d+$|\.gl\d+$|in\d+[._-]cu|inner|\.ly\d+$|\.in\d+$)" },
    { "top-copper", R"(\.gtl$|f[._-]cu([._-]|$)|toplayer|top[._-]?copper|copper[._-]?top|\.cmp$|\.top$|_top\.\w+$)" },
    { "bottom-copper", R"(\.gbl$|b[._-]cu([._-]|$)|bottomlayer|bottom[._-]?copper|copper[._-]?bot|\.sol$|\.sld$|\.bot$|_bottom\.\w+$)" } };
  for (auto& x : R) r.push_back({ x[0], std::regex(x[1], std::regex::ECMAScript | std::regex::optimize) });
  return r;
}
std::string identify(const std::string& name, const std::string& text) {
  std::string head = text.substr(0, 4000);
  // Excellon by content: a line starting with M48 near the top (after comments)
  {
    std::string h = head.substr(0, 600);
    size_t p = 0; int ln = 0;
    while (p < h.size()) {
      size_t e = h.find('\n', p); if (e == std::string::npos) e = h.size();
      std::string l = trim(h.substr(p, e - p));
      if (l.rfind("M48", 0) == 0 && (p < 200 || ln < 40)) return "drill";
      p = e + 1; ln++;
    }
  }
  size_t ff = head.find("%TF.FileFunction,");
  if (ff != std::string::npos) {
    size_t a = ff + 17, e = head.find_first_of("*%", a);
    std::vector<std::string> f;
    std::string v = head.substr(a, e == std::string::npos ? std::string::npos : e - a);
    size_t p = 0;
    while (true) { size_t c = v.find(',', p); f.push_back(lower(trim(v.substr(p, c == std::string::npos ? std::string::npos : c - p)))); if (c == std::string::npos) break; p = c + 1; }
    auto has = [&](const char* x) { return std::find(f.begin(), f.end(), x) != f.end(); };
    std::string f1 = f.size() > 1 ? f[1] : "";
    if (f[0] == "copper") return has("top") ? "top-copper" : has("bot") ? "bottom-copper" : "inner";
    if (f[0] == "soldermask") return f1 == "top" ? "top-mask" : "bottom-mask";
    if (f[0] == "legend") return f1 == "top" ? "top-silk" : "bottom-silk";
    if (f[0] == "paste") return f1 == "top" ? "top-paste" : "bottom-paste";
    if (f[0] == "profile") return "outline";
    if (f[0] == "plated" || f[0] == "nonplated") return "drill";
    return "ignore";
  }
  std::string n = lower(name);
  for (auto& r : nameRules()) if (std::regex_search(n, r.second)) return r.first;
  return "ignore";
}
bool isGerber(const std::string& text) {
  static std::regex a(R"(%FS[LTD]?[AI]?X\d\dY\d\d)", std::regex::icase), b(R"(%MO(IN|MM))");
  std::string h = text.substr(0, 20000);
  return std::regex_search(h, a) || std::regex_search(h, b);
}

// ================================================================ geometry helpers
static Pts arcPoints(double x0, double y0, double x1, double y1, double cx, double cy, bool cw, bool full) {
  double r = std::hypot(x0 - cx, y0 - cy), r1 = std::hypot(x1 - cx, y1 - cy);
  double a0 = std::atan2(y0 - cy, x0 - cx), a1 = std::atan2(y1 - cy, x1 - cx);
  double sweep = a1 - a0;
  if (cw) { if (sweep >= 0) sweep -= 2 * M_PI; } else if (sweep <= 0) sweep += 2 * M_PI;
  if (full) sweep = cw ? -2 * M_PI : 2 * M_PI;
  int n = (int)std::max(4.0, std::min(720.0, std::ceil(std::fabs(sweep) * std::max(r, r1) / 0.02)));
  Pts pts;
  for (int i = 1; i <= n; i++) { double t = (double)i / n, a = a0 + sweep * t, rr = r + (r1 - r) * t; pts.push_back({ cx + rr * std::cos(a), cy + rr * std::sin(a) }); }
  pts.back() = full ? Pt{ x0, y0 } : Pt{ x1, y1 };
  return pts;
}
static Pts hull(Pts p) {
  std::sort(p.begin(), p.end(), [](const Pt& a, const Pt& b) { return a.x != b.x ? a.x < b.x : a.y < b.y; });
  if (p.size() < 3) return p;
  auto cross = [](const Pt& o, const Pt& a, const Pt& b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
  Pts lo, up;
  for (auto& q : p) { while (lo.size() >= 2 && cross(lo[lo.size() - 2], lo.back(), q) <= 0) lo.pop_back(); lo.push_back(q); }
  for (int i = (int)p.size() - 1; i >= 0; i--) { auto& q = p[i]; while (up.size() >= 2 && cross(up[up.size() - 2], up.back(), q) <= 0) up.pop_back(); up.push_back(q); }
  lo.pop_back(); up.pop_back();
  lo.insert(lo.end(), up.begin(), up.end());
  return lo;
}
static double area(const Pts& p) { double a = 0; for (size_t i = 0; i < p.size(); i++) { const Pt& u = p[i]; const Pt& v = p[(i + 1) % p.size()]; a += u.x * v.y - v.x * u.y; } return a; }
static void polyPath(BLPath& path, const Pts& pts, bool reverse = false) {
  if (pts.empty()) return;
  if (!reverse) { path.move_to(pts[0].x, pts[0].y); for (size_t i = 1; i < pts.size(); i++) path.line_to(pts[i].x, pts[i].y); }
  else { size_t n = pts.size(); path.move_to(pts[n - 1].x, pts[n - 1].y); for (size_t i = n - 1; i-- > 0;) path.line_to(pts[i].x, pts[i].y); }
  path.close();
}
// like canvas: moveTo(x + r, y); arc(x, y, r, 0, 2π, reverse)
static void circlePath(BLPath& path, double x, double y, double r, bool reverse = false) {
  path.move_to(x + r, y);
  path.arc_to(x, y, r, r, 0, reverse ? -2 * M_PI : 2 * M_PI, false);
  path.close();
}
static Pts rot(Pts pts, double deg) {
  if (!deg) return pts;
  double a = deg * M_PI / 180, c = std::cos(a), s = std::sin(a);
  for (auto& p : pts) { double x = p.x * c - p.y * s, y = p.x * s + p.y * c; p.x = x; p.y = y; }
  return pts;
}

// ================================================================ aperture macros
static double evalExpr(const std::string& expr, const std::vector<double>& vars) {
  std::string s;
  for (char c : expr) if (!isspace((unsigned char)c)) s += (c == 'x' || c == 'X') ? '*' : c;
  size_t i = 0;
  std::function<double()> add, mul, num;
  num = [&]() -> double {
    if (i < s.size() && s[i] == '(') { i++; double v = add(); i++; return v; }
    if (i < s.size() && s[i] == '-') { i++; return -num(); }
    if (i < s.size() && s[i] == '+') { i++; return num(); }
    if (i < s.size() && s[i] == '$') {
      size_t j = i + 1; while (j < s.size() && isdigit((unsigned char)s[j])) j++;
      int k = atoi(s.substr(i + 1, j - i - 1).c_str());
      double v = k >= 0 && k < (int)vars.size() ? vars[k] : 0; i = j; return v;
    }
    size_t j = i; while (j < s.size() && (isdigit((unsigned char)s[j]) || s[j] == '.')) j++;
    std::string t = s.substr(i, j - i); i = j;
    if (t.empty()) return 0;
    char* e; double v = strtod(t.c_str(), &e); return e == t.c_str() ? 0 : v;
  };
  mul = [&]() { double v = num(); while (i < s.size() && (s[i] == '*' || s[i] == '/')) { char op = s[i++]; double w = num(); v = op == '*' ? v * w : v / w; } return v; };
  add = [&]() { double v = mul(); while (i < s.size() && (s[i] == '+' || s[i] == '-')) { char op = s[i++]; double w = mul(); v = op == '+' ? v + w : v - w; } return v; };
  return add();
}
struct Shape { bool circle; double cx, cy, r; Pts pts; bool exp; };
static std::vector<std::string> split(const std::string& s, char c) {
  std::vector<std::string> r; size_t p = 0;
  while (true) { size_t e = s.find(c, p); r.push_back(s.substr(p, e == std::string::npos ? std::string::npos : e - p)); if (e == std::string::npos) break; p = e + 1; }
  return r;
}
static std::vector<Shape> macroShapes(const std::vector<std::string>& blocks, const std::vector<double>& params, double k) {
  std::vector<double> vars(1, 0); vars.insert(vars.end(), params.begin(), params.end());
  std::vector<Shape> shapes;
  for (auto& raw : blocks) {
    std::string b = trim(raw);
    if (b.empty() || b[0] == '0') continue;
    if (b[0] == '$') {
      size_t eq = b.find('=');
      if (eq != std::string::npos) {
        int n = atoi(b.substr(1, eq - 1).c_str());
        if (n >= 0 && n < 10000) { if ((int)vars.size() <= n) vars.resize(n + 1, 0); vars[n] = evalExpr(b.substr(eq + 1), vars); }
      }
      continue;
    }
    std::vector<double> f;
    for (auto& e : split(b, ',')) f.push_back(evalExpr(e, vars));
    auto F = [&](size_t i) { return i < f.size() ? f[i] : 0.0; };
    int code = (int)F(0); bool exp = F(1) != 0;
    if (code == 1) {
      Pts c = rot({ { F(3) * k, F(4) * k } }, F(5));
      shapes.push_back({ true, c[0].x, c[0].y, F(2) * k / 2, {}, exp });
    } else if (code == 20 || code == 2) {
      double w = F(2) * k, x0 = F(3) * k, y0 = F(4) * k, x1 = F(5) * k, y1 = F(6) * k;
      double len = std::hypot(x1 - x0, y1 - y0); if (!len) len = 1;
      double nx = -(y1 - y0) / len * w / 2, ny = (x1 - x0) / len * w / 2;
      shapes.push_back({ false, 0, 0, 0, rot({ { x0 + nx, y0 + ny }, { x1 + nx, y1 + ny }, { x1 - nx, y1 - ny }, { x0 - nx, y0 - ny } }, F(7)), exp });
    } else if (code == 21) {
      double w = F(2) * k / 2, h = F(3) * k / 2, cx = F(4) * k, cy = F(5) * k;
      shapes.push_back({ false, 0, 0, 0, rot({ { cx - w, cy - h }, { cx + w, cy - h }, { cx + w, cy + h }, { cx - w, cy + h } }, F(6)), exp });
    } else if (code == 22) {
      double w = F(2) * k, h = F(3) * k, x = F(4) * k, y = F(5) * k;
      shapes.push_back({ false, 0, 0, 0, rot({ { x, y }, { x + w, y }, { x + w, y + h }, { x, y + h } }, F(6)), exp });
    } else if (code == 4) {
      int n = (int)F(2); Pts pts;
      for (int i = 0; i <= n; i++) pts.push_back({ F(3 + 2 * i) * k, F(4 + 2 * i) * k });
      shapes.push_back({ false, 0, 0, 0, rot(pts, F(5 + 2 * n)), exp });
    } else if (code == 5) {
      int n = (int)F(2); double cx = F(3) * k, cy = F(4) * k, r = F(5) * k / 2; Pts pts;
      for (int i = 0; i < n; i++) { double a = 2 * M_PI * i / n; pts.push_back({ cx + r * std::cos(a), cy + r * std::sin(a) }); }
      shapes.push_back({ false, 0, 0, 0, rot(pts, F(6)), exp });
    } else if (code == 6) {
      Pts c = rot({ { F(1) * k, F(2) * k } }, F(9));
      shapes.push_back({ true, c[0].x, c[0].y, F(3) * k / 2, {}, true });
    } else if (code == 7) {
      Pts c = rot({ { F(1) * k, F(2) * k } }, F(6));
      shapes.push_back({ true, c[0].x, c[0].y, F(3) * k / 2, {}, true });
      shapes.push_back({ true, c[0].x, c[0].y, F(4) * k / 2, {}, false });
    }
  }
  return shapes;
}

// ================================================================ Gerber parser
struct Aperture { char type; std::string name; std::vector<double> p; };
// finds letter followed by [+-]?[\d.]+ ; returns false if absent
static bool word(const std::string& s, char L, std::string& out, size_t from = 0, size_t to = std::string::npos) {
  if (to == std::string::npos) to = s.size();
  for (size_t i = from; i < to; i++) {
    if (s[i] != L) continue;
    size_t j = i + 1;
    if (j < to && (s[j] == '+' || s[j] == '-')) j++;
    size_t d = j;
    while (j < to && (isdigit((unsigned char)s[j]) || s[j] == '.')) j++;
    if (j > d) { out = s.substr(i + 1, j - i - 1); return true; }
  }
  return false;
}
static double pf(const std::string& s) { return strtod(s.c_str(), nullptr); }
static double pint(const std::string& s) {   // parseInt(s, 10)
  size_t i = 0; bool neg = false;
  if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-';
  double v = 0; bool any = false;
  while (i < s.size() && isdigit((unsigned char)s[i])) { v = v * 10 + (s[i++] - '0'); any = true; }
  if (!any) return NAN;
  return neg ? -v : v;
}

Layer parseGerber(const std::string& text) {
  Layer L;
  std::set<std::string> warns;
  std::map<std::string, Aperture> apertures;
  std::map<std::string, std::vector<std::string>> macros;
  double k = 25.4;
  struct { int xi = 2, xd = 4, yi = 2, yd = 4; bool trailing = false, incremental = false; } fmt;
  double x = 0, y = 0; int interp = 1, quadrant = 75, pol = 1, lastD = 2;
  const Aperture* ap = nullptr;
  bool region = false, regionHas = false, hasContour = false;
  Pts contour;
  BLPath regionPath;
  bool hasStroke = false, hasFlash = false;
  Op strokeOp, flashOp; std::string strokeKey, flashKey;
  struct SR { size_t start; int nx, ny; double dx, dy; };
  bool hasSr = false; SR sr{};
  auto& ops = L.ops; auto& bbox = L.bbox;
  auto flushStroke = [&]() { if (hasStroke) { ops.push_back(std::move(strokeOp)); strokeOp = Op(); hasStroke = false; strokeKey.clear(); } };
  auto flushFlash = [&]() { if (hasFlash) { ops.push_back(std::move(flashOp)); flashOp = Op(); hasFlash = false; flashKey.clear(); } };
  auto flushAll = [&]() { flushStroke(); flushFlash(); };
  auto coord = [&](std::string s, bool isX) -> double {
    if (s.find('.') != std::string::npos) return pf(s) * k;
    bool neg = !s.empty() && s[0] == '-';
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) s = s.substr(1);
    int i = isX ? fmt.xi : fmt.yi, d = isX ? fmt.xd : fmt.yd;
    if (fmt.trailing && (int)s.size() < i + d) s.append(i + d - s.size(), '0');
    double v = pint(s) / std::pow(10, d);
    return (neg ? -v : v) * k;
  };
  auto aperturePoints = [&](const Aperture& a, double px, double py) -> Pts {
    auto P = [&](size_t i, double d) { return i < a.p.size() ? a.p[i] : d; };
    if (a.type == 'R' || a.type == 'O') {
      double w = P(0, 0) * k / 2, h = (P(1, 0) ? P(1, 0) : P(0, 0)) * k / 2;
      return { { px - w, py - h }, { px + w, py - h }, { px + w, py + h }, { px - w, py + h } };
    }
    if (a.type == 'P') {
      double r = P(0, 0) * k / 2; int n = (int)(P(1, 0) ? P(1, 0) : 4); double rr = P(2, 0); Pts pts;
      for (int i = 0; i < n; i++) { double t = (rr + 360.0 * i / n) * M_PI / 180; pts.push_back({ px + r * std::cos(t), py + r * std::sin(t) }); }
      return pts;
    }
    return {};
  };
  auto newFlash = [&]() {
    std::string key = std::to_string(pol);
    if (flashKey != key) { flushFlash(); flashOp = Op(); flashOp.pol = pol; flashOp.fill = true; hasFlash = true; flashKey = key; }
  };
  auto flash = [&](const Aperture& a, double px, double py) {
    newFlash();
    BLPath& P = flashOp.path;
    auto A = [&](size_t i) { return i < a.p.size() ? a.p[i] : 0.0; };
    double hole = 0;
    if (a.type == 'C') { double r = A(0) * k / 2; circlePath(P, px, py, r); bbox.add(px, py, r); hole = A(1); }
    else if (a.type == 'R') {
      double w = A(0) * k / 2, h = A(1) * k / 2;
      polyPath(P, { { px - w, py - h }, { px + w, py - h }, { px + w, py + h }, { px - w, py + h } });
      bbox.add(px - w, py - h); bbox.add(px + w, py + h); hole = A(2);
    } else if (a.type == 'O') {
      double w = A(0) * k, h = A(1) * k, r = std::min(w, h) / 2; Pts pts;
      if (w >= h) {
        double dx = w / 2 - r;
        for (int i = 0; i <= 16; i++) { double t = -M_PI / 2 + M_PI * i / 16; pts.push_back({ px + dx + r * std::cos(t), py + r * std::sin(t) }); }
        for (int i = 0; i <= 16; i++) { double t = M_PI / 2 + M_PI * i / 16; pts.push_back({ px - dx + r * std::cos(t), py + r * std::sin(t) }); }
      } else {
        double dy = h / 2 - r;
        for (int i = 0; i <= 16; i++) { double t = M_PI * i / 16; pts.push_back({ px + r * std::cos(t), py + dy + r * std::sin(t) }); }
        for (int i = 0; i <= 16; i++) { double t = M_PI + M_PI * i / 16; pts.push_back({ px + r * std::cos(t), py - dy + r * std::sin(t) }); }
      }
      polyPath(P, pts); bbox.add(px - w / 2, py - h / 2); bbox.add(px + w / 2, py + h / 2); hole = A(2);
    } else if (a.type == 'P') {
      polyPath(P, aperturePoints(a, px, py)); bbox.add(px, py, A(0) * k / 2); hole = A(3);
    } else if (a.type == 'M') {
      auto it = macros.find(a.name);
      if (it == macros.end()) { warns.insert("unknown aperture macro " + a.name); return; }
      for (auto& s : macroShapes(it->second, a.p, k)) {
        if (s.circle) { circlePath(P, px + s.cx, py + s.cy, s.r, !s.exp); bbox.add(px + s.cx, py + s.cy, s.r); }
        else {
          Pts pts = s.pts; for (auto& q : pts) { q.x += px; q.y += py; }
          double ar = area(pts);
          polyPath(P, pts, s.exp ? ar < 0 : ar > 0);
          if (s.exp) for (auto& q : pts) bbox.add(q.x, q.y);
        }
      }
    }
    if (hole) circlePath(P, px, py, hole * k / 2, true);
  };
  auto draw = [&](double x0, double y0, const Pts& pts) {
    Pts seg; seg.push_back({ x0, y0 }); seg.insert(seg.end(), pts.begin(), pts.end());
    L.segments.push_back(seg);
    if (!ap) return;
    if (ap->type == 'C' || ap->type == 'M') {
      double w = ap->type == 'C' && !ap->p.empty() ? ap->p[0] * k : 0;
      char kb[64]; snprintf(kb, sizeof kb, "%d:%.17g", pol, w);
      if (strokeKey != kb) { flushStroke(); strokeOp = Op(); strokeOp.pol = pol; strokeOp.fill = false; strokeOp.width = w; hasStroke = true; strokeKey = kb; }
      strokeOp.path.move_to(x0, y0);
      for (auto& q : pts) { strokeOp.path.line_to(q.x, q.y); bbox.add(q.x, q.y, w / 2); }
      bbox.add(x0, y0, w / 2);
      if (ap->type == 'M') warns.insert("macro aperture used for drawing");
    } else {
      newFlash();
      double px = x0, py = y0;
      for (auto& q : pts) {
        Pts a = aperturePoints(*ap, px, py), b = aperturePoints(*ap, q.x, q.y);
        a.insert(a.end(), b.begin(), b.end());
        Pts h = hull(a);
        polyPath(flashOp.path, h, area(h) < 0);
        for (auto& c : h) bbox.add(c.x, c.y);
        px = q.x; py = q.y;
      }
    }
  };

  // split into commands: extended %...% and word commands ending with *
  struct Cmd { bool ext; std::string s; };
  std::vector<Cmd> cmds;
  {
    size_t i = 0, n = text.size();
    auto strip = [](const std::string& s) { std::string r; r.reserve(s.size()); for (char c : s) if (!isspace((unsigned char)c)) r += c; return r; };
    while (i < n) {
      char c = text[i];
      if (c == '%') {
        size_t j = text.find('%', i + 1); if (j == std::string::npos) break;
        cmds.push_back({ true, strip(text.substr(i + 1, j - i - 1)) });
        i = j + 1;
      } else if (c == '\r' || c == '\n' || c == ' ' || c == '\t') i++;
      else {
        size_t j = text.find('*', i); if (j == std::string::npos) break;
        cmds.push_back({ false, strip(text.substr(i, j - i)) });
        i = j + 1;
      }
    }
  }

  for (auto& cmd : cmds) {
    std::string s = cmd.s;
    if (cmd.ext) {
      std::vector<std::string> blocks;
      for (auto& b : split(s, '*')) if (!b.empty()) blocks.push_back(b);
      if (blocks.empty()) continue;
      if (blocks[0].rfind("AM", 0) == 0) { macros[blocks[0].substr(2)] = std::vector<std::string>(blocks.begin() + 1, blocks.end()); continue; }
      for (auto& b : blocks) {
        if (b.rfind("FS", 0) == 0) {
          static std::regex re(R"(FS([LTD]?)([AI]?)(?:N\d)?(?:G\d)?X(\d)(\d)Y(\d)(\d))");
          std::smatch m;
          if (std::regex_search(b, m, re)) {
            fmt.trailing = m[1] == "T"; fmt.incremental = m[2] == "I";
            fmt.xi = std::stoi(m[3]); fmt.xd = std::stoi(m[4]); fmt.yi = std::stoi(m[5]); fmt.yd = std::stoi(m[6]);
          }
        } else if (b.rfind("MO", 0) == 0) k = b.rfind("MOMM", 0) == 0 ? 1 : 25.4;
        else if (b.rfind("AD", 0) == 0) {
          static std::regex re(R"(^ADD(\d+)([A-Za-z_.$][^,]*)(?:,(.*))?$)");
          std::smatch m;
          if (!std::regex_match(b, m, re)) continue;
          Aperture a;
          std::string t = m[2];
          if (m[3].matched) {
            std::string ps = m[3]; size_t p = 0;
            while (true) { size_t e = ps.find_first_of("Xx", p); a.p.push_back(pf(ps.substr(p, e == std::string::npos ? std::string::npos : e - p))); if (e == std::string::npos) break; p = e + 1; }
          }
          if (t == "C" || t == "R" || t == "O" || t == "P") a.type = t[0]; else { a.type = 'M'; a.name = t; }
          apertures[m[1]] = a;
        } else if (b.rfind("LP", 0) == 0) { flushAll(); pol = b.size() > 2 && b[2] == 'C' ? 0 : 1; }
        else if (b.rfind("SR", 0) == 0) {
          flushAll();
          if (hasSr) {
            std::vector<Op> blockOps(std::make_move_iterator(ops.begin() + sr.start), std::make_move_iterator(ops.end()));
            ops.resize(sr.start);
            for (int ix = 0; ix < sr.nx; ix++) for (int iy = 0; iy < sr.ny; iy++)
              for (auto& o : blockOps) { Op c; c.pol = o.pol; c.fill = o.fill; c.width = o.width; c.path.add_path(o.path, BLPoint(ix * sr.dx, iy * sr.dy)); ops.push_back(std::move(c)); }
            double bx = bbox.x1, by = bbox.y1;
            bbox.add(bx + (sr.nx - 1) * sr.dx, by + (sr.ny - 1) * sr.dy);
            hasSr = false;
          }
          static std::regex re(R"(SRX(\d+)Y(\d+)I([\d.]+)J([\d.]+))");
          std::smatch m;
          if (std::regex_search(b, m, re) && (std::stoi(m[1]) > 1 || std::stoi(m[2]) > 1)) {
            hasSr = true; sr = { ops.size(), std::stoi(m[1]), std::stoi(m[2]), pf(m[3]) * k, pf(m[4]) * k };
          }
        } else if (b.rfind("LM", 0) == 0 || b.rfind("LR", 0) == 0 || b.rfind("LS", 0) == 0) {
          static std::regex ok(R"(^LMN|^LR0(\.0*)?$|^LS1(\.0*)?$)");
          if (!std::regex_search(b, ok)) warns.insert("mirroring/rotation/scaling (" + b.substr(0, 2) + ") is not supported");
        } else if (b.rfind("IPNEG", 0) == 0) warns.insert("negative image polarity is not supported");
      }
      continue;
    }
    if (s.empty()) continue;
    if (s.rfind("G04", 0) == 0 || s.rfind("G4", 0) == 0) continue;
    if (s.rfind("M02", 0) == 0 || s.rfind("M00", 0) == 0) break;
    // G codes at the start: /^G0?(\d+)/
    while (s.size() >= 2 && s[0] == 'G' && isdigit((unsigned char)s[1])) {
      size_t j = 1; while (j < s.size() && isdigit((unsigned char)s[j])) j++;
      int g = atoi(s.substr(1, j - 1).c_str());
      if (g == 1 || g == 2 || g == 3) interp = g;
      else if (g == 74 || g == 75) quadrant = g;
      else if (g == 36) { flushAll(); region = true; regionPath = BLPath(); regionHas = false; hasContour = false; contour.clear(); }
      else if (g == 37) {
        if (hasContour && contour.size() > 2) L.segments.push_back(contour);
        if (regionHas) { Op o; o.path = regionPath; o.pol = pol; o.fill = true; ops.push_back(std::move(o)); }
        region = false; regionPath = BLPath(); hasContour = false; contour.clear();
      } else if (g == 70) k = 25.4;
      else if (g == 71) k = 1;
      else if (g == 90) fmt.incremental = false;
      else if (g == 91) fmt.incremental = true;
      s = s.substr(j);
    }
    if (s.empty()) continue;
    // D code at the end: /D0*(\d+)$/
    int d = -1;
    {
      size_t e = s.size(), j = e;
      while (j > 0 && isdigit((unsigned char)s[j - 1])) j--;
      if (j < e && j > 0 && s[j - 1] == 'D') d = atoi(s.substr(j).c_str());
    }
    if (d >= 10) {
      auto it = apertures.find(std::to_string(d));
      ap = it == apertures.end() ? nullptr : &it->second;
      if (!ap) warns.insert("undefined aperture D" + std::to_string(d));
      continue;
    }
    std::string sx, sy, si, sj;
    bool hx = word(s, 'X', sx), hy = word(s, 'Y', sy), hi = word(s, 'I', si), hj = word(s, 'J', sj);
    if (!hx && !hy && d < 0) continue;
    if (d < 0) d = lastD; else lastD = d;
    double nx = x, ny = y;
    if (fmt.incremental) { if (hx) nx = x + coord(sx, true); if (hy) ny = y + coord(sy, false); }
    else { if (hx) nx = coord(sx, true); if (hy) ny = coord(sy, false); }
    double ii = hi ? coord(si, true) : 0, jj = hj ? coord(sj, false) : 0;
    if (d == 1) {
      Pts pts;
      if (interp == 1) pts.push_back({ nx, ny });
      else {
        bool cw = interp == 2;
        double ccx, ccy;
        if (quadrant == 75) { ccx = x + ii; ccy = y + jj; }
        else {
          double bestErr = INFINITY, btx = x, bty = y;
          for (int sxs : { 1, -1 }) for (int sys : { 1, -1 }) {
            double tx = x + sxs * std::fabs(ii), ty = y + sys * std::fabs(jj);
            double r0 = std::hypot(x - tx, y - ty), r1 = std::hypot(nx - tx, ny - ty);
            double sw = std::atan2(ny - ty, nx - tx) - std::atan2(y - ty, x - tx);
            if (cw) { if (sw > 0) sw -= 2 * M_PI; } else if (sw < 0) sw += 2 * M_PI;
            double err = std::fabs(r0 - r1) + (std::fabs(sw) > M_PI / 2 + 1e-6 ? 1e6 : 0);
            if (err < bestErr) { bestErr = err; btx = tx; bty = ty; }
          }
          ccx = btx; ccy = bty;
        }
        bool full = quadrant == 75 && std::fabs(nx - x) < 1e-9 && std::fabs(ny - y) < 1e-9;
        pts = arcPoints(x, y, nx, ny, ccx, ccy, cw, full);
      }
      if (region) {
        if (!hasContour) { hasContour = true; contour = { { x, y } }; regionPath.move_to(x, y); }
        for (auto& q : pts) { regionPath.line_to(q.x, q.y); contour.push_back(q); bbox.add(q.x, q.y); }
        regionHas = true;
      } else draw(x, y, pts);
    } else if (d == 2) {
      if (region) {
        if (hasContour) { regionPath.close(); if (contour.size() > 2) L.segments.push_back(contour); }
        hasContour = false; contour.clear();
      }
    } else if (d == 3) {
      if (ap && !region) flash(*ap, nx, ny);
    }
    x = nx; y = ny;
  }
  flushAll();
  L.warnings.assign(warns.begin(), warns.end());
  return L;
}

// ================================================================ Excellon parser
Drill parseExcellon(const std::string& text) {
  Drill D;
  double k = 25.4; bool lz = false; int fi = 2, fd = 4; bool fmtSet = false; std::string tool; bool hasTool = false;
  double x = 0, y = 0; bool route = false, down = false, incremental = false;
  auto num = [&](std::string s) -> double {
    if (s.find('.') != std::string::npos) return pf(s) * k;
    bool neg = !s.empty() && s[0] == '-';
    if (!s.empty() && (s[0] == '+' || s[0] == '-')) s = s.substr(1);
    double v;
    if (lz) { if ((int)s.size() < fi + fd) s.append(fi + fd - s.size(), '0'); v = pint(s) / std::pow(10, fd); }
    else v = pint(s) / std::pow(10, fd);
    return (neg ? -v : v) * k;
  };
  static std::regex umRe(R"(^(METRIC|INCH)(?:,(LZ|TZ))?(?:,(0+)\.(0+))?)"), ffRe(R"(FILE_FORMAT\s*=\s*(\d+):(\d+))", std::regex::icase);
  size_t p = 0;
  while (p <= text.size()) {
    size_t e = text.find('\n', p); if (e == std::string::npos) e = text.size();
    std::string l = trim(text.substr(p, e - p));
    p = e + 1;
    if (l.empty()) { if (e >= text.size()) break; continue; }
    if (l[0] == ';') { std::smatch m; if (std::regex_search(l, m, ffRe)) { fi = std::stoi(m[1]); fd = std::stoi(m[2]); fmtSet = true; } continue; }
    std::smatch um;
    if (std::regex_search(l, um, umRe)) {
      k = um[1] == "METRIC" ? 1 : 25.4;
      if (um[2].matched) lz = um[2] == "LZ";
      if (um[3].matched) { fi = (int)um[3].length(); fd = (int)um[4].length(); fmtSet = true; }
      else if (!fmtSet) { if (k == 1) { fi = 3; fd = 3; } else { fi = 2; fd = 4; } }
      continue;
    }
    auto starts = [&](const char* q) { return l.rfind(q, 0) == 0; };
    if (starts("M71")) { k = 1; if (!fmtSet) { fi = 3; fd = 3; } continue; }
    if (starts("M72")) { k = 25.4; if (!fmtSet) { fi = 2; fd = 4; } continue; }
    if (starts("ICI,ON")) { incremental = true; continue; }
    if (l.size() > 1 && l[0] == 'T' && isdigit((unsigned char)l[1])) {
      size_t j = 1; while (j < l.size() && l[j] == '0') j++;
      size_t q = j; while (q < l.size() && isdigit((unsigned char)l[q])) q++;
      if (q == j && j > 1) j--;   // T0 -> "0"
      std::string id = l.substr(j, q - j), rest = l.substr(q);
      std::string c;
      if (word(rest, 'C', c)) D.tools[id] = pf(c) * k;
      tool = id; hasTool = true;
      continue;
    }
    if (starts("G00")) { route = true; down = false; }
    if (starts("M15")) { down = true; continue; }
    if (starts("M16") || starts("M17")) { down = false; continue; }
    if (starts("G05") || starts("G90") || starts("M30") || starts("M00") || starts("%") || starts("M48") || starts("M95")) { if (starts("G05")) route = false; continue; }
    std::string xs, ys;
    if (!word(l, 'X', xs) && !word(l, 'Y', ys)) continue;
    size_t slot = l.find("G85");
    size_t firstEnd = slot == std::string::npos ? l.size() : slot;
    std::string fx, fy;
    bool hfx = word(l, 'X', fx, 0, firstEnd), hfy = word(l, 'Y', fy, 0, firstEnd);
    double nx = hfx ? num(fx) : x, ny = hfy ? num(fy) : y;
    if (incremental) { nx = hfx ? x + num(fx) : x; ny = hfy ? y + num(fy) : y; }
    double d = 0;
    if (hasTool) { auto it = D.tools.find(tool); if (it != D.tools.end()) d = it->second; }
    if (slot != std::string::npos) {
      std::string ex, ey;
      bool hex_ = word(l, 'X', ex, slot + 3), hey = word(l, 'Y', ey, slot + 3);
      double exv = hex_ ? num(ex) : nx, eyv = hey ? num(ey) : ny;
      D.holes.push_back({ nx, ny, exv, eyv, d, true }); D.bbox.add(nx, ny, d / 2); D.bbox.add(exv, eyv, d / 2);
      x = exv; y = eyv; continue;
    }
    if (route) {
      if (starts("G01") && down) { D.holes.push_back({ x, y, nx, ny, d, true }); D.bbox.add(nx, ny, d / 2); }
      x = nx; y = ny; continue;
    }
    D.holes.push_back({ nx, ny, nx, ny, d, false }); D.bbox.add(nx, ny, d / 2);
    x = nx; y = ny;
  }
  return D;
}

// ================================================================ board outline
std::vector<Pts> outlineLoops(const std::vector<Pts>& segments) {
  const double tol = 0.05;
  std::vector<Pts> segs;
  for (auto& s : segments) if (s.size() >= 2) segs.push_back(s);
  std::vector<Pts> loops;
  auto closed = [&](const Pts& p) { return std::hypot(p[0].x - p.back().x, p[0].y - p.back().y) < tol; };
  std::vector<bool> used(segs.size(), false);
  for (size_t i = 0; i < segs.size(); i++) {
    if (used[i]) continue;
    used[i] = true;
    Pts chain = segs[i];
    bool grown = true;
    while (!closed(chain) && grown) {
      grown = false;
      Pt end = chain.back();
      for (size_t j = 0; j < segs.size(); j++) {
        if (used[j]) continue;
        const Pts& s = segs[j];
        if (std::hypot(s[0].x - end.x, s[0].y - end.y) < tol) { chain.insert(chain.end(), s.begin() + 1, s.end()); used[j] = true; grown = true; break; }
        const Pt& e = s.back();
        if (std::hypot(e.x - end.x, e.y - end.y) < tol) { for (size_t q = s.size() - 1; q-- > 0;) chain.push_back(s[q]); used[j] = true; grown = true; break; }
      }
    }
    if (chain.size() > 2 && closed(chain) && std::fabs(area(chain)) > 0.01) loops.push_back(chain);
  }
  return loops;
}

Board buildBoard(const std::vector<File>& files) {
  Board B;
  for (auto& f : files) {
    if (f.type == "ignore" || f.type == "inner" || f.type == "top-paste" || f.type == "bottom-paste") continue;
    if (f.type == "drill") { Drill d = parseExcellon(f.text); B.holes += (int)d.holes.size(); B.drills.push_back(std::move(d)); continue; }
    Layer g = parseGerber(f.text);
    for (auto& w : g.warnings) B.warnings.push_back(f.name + ": " + w);
    if (f.type == "outline") {
      auto l = outlineLoops(g.segments);
      B.loops.insert(B.loops.end(), l.begin(), l.end());
      B.hasOutline = true;
      for (auto& s : g.segments) for (auto& q : s) B.outlineBBox.add(q.x, q.y);
    } else B.layers[f.type].push_back(std::move(g));
  }
  if (!B.loops.empty()) { for (auto& l : B.loops) for (auto& q : l) B.bbox.add(q.x, q.y); }
  else {
    if (B.hasOutline && B.outlineBBox.valid()) B.bbox.merge(B.outlineBBox);
    else {
      for (auto& kv : B.layers) for (auto& g : kv.second) B.bbox.merge(g.bbox);
      for (auto& d : B.drills) B.bbox.merge(d.bbox);
    }
    if (B.bbox.valid()) {
      const BBox& b = B.bbox;
      B.loops = { { { b.x0, b.y0 }, { b.x1, b.y0 }, { b.x1, b.y1 }, { b.x0, b.y1 }, { b.x0, b.y0 } } };
      B.noOutline = true;
    }
  }
  return B;
}

// ================================================================ files
static const char* SHOWN[] = { "top-copper", "top-mask", "top-silk", "bottom-copper", "bottom-mask", "bottom-silk", "outline", "drill" };
bool shownType(const std::string& t) { for (auto s : SHOWN) if (t == s) return true; return false; }
static int order(const std::string& t) { for (int i = 0; i < 8; i++) if (t == SHOWN[i]) return i; return 99; }
std::string readInputs(const std::vector<std::string>& paths, std::vector<Raw>& out) {
  for (auto& p : paths) {
    std::vector<uint8_t> d;
    if (!app::readFile(p, d)) return "\xE2\x80\x9C" + app::baseName(p) + "\xE2\x80\x9D could not be read.";
    if (app::extLower(p) == "zip" || zipio::isZip(d)) {
      std::vector<zipio::Entry> es;
      if (!zipio::read(d, es)) return "\xE2\x80\x9C" + app::baseName(p) + "\xE2\x80\x9D is not a valid ZIP archive.";
      for (auto& e : es) out.push_back({ e.name, std::move(e.data) });
    } else out.push_back({ app::baseName(p), std::move(d) });
  }
  return "";
}
std::vector<File> classify(const std::vector<Raw>& raws) {
  static std::regex skip(R"(\.(zip|pdf|png|jpe?g|gif|bmp|xlsx?|docx?|step|stp|wrl|3mf|stl)$)", std::regex::icase);
  std::vector<File> fs;
  for (auto& r : raws) {
    if (std::regex_search(r.name, skip) || r.data.size() >= 64u * 1024 * 1024) continue;
    File f; f.name = r.name; f.text.assign(r.data.begin(), r.data.end());   // latin1: bytes as they are
    f.type = identify(f.name, f.text);
    fs.push_back(std::move(f));
  }
  std::stable_sort(fs.begin(), fs.end(), [](const File& a, const File& b) {
    int oa = order(a.type), ob = order(b.type);
    if (oa != ob) return oa < ob;
    return lower(a.name) < lower(b.name);
  });
  return fs;
}

// ================================================================ renderer
void drawLayer(BLContext& ctx, const Layer& g, double pxPerMm) {
  ctx.set_fill_style(BLRgba32(0xFFFFFFFF));
  ctx.set_stroke_style(BLRgba32(0xFFFFFFFF));
  ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
  ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
  for (auto& o : g.ops) {
    ctx.set_comp_op(o.pol ? BL_COMP_OP_SRC_OVER : BL_COMP_OP_DST_OUT);
    if (o.fill) { ctx.set_fill_rule(BL_FILL_RULE_NON_ZERO); ctx.fill_path(o.path); }
    else { ctx.set_stroke_width(std::max(o.width, 1.0 / pxPerMm)); ctx.stroke_path(o.path); }
  }
  ctx.set_comp_op(BL_COMP_OP_SRC_OVER);
}
static std::vector<uint8_t> mask(int W, int H, const BLMatrix2D& T, const std::function<void(BLContext&)>& fn) {
  BLImage img(W, H, BL_FORMAT_A8);
  {
    BLContextCreateInfo ci{}; ci.thread_count = 0;
    BLContext ctx(img, ci);
    ctx.clear_all();
    ctx.set_transform(T);
    fn(ctx);
    ctx.end();
  }
  BLImageData d; img.get_data(&d);
  std::vector<uint8_t> m((size_t)W * H);
  for (int y = 0; y < H; y++) memcpy(&m[(size_t)y * W], (const uint8_t*)d.pixel_data + y * d.stride, W);
  return m;
}
Image render(const Board& b, const RenderOpts& o) {
  const BBox& bb = b.bbox; double s = o.scale;
  Image out;
  int W = std::max(1, (int)std::ceil(bb.w() * s)), H = std::max(1, (int)std::ceil(bb.h() * s));
  BLMatrix2D T = o.top ? BLMatrix2D(s, 0, 0, -s, -bb.x0 * s, bb.y1 * s) : BLMatrix2D(-s, 0, 0, -s, bb.x1 * s, bb.y1 * s);
  std::string pre = o.top ? "top-" : "bottom-";
  auto group = [&](const std::string& t) { return [&, t](BLContext& c) { auto it = b.layers.find(t); if (it != b.layers.end()) for (auto& g : it->second) drawLayer(c, g, s); }; };
  auto mBoard = mask(W, H, T, [&](BLContext& c) {
    BLPath p; for (auto& l : b.loops) polyPath(p, l);
    c.set_fill_rule(BL_FILL_RULE_EVEN_ODD); c.set_fill_style(BLRgba32(0xFFFFFFFF)); c.fill_path(p);
  });
  auto mCopper = mask(W, H, T, group(pre + "copper"));
  bool hasMask = b.has(pre + "mask");
  std::vector<uint8_t> mOpen;
  if (hasMask) mOpen = mask(W, H, T, group(pre + "mask"));
  auto mSilk = mask(W, H, T, group(pre + "silk"));
  auto mHoles = mask(W, H, T, [&](BLContext& c) {
    c.set_fill_style(BLRgba32(0xFFFFFFFF)); c.set_stroke_style(BLRgba32(0xFFFFFFFF)); c.set_stroke_caps(BL_STROKE_CAP_ROUND);
    for (auto& d : b.drills) for (auto& h : d.holes) {
      if (h.slot) { c.set_stroke_width(h.d); c.stroke_line(h.x, h.y, h.x1, h.y1); }
      else c.fill_circle(h.x, h.y, h.d / 2);
    }
  });
  const MaskColor& mc = MASK_COLORS[std::clamp(o.mask, 0, 6)];
  const uint8_t* sc = SILK_COLORS[std::clamp(o.silk, 0, 1)];
  const uint8_t* fc = FINISHES[std::clamp(o.finish, 0, 2)].color;
  out.w = W; out.h = H; out.px.assign((size_t)W * H, 0);
  for (size_t i = 0; i < (size_t)W * H; i++) {
    int ab = mBoard[i];
    if (!ab) continue;
    double c = mCopper[i] / 255.0, open = hasMask ? mOpen[i] / 255.0 : 0, cover = 1 - open;
    double sl = mSilk[i] / 255.0 * cover, h = mHoles[i] / 255.0;
    uint32_t px = 0;
    for (int ch = 0; ch < 3; ch++) {
      double masked = mc.bare[ch] + (mc.copper[ch] - mc.bare[ch]) * c;
      double bare = SUBSTRATE[ch] + (fc[ch] - SUBSTRATE[ch]) * c;
      double v = bare + (masked - bare) * cover;
      v = v + (sc[ch] - v) * sl;
      int iv = (int)std::lround(std::clamp(v, 0.0, 255.0));
      px |= (uint32_t)iv << (8 * ch);
    }
    int a = (int)std::lround(ab * (1 - h));
    out.px[i] = px | ((uint32_t)a << 24);
  }
  return out;
}

}  // namespace gerber
