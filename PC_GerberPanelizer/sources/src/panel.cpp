// Gerber Panelizer: the panel (port of panel.js of the browser version)
#include "panel.h"
#include <regex>
#include <set>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <cstdio>
#include <utility>
#include <cstdlib>

namespace panel {

static const double EPS = 1e-6;
typedef std::string S;

static double jr(double v) { return std::floor(v + 0.5); }   // Math.round
S fmtN(double v, int dec) {
  double p = std::pow(10.0, dec);
  double r = jr(v * p) / p;
  char b[64]; snprintf(b, sizeof b, "%.*f", dec, r);
  S s = b;
  if (s.find('.') != S::npos) { while (!s.empty() && s.back() == '0') s.pop_back(); if (!s.empty() && s.back() == '.') s.pop_back(); }
  if (s == "-0" || s.empty()) s = "0";
  return s;
}
static S coordStr(double v) { char b[32]; snprintf(b, sizeof b, "%.0f", jr(v * 1e6)); S s = b; return s == "-0" ? "0" : s; }
static S istr(double v) { char b[32]; snprintf(b, sizeof b, "%.0f", v); return b; }

// ================================================================ aperture macro expressions
static double evalExpr(const S& expr, const std::vector<double>& vars) {
  S s; for (char c : expr) if (!isspace((unsigned char)c)) s += (c == 'x' || c == 'X') ? '*' : c;
  size_t i = 0;
  std::function<double()> add, mul, num;
  num = [&]() -> double {
    if (i < s.size() && s[i] == '(') { i++; double v = add(); i++; return v; }
    if (i < s.size() && s[i] == '-') { i++; return -num(); }
    if (i < s.size() && s[i] == '+') { i++; return num(); }
    if (i < s.size() && s[i] == '$') { size_t j = i + 1; while (j < s.size() && isdigit((unsigned char)s[j])) j++; int k = atoi(s.substr(i + 1, j - i - 1).c_str()); i = j; return k >= 0 && k < (int)vars.size() ? vars[k] : 0; }
    size_t j = i; while (j < s.size() && (isdigit((unsigned char)s[j]) || s[j] == '.')) j++;
    S t = s.substr(i, j - i); i = j;
    if (t.empty()) return 0; char* e; double v = strtod(t.c_str(), &e); return e == t.c_str() ? 0 : v;
  };
  mul = [&]() { double v = num(); while (i < s.size() && (s[i] == '*' || s[i] == '/')) { char op = s[i++]; double w = num(); v = op == '*' ? v * w : v / w; } return v; };
  add = [&]() { double v = mul(); while (i < s.size() && (s[i] == '+' || s[i] == '-')) { char op = s[i++]; double w = mul(); v = op == '+' ? v + w : v - w; } return v; };
  return add();
}
static void rotPt(double x, double y, double deg, double& u, double& v) {
  double r = std::fmod(std::fmod(deg, 360) + 360, 360);
  if (r == 0) { u = x; v = y; return; }
  if (r == 90) { u = -y; v = x; return; }
  if (r == 180) { u = -x; v = -y; return; }
  if (r == 270) { u = y; v = -x; return; }
  double a = deg * M_PI / 180, c = std::cos(a), s = std::sin(a);
  u = x * c - y * s; v = x * s + y * c;
}
static S normDeg(double d) { return fmtN(std::fmod(std::fmod(d, 360) + 360, 360), 4); }
static std::vector<S> split(const S& s, char c) {
  std::vector<S> r; size_t p = 0;
  while (true) { size_t e = s.find(c, p); r.push_back(s.substr(p, e == S::npos ? S::npos : e - p)); if (e == S::npos) break; p = e + 1; }
  return r;
}
static S trim(const S& s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == S::npos ? "" : s.substr(a, b - a + 1); }
static S join(const std::vector<S>& v, const char* sep) { S r; for (size_t i = 0; i < v.size(); i++) { if (i) r += sep; r += v[i]; } return r; }

static std::vector<S> instantiateMacro(const std::vector<S>& blocks, const std::vector<double>& params, double k, double rot) {
  std::vector<double> vars(1, 0); vars.insert(vars.end(), params.begin(), params.end());
  std::vector<S> out;
  for (auto& raw : blocks) {
    S b = trim(raw);
    if (b.empty() || b[0] == '0') continue;
    if (b[0] == '$') { size_t eq = b.find('='); if (eq != S::npos) { int n = atoi(b.substr(1, eq - 1).c_str()); if (n >= 0 && n < 10000) { if ((int)vars.size() <= n) vars.resize(n + 1, 0); vars[n] = evalExpr(b.substr(eq + 1), vars); } } continue; }
    std::vector<double> f; for (auto& e : split(b, ',')) f.push_back(evalExpr(e, vars));
    auto F = [&](size_t i) { return i < f.size() ? f[i] : 0.0; };
    auto L = [&](double v) { return fmtN(v * k); };
    auto N = [&](double v) { return fmtN(v); };   // f[1] etc. printed as numbers
    int code = (int)F(0);
    if (code == 1) {
      double cx, cy; rotPt(F(3) * k, F(4) * k, F(5) + rot, cx, cy);
      out.push_back(join({ "1", N(F(1)), L(F(2)), fmtN(cx), fmtN(cy) }, ","));
    } else if (code == 20 || code == 2) out.push_back(join({ "20", N(F(1)), L(F(2)), L(F(3)), L(F(4)), L(F(5)), L(F(6)), normDeg(F(7) + rot) }, ","));
    else if (code == 21) out.push_back(join({ "21", N(F(1)), L(F(2)), L(F(3)), L(F(4)), L(F(5)), normDeg(F(6) + rot) }, ","));
    else if (code == 22) out.push_back(join({ "21", N(F(1)), L(F(2)), L(F(3)), L(F(4) + F(2) / 2), L(F(5) + F(3) / 2), normDeg(F(6) + rot) }, ","));
    else if (code == 4) {
      int n = (int)jr(F(2));
      std::vector<S> v = { "4", N(F(1)), std::to_string(n) };
      for (int i = 0; i <= n; i++) { v.push_back(L(F(3 + 2 * i))); v.push_back(L(F(4 + 2 * i))); }
      v.push_back(normDeg(F(5 + 2 * n) + rot));
      out.push_back(join(v, ","));
    } else if (code == 5) out.push_back(join({ "5", N(F(1)), istr(jr(F(2))), L(F(3)), L(F(4)), L(F(5)), normDeg(F(6) + rot) }, ","));
    else if (code == 6) out.push_back(join({ "6", L(F(1)), L(F(2)), L(F(3)), L(F(4)), L(F(5)), istr(jr(F(6))), L(F(7)), L(F(8)), normDeg(F(9) + rot) }, ","));
    else if (code == 7) out.push_back(join({ "7", L(F(1)), L(F(2)), L(F(3)), L(F(4)), L(F(5)), normDeg(F(6) + rot) }, ","));
  }
  return out;
}

// ================================================================ Gerber -> neutral command list
static bool word(const S& s, char Lc, S& out) {
  for (size_t i = 0; i < s.size(); i++) {
    if (s[i] != Lc) continue;
    size_t j = i + 1; if (j < s.size() && (s[j] == '+' || s[j] == '-')) j++;
    size_t d = j; while (j < s.size() && (isdigit((unsigned char)s[j]) || s[j] == '.')) j++;
    if (j > d) { out = s.substr(i + 1, j - i - 1); return true; }
  }
  return false;
}
static double pint(const S& s) { size_t i = 0; bool neg = false; if (i < s.size() && (s[i] == '+' || s[i] == '-')) neg = s[i++] == '-'; double v = 0; bool any = false; while (i < s.size() && isdigit((unsigned char)s[i])) { v = v * 10 + (s[i++] - '0'); any = true; } return any ? (neg ? -v : v) : NAN; }

RG readGerber(const S& text) {
  RG R; std::set<S> warns;
  double k = 25.4;
  struct { int xi = 2, xd = 4, yi = 2, yd = 4; bool trailing = false, incremental = false; } fmt;
  double x = 0, y = 0; int interp = 1, quadrant = 75, lastD = 2; bool region = false;
  struct SR { size_t start; int nx, ny; double dx, dy; }; bool hasSr = false; SR sr{};
  auto& ops = R.ops;
  auto coord = [&](S s, bool isX) -> double {
    if (s.find('.') != S::npos) return strtod(s.c_str(), nullptr) * k;
    bool neg = !s.empty() && s[0] == '-'; if (!s.empty() && (s[0] == '+' || s[0] == '-')) s = s.substr(1);
    int i = isX ? fmt.xi : fmt.yi, d = isX ? fmt.xd : fmt.yd;
    if (fmt.trailing && (int)s.size() < i + d) s.append(i + d - s.size(), '0');
    double v = pint(s) / std::pow(10, d); return (neg ? -v : v) * k;
  };
  auto closeSR = [&]() {
    if (!hasSr) return;
    std::vector<GOp> block(ops.begin() + sr.start, ops.end()); ops.resize(sr.start);
    for (int ix = 0; ix < sr.nx; ix++) for (int iy = 0; iy < sr.ny; iy++) {
      double dx = ix * sr.dx, dy = iy * sr.dy;
      for (auto o : block) { if (strchr("MLAF", o.t)) { o.x += dx; o.y += dy; } ops.push_back(o); }
    }
    hasSr = false;
  };
  auto strip = [](const S& s) { S r; for (char c : s) if (!isspace((unsigned char)c)) r += c; return r; };
  struct Cmd { bool ext; S s; }; std::vector<Cmd> cmds;
  for (size_t i = 0, n = text.size(); i < n;) {
    char c = text[i];
    if (c == '%') { size_t j = text.find('%', i + 1); if (j == S::npos) break; cmds.push_back({ true, strip(text.substr(i + 1, j - i - 1)) }); i = j + 1; }
    else if (c == '\r' || c == '\n' || c == ' ' || c == '\t') i++;
    else { size_t j = text.find('*', i); if (j == S::npos) break; cmds.push_back({ false, strip(text.substr(i, j - i)) }); i = j + 1; }
  }
  static std::regex fsRe(R"(FS([LTD]?)([AI]?)(?:N\d)?(?:G\d)?X(\d)(\d)Y(\d)(\d))"), adRe(R"(^ADD(\d+)([A-Za-z_.$][^,]*)(?:,(.*))?$)"),
    srRe(R"(SRX(\d+)Y(\d+)I([\d.]+)J([\d.]+))"), okL(R"(^LMN|^LR0(\.0*)?$|^LS1(\.0*)?$)"), okT(R"(^(OFA0B0|IR0|SFA1B1|MIA0B0))");
  for (auto& cmd : cmds) {
    S s = cmd.s;
    if (cmd.ext) {
      std::vector<S> blocks; for (auto& b : split(s, '*')) if (!b.empty()) blocks.push_back(b);
      if (blocks.empty()) continue;
      if (blocks[0].rfind("AM", 0) == 0) { R.macros[blocks[0].substr(2)] = std::vector<S>(blocks.begin() + 1, blocks.end()); continue; }
      for (auto& b : blocks) {
        std::smatch m;
        if (b.rfind("FS", 0) == 0) { if (std::regex_search(b, m, fsRe)) { fmt.trailing = m[1] == "T"; fmt.incremental = m[2] == "I"; fmt.xi = std::stoi(m[3]); fmt.xd = std::stoi(m[4]); fmt.yi = std::stoi(m[5]); fmt.yd = std::stoi(m[6]); } }
        else if (b.rfind("MO", 0) == 0) k = b.rfind("MOMM", 0) == 0 ? 1 : 25.4;
        else if (b.rfind("AD", 0) == 0) {
          if (!std::regex_match(b, m, adRe)) continue;
          Ap a; a.k = k; S t = m[2];
          if (m[3].matched) { S ps = m[3]; size_t p = 0; while (true) { size_t e = ps.find_first_of("Xx", p); a.p.push_back(strtod(ps.substr(p, e == S::npos ? S::npos : e - p).c_str(), nullptr)); if (e == S::npos) break; p = e + 1; } }
          if (t == "C" || t == "R" || t == "O" || t == "P") a.type = t[0]; else { a.type = 'M'; a.name = t; }
          R.aps[m[1]] = a;
        } else if (b.rfind("LP", 0) == 0) { GOp o; o.t = 'P'; o.c = b.size() > 2 && b[2] == 'C'; ops.push_back(o); }
        else if (b.rfind("SR", 0) == 0) {
          closeSR();
          if (std::regex_search(b, m, srRe) && (std::stoi(m[1]) > 1 || std::stoi(m[2]) > 1)) { hasSr = true; sr = { ops.size(), std::stoi(m[1]), std::stoi(m[2]), strtod(S(m[3]).c_str(), nullptr) * k, strtod(S(m[4]).c_str(), nullptr) * k }; }
        } else if (b.rfind("LM", 0) == 0 || b.rfind("LR", 0) == 0 || b.rfind("LS", 0) == 0) {
          if (!std::regex_search(b, okL)) warns.insert("mirroring, rotation or scaling of apertures (" + b.substr(0, 2) + ") is not supported");
        } else if (b.rfind("AB", 0) == 0) warns.insert("block apertures (AB) are not supported");
        else if (b.rfind("IPNEG", 0) == 0) warns.insert("negative image polarity is not supported");
        else if ((b.rfind("OF", 0) == 0 || b.rfind("IR", 0) == 0 || b.rfind("SF", 0) == 0 || b.rfind("MI", 0) == 0) && !std::regex_search(b, okT))
          warns.insert("image transformation " + b.substr(0, 2) + " is not supported");
      }
      continue;
    }
    if (s.empty()) continue;
    if (s.rfind("G04", 0) == 0 || (s.rfind("G4", 0) == 0 && (s.size() == 2 || !isdigit((unsigned char)s[2])))) continue;
    if (s.rfind("M02", 0) == 0 || s.rfind("M00", 0) == 0) break;
    while (s.size() >= 2 && s[0] == 'G' && isdigit((unsigned char)s[1])) {
      size_t j = 1; while (j < s.size() && isdigit((unsigned char)s[j])) j++;
      int g = atoi(s.substr(1, j - 1).c_str());
      if (g == 1 || g == 2 || g == 3) interp = g;
      else if (g == 74 || g == 75) quadrant = g;
      else if (g == 36) { region = true; GOp o; o.t = '('; ops.push_back(o); }
      else if (g == 37) { region = false; GOp o; o.t = ')'; ops.push_back(o); }
      else if (g == 70) k = 25.4; else if (g == 71) k = 1;
      else if (g == 90) fmt.incremental = false; else if (g == 91) fmt.incremental = true;
      s = s.substr(j);
    }
    if (s.empty()) continue;
    int d = -1;
    { size_t e = s.size(), j = e; while (j > 0 && isdigit((unsigned char)s[j - 1])) j--; if (j < e && j > 0 && s[j - 1] == 'D') d = atoi(s.substr(j).c_str()); }
    if (d >= 10) { if (!R.aps.count(std::to_string(d))) warns.insert("undefined aperture D" + std::to_string(d)); GOp o; o.t = 'D'; o.d = std::to_string(d); ops.push_back(o); continue; }
    S sx, sy, si, sj;
    bool hx = word(s, 'X', sx), hy = word(s, 'Y', sy), hi = word(s, 'I', si), hj = word(s, 'J', sj);
    if (!hx && !hy && d < 0) continue;
    if (d < 0) d = lastD; else lastD = d;
    double nx = x, ny = y;
    if (fmt.incremental) { if (hx) nx = x + coord(sx, true); if (hy) ny = y + coord(sy, false); }
    else { if (hx) nx = coord(sx, true); if (hy) ny = coord(sy, false); }
    double ii = hi ? coord(si, true) : 0, jj = hj ? coord(sj, false) : 0;
    if (d == 1) {
      if (interp == 1) { GOp o; o.t = 'L'; o.x = nx; o.y = ny; ops.push_back(o); }
      else {
        bool cw = interp == 2;
        double ccx = x + ii, ccy = y + jj;
        if (quadrant == 74) {
          double bestErr = INFINITY;
          for (int a : { 1, -1 }) for (int b : { 1, -1 }) {
            double tx = x + a * std::fabs(ii), ty = y + b * std::fabs(jj);
            double r0 = std::hypot(x - tx, y - ty), r1 = std::hypot(nx - tx, ny - ty);
            double sw = std::atan2(ny - ty, nx - tx) - std::atan2(y - ty, x - tx);
            if (cw) { if (sw > 0) sw -= 2 * M_PI; } else if (sw < 0) sw += 2 * M_PI;
            double err = std::fabs(r0 - r1) + (std::fabs(sw) > M_PI / 2 + 1e-6 ? 1e6 : 0);
            if (err < bestErr) { bestErr = err; ccx = tx; ccy = ty; }
          }
          if (std::fabs(nx - x) < 1e-9 && std::fabs(ny - y) < 1e-9) { x = nx; y = ny; continue; }
        }
        GOp o; o.t = 'A'; o.x = nx; o.y = ny; o.i = ccx - x; o.j = ccy - y; o.cw = cw; ops.push_back(o);
      }
    } else if (d == 2) { GOp o; o.t = 'M'; o.x = nx; o.y = ny; ops.push_back(o); }
    else if (d == 3) { if (!region) { GOp o; o.t = 'F'; o.x = nx; o.y = ny; ops.push_back(o); } }
    x = nx; y = ny;
  }
  closeSR();
  R.warnings.assign(warns.begin(), warns.end());
  return R;
}

// ================================================================ board designs
static bool looksExcellon(const S& text, size_t limit) {
  S h = text.substr(0, limit);
  size_t p = 0;
  while (p < h.size()) { size_t e = h.find('\n', p); if (e == S::npos) e = h.size(); if (trim(h.substr(p, e - p)).rfind("M48", 0) == 0) return true; p = e + 1; }
  return false;
}
static int innerIndex(const S& name, const S& text) {
  static std::regex ff(R"(%TF\.FileFunction,Copper,L(\d+),Inr)", std::regex::icase);
  std::smatch m; S head = text.substr(0, 4000);
  if (std::regex_search(head, m, ff)) return std::stoi(m[1]) - 1;
  S n = name; for (auto& c : n) c = (char)tolower((unsigned char)c);
  static std::regex r1(R"(in(\d+)[._-]cu)"), r2(R"(inner[_ -]?(?:layer)?[_ -]?(\d+))"), r3(R"(\.g(?:p|l)?(\d+)$)"), r4(R"(\.in(\d+)$)"), r5(R"(\.ly(\d+)$)");
  for (auto* r : { &r1, &r2, &r3, &r4, &r5 }) if (std::regex_search(n, m, *r)) return std::stoi(m[1]);
  return 0;
}
static bool isNonPlated(const S& name, const S& text) {
  static std::regex rn(R"(npth|non[_ -]?plated|nonplated|unplated)", std::regex::icase),
    h1(R"(%TF\.FileFunction,NonPlated)", std::regex::icase), h2(R"(;\s*TYPE\s*=\s*NON_PLATED)", std::regex::icase), h3(R"(;\s*#@!\s*TF\.FileFunction,NonPlated)", std::regex::icase);
  if (std::regex_search(name, rn)) return true;
  S head = text.substr(0, 3000);
  return std::regex_search(head, h1) || std::regex_search(head, h2) || std::regex_search(head, h3);
}
static gerber::Pts simplify(const gerber::Pts& l, double tol) {
  if (l.size() < 5) return l;
  std::vector<char> keep(l.size(), 0); keep[0] = keep[l.size() - 1] = 1;
  size_t far = 0; double fd = -1;
  for (size_t i = 1; i + 1 < l.size(); i++) { double d = std::hypot(l[i].x - l[0].x, l[i].y - l[0].y); if (d > fd) { fd = d; far = i; } }
  keep[far] = 1;
  std::vector<std::pair<size_t, size_t>> st = { { 0, far }, { far, l.size() - 1 } };
  while (!st.empty()) {
    auto [a, b] = st.back(); st.pop_back();
    if (b - a < 2) continue;
    double x0 = l[a].x, y0 = l[a].y, x1 = l[b].x, y1 = l[b].y, len = std::hypot(x1 - x0, y1 - y0); if (!len) len = 1e-12;
    long mi = -1; double md = 0;
    for (size_t i = a + 1; i < b; i++) { double d = std::fabs((x1 - x0) * (y0 - l[i].y) - (x0 - l[i].x) * (y1 - y0)) / len; if (d > md) { md = d; mi = (long)i; } }
    if (md > tol) { keep[mi] = 1; st.push_back({ a, (size_t)mi }); st.push_back({ (size_t)mi, b }); }
  }
  gerber::Pts r; for (size_t i = 0; i < l.size(); i++) if (keep[i]) r.push_back(l[i]);
  return r;
}
DesignP makeDesign(const S& name, const std::vector<gerber::File>& files) {
  auto d = std::make_shared<Design>(); d->name = name;
  S outline; bool hasOutline = false; int innerAuto = 0;
  for (auto& f : files) {
    const S& text = f.text;
    bool isDrill = looksExcellon(text, 2000);
    S type = gerber::identify(f.name, text);
    if (isDrill) type = "drill";
    else if (type != "ignore" && !gerber::isGerber(text)) type = "ignore";
    d->files.push_back({ f.name, type });
    if (type == "ignore") continue;
    if (type == "drill") {
      gerber::Drill ex = gerber::parseExcellon(text);
      auto& dst = isNonPlated(f.name, text) ? d->npth : d->pth;
      for (auto& h : ex.holes) if (h.d > 0) dst.push_back({ h.x, h.y, h.x1, h.y1, h.d, h.slot });
      continue;
    }
    if (type == "outline") { outline = hasOutline ? outline + "\n" + text : text; hasOutline = true; }
    RG g = readGerber(text);
    for (auto& w : g.warnings) d->warnings.push_back(f.name + ": " + w);
    if (type == "outline") continue;
    if (type == "inner") { int n = innerIndex(f.name, text); if (!n) n = ++innerAuto; d->inner[n].push_back({ f.name, std::move(g) }); }
    else d->layers[type].push_back({ f.name, std::move(g) });
  }
  if (hasOutline) {
    gerber::Board b = gerber::buildBoard({ { "outline", outline, "outline" } });
    d->loops = b.loops; d->noOutline = b.noOutline;
  }
  if (d->loops.empty()) {
    std::vector<gerber::File> f2;
    for (auto& f : files) {
      if (looksExcellon(f.text, 2000)) continue;
      S t = gerber::identify(f.name, f.text);
      if (t.find("copper") != S::npos || t.find("mask") != S::npos) f2.push_back({ f.name, f.text, t });
    }
    gerber::Board b = gerber::buildBoard(f2);
    if (b.bbox.valid()) { auto& x = b.bbox; d->loops = { { { x.x0, x.y0 }, { x.x1, x.y0 }, { x.x1, x.y1 }, { x.x0, x.y1 }, { x.x0, x.y0 } } }; }
    d->noOutline = true;
  }
  for (auto& l : d->loops) l = simplify(l, 0.002);
  if (d->noOutline) d->warnings.push_back("No closed board outline found; the extents of the board are used as a rectangle.");
  double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
  for (auto& l : d->loops) for (auto& p : l) { x0 = std::min(x0, p.x); y0 = std::min(y0, p.y); x1 = std::max(x1, p.x); y1 = std::max(y1, p.y); }
  d->x0 = x0; d->y0 = y0; d->x1 = x1; d->y1 = y1; d->w = x1 - x0; d->h = y1 - y0;
  double best = 0;
  for (size_t i = 0; i < d->loops.size(); i++) {
    auto& l = d->loops[i]; double a = 0;
    for (size_t n = 0; n < l.size(); n++) { auto& p = l[n]; auto& q = l[(n + 1) % l.size()]; a += p.x * q.y - q.x * p.y; }
    a = std::fabs(a / 2);
    if (a > best) { best = a; d->outer = (int)i; }
  }
  d->rect = d->w > 0 && d->h > 0 && !d->loops.empty() && d->loops[d->outer].size() <= 5 && best / (d->w * d->h) > 0.999;
  d->layerCount = 2 + (int)d->inner.size();
  if (!d->layers.count("top-copper") && !d->layers.count("bottom-copper")) d->warnings.push_back("No copper layer found.");
  return d;
}

// ================================================================ placement
void Placement::tf(double x, double y, double& u, double& v) const { rotPt(x, y, rot, u, v); u += dx; v += dy; }
static Placement placement(const DesignP& d, int rot, double px, double py) {
  double xs[4] = { d->x0, d->x1, d->x1, d->x0 }, ys[4] = { d->y0, d->y0, d->y1, d->y1 };
  double rx0 = INFINITY, ry0 = INFINITY, rx1 = -INFINITY, ry1 = -INFINITY;
  for (int i = 0; i < 4; i++) { double u, v; rotPt(xs[i], ys[i], rot, u, v); rx0 = std::min(rx0, u); ry0 = std::min(ry0, v); rx1 = std::max(rx1, u); ry1 = std::max(ry1, v); }
  Placement P; P.design = d; P.rot = rot; P.dx = px - rx0; P.dy = py - ry0; P.x0 = px; P.y0 = py; P.x1 = px + rx1 - rx0; P.y1 = py + ry1 - ry0;
  for (auto& l : d->loops) { gerber::Pts t; for (auto& p : l) { double u, v; P.tf(p.x, p.y, u, v); t.push_back({ u, v }); } P.loops.push_back(t); }
  for (size_t li = 0; li < P.loops.size(); li++) { auto& l = P.loops[li]; for (size_t i = 0; i + 1 < l.size(); i++) P.segs.push_back({ l[i].x, l[i].y, l[i + 1].x, l[i + 1].y, (int)li }); }
  return P;
}
static void sizeOf(const Design& d, int rot, double& a, double& b) { if (rot % 180) { a = d.h; b = d.w; } else { a = d.w; b = d.h; } }

// ================================================================ geometry
static bool insidePoly(const std::vector<Seg>& segs, double x, double y) {
  bool c = false;
  for (auto& s : segs) if ((s.y0 > y) != (s.y1 > y)) { double xi = s.x0 + (y - s.y0) * (s.x1 - s.x0) / (s.y1 - s.y0); if (xi > x) c = !c; }
  return c;
}
static Piece rectPiece(double x0, double y0, double x1, double y1, int kind) {
  Piece p; p.kind = kind; p.shape = 0; p.box = { x0, y0, x1, y1 };
  p.segs = { { x0, y0, x1, y0, 0 }, { x1, y0, x1, y1, 0 }, { x1, y1, x0, y1, 0 }, { x0, y1, x0, y0, 0 } };
  return p;
}
static Piece ringPiece(Box o, Box i) {
  Piece a = rectPiece(o.x0, o.y0, o.x1, o.y1, 1), b = rectPiece(i.x0, i.y0, i.x1, i.y1, 1);
  a.segs.insert(a.segs.end(), b.segs.begin(), b.segs.end());
  a.shape = 1; a.inner = i; return a;
}
static Piece boardPiece(const Placement& P) { Piece p; p.kind = 0; p.shape = 2; p.P = &P; p.box = { P.x0, P.y0, P.x1, P.y1 }; p.segs = P.segs; return p; }
bool Piece::inside(double x, double y) const {
  if (shape == 0) return x > box.x0 + EPS && x < box.x1 - EPS && y > box.y0 + EPS && y < box.y1 - EPS;
  if (shape == 1) {
    bool a = x > box.x0 + EPS && x < box.x1 - EPS && y > box.y0 + EPS && y < box.y1 - EPS;
    return a && !(x >= inner.x0 - EPS && x <= inner.x1 + EPS && y >= inner.y0 - EPS && y <= inner.y1 + EPS);
  }
  return x > P->x0 - EPS && x < P->x1 + EPS && y > P->y0 - EPS && y < P->y1 + EPS && insidePoly(P->segs, x, y);
}
static bool cross(const Seg& a, const Seg& b, double& t) {
  double dx = a.x1 - a.x0, dy = a.y1 - a.y0, ex = b.x1 - b.x0, ey = b.y1 - b.y0, den = dx * ey - dy * ex;
  if (std::fabs(den) < 1e-12) return false;
  t = ((b.x0 - a.x0) * ey - (b.y0 - a.y0) * ex) / den;
  double u = ((b.x0 - a.x0) * dy - (b.y0 - a.y0) * dx) / den;
  return t > 1e-9 && t < 1 - 1e-9 && u >= -1e-9 && u <= 1 + 1e-9;
}
static bool boxHit(const Seg& s, const Box& b, double m = 0) {
  return std::max(s.x0, s.x1) >= b.x0 - m && std::min(s.x0, s.x1) <= b.x1 + m && std::max(s.y0, s.y1) >= b.y0 - m && std::min(s.y0, s.y1) <= b.y1 + m;
}
static std::vector<Seg> keepOutside(const Seg& s, const std::vector<const Piece*>& cutters) {
  std::vector<double> ts = { 0, 1 };
  for (auto* p : cutters) {
    if (!boxHit(s, p->box, 0.01)) continue;
    for (auto& c : p->segs) {
      Box cb = { std::min(c.x0, c.x1), std::min(c.y0, c.y1), std::max(c.x0, c.x1), std::max(c.y0, c.y1) };
      if (!boxHit(s, cb, 0.001)) continue;
      double t; if (cross(s, c, t)) ts.push_back(t);
    }
  }
  std::sort(ts.begin(), ts.end());
  std::vector<Seg> out;
  for (size_t i = 0; i + 1 < ts.size(); i++) {
    double t0 = ts[i], t1 = ts[i + 1];
    if (t1 - t0 < 1e-9) continue;
    double tm = (t0 + t1) / 2, mx = s.x0 + (s.x1 - s.x0) * tm, my = s.y0 + (s.y1 - s.y0) * tm;
    bool in = false; for (auto* p : cutters) if (p->inside(mx, my)) { in = true; break; }
    if (in) continue;
    Seg a = { s.x0 + (s.x1 - s.x0) * t0, s.y0 + (s.y1 - s.y0) * t0, s.x0 + (s.x1 - s.x0) * t1, s.y0 + (s.y1 - s.y0) * t1, 0 };
    if (!out.empty() && std::fabs(out.back().x1 - a.x0) < 1e-9 && std::fabs(out.back().y1 - a.y0) < 1e-9) { out.back().x1 = a.x1; out.back().y1 = a.y1; }
    else out.push_back(a);
  }
  std::vector<Seg> r; for (auto& a : out) if (std::hypot(a.x1 - a.x0, a.y1 - a.y0) > 1e-6) r.push_back(a);
  return r;
}
// edge of a board along axis at cross position c, from side (+1 high, -1 low); NAN if none
static double edgeAt(const Placement& P, bool axisX, double c, int side) {
  double best = NAN;
  for (auto& s : P.segs) {
    if (axisX) {
      if ((s.y0 > c) == (s.y1 > c)) continue;
      double xi = s.x0 + (c - s.y0) * (s.x1 - s.x0) / (s.y1 - s.y0);
      if (std::isnan(best) || (side > 0 ? xi > best : xi < best)) best = xi;
    } else {
      if ((s.x0 > c) == (s.x1 > c)) continue;
      double yi = s.y0 + (c - s.x0) * (s.y1 - s.y0) / (s.x1 - s.x0);
      if (std::isnan(best) || (side > 0 ? yi > best : yi < best)) best = yi;
    }
  }
  return best;
}

// ================================================================ layout
static Layout layout(const std::vector<Item>& items, const Options& o) {
  Layout L;
  double gap = o.mode == "vscore" ? 0 : o.gap, rail = o.frame == "none" ? 0 : o.rail, fgap = o.mode == "vscore" ? 0 : o.gap;
  size_t n = items.size(); size_t per = o.perRow > 0 ? (size_t)o.perRow : std::max<size_t>(1, (size_t)std::ceil(std::sqrt((double)n)));
  std::vector<std::vector<Item>> rows;
  for (size_t i = 0; i < n; i += per) rows.push_back(std::vector<Item>(items.begin() + i, items.begin() + std::min(n, i + per)));
  std::vector<std::pair<double, double>> dims;
  for (auto& r : rows) { double w = 0, h = 0; for (size_t i = 0; i < r.size(); i++) { double a, b; sizeOf(*r[i].design, r[i].rot, a, b); w += a + (i ? gap : 0); h = std::max(h, b); } dims.push_back({ w, h }); }
  double areaW = 0, areaH = 0;
  for (size_t i = 0; i < dims.size(); i++) { areaW = std::max(areaW, dims[i].first); areaH += dims[i].second + (i ? gap : 0); }
  double left = (o.frame == "lr" || o.frame == "all") ? rail + fgap : 0, bottom = (o.frame == "tb" || o.frame == "all") ? rail + fgap : 0;
  L.W = areaW + 2 * left; L.H = areaH + 2 * bottom; L.rail = rail; L.left = left; L.bottom = bottom;
  double top = bottom + areaH;
  L.places.reserve(n);
  for (size_t ri = 0; ri < rows.size(); ri++) {
    auto& d = dims[ri];
    double x = left + (areaW - d.first) / 2;
    for (auto& it : rows[ri]) {
      double w, h; sizeOf(*it.design, it.rot, w, h);
      double y = o.mode == "vscore" ? top - h : top - d.second + (d.second - h) / 2;
      L.places.push_back(placement(it.design, it.rot, x, y));
      x += w + gap;
    }
    top -= d.second + gap;
  }
  double W = L.W, H = L.H;
  if (o.frame == "all") L.frame.push_back(ringPiece({ 0, 0, W, H }, { rail, rail, W - rail, H - rail }));
  else if (o.frame == "tb") { L.frame.push_back(rectPiece(0, 0, W, rail, 1)); L.frame.push_back(rectPiece(0, H - rail, W, H, 1)); }
  else if (o.frame == "lr") { L.frame.push_back(rectPiece(0, 0, rail, H, 1)); L.frame.push_back(rectPiece(W - rail, 0, W, H, 1)); }
  for (auto& f : L.frame) f.rail = true;
  L.equalSize = true;
  for (auto& p : L.places) if (std::fabs((p.x1 - p.x0) - (L.places[0].x1 - L.places[0].x0)) >= 0.02 || std::fabs((p.y1 - p.y0) - (L.places[0].y1 - L.places[0].y0)) >= 0.02) L.equalSize = false;
  return L;
}
struct FEdge { char dir; double at, a0, a1; };
static std::vector<FEdge> frameEdges(const Layout& L, const Options& o) {
  double r = L.rail, W = L.W, H = L.H; std::vector<FEdge> e;
  if (o.frame == "all") e = { { 'T', r, r, W - r }, { 'B', H - r, r, W - r }, { 'R', r, r, H - r }, { 'L', W - r, r, H - r } };
  else if (o.frame == "tb") e = { { 'T', r, 0, W }, { 'B', H - r, 0, W } };
  else if (o.frame == "lr") e = { { 'R', r, 0, H }, { 'L', W - r, 0, H } };
  return e;
}

// ================================================================ tabs and mouse bites
static bool axisX(char d) { return d == 'R' || d == 'L'; }
static int dirS(char d) { return (d == 'R' || d == 'T') ? 1 : -1; }
static char opp(char d) { return d == 'R' ? 'L' : d == 'L' ? 'R' : d == 'T' ? 'B' : 'T'; }
struct Side { double at, a0, a1; };
static Side sideOf(const Placement& P, char dir) {
  if (dir == 'R') return { P.x1, P.y0, P.y1 };
  if (dir == 'L') return { P.x0, P.y0, P.y1 };
  if (dir == 'T') return { P.y1, P.x0, P.x1 };
  return { P.y0, P.x0, P.x1 };
}
struct Tabs { std::vector<Piece> tabs; std::vector<Hole> bites; std::vector<S> warnings; };
static Tabs tabsFor(const Layout& L, const Options& o) {
  Tabs T; std::vector<S> warn; auto addW = [&](const S& w) { if (std::find(warn.begin(), warn.end(), w) == warn.end()) warn.push_back(w); };
  auto fe = frameEdges(L, o);
  double maxGap = std::max(o.gap * 3, o.gap + 12), overlap = 0.3;
  auto edge = [&](const Placement& P, char dir, double c) { return edgeAt(P, axisX(dir), c, dirS(dir)); };
  auto inner = [&](const Placement& P, char dir, double c, double w) -> double {
    double pts[3] = { edge(P, dir, c - w / 2 + 0.05), edge(P, dir, c), edge(P, dir, c + w / 2 - 0.05) };
    for (double v : pts) if (std::isnan(v)) return NAN;
    double side = sideOf(P, dir).at;
    for (double v : pts) if (std::fabs(side - v) > o.maxReach) return NAN;
    return dirS(dir) > 0 ? std::min({ pts[0], pts[1], pts[2] }) - overlap : std::max({ pts[0], pts[1], pts[2] }) + overlap;
  };
  auto addBites = [&](const Placement& P, char dir, double c, double w) {
    if (!o.bites) return;
    int n = std::max(1, (int)std::floor((w - o.biteD) / o.bitePitch + 1e-9) + 1);
    double span = (n - 1) * o.bitePitch;
    for (int i = 0; i < n; i++) {
      double u = c - span / 2 + i * o.bitePitch, e = edge(P, dir, u);
      if (std::isnan(e)) continue;
      double v = e - dirS(dir) * o.biteOff;
      if (axisX(dir)) T.bites.push_back({ v, u, v, u, o.biteD, false }); else T.bites.push_back({ u, v, u, v, o.biteD, false });
    }
  };
  auto positions = [&](double a0, double a1) {
    std::vector<double> out; double len = a1 - a0, w = o.tabW;
    if (len < w + 0.5) return out;
    double m = std::min(w / 2 + std::min(3.0, len * 0.15), len / 2), s0 = a0 + m, s1 = a1 - m;
    int n = o.perEdge > 0 ? o.perEdge : len < 30 ? 1 : len < 80 ? 2 : 3;
    n = std::max(1, std::min(n, (int)std::floor((s1 - s0) / (w * 1.5)) + 1));
    if (n == 1) { out.push_back((a0 + a1) / 2); return out; }
    for (int i = 0; i < n; i++) out.push_back(s0 + (s1 - s0) * i / (n - 1));
    return out;
  };
  auto addTab = [&](char dir, double c, double from, double to) {
    double lo = std::min(from, to), hi = std::max(from, to), w = o.tabW;
    T.tabs.push_back(axisX(dir) ? rectPiece(lo, c - w / 2, hi, c + w / 2, 2) : rectPiece(c - w / 2, lo, c + w / 2, hi, 2));
  };
  for (size_t pi = 0; pi < L.places.size(); pi++) {
    const Placement& P = L.places[pi];
    for (char dir : { 'R', 'T', 'L', 'B' }) {
      Side me = sideOf(P, dir); int ds = dirS(dir);
      struct Best { const Placement* Q = nullptr; const FEdge* f = nullptr; double dist, a0, a1; bool has = false; } best;
      if (dir == 'R' || dir == 'T') for (size_t qi = 0; qi < L.places.size(); qi++) {
        if (qi == pi) continue;
        Side them = sideOf(L.places[qi], opp(dir)); double dist = (them.at - me.at) * ds;
        double a0 = std::max(me.a0, them.a0), a1 = std::min(me.a1, them.a1);
        if (dist < -1e-6 || dist > maxGap || a1 - a0 < o.tabW + 0.5) continue;
        if (!best.has || dist < best.dist) { best = Best(); best.Q = &L.places[qi]; best.dist = dist; best.a0 = a0; best.a1 = a1; best.has = true; }
      }
      for (auto& f : fe) {
        if (f.dir != opp(dir)) continue;
        double dist = (f.at - me.at) * ds, a0 = std::max(me.a0, f.a0), a1 = std::min(me.a1, f.a1);
        if (dist < -1e-6 || dist > maxGap || a1 - a0 < o.tabW + 0.5) continue;
        if (!best.has || dist < best.dist) { best = Best(); best.f = &f; best.dist = dist; best.a0 = a0; best.a1 = a1; best.has = true; }
      }
      if (!best.has) continue;
      int made = 0;
      for (double c : positions(best.a0, best.a1)) {
        double a = inner(P, dir, c, o.tabW);
        if (std::isnan(a)) continue;
        double b;
        if (best.Q) { b = inner(*best.Q, opp(dir), c, o.tabW); if (std::isnan(b)) continue; }
        else b = best.f->at + ds * overlap;
        addTab(dir, c, a, b);
        addBites(P, dir, c, o.tabW);
        if (best.Q) addBites(*best.Q, opp(dir), c, o.tabW);
        made++;
      }
      if (!made && best.Q) addW("Some neighbouring edges are too short or too far apart for a tab.");
    }
  }
  for (auto& P : L.places) {
    bool touched = false;
    for (auto& t : T.tabs) if (t.box.x1 > P.x0 && t.box.x0 < P.x1 && t.box.y1 > P.y0 && t.box.y0 < P.y1) { touched = true; break; }
    if (!touched) addW(P.design->name + ": no tab holds this board; it would fall out of the panel. Change the arrangement, spacing or tab width.");
  }
  T.warnings = warn;
  return T;
}
static std::vector<Seg> outline(const Layout& L, const std::vector<Piece>& tabs, std::vector<Piece>& boardsKeep) {
  boardsKeep.clear();
  for (auto& P : L.places) boardsKeep.push_back(boardPiece(P));
  std::vector<const Piece*> all;
  for (auto& b : boardsKeep) all.push_back(&b);
  for (auto& f : L.frame) all.push_back(&f);
  std::vector<Seg> out;
  for (auto* p : all) for (auto& s : p->segs) {
    std::vector<const Piece*> near;
    for (auto& t : tabs) if (boxHit(s, t.box, 0.01)) near.push_back(&t);
    if (near.empty()) { Seg c = s; c.li = 0; out.push_back(c); continue; }
    auto k = keepOutside(s, near); out.insert(out.end(), k.begin(), k.end());
  }
  for (auto& t : tabs) {
    std::vector<const Piece*> others;
    auto consider = [&](const Piece* p) { if (p->box.x1 >= t.box.x0 - 0.01 && p->box.x0 <= t.box.x1 + 0.01 && p->box.y1 >= t.box.y0 - 0.01 && p->box.y0 <= t.box.y1 + 0.01) others.push_back(p); };
    for (auto* p : all) consider(p);
    for (auto& u : tabs) if (&u != &t) consider(&u);
    for (auto& s : t.segs) { auto k = keepOutside(s, others); out.insert(out.end(), k.begin(), k.end()); }
  }
  return out;
}
static void vscore(const Layout& L, std::vector<Seg>& segs, std::vector<Seg>& lines) {
  std::set<double> xs, ys; auto r = [](double v) { return jr(v * 1000) / 1000; };
  for (auto& P : L.places) { xs.insert(r(P.x0)); xs.insert(r(P.x1)); ys.insert(r(P.y0)); ys.insert(r(P.y1)); }
  for (double x : xs) if (x > 0.01 && x < L.W - 0.01) lines.push_back({ x, 0, x, L.H, 0 });
  for (double y : ys) if (y > 0.01 && y < L.H - 0.01) lines.push_back({ 0, y, L.W, y, 0 });
  segs = { { 0, 0, L.W, 0, 0 }, { L.W, 0, L.W, L.H, 0 }, { L.W, L.H, 0, L.H, 0 }, { 0, L.H, 0, 0, 0 } };
  for (auto& P : L.places) for (size_t li = 0; li < P.loops.size(); li++) {
    if ((int)li == P.design->outer) continue;
    auto& l = P.loops[li];
    for (size_t i = 0; i + 1 < l.size(); i++) segs.push_back({ l[i].x, l[i].y, l[i + 1].x, l[i + 1].y, 0 });
  }
}
struct Marks { std::vector<Hole> holes; std::vector<gerber::Pt> fids; std::vector<S> warn; };
static Marks railMarks(const Layout& L, const Options& o) {
  Marks M; double r = L.rail, W = L.W, H = L.H;
  if (o.frame == "none" || (!o.tooling && !o.fiducials)) return M;
  double need = std::max(o.tooling ? o.toolD : 0, o.fiducials ? o.fidMask : 0) + 1;
  if (r < need) { M.warn.push_back("The rails are too narrow for the fiducials and tooling holes (" + fmtN(need, 1) + " mm needed)."); return M; }
  double e = std::max(r / 2, 3.0), f = e + std::max(o.toolD, o.fidMask) + 3;
  std::vector<gerber::Pt> h;
  if (o.frame == "lr") {
    if (o.tooling) h = { { r / 2, e }, { r / 2, H - e }, { W - r / 2, e }, { W - r / 2, H - e } };
    if (o.fiducials) M.fids = { { r / 2, f }, { W - r / 2, f }, { W - r / 2, H - f } };
  } else {
    if (o.tooling) h = { { e, r / 2 }, { W - e, r / 2 }, { e, H - r / 2 }, { W - e, H - r / 2 } };
    if (o.fiducials) M.fids = { { f, r / 2 }, { f, H - r / 2 }, { W - f, H - r / 2 } };
  }
  for (auto& p : h) M.holes.push_back({ p.x, p.y, p.x, p.y, o.toolD, false });
  return M;
}

// ================================================================ writers
static const char* extOf(const S& t) {
  static const std::map<S, const char*> E = { { "top-copper", "GTL" }, { "bottom-copper", "GBL" }, { "top-mask", "GTS" }, { "bottom-mask", "GBS" },
    { "top-silk", "GTO" }, { "bottom-silk", "GBO" }, { "top-paste", "GTP" }, { "bottom-paste", "GBP" }, { "outline", "GKO" } };
  auto it = E.find(t); return it == E.end() ? "GBR" : it->second;
}
static S fileFunction(const S& type, int n, int layers) {
  if (type == "top-copper") return "Copper,L1,Top";
  if (type == "bottom-copper") return "Copper,L" + std::to_string(layers) + ",Bot";
  if (type == "inner") return "Copper,L" + std::to_string(n + 1) + ",Inr";
  if (type == "top-mask") return "Soldermask,Top"; if (type == "bottom-mask") return "Soldermask,Bot";
  if (type == "top-silk") return "Legend,Top"; if (type == "bottom-silk") return "Legend,Bot";
  if (type == "top-paste") return "Paste,Top"; if (type == "bottom-paste") return "Paste,Bot";
  if (type == "outline") return "Profile,NP";
  return "Other,V-score";
}
static std::vector<S> header(const S& ff) {
  return { "%TF.GenerationSoftware,wagiminator,Gerber Panelizer,1.0*%", "%TF.FileFunction," + ff + "*%", "%TF.FilePolarity,Positive*%", "%FSLAX46Y46*%", "%MOMM*%",
           "G04 Panel made with the Gerber Panelizer (wagiminator.github.io)*", "%LPD*%", "G75*", "G01*" };
}
struct Src { const Placement* P; const RG* g; };
struct Writer { std::vector<S>* defs; std::vector<S>* body; int* next; };
static S writeLayer(const S& type, int n, int layers, const std::vector<Src>& sources, std::function<void(Writer&)> extra) {
  std::vector<S> defs, body; int next = 10;
  auto fx = [](double x) { return "X" + coordStr(x); };
  auto fy = [](double y) { return "Y" + coordStr(y); };
  for (auto& src : sources) {
    const Placement& P = *src.P; const RG& g = *src.g;
    std::map<S, int> map; int rot = P.rot;
    auto apOf = [&](const S& d) -> int {
      auto it = map.find(d); if (it != map.end()) return it->second;
      auto ai = g.aps.find(d); if (ai == g.aps.end()) return map[d] = -1;
      const Ap& a = ai->second;
      int D = next++; double k = a.k; auto p = [&](size_t i) { return i < a.p.size() ? a.p[i] : 0.0; };
      auto hole = [&](double v) { return v ? "X" + fmtN(v * k) : S(); };
      S Ds = std::to_string(D);
      if (a.type == 'C') defs.push_back("%ADD" + Ds + "C," + fmtN(p(0) * k) + hole(p(1)) + "*%");
      else if (a.type == 'R' || a.type == 'O') {
        double w = rot % 180 ? p(1) : p(0), h = rot % 180 ? p(0) : p(1);
        defs.push_back("%ADD" + Ds + a.type + "," + fmtN(w * k) + "X" + fmtN(h * k) + hole(p(2)) + "*%");
      } else if (a.type == 'P') defs.push_back("%ADD" + Ds + "P," + fmtN(p(0) * k) + "X" + istr(jr(p(1))) + "X" + normDeg(p(2) + rot) + hole(p(3)) + "*%");
      else {
        auto mi = g.macros.find(a.name); if (mi == g.macros.end()) return map[d] = -1;
        auto prims = instantiateMacro(mi->second, a.p, k, rot);
        if (prims.empty()) return map[d] = -1;
        defs.push_back("%AMPNL" + Ds + "*\n" + join(prims, "*\n") + "*%");
        defs.push_back("%ADD" + Ds + "PNL" + Ds + "*%");
      }
      return map[d] = D;
    };
    S nm; for (char c : P.design->name) if (c != '*' && c != '%') nm += c;
    body.push_back("G04 " + nm + "*"); body.push_back("%LPD*%"); body.push_back("G01*");
    int mode = 1; bool clear = false, apOk = false;
    for (auto& o : g.ops) {
      if (o.t == 'D') { int D = apOf(o.d); apOk = D >= 0; if (apOk) body.push_back("D" + std::to_string(D) + "*"); continue; }
      if (o.t == 'P') { if (o.c != clear) { clear = o.c; body.push_back(clear ? "%LPC*%" : "%LPD*%"); } continue; }
      if (o.t == '(') { body.push_back("G36*"); continue; }
      if (o.t == ')') { body.push_back("G37*"); continue; }
      double x, y; P.tf(o.x, o.y, x, y);
      if (o.t == 'M') body.push_back(fx(x) + fy(y) + "D02*");
      else if (o.t == 'L') { if (mode != 1) { body.push_back("G01*"); mode = 1; } body.push_back(fx(x) + fy(y) + "D01*"); }
      else if (o.t == 'A') {
        int m = o.cw ? 2 : 3; double i, j; rotPt(o.i, o.j, rot, i, j);
        if (mode != m) { body.push_back("G0" + std::to_string(m) + "*"); mode = m; }
        body.push_back(fx(x) + fy(y) + "I" + coordStr(i) + "J" + coordStr(j) + "D01*");
      } else if (o.t == 'F') { if (apOk) body.push_back(fx(x) + fy(y) + "D03*"); }
    }
    if (clear) body.push_back("%LPD*%");
  }
  if (extra) { Writer w{ &defs, &body, &next }; extra(w); }
  std::vector<S> all = header(fileFunction(type, n, layers));
  all.insert(all.end(), defs.begin(), defs.end()); all.insert(all.end(), body.begin(), body.end()); all.push_back("M02*");
  return join(all, "\n") + "\n";
}
static S writeOutline(const std::vector<Seg>& segs, const S& ff, double width) {
  std::vector<S> L = header(ff);
  L.push_back("%ADD10C," + fmtN(width) + "*%"); L.push_back("D10*");
  bool has = false; double cx = 0, cy = 0;
  for (auto& s : segs) {
    if (!has || std::fabs(cx - s.x0) > 1e-7 || std::fabs(cy - s.y0) > 1e-7) L.push_back("X" + coordStr(s.x0) + "Y" + coordStr(s.y0) + "D02*");
    L.push_back("X" + coordStr(s.x1) + "Y" + coordStr(s.y1) + "D01*"); cx = s.x1; cy = s.y1; has = true;
  }
  L.push_back("M02*");
  return join(L, "\n") + "\n";
}
static S writeDrill(const std::vector<Hole>& holes, bool plated, int layers) {
  std::vector<double> tools;
  for (auto& h : holes) { double d = jr(h.d * 1000) / 1000; if (std::find(tools.begin(), tools.end(), d) == tools.end()) tools.push_back(d); }
  std::sort(tools.begin(), tools.end());
  S ly = std::to_string(layers ? layers : 2);
  std::vector<S> L = { "M48", "; Gerber Panelizer (wagiminator.github.io)", "; #@! TF.FileFunction," + (plated ? "Plated,1," + ly + ",PTH" : "NonPlated,1," + ly + ",NPTH"), "FMAT,2", "METRIC,TZ" };
  auto f3 = [](double v) { char b[32]; snprintf(b, sizeof b, "%.3f", jr(v * 1000) / 1000); S s = b; return s == "-0.000" ? S("0.000") : s; };
  for (size_t i = 0; i < tools.size(); i++) { char b[32]; snprintf(b, sizeof b, "T%dC%.3f", (int)i + 1, tools[i]); L.push_back(b); }
  L.push_back("%"); L.push_back("G90"); L.push_back("G05");
  for (size_t i = 0; i < tools.size(); i++) {
    L.push_back("T" + std::to_string(i + 1));
    for (auto& h : holes) {
      if (jr(h.d * 1000) / 1000 != tools[i]) continue;
      if (h.slot) L.push_back("X" + f3(h.x) + "Y" + f3(h.y) + "G85X" + f3(h.x1) + "Y" + f3(h.y1));
      else L.push_back("X" + f3(h.x) + "Y" + f3(h.y));
    }
  }
  L.push_back("T0"); L.push_back("M30");
  return join(L, "\n") + "\n";
}

// ================================================================ the whole panel
std::unique_ptr<Result> build(const std::vector<Item>& items, const Options& o) {
  if (items.empty()) return nullptr;
  auto R = std::make_unique<Result>();
  std::vector<S> warnings;
  auto addW = [&](const S& w) { if (std::find(warnings.begin(), warnings.end(), w) == warnings.end()) warnings.push_back(w); };
  if (o.mode == "vscore") for (auto& it : items) if (!it.design->rect) { addW("V-score cuts straight lines only: rounded corners and other shapes of the boards are lost (cut-outs inside the boards stay). Use tabs to keep them."); break; }
  R->L = layout(items, o);
  Layout& L = R->L;
  if (o.mode == "vscore" && !L.equalSize) addW("V-score works best with boards of the same size: the score lines run across the whole panel.");
  std::vector<Seg> segs; Tabs T; std::vector<Piece> boardsKeep;
  if (o.mode == "vscore") vscore(L, segs, R->vlines);
  else { T = tabsFor(L, o); segs = outline(L, T.tabs, boardsKeep); }
  for (auto& w : T.warnings) addW(w);
  Marks marks = railMarks(L, o);
  for (auto& w : marks.warn) addW(w);
  std::vector<DesignP> designs;
  for (auto& it : items) if (std::find(designs.begin(), designs.end(), it.design) == designs.end()) designs.push_back(it.design);
  const char* ORDER[] = { "top-copper", "bottom-copper", "top-mask", "bottom-mask", "top-silk", "bottom-silk", "top-paste", "bottom-paste" };
  std::vector<S> types;
  for (auto t : ORDER) for (auto& d : designs) if (d->layers.count(t)) { types.push_back(t); break; }
  int innerN = 0;
  for (auto& d : designs) for (auto& kv : d->inner) innerN = std::max(innerN, kv.first);
  int layerCount = 2 + innerN;
  for (auto& d : designs) if (d->layerCount != layerCount) { addW("The boards have different numbers of copper layers; the panel gets " + std::to_string(layerCount) + "."); break; }
  S base; bool lastBad = false;
  for (char c : (o.name.empty() ? S("panel") : o.name)) { bool ok = isalnum((unsigned char)c) || c == '_' || c == '.' || c == '-'; if (ok) { base += c; lastBad = false; } else if (!lastBad) { base += '_'; lastBad = true; } }
  bool hasBottom = false; for (auto& d : designs) if (d->layers.count("bottom-copper")) hasBottom = true;
  std::vector<S> fidTypes;
  if (o.fiducials && !marks.fids.empty()) { fidTypes = { "top-copper", "top-mask" }; if (hasBottom) { fidTypes.push_back("bottom-copper"); fidTypes.push_back("bottom-mask"); } }
  auto in = [](const std::vector<S>& v, const S& x) { return std::find(v.begin(), v.end(), x) != v.end(); };
  for (auto t : ORDER) {
    S type = t;
    if (!in(types, type) && !in(fidTypes, type)) continue;
    std::vector<Src> sources;
    for (auto& P : L.places) { auto it = P.design->layers.find(type); if (it != P.design->layers.end()) for (auto& f : it->second) sources.push_back({ &P, &f.g }); }
    std::function<void(Writer&)> extra;
    if (in(fidTypes, type)) extra = [&, type](Writer& w) {
      int D = (*w.next)++;
      w.defs->push_back("%ADD" + std::to_string(D) + "C," + fmtN(type.find("mask") != S::npos ? o.fidMask : o.fidD) + "*%");
      w.body->push_back("G04 fiducials*"); w.body->push_back("D" + std::to_string(D) + "*");
      for (auto& p : marks.fids) w.body->push_back("X" + coordStr(p.x) + "Y" + coordStr(p.y) + "D03*");
    };
    R->files.push_back({ base + "." + extOf(type), type, writeLayer(type, 0, layerCount, sources, extra) });
  }
  for (int n = 1; n <= innerN; n++) {
    std::vector<Src> sources;
    for (auto& P : L.places) { auto it = P.design->inner.find(n); if (it != P.design->inner.end()) for (auto& f : it->second) sources.push_back({ &P, &f.g }); }
    R->files.push_back({ base + ".G" + std::to_string(n), "inner", writeLayer("inner", n, layerCount, sources, nullptr) });
  }
  std::vector<Seg> outSegs = segs;
  if (o.vsOnOutline) outSegs.insert(outSegs.end(), R->vlines.begin(), R->vlines.end());
  R->files.push_back({ base + ".GKO", "outline", writeOutline(outSegs, "Profile,NP", 0.1) });
  if (!R->vlines.empty()) R->files.push_back({ base + "-VScore.gbr", "vscore", writeOutline(R->vlines, "Other,V-score", 0.1) });
  auto mv = [](const Placement& P, const Hole& h) { Hole r = h; P.tf(h.x, h.y, r.x, r.y); if (h.slot) P.tf(h.x1, h.y1, r.x1, r.y1); else { r.x1 = r.x; r.y1 = r.y; } return r; };
  std::vector<Hole> pth, npth;
  for (auto& P : L.places) { for (auto& h : P.design->pth) pth.push_back(mv(P, h)); for (auto& h : P.design->npth) npth.push_back(mv(P, h)); }
  npth.insert(npth.end(), T.bites.begin(), T.bites.end());
  npth.insert(npth.end(), marks.holes.begin(), marks.holes.end());
  if (!pth.empty()) R->files.push_back({ base + "-PTH.DRL", "drill", writeDrill(pth, true, layerCount) });
  if (!npth.empty()) R->files.push_back({ base + "-NPTH.DRL", "drill", writeDrill(npth, false, layerCount) });
  for (auto& d : designs) for (auto& w : d->warnings) addW(d->name + ": " + w);
  R->tabs = T.tabs; R->bites = T.bites; R->warnings = warnings; R->layerCount = layerCount;
  R->boards = (int)L.places.size(); R->holes = (int)(pth.size() + npth.size());
  return R;
}

}  // namespace panel
