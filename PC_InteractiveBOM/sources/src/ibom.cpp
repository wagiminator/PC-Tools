// Interactive BOM: files, sizes, pads and the A4 soldering sheet (port of parts.js, board.js and export.js)
#include "ibom.h"
#include "stb_image_write.h"
#include <regex>
#include <set>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <array>
#include <utility>
#include <cstdlib>

namespace ibom {

static std::regex RX(const char* s) { return std::regex(s, std::regex::icase | std::regex::ECMAScript); }
static S trim(const S& s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == S::npos ? "" : s.substr(a, b - a + 1); }
static double pf(const S& s) { char* e; double v = strtod(s.c_str(), &e); return e == s.c_str() ? NAN : v; }
static double jr(double v) { return std::floor(v + 0.5); }

// ================================================================ text and tables
static S utf16(const uint8_t* p, size_t n, bool le) {
  S out;
  for (size_t i = 0; i + 1 < n; i += 2) {
    unsigned c = le ? p[i] | p[i + 1] << 8 : p[i] << 8 | p[i + 1];
    if (c >= 0xD800 && c < 0xDC00 && i + 3 < n) { unsigned d = le ? p[i + 2] | p[i + 3] << 8 : p[i + 2] << 8 | p[i + 3]; c = 0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00); i += 2; }
    if (c < 0x80) out += (char)c; else if (c < 0x800) { out += (char)(0xC0 | (c >> 6)); out += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { out += (char)(0xE0 | (c >> 12)); out += (char)(0x80 | ((c >> 6) & 63)); out += (char)(0x80 | (c & 63)); }
    else { out += (char)(0xF0 | (c >> 18)); out += (char)(0x80 | ((c >> 12) & 63)); out += (char)(0x80 | ((c >> 6) & 63)); out += (char)(0x80 | (c & 63)); }
  }
  return out;
}
S decode(const std::vector<uint8_t>& u) {
  if (u.size() >= 2 && u[0] == 0xFF && u[1] == 0xFE) return utf16(u.data() + 2, u.size() - 2, true);
  if (u.size() >= 2 && u[0] == 0xFE && u[1] == 0xFF) return utf16(u.data() + 2, u.size() - 2, false);
  if (u.size() > 3 && u[1] == 0 && u[3] == 0) return utf16(u.data(), u.size(), true);
  S t(u.begin(), u.end());
  if (t.size() >= 3 && (uint8_t)t[0] == 0xEF && (uint8_t)t[1] == 0xBB && (uint8_t)t[2] == 0xBF) t = t.substr(3);
  return t;
}
static std::vector<S> splitLine(const S& l, char sep) {
  std::vector<S> out; S cur; bool q = false;
  for (size_t i = 0; i < l.size(); i++) {
    char c = l[i];
    if (q) { if (c == '"') { if (i + 1 < l.size() && l[i + 1] == '"') { cur += '"'; i++; } else q = false; } else cur += c; }
    else if (c == '"') q = true;
    else if (sep == ' ' ? isspace((unsigned char)c) : c == sep) { if (sep != ' ' || !cur.empty()) out.push_back(trim(cur)); cur.clear(); }
    else cur += c;
  }
  if (sep != ' ' || !cur.empty()) out.push_back(trim(cur));
  return out;
}
Table table(const S& text) {
  Table t; std::vector<S> lines;
  size_t p = 0;
  while (p <= text.size()) { size_t e = text.find('\n', p); if (e == S::npos) e = text.size(); S l = text.substr(p, e - p); if (!l.empty() && l.back() == '\r') l.pop_back(); if (!trim(l).empty()) lines.push_back(l); p = e + 1; }
  while (!lines.empty() && trim(lines[0]).rfind("#", 0) == 0) { t.comments.push_back(lines[0]); lines.erase(lines.begin()); }
  if (lines.empty()) return t;
  char sep = ' '; size_t best = 0;
  for (char s : { '\t', ';', ',' }) { size_t n = splitLine(lines[0], s).size(); if (n > best && n > 1) { best = n; sep = s; } }
  bool haveHead = false;
  if (sep == ' ' || best < 3) {
    sep = ' ';
    static std::regex ref = RX("ref");
    S hc; for (auto& c : t.comments) if (std::regex_search(c, ref)) hc = c;
    if (!hc.empty()) { size_t a = hc.find_first_not_of(" \t#"); t.head = splitLine(a == S::npos ? "" : hc.substr(a), ' '); haveHead = true; }
  }
  for (auto& l : lines) t.rows.push_back(splitLine(l, sep));
  if (!haveHead) { t.head = t.rows[0]; t.rows.erase(t.rows.begin()); }
  for (auto& h : t.head) { if (h.size() >= 3 && (uint8_t)h[0] == 0xEF && (uint8_t)h[1] == 0xBB && (uint8_t)h[2] == 0xBF) h = h.substr(3); h = trim(h); }
  t.ok = true;
  return t;
}
static int col(const std::vector<S>& head, const std::regex& re) { for (size_t i = 0; i < head.size(); i++) if (std::regex_search(head[i], re)) return (int)i; return -1; }
static S at(const std::vector<S>& r, int i) { return i >= 0 && i < (int)r.size() ? r[i] : S(); }

// ================================================================ designators
std::vector<S> designators(const S& s) {
  std::vector<S> out; static std::regex sp(R"([,;\s]+)"), rng(R"(^([A-Za-z_]+)(\d+)\s*(?:-|\xE2\x80\x93)\s*([A-Za-z_]+)?(\d+)$)");
  for (std::sregex_token_iterator it(s.begin(), s.end(), sp, -1), end; it != end; ++it) {
    S p = *it; if (p.empty()) continue;
    std::smatch m;
    if (std::regex_match(p, m, rng) && (!m[3].matched || m[3] == m[1])) {
      long a = atol(S(m[2]).c_str()), b = atol(S(m[4]).c_str());
      if (b > a && b - a < 500) { for (long k = a; k <= b; k++) out.push_back(S(m[1]) + std::to_string(k)); continue; }
    }
    out.push_back(p);
  }
  return out;
}
int natCmp(const S& a, const S& b) {
  auto split = [](const S& s, S& x, S& d, S& r) { size_t i = 0; while (i < s.size() && !isdigit((unsigned char)s[i])) i++; x = s.substr(0, i); size_t j = i; while (j < s.size() && isdigit((unsigned char)s[j])) j++; d = s.substr(i, j - i); r = s.substr(j); };
  S a1, a2, a3, b1, b2, b3; split(a, a1, a2, a3); split(b, b1, b2, b3);
  if (a1 != b1) return a1 < b1 ? -1 : 1;
  double na = a2.empty() ? 0 : atof(a2.c_str()), nb = b2.empty() ? 0 : atof(b2.c_str());
  if (na != nb) return na < nb ? -1 : 1;
  return a3 < b3 ? -1 : a3 > b3 ? 1 : 0;
}
bool natLess(const S& a, const S& b) { return natCmp(a, b) < 0; }

// ================================================================ kind of file
S kind(const Table& t) {
  if (!t.ok || t.head.size() < 2) return "";
  S h; for (size_t i = 0; i < t.head.size(); i++) { if (i) h += " "; h += t.head[i]; }
  for (auto& c : h) c = (char)tolower((unsigned char)c);
  static std::regex r1(R"(designator|reference|\bref\b|refdes|\bpart\b|\bparts\b)"), rx(R"(mid ?x|pos ?x|center ?x|\bx\b|posx|loc ?x|ref ?x)"), ry(R"(mid ?y|pos ?y|center ?y|\by\b|posy|loc ?y|ref ?y)");
  bool hasRef = std::regex_search(h, r1), hasPos = std::regex_search(h, rx) && std::regex_search(h, ry);
  if (hasRef && hasPos) return "cpl";
  if (hasRef) return "bom";
  if (t.head.size() >= 4 && !std::isnan(pf(t.head[1])) && !std::isnan(pf(t.head[2]))) return "cpl-eagle";
  return "";
}

// ================================================================ BOM
std::vector<Line> readBom(const Table& t) {
  auto& h = t.head;
  int cRef = col(h, RX("^(designator|designators|reference|references|ref|refs|refdes|parts?)$")); if (cRef < 0) cRef = col(h, RX("designator|reference|refdes"));
  int cVal = col(h, RX("^(name|value|val|comment|description)$")); if (cVal < 0) cVal = col(h, RX("value|comment|name"));
  int cFp = col(h, RX("footprint|package|pattern|case")), cQty = col(h, RX("^(quantity|qty|qnty|count)$"));
  int cMpn = col(h, RX("manufacturer part|mpn|mfr.? ?part|part ?number")), cMk = col(h, RX("^manufacturer$|^mfr$|^maker$")), cLcsc = col(h, RX("lcsc|supplier part|jlcpcb part"));
  static std::regex lc = RX("^C\\d+$");
  std::vector<Line> lines;
  for (auto& r : t.rows) {
    auto refs = designators(at(r, cRef));
    if (refs.empty()) continue;
    std::stable_sort(refs.begin(), refs.end(), natLess);
    Line l; l.value = at(r, cVal); l.footprint = at(r, cFp); l.refs = refs;
    double q = pf(at(r, cQty)); l.qty = cQty >= 0 && q > 0 ? (int)q : (int)refs.size();
    l.mpn = at(r, cMpn); l.maker = at(r, cMk);
    S lcsc = at(r, cLcsc); if (cLcsc >= 0 && std::regex_match(lcsc, lc)) { for (auto& c : lcsc) c = (char)toupper((unsigned char)c); l.lcsc = lcsc; }
    lines.push_back(l);
  }
  return lines;
}

// ================================================================ pick and place
static double numU(const S& s, const S& unit) {
  static std::regex re(R"((-?[\d.]+)\s*(mm|mil|in|inch)?)", std::regex::icase);
  std::smatch m; if (!std::regex_search(s, m, re)) return NAN;
  double v = pf(m[1]); S u = m[2].matched ? S(m[2]) : (unit.empty() ? S("mm") : unit);
  for (auto& c : u) c = (char)tolower((unsigned char)c);
  return u == "mil" ? v * 0.0254 : (u == "in" || u == "inch" || u == "inches") ? v * 25.4 : v;
}
std::map<S, Part> readCpl(const Table& t, const S& k, int& n) {
  std::map<S, Part> parts; n = 0; S unit = "mm";
  for (auto& c : t.comments) if (std::regex_search(c, RX(R"(unit\s*=\s*inch)"))) unit = "in";
  if (k == "cpl-eagle") {
    std::vector<std::vector<S>> rows = { t.head }; rows.insert(rows.end(), t.rows.begin(), t.rows.end());
    for (auto& r : rows) {
      if (r.size() < 4) continue;
      double rot = pf(r[3]);
      parts[r[0]] = { numU(r[1], "mm"), numU(r[2], "mm"), std::isnan(rot) ? 0 : rot, "top", at(r, 4), at(r, 5) }; n++;
    }
    return parts;
  }
  auto& h = t.head;
  int cRef = col(h, RX("^(designator|reference|ref|refdes|part)$")); if (cRef < 0) cRef = col(h, RX("designator|ref"));
  int cX = col(h, RX("^(mid ?x|center ?x|pos ?x|posx|x|loc ?x)$")); if (cX < 0) cX = col(h, RX("mid ?x|center ?x|pos ?x|ref ?x"));
  int cY = col(h, RX("^(mid ?y|center ?y|pos ?y|posy|y|loc ?y)$")); if (cY < 0) cY = col(h, RX("mid ?y|center ?y|pos ?y|ref ?y"));
  int cR = col(h, RX("rot|angle")), cL = col(h, RX("layer|side|tb")), cV = col(h, RX("^(val|value|comment|name)$")), cF = col(h, RX("footprint|package"));
  static std::regex bot = RX("^(b|bot|bottom|bottomlayer|back)$");
  for (auto& r : t.rows) {
    S ref = at(r, cRef); if (ref.empty()) continue;
    double x = numU(at(r, cX), unit), y = numU(at(r, cY), unit);
    if (std::isnan(x) || std::isnan(y)) continue;
    S side = cL >= 0 && std::regex_match(trim(at(r, cL)), bot) ? "bottom" : "top";
    double rot = cR >= 0 ? pf(at(r, cR)) : 0; if (std::isnan(rot)) rot = 0;
    parts[ref] = { x, y, rot, side, at(r, cV), at(r, cF) }; n++;
  }
  return parts;
}
S writeCpl(std::vector<PlacedPart> list) {
  std::stable_sort(list.begin(), list.end(), [](const PlacedPart& a, const PlacedPart& b) { return natLess(a.ref, b.ref); });
  S out = "Designator,Mid X,Mid Y,Layer,Rotation\r\n";
  char b[64];
  for (auto& p : list) {
    out += p.ref + ","; snprintf(b, sizeof b, "%.4fmm,%.4fmm,", p.x, p.y); out += b;
    out += p.side == "bottom" ? "Bottom," : "Top,";
    snprintf(b, sizeof b, "%.0f\r\n", jr(p.rot)); out += b;
  }
  return out;
}

// ================================================================ part size from the footprint name
void size(const S& footprint, double& len, double& wid) {
  S f = footprint; for (auto& c : f) c = (char)tolower((unsigned char)c);
  std::smatch m;
  static std::regex r1(R"(l(\d+(?:\.\d+)?)-w(\d+(?:\.\d+)?)(?:.*?-ls(\d+(?:\.\d+)?))?)"), r2(R"((\d+(?:\.\d+)?)\s*[x*]\s*(\d+(?:\.\d+)?)\s*mm)"),
    r3(R"((?:^|[^\d])(01005|0201|0402|0603|0805|1206|1210|1812|2010|2512)(?:[^\d]|$))"), r4(R"((\d+)\s*p(?:in)?\b|(\d+)x(\d+))");
  if (std::regex_search(f, m, r1)) { len = std::max(pf(m[1]), m[3].matched ? pf(m[3]) : 0.0); wid = pf(m[2]); return; }
  if (std::regex_search(f, m, r2)) { len = pf(m[1]); wid = pf(m[2]); return; }
  if (std::regex_search(f, m, r3)) {
    static const std::map<S, std::pair<double, double>> IMP = { { "01005", { 0.4, 0.2 } }, { "0201", { 0.6, 0.3 } }, { "0402", { 1.0, 0.5 } }, { "0603", { 1.6, 0.8 } },
      { "0805", { 2.0, 1.25 } }, { "1206", { 3.2, 1.6 } }, { "1210", { 3.2, 2.5 } }, { "1812", { 4.5, 3.2 } }, { "2010", { 5.0, 2.5 } }, { "2512", { 6.4, 3.2 } } };
    auto s = IMP.at(m[1]); len = s.first + 0.8; wid = s.second + 0.3; return;
  }
  static const std::vector<std::pair<std::regex, std::pair<double, double>>> NAMED = {
    { std::regex("sod-?923"), { 1, 0.8 } }, { std::regex("sod-?523"), { 1.2, 0.8 } }, { std::regex("sod-?323"), { 2.5, 1.3 } }, { std::regex("sod-?123"), { 3.7, 1.6 } },
    { std::regex(R"(sma\b|do-?214ac)"), { 5.2, 2.6 } }, { std::regex(R"(smb\b|do-?214aa)"), { 5.4, 3.6 } }, { std::regex("sot-?23-?[56]|sot-?26|tsot"), { 3, 2.8 } },
    { std::regex("sot-?23|sot-?346"), { 3, 2.4 } }, { std::regex("sot-?89"), { 4.5, 4.1 } }, { std::regex("sot-?223"), { 6.5, 7 } }, { std::regex("sot-?363|sc-?70"), { 2.1, 2.1 } },
    { std::regex("sot-?323|sc-?70-3"), { 2.1, 2.1 } }, { std::regex("to-?252|dpak"), { 6.6, 10 } }, { std::regex("to-?263|d2pak"), { 10.2, 15 } },
    { std::regex("msop-?(8|10)|tssop-?8"), { 3, 4.9 } }, { std::regex("tssop-?(14|16)"), { 5, 6.4 } }, { std::regex("tssop-?20"), { 6.5, 6.4 } },
    { std::regex("sop-?8|soic-?8|so-?8"), { 5, 6 } }, { std::regex("sop-?14|soic-?14"), { 8.7, 6 } }, { std::regex("sop-?16|soic-?16"), { 10, 6 } },
    { std::regex("ssop-?20|qsop-?20"), { 7.2, 6 } }, { std::regex("ssop-?24|qsop-?24"), { 8.7, 6 } }, { std::regex("lqfp-?32|tqfp-?32"), { 9, 9 } },
    { std::regex("lqfp-?48|tqfp-?48"), { 9, 9 } }, { std::regex("lqfp-?64|tqfp-?64"), { 12, 12 } }, { std::regex("qfn-?16|dfn-?8"), { 3, 3 } }, { std::regex("qfn-?20"), { 4, 4 } },
    { std::regex("qfn-?24"), { 4, 4 } }, { std::regex("qfn-?28"), { 5, 5 } }, { std::regex("qfn-?32"), { 5, 5 } }, { std::regex("hc-?49|crystal"), { 11, 4.7 } },
    { std::regex("usb.*c|type-?c"), { 9, 7.5 } }, { std::regex("micro.?usb"), { 8, 5.5 } }, { std::regex("mini.?usb"), { 9.5, 7.5 } }, { std::regex("led-?5050|ws2812"), { 5, 5 } },
    { std::regex("led-?3528"), { 3.5, 2.8 } }, { std::regex("dip-?8"), { 10, 9.5 } }, { std::regex("dip-?14"), { 19, 9.5 } }, { std::regex("dip-?16"), { 21, 9.5 } },
    { std::regex("dip-?20"), { 26, 9.5 } }, { std::regex("dip-?28"), { 36, 9.5 } }, { std::regex("header|pin.?hdr|hdr-?"), { 5, 2.5 } } };
  for (auto& n : NAMED) if (std::regex_search(f, n.first)) { len = n.second.first; wid = n.second.second; return; }
  if (std::regex_search(f, m, r4) && m[1].matched) { len = std::min(30.0, 2.54 * pf(m[1])); wid = 2.54; return; }
  len = 2.6; wid = 2.6;
}

// ================================================================ pads
std::vector<Pad> findPads(const gerber::Board& board, const std::vector<const gerber::Layer*>& layers) {
  const auto& b = board.bbox; double w = b.w(), h = b.h();
  if (layers.empty() || !(w > 0) || !(h > 0)) return {};
  double s = std::min(25.0, 2400 / std::max(w, h));
  int W = (int)std::ceil(w * s) + 2, H = (int)std::ceil(h * s) + 2;
  BLImage img(W, H, BL_FORMAT_A8);
  {
    BLContext ctx(img); ctx.clear_all();
    ctx.set_transform(BLMatrix2D(s, 0, 0, -s, -b.x0 * s + 1, b.y1 * s + 1));
    for (auto* g : layers) {
      ctx.set_fill_style(BLRgba32(0xFFFFFFFF)); ctx.set_stroke_style(BLRgba32(0xFFFFFFFF));
      ctx.set_stroke_caps(BL_STROKE_CAP_ROUND); ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
      for (auto& o : g->ops) {
        ctx.set_comp_op(o.pol ? BL_COMP_OP_SRC_OVER : BL_COMP_OP_DST_OUT);
        if (o.fill) ctx.fill_path(o.path); else { ctx.set_stroke_width(std::max(o.width, 0.01)); ctx.stroke_path(o.path); }
      }
      ctx.set_comp_op(BL_COMP_OP_SRC_OVER);
    }
    ctx.end();
  }
  BLImageData d; img.get_data(&d);
  std::vector<uint8_t> m((size_t)W * H);
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) m[(size_t)y * W + x] = ((const uint8_t*)d.pixel_data)[(size_t)y * d.stride + x] > 120;
  std::vector<int> lab((size_t)W * H, 0), stack((size_t)W * H);
  std::vector<Pad> pads; double mx = 15 * 15 * s * s; int idCount = 0;
  for (size_t i = 0; i < (size_t)W * H; i++) {
    if (!m[i] || lab[i]) continue;
    size_t sp = 0; long n = 0; int x0 = W, x1 = 0, y0 = H, y1 = 0, id = ++idCount;
    stack[sp++] = (int)i; lab[i] = id;
    while (sp) {
      int p = stack[--sp], x = p % W, y = p / W; n++;
      x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y);
      if (x > 0 && m[p - 1] && !lab[p - 1]) { lab[p - 1] = id; stack[sp++] = p - 1; }
      if (x < W - 1 && m[p + 1] && !lab[p + 1]) { lab[p + 1] = id; stack[sp++] = p + 1; }
      if (y > 0 && m[p - W] && !lab[p - W]) { lab[p - W] = id; stack[sp++] = p - W; }
      if (y < H - 1 && m[p + W] && !lab[p + W]) { lab[p + W] = id; stack[sp++] = p + W; }
    }
    Pad pd; pd.x0 = b.x0 + (x0 - 1) / s; pd.x1 = b.x0 + (x1 + 1 - 1) / s; pd.y0 = b.y1 - (y1 + 1 - 1) / s; pd.y1 = b.y1 - (y0 - 1) / s; pd.a = n / (s * s);
    pd.cx = (pd.x0 + pd.x1) / 2; pd.cy = (pd.y0 + pd.y1) / 2;
    if (n >= 3 && n < mx) pads.push_back(pd);
  }
  return pads;
}
Snap snap(const std::vector<Pad>& pads, double x, double y) {
  Snap r;
  if (pads.empty()) return r;
  const double radii[] = { 2.4, 4.2, 7 };
  for (double R : radii) {
    std::vector<const Pad*> near;
    for (auto& d : pads) if (std::hypot(d.cx - x, d.cy - y) < R) near.push_back(&d);
    if (near.size() < 2) continue;
    double cx = x, cy = y, tol = 1.5; std::vector<const Pad*> used; bool has = false;
    for (int it = 0; it < 4; it++) {
      std::vector<const Pad*> m;
      for (auto* d : near) {
        double tx = 2 * cx - d->cx, ty = 2 * cy - d->cy, bd = tol; const Pad* best = nullptr;
        for (auto* q : near) { if (q == d) continue; double dd = std::hypot(q->cx - tx, q->cy - ty), ra = q->a / d->a; if (dd < bd && ra > 0.55 && ra < 1.8) { bd = dd; best = q; } }
        if (best) m.push_back(d);
      }
      if (m.size() < 2) { has = false; break; }
      double sx = 0, sy = 0; for (auto* d : m) { sx += d->cx; sy += d->cy; }
      cx = sx / m.size(); cy = sy / m.size(); used = m; has = true; tol = 0.45;
    }
    if (has && std::hypot(cx - x, cy - y) < std::min(1.8, R * 0.6)) { r.ok = true; r.x = cx; r.y = cy; for (auto* d : used) r.pads.push_back(*d); return r; }
  }
  return r;
}

// ================================================================ PDF
static const int WH_[] = { 278,278,355,556,556,889,667,191,333,333,389,584,278,333,278,278,556,556,556,556,556,556,556,556,556,556,278,278,584,584,584,556,1015,667,667,722,722,667,611,778,722,278,500,667,556,833,722,778,667,778,722,667,611,722,667,944,667,667,611,278,278,278,469,556,333,556,556,500,556,556,278,556,556,222,222,500,222,833,556,556,556,556,333,500,278,556,500,722,500,500,500,334,260,334,584 };
static const int WB_[] = { 278,333,474,556,556,889,722,238,333,333,389,584,278,333,278,278,556,556,556,556,556,556,556,556,556,556,333,333,584,584,584,611,975,722,722,722,722,667,611,778,722,278,556,722,611,833,722,778,667,778,722,667,611,722,667,944,667,667,611,333,278,333,584,556,333,556,611,556,611,556,333,611,611,278,278,556,278,889,611,611,611,611,389,556,333,611,556,778,556,556,500,389,280,389,584 };
// UTF-8 -> WinAnsi bytes
static S ansi(const S& in) {
  S s = std::regex_replace(in, std::regex("\xCE\xA9"), "Ohm");
  s = std::regex_replace(s, std::regex("\xE2\x89\xA4"), "<="); s = std::regex_replace(s, std::regex("\xE2\x89\xA5"), ">="); s = std::regex_replace(s, std::regex("\xC2\xA0"), " ");
  S out; size_t i = 0;
  while (i < s.size()) {
    unsigned char c = s[i]; unsigned cp; int n;
    if (c < 0x80) { cp = c; n = 1; } else if ((c >> 5) == 6) { cp = c & 31; n = 2; } else if ((c >> 4) == 14) { cp = c & 15; n = 3; } else { cp = c & 7; n = 4; }
    for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | (s[i + k] & 63);
    i += n;
    if (cp < 256) out += (char)cp;
    else { static const std::map<unsigned, unsigned char> W = { { 0x2013, 0x96 }, { 0x2014, 0x97 }, { 0x2018, 0x91 }, { 0x2019, 0x92 }, { 0x201C, 0x93 }, { 0x201D, 0x94 }, { 0x2022, 0x95 }, { 0x2026, 0x85 }, { 0x20AC, 0x80 } };
      auto it = W.find(cp); out += it != W.end() ? (char)it->second : '?'; }
  }
  return out;
}
static double textW(const S& s, double size, bool bold) { double w = 0; const int* t = bold ? WB_ : WH_; for (unsigned char c : s) w += (c >= 32 && c <= 126) ? t[c - 32] : 556; return w * size / 1000; }
static S fitT(const S& s0, double size, bool bold, double max) {
  S s = ansi(s0);
  if (textW(s, size, bold) <= max) return s;
  while (s.size() > 1 && textW(s + "\x85", size, bold) > max) s.pop_back();
  return s + "\x85";
}
static const double PT = 72 / 25.4;
static S f2(double n) { double v = jr(n * 100) / 100; char b[32]; snprintf(b, sizeof b, "%.2f", v); S s = b; while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); return s == "-0" ? "0" : s; }
typedef std::array<int, 3> C3;
struct Img { int w, h; std::vector<uint8_t> data; };
struct Page {
  std::vector<S> ops; std::vector<std::pair<S, Img>> images;
  S X(double x) { return f2(x * PT); } S Y(double y) { return f2((297 - y) * PT); }
  void color(C3 c, bool stroke = false) { char b[64]; snprintf(b, sizeof b, "%.3f %.3f %.3f %s", c[0] / 255.0, c[1] / 255.0, c[2] / 255.0, stroke ? "RG" : "rg"); ops.push_back(b); }
  void text(double x, double y, const S& s, double size, bool bold = false, int align = 0, C3 col = { 30, 33, 40 }, bool raw = false) {
    S t = raw ? s : ansi(s); double w = textW(t, size, bold);
    if (align == 1) x -= w / PT / 2; else if (align == 2) x -= w / PT;
    color(col);
    S e; for (char c : t) { if (c == '\\' || c == '(' || c == ')') e += '\\'; e += c; }
    ops.push_back(S("BT /") + (bold ? "F2" : "F1") + " " + f2(size) + " Tf " + X(x) + " " + Y(y) + " Td (" + e + ") Tj ET");
  }
  void rect(double x, double y, double w, double h, const C3* fill, const C3* stroke, double lw = 0.2) {
    if (fill) color(*fill);
    if (stroke) { color(*stroke, true); ops.push_back(f2(lw * PT) + " w"); }
    ops.push_back(X(x) + " " + Y(y + h) + " " + f2(w * PT) + " " + f2(h * PT) + " re " + (fill && stroke ? "B" : fill ? "f" : "S"));
  }
  void line(double x0, double y0, double x1, double y1, C3 c, double lw) { color(c, true); ops.push_back(f2(lw * PT) + " w " + X(x0) + " " + Y(y0) + " m " + X(x1) + " " + Y(y1) + " l S"); }
  void circle(double x, double y, double r, const C3* fill, const C3* stroke, double lw = 0.2) {
    double k = 0.5523 * r; auto P = [&](double a, double b) { return X(a) + " " + Y(b); };
    if (fill) color(*fill);
    if (stroke) { color(*stroke, true); ops.push_back(f2(lw * PT) + " w"); }
    ops.push_back(P(x + r, y) + " m " + P(x + r, y + k) + " " + P(x + k, y + r) + " " + P(x, y + r) + " c " + P(x - k, y + r) + " " + P(x - r, y + k) + " " + P(x - r, y) + " c " +
                  P(x - r, y - k) + " " + P(x - k, y - r) + " " + P(x, y - r) + " c " + P(x + k, y - r) + " " + P(x + r, y - k) + " " + P(x + r, y) + " c " + (fill && stroke ? "B" : fill ? "f" : "S"));
  }
  void image(Img img, double x, double y, double w, double h) {
    S name = "Im" + std::to_string(images.size() + 1); images.push_back({ name, std::move(img) });
    ops.push_back("q " + f2(w * PT) + " 0 0 " + f2(h * PT) + " " + X(x) + " " + Y(y + h) + " cm /" + name + " Do Q");
  }
};
static std::vector<uint8_t> pdf(std::vector<Page>& pages, const S& title) {
  std::vector<uint8_t> out; std::vector<size_t> offs(4096, 0);
  auto put = [&](const S& s) { out.insert(out.end(), s.begin(), s.end()); };
  auto putb = [&](const std::vector<uint8_t>& b) { out.insert(out.end(), b.begin(), b.end()); };
  put("%PDF-1.4\n%\xE2\xE3\xCF\xD3\n");
  int n = 5; std::vector<S> kids;
  struct PO { Page* pg; std::vector<int> imgN; int content, page; };
  std::vector<PO> po;
  for (auto& pg : pages) { PO p{ &pg, {}, 0, 0 }; for (size_t i = 0; i < pg.images.size(); i++) p.imgN.push_back(n++); p.content = n++; p.page = n++; kids.push_back(std::to_string(p.page) + " 0 R"); po.push_back(p); }
  auto obj = [&](int k, const S& body) { offs[k] = out.size(); put(std::to_string(k) + " 0 obj\n" + body + "\nendobj\n"); };
  S kj; for (size_t i = 0; i < kids.size(); i++) { if (i) kj += " "; kj += kids[i]; }
  obj(1, "<< /Type /Catalog /Pages 2 0 R >>");
  obj(2, "<< /Type /Pages /Kids [" + kj + "] /Count " + std::to_string(pages.size()) + " >>");
  obj(3, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>");
  obj(4, "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>");
  for (auto& p : po) {
    for (size_t i = 0; i < p.pg->images.size(); i++) {
      auto& im = p.pg->images[i].second; int k = p.imgN[i]; offs[k] = out.size();
      put(std::to_string(k) + " 0 obj\n<< /Type /XObject /Subtype /Image /Width " + std::to_string(im.w) + " /Height " + std::to_string(im.h) +
          " /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode /Length " + std::to_string(im.data.size()) + " >>\nstream\n");
      putb(im.data); put("\nendstream\nendobj\n");
    }
    S s; for (size_t i = 0; i < p.pg->ops.size(); i++) { if (i) s += "\n"; s += p.pg->ops[i]; }
    obj(p.content, "<< /Length " + std::to_string(s.size()) + " >>\nstream\n" + s + "\nendstream");
    S xo; for (size_t i = 0; i < p.pg->images.size(); i++) { if (i) xo += " "; xo += "/" + p.pg->images[i].first + " " + std::to_string(p.imgN[i]) + " 0 R"; }
    obj(p.page, "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595.28 841.89] /Contents " + std::to_string(p.content) + " 0 R /Resources << /Font << /F1 3 0 R /F2 4 0 R >> /XObject << " + xo + " >> >> >>");
  }
  int info = n++;
  S t; for (char c : ansi(title)) { if (c == '\\' || c == '(' || c == ')') t += '\\'; t += c; }
  obj(info, "<< /Title (" + t + ") /Creator (Interactive BOM by wagiminator) >>");
  size_t xref = out.size();
  put("xref\n0 " + std::to_string(n) + "\n0000000000 65535 f \n");
  for (int i = 1; i < n; i++) { char b[32]; snprintf(b, sizeof b, "%010zu 00000 n \n", offs[i]); put(b); }
  put("trailer\n<< /Size " + std::to_string(n) + " /Root 1 0 R /Info " + std::to_string(info) + " 0 R >>\nstartxref\n" + std::to_string(xref) + "\n%%EOF\n");
  return out;
}
static void jpgWrite(void* ctx, void* data, int size) { auto* v = (std::vector<uint8_t>*)ctx; v->insert(v->end(), (uint8_t*)data, (uint8_t*)data + size); }
static Img boardImage(const gerber::Board& board, bool top, double mmW) {
  const auto& b = board.bbox; double bw = b.w(), bh = b.h();
  double s = std::max(4.0, std::min({ 16.0, mmW * 12 / bw, 4200 / std::max(bw, bh) }));
  gerber::RenderOpts o; o.top = top; o.scale = s; o.mask = 5; o.silk = 1; o.finish = 0;
  gerber::Image src = gerber::render(board, o);
  int W = src.w, H = src.h; std::vector<uint8_t> rgb((size_t)W * H * 3);
  double lw = std::max(1.0, s * 0.15);
  for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
    uint32_t c = src.px[(size_t)y * W + x]; double a = (c >> 24) / 255.0;
    uint8_t* d = &rgb[((size_t)y * W + x) * 3];
    for (int k = 0; k < 3; k++) d[k] = (uint8_t)jr(((c >> (8 * k)) & 255) * a + 255 * (1 - a));
    if (x < lw || y < lw || x >= W - lw || y >= H - lw) { d[0] = 0x9a; d[1] = 0xa0; d[2] = 0xad; }
  }
  Img im; im.w = W; im.h = H;
  stbi_write_jpg_to_func(jpgWrite, &im.data, W, H, 3, rgb.data(), 90);
  return im;
}
static const C3 COLORS[] = { { 31, 111, 178 }, { 196, 62, 28 }, { 46, 139, 64 }, { 142, 68, 173 }, { 214, 130, 0 }, { 0, 128, 128 }, { 190, 40, 110 }, { 90, 96, 110 } };
static const C3 INK = { 30, 33, 40 }, SOFT = { 100, 106, 118 }, RULE = { 214, 218, 226 }, WHITE = { 255, 255, 255 };
struct Lay { int cols; double size, row; struct { double box, num, qty, val, refs, fp; } c; double cw; struct Row { std::vector<S> refs; int n; }; std::vector<Row> rows; double h, k; S arr; };
static void rowLayout(const SheetData& d, Lay& L, double W) {
  L.cw = L.cols == 1 ? W : (W - 6) / 2; double s = L.size;
  if (L.cols == 1) L.c = { 5, 7, 8, 46, 0, 44 }; else L.c = { 4.5, 6.5, 7, 30, 0, 0 };
  L.c.refs = L.cw - L.c.box - L.c.num - L.c.qty - L.c.val - L.c.fp;
  L.rows.clear();
  for (auto* l : d.lines) {
    std::vector<S> lines; S cur; double mx = (L.c.refs - 1.5) * PT;
    for (auto& r : l->refs) { S t = cur.empty() ? r : cur + ", " + r; if (textW(ansi(t), s, false) > mx && !cur.empty()) { lines.push_back(cur + ","); cur = r; } else cur = t; }
    if (!cur.empty()) lines.push_back(cur);
    if (lines.empty()) lines.push_back("");
    L.rows.push_back({ lines, (int)std::max<size_t>(1, lines.size()) });
  }
}
static double tableHeight(const Lay& L) {
  double head = L.row + 1, lineH = L.size * 1.18 / PT; std::vector<double> hs; double all = 0;
  for (auto& r : L.rows) { hs.push_back(L.row + (r.n - 1) * lineH); all += hs.back(); }
  if (L.cols == 1) return head + all;
  double half = 0, acc = 0;
  for (double h : hs) { acc += h; if (acc >= all / 2) { half = std::max(acc, all - acc); break; } }
  return head + half;
}
static void drawTable(std::vector<Page>& pages, const SheetData& d, const Lay& L, double y0, double M, double foot) {
  Page* page = &pages[0]; auto c = L.c; double s = L.size, lineH = s * 1.18 / PT;
  std::vector<double> hs; double all = 0; for (auto& r : L.rows) { hs.push_back(L.row + (r.n - 1) * lineH); all += hs.back(); }
  size_t split = L.rows.size(); double acc = 0;
  if (L.cols == 2) for (size_t i = 0; i < hs.size(); i++) { acc += hs[i]; if (acc >= all / 2) { split = i + 1; break; } }
  int colN = 0; double x = M, y = y0, top = y0;
  auto header = [&]() {
    double hy = y + L.row * 0.62;
    page->text(x + c.box + c.num - 1, hy, "#", s - 0.5, true, 2, SOFT);
    page->text(x + c.box + c.num + c.qty - 1.5, hy, "Qty", s - 0.5, true, 2, SOFT);
    page->text(x + c.box + c.num + c.qty, hy, "Value", s - 0.5, true, 0, SOFT);
    page->text(x + c.box + c.num + c.qty + c.val, hy, "Designators", s - 0.5, true, 0, SOFT);
    if (c.fp) page->text(x + c.box + c.num + c.qty + c.val + c.refs, hy, "Footprint / LCSC", s - 0.5, true, 0, SOFT);
    page->line(x, y + L.row, x + L.cw, y + L.row, INK, 0.25);
    y += L.row + 1;
  };
  header();
  for (size_t i = 0; i < L.rows.size(); i++) {
    auto& r = L.rows[i]; auto* l = d.lines[i]; double h = hs[i];
    if (L.cols == 2 && i == split && colN == 0) { colN = 1; x = M + L.cw + 6; y = top; header(); }
    if (y + h > foot) { pages.emplace_back(); page = &pages.back(); colN = 0; x = M; y = M; top = M; header(); }
    double base = y + L.row * 0.66; C3 colr = COLORS[i % 8];
    page->rect(x + 0.6, y + (L.row - 2.8) / 2, 2.8, 2.8, nullptr, &INK, 0.25);
    double nx = x + c.box + c.num - 1; S label = std::to_string(i + 1); double bw = textW(label, s, true) / PT + 1.6;
    page->rect(nx - bw + 0.8, y + (L.row - s * 1.15 / PT) / 2, bw, s * 1.15 / PT, &colr, nullptr);
    page->text(nx, base, label, s, true, 2, WHITE);
    page->text(x + c.box + c.num + c.qty - 1.5, base, std::to_string(l->refs.size()) + "\xD7", s, true, 2, INK, true);
    S val = l->value.empty() ? S("\xE2\x80\x93") : l->value;
    page->text(x + c.box + c.num + c.qty, base, fitT(val, s, true, (c.val - 1.5) * PT), s, true, 0, INK, true);
    for (size_t k = 0; k < r.refs.size(); k++) page->text(x + c.box + c.num + c.qty + c.val, base + k * lineH, r.refs[k], s);
    if (c.fp) { S fp = l->footprint; if (!l->lcsc.empty()) fp += (fp.empty() ? "" : "  ") + l->lcsc; page->text(x + c.box + c.num + c.qty + c.val + c.refs, base, fitT(fp, s - 0.4, false, (c.fp - 0.5) * PT), s - 0.4, false, 0, SOFT, true); }
    else if (r.n == 1 && !l->footprint.empty()) {
      double vw = textW(fitT(val, s, true, (c.val - 1.5) * PT), s, true) / PT;
      if (vw < c.val - 8) page->text(x + c.box + c.num + c.qty + vw + 1.2, base, fitT(l->footprint, s - 1, false, (c.val - vw - 2.5) * PT), s - 1, false, 0, SOFT, true);
    }
    y += h;
    page->line(x, y, x + L.cw, y, RULE, 0.15);
  }
}
std::vector<uint8_t> sheet(const SheetData& d) {
  double M = 12, W = 210 - 2 * M;
  std::vector<Page> pages(1);
  const auto& b = d.board->bbox; double bw = b.w(), bh = b.h();
  std::vector<bool> sides = { true }; bool hasBottom = false;
  for (auto* l : d.lines) for (auto& r : l->refs) { double x, y; S side; if (d.pos(r, x, y, side) && side == "bottom") hasBottom = true; }
  if (hasBottom) sides.push_back(false);
  Page& p0 = pages[0];
  p0.text(M, M + 5, fitT(d.title, 15, true, W * PT - 120), 15, true, 0, INK, true);
  p0.text(210 - M, M + 2.5, "Soldering sheet", 8, false, 2, SOFT);
  p0.text(210 - M, M + 6, d.date, 8, false, 2, SOFT);
  p0.text(M, M + 10.5, fitT(d.info, 8.5, false, W * PT), 8.5, false, 0, SOFT, true);
  double y = M + 14;
  std::vector<Lay> layouts = { { 1, 7.5, 4.6 }, { 2, 7.5, 4.6 }, { 2, 6.6, 3.9 }, { 2, 5.8, 3.4 } };
  double foot = 297 - M - 3, capH = 4, gap = 6; int n = (int)sides.size(); Lay* best = nullptr;
  for (auto& L : layouts) {
    rowLayout(d, L, W); L.h = tableHeight(L);
    double room = foot - y - L.h - 8;
    L.arr = "row"; L.k = std::min({ (W - gap * (n - 1)) / n / bw, (room - capH) / bh, 8.0 });
    if (n == 2) { double k2 = std::min({ W / bw, (room - 2 * capH - gap) / 2 / bh, 8.0 }); if (k2 > L.k) { L.k = k2; L.arr = "column"; } }
    if (!best || L.k > best->k) best = &L;
  }
  Lay* L = best; for (auto& x : layouts) if (x.k >= best->k * 0.8 && x.k > 0.6) { L = &x; break; }
  double k = std::max(0.3, L->k), pw = bw * k, ph = bh * k;
  struct Mark { double x, y; bool top; size_t i; double r; };
  std::vector<Mark> marks;
  for (size_t i = 0; i < d.lines.size(); i++) for (auto& r : d.lines[i]->refs) { double x, yy; S side; if (d.pos(r, x, yy, side)) marks.push_back({ x, yy, side != "bottom", i, d.lines[i]->r }); }
  double mr = std::max(1.15, std::min(2.1, 0.5 * std::sqrt(pw * ph / std::max<size_t>(1, marks.size())) * 0.55));
  for (int si = 0; si < n; si++) {
    bool top = sides[si]; double bx, cy;
    if (L->arr == "row") { bx = M + (W - (pw * n + gap * (n - 1))) / 2 + si * (pw + gap); cy = y; }
    else { bx = M + (W - pw) / 2; cy = y + si * (capH + ph + gap); }
    double by = cy + capH;
    p0.text(bx, cy + 2.6, top ? "Top side" : "Bottom side (seen from below)", 7.5, true, 0, SOFT);
    p0.image(boardImage(*d.board, top, pw), bx, by, pw, ph);
    auto at = [&](const Mark& m, double& X, double& Y) { X = bx + (top ? m.x - b.x0 : b.x1 - m.x) * k; Y = by + (b.y1 - m.y) * k; };
    for (auto& m : marks) if (m.top == top) { double X, Y; at(m, X, Y); C3 c = COLORS[m.i % 8]; p0.circle(X, Y, std::max(mr, m.r * k), nullptr, &c, 0.25); }
    for (auto& m : marks) if (m.top == top) {
      double X, Y; at(m, X, Y); C3 c = COLORS[m.i % 8]; S label = std::to_string(m.i + 1);
      p0.circle(X, Y, mr, &c, &WHITE, 0.2);
      double fs = mr * PT * (label.size() > 2 ? 0.78 : label.size() > 1 ? 0.98 : 1.15);
      fs = jr(fs * 100) / 100;
      p0.text(X, Y + fs / PT * 0.36, label, fs, true, 1, WHITE);
    }
  }
  y += (L->arr == "column" ? n * (capH + ph) + (n - 1) * gap : capH + ph) + 6;
  drawTable(pages, d, *L, y, M, foot);
  for (size_t i = 0; i < pages.size(); i++) {
    pages[i].text(M, 297 - M + 2, ansi(d.source), 6.5, false, 0, SOFT, true);
    pages[i].text(210 - M, 297 - M + 2, S("Interactive BOM \xC2\xB7 wagiminator.github.io/apps/interactive-bom") + (pages.size() > 1 ? "  \xC2\xB7  page " + std::to_string(i + 1) + " of " + std::to_string(pages.size()) : ""), 6.5, false, 2, SOFT);
  }
  return pdf(pages, d.title);
}

}  // namespace ibom
