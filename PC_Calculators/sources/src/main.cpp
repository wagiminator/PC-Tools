// Electronics Calculators: regulators, chargers, resistors, LEDs, MCU timing, traces, vias, DC/DC converters
#include "app.h"
#include "ui.h"
#include "num.h"
#include <map>
#include <set>
#include <functional>
#include <algorithm>
#include <cmath>
#include <utility>

using num::si; using num::rn; using num::pct; using num::fixed; using num::str;
typedef std::string S;

namespace {

// ================================================================ values of all inputs (kept between runs)
std::map<S, S> V;
std::set<S> bad;
void def(const S& id, const S& v) { V[id] = app::store::get("v." + id, v); }
void put(const S& id, const S& v) { V[id] = v; app::store::set("v." + id, v); }
double val(const S& id) {
  double v = num::parse(V[id]);
  bool b = false;
  for (char c : V[id]) if (!isspace((unsigned char)c)) { b = true; break; }
  if (b && !std::isfinite(v)) bad.insert(id); else bad.erase(id);
  return v;
}
int sel(const S& id) { return atoi(V[id].c_str()); }
// input field bound to V[id]
void fld(const S& id, const char* label, const char* unit = nullptr, int span = 1) {
  ui::nextField(span);
  if (ui::field((S(label) + "##" + id).c_str(), V[id], unit, 0, bad.count(id) > 0)) app::store::set("v." + id, V[id]);
}
bool cmb(const S& id, const char* label, const std::vector<S>& items, int span = 1) {
  ui::nextField(span);
  int i = sel(id);
  if (ui::combo((S(label) + "##" + id).c_str(), i, items)) { put(id, std::to_string(i)); return true; }
  return false;
}
S esc(const S& s) { S r; for (char c : s) r += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : S(1, c); return r; }
S big(const S& s) { return "<big>" + s + "</big>"; }
S cls(const char* c, const S& s) { return S("<") + c + ">" + s + "</" + c + ">"; }

// ================================================================ E series
const double E24[] = { 1.0, 1.1, 1.2, 1.3, 1.5, 1.6, 1.8, 2.0, 2.2, 2.4, 2.7, 3.0, 3.3, 3.6, 3.9, 4.3, 4.7, 5.1, 5.6, 6.2, 6.8, 7.5, 8.2, 9.1 };
std::vector<double> E96;
const std::vector<S> SERIES = { "E6", "E12", "E24", "E48", "E96" };
std::map<S, std::vector<double>> cacheS;
std::vector<double> bases(const S& n) {
  std::vector<double> o;
  if (n == "E6") for (int i = 0; i < 24; i += 4) o.push_back(E24[i]);
  else if (n == "E12") for (int i = 0; i < 24; i += 2) o.push_back(E24[i]);
  else if (n == "E24") o.assign(E24, E24 + 24);
  else if (n == "E48") for (int i = 0; i < 96; i += 2) o.push_back(E96[i]);
  else o = E96;
  return o;
}
const std::vector<double>& series(const S& n) {
  auto it = cacheS.find(n);
  if (it != cacheS.end()) return it->second;
  std::vector<double> out;
  for (int d = 0; d <= 6; d++) for (double b : bases(n)) out.push_back(num::roundPrec(b * std::pow(10, d), 3));
  out.push_back(1e7);
  return cacheS[n] = out;
}
double nearest(double v, const S& n, int how) {   // 0 near, 1 up, -1 down; NaN if none
  double best = NAN;
  for (double x : series(n)) {
    if (how == 1 && x < v * (1 - 1e-9)) continue;
    if (how == -1 && x > v * (1 + 1e-9)) continue;
    if (std::isnan(best) || std::fabs(std::log(x / v)) < std::fabs(std::log(best / v))) best = x;
  }
  return best;
}
struct Pair { double a, b, r, err; };
std::vector<Pair> ratioPairs(double ratio, const S& n, double lo, double hi, bool sumRange) {
  std::vector<Pair> out;
  for (double b : series(n)) {
    if (!sumRange && (b < lo || b > hi)) continue;
    double ideal = ratio * b;
    for (double a : { nearest(ideal, n, -1), nearest(ideal, n, 1) }) {
      if (std::isnan(a) || a == 0) continue;
      if (sumRange && (a + b < lo || a + b > hi)) continue;
      out.push_back({ a, b, a / b, (a / b) / ratio - 1 });
    }
  }
  std::vector<Pair> u; std::set<std::pair<double, double>> seen;
  for (auto& p : out) if (seen.insert({ p.a, p.b }).second) u.push_back(p);
  std::stable_sort(u.begin(), u.end(), [](const Pair& x, const Pair& y) {
    double d = std::fabs(x.err) - std::fabs(y.err);
    return d != 0 ? d < 0 : x.b < y.b;
  });
  return u;
}
S curSeries(const S& id) { int i = sel(id); return SERIES[std::clamp(i, 0, 4)]; }
void seriesField(const S& id) { cmb(id, "Series", SERIES); }

// result block
void result(const S& html) { if (html.empty()) return; ImGui::Dummy(ImVec2(0, ui::s(2))); ui::rich(html, 0, 15.5f); }
void noteLine(const S& t) { if (!t.empty()) { ImGui::Dummy(ImVec2(0, ui::s(2))); ui::note(t); } }

// ================================================================ feedback divider
struct Reg { const char* name; double vref; const char* note; };
const Reg REGS[] = {
  { "MT3608 (boost, SEPIC)", 0.6, "MT3608: 1.2 MHz boost converter with 4 A switch, used in the SEPIC and boost boards of the Power Boards." },
  { "SX1308 (boost)", 0.6, "" },
  { "SD8942 (buck)", 0.6, "SD8942: used in the 78xx replacement of the Power Boards (V = 0.6 \xC2\xB7 (R1 / R2 + 1), R1 = top)." },
  { "MP1584 (buck)", 0.8, "" }, { "MP2307 (buck)", 0.925, "" }, { "LM2596-ADJ (buck)", 1.23, "" }, { "LM2577-ADJ (boost)", 1.23, "" },
  { "XL6009 (boost, SEPIC)", 1.25, "" }, { "MC34063 (buck, boost, inverting)", 1.25, "" },
  { "LM317 (linear)", 1.25, "LM317: the adjust pin current (about 50 \xC2\xB5" "A) flows through R_bottom too; keep R_top small (120\xE2\x80\x93" "240 \xCE\xA9) for exact values." },
  { "AMS1117-ADJ (linear)", 1.25, "AMS1117-ADJ: needs about 5 mA load; R_top of 120 \xCE\xA9 does that by itself." },
  { "Other", 0, "" } };
const int NREGS = sizeof REGS / sizeof REGS[0];
const double FB_RANGE[][2] = { { 1e3, 10e3 }, { 2e3, 47e3 }, { 10e3, 100e3 }, { 47e3, 1e6 } };
const std::vector<S> FB_RANGE_N = { "1 k \xE2\x80\x93 10 k", "2 k \xE2\x80\x93 47 k", "10 k \xE2\x80\x93 100 k", "47 k \xE2\x80\x93 1 M" };
const double DV_RANGE[][2] = { { 1e3, 10e3 }, { 10e3, 100e3 }, { 100e3, 1e6 }, { 1e6, 10e6 } };
const std::vector<S> DV_RANGE_N = { "1 k \xE2\x80\x93 10 k", "10 k \xE2\x80\x93 100 k", "100 k \xE2\x80\x93 1 M", "1 M \xE2\x80\x93 10 M" };

void pairTable(const char* id, const std::vector<Pair>& ps, std::function<double(const Pair&)> vfn, double want, double base,
               bool sum, const S& rtId, const S& rbId, const S& empty) {
  if (ui::beginTable(id, 5, true)) {
    ui::header({ "R<sub>top</sub>", "R<sub>bottom</sub>", "V<sub>out</sub>", "Error", "Current" }, { false, false, true, true, true });
    if (ps.empty()) { ui::rowClicked(0); ui::cell(empty); }
    for (size_t i = 0; i < ps.size(); i++) {
      const Pair& p = ps[i];
      double v = vfn(p);
      if (ui::rowClicked((int)i)) { put(rtId, rn(p.a)); put(rbId, rn(p.b)); }
      S b0 = i == 0 ? "<b>" : "", b1 = i == 0 ? "</b>" : "";
      ui::cell(b0 + rn(p.a) + b1); ui::cell(b0 + rn(p.b) + b1);
      ui::cell(b0 + fixed(v, 3) + " V" + b1, true);
      ui::cell(pct(v / want - 1), true);
      ui::cell(si(sum ? base / (p.a + p.b) : v / (p.a + p.b), "A"), true);
    }
    ui::endTable();
  }
}

void calcFeedback() {
  std::vector<S> names;
  for (auto& r : REGS) names.push_back(S(r.name) + (r.vref ? " \xC2\xB7 " + str(r.vref) + " V" : ""));
  int ci = sel("fb-chip");
  ImVec2 av = ImGui::GetContentRegionAvail();
  bool two = av.x > ui::s(760);
  float colW = two ? (av.x - ui::s(28)) * 0.5f : av.x;
  ImGui::BeginGroup();
  ImGui::PushItemWidth(colW);
  ImGui::BeginChild("##fbl", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY);
  ui::beginFields(140);
  if (cmb("fb-chip", "Regulator", names, 2)) { const Reg& r = REGS[sel("fb-chip")]; if (r.vref) put("fb-vref", str(r.vref)); }
  fld("fb-vref", "V<sub>ref</sub> (FB)", "V");
  fld("fb-vout", "Wanted V<sub>out</sub>", "V");
  seriesField("fb-series");
  cmb("fb-range", "R<sub>bottom</sub> range", FB_RANGE_N);
  ui::endFields();
  noteLine(REGS[std::clamp(ci, 0, NREGS - 1)].note);
  ui::subheading("Check two resistors");
  ui::beginFields(140);
  fld("fb-rt", "R<sub>top</sub>", "\xCE\xA9");
  fld("fb-rb", "R<sub>bottom</sub>", "\xCE\xA9");
  ui::endFields();
  double vref = val("fb-vref"), vout = val("fb-vout"), rt = val("fb-rt"), rb = val("fb-rb");
  if (rt >= 0 && rb > 0 && vref > 0)
    result("V<sub>out</sub> = " + big(fixed(vref * (1 + rt / rb), 3) + " V") + "<br>Divider current " + si(vref / rb, "A") +
           ", R<sub>top</sub> : R<sub>bottom</sub> = " + fixed(rt / rb, 4));
  ImGui::EndChild();
  ImGui::PopItemWidth();
  ImGui::EndGroup();
  if (two) ImGui::SameLine(0, ui::s(28));
  ImGui::BeginGroup();
  ImGui::BeginChild("##fbr", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY);
  ui::subheading("Nearest pairs");
  ui::note("Click one to check it.");
  S name = curSeries("fb-series");
  int rg = std::clamp(sel("fb-range"), 0, 3);
  std::vector<Pair> ps;
  if (vref > 0 && vout > vref) { ps = ratioPairs(vout / vref - 1, name, FB_RANGE[rg][0], FB_RANGE[rg][1], false); if (ps.size() > 8) ps.resize(8); }
  pairTable("fbp", ps, [&](const Pair& p) { return vref * (1 + p.r); }, vout, 0, false, "fb-rt", "fb-rb",
            "V<sub>out</sub> must be higher than V<sub>ref</sub>.");
  ImGui::EndChild();
  ImGui::EndGroup();
}

// ================================================================ charge current
struct Charger { const char* name; double k; const char* pin; double max, min; const char* note; };
const Charger CHARGERS[] = {
  { "TP4056 (Li-ion, 4.2 V, PROG)", 1200, "R<sub>PROG</sub>", 1000, 0, "TP4056: I = 1200 V / R_PROG, up to 1 A; the datasheet table gives slightly more at small currents (10 k \xE2\x86\x92 130 mA). Pre-charge below 2.9 V is 1/10 of the current." },
  { "TP4054 / LTC4054 (Li-ion, PROG)", 1000, "R<sub>PROG</sub>", 500, 0, "TP4054 / LTC4054: I = 1000 V / R_PROG, up to 500 mA." },
  { "MCP73831 (Li-ion, PROG)", 1000, "R<sub>PROG</sub>", 500, 15, "MCP73831: I = 1000 V / R_PROG, 15 to 500 mA." },
  { "CN3058E (LiFePO4, 3.6 V, ISET)", 1218, "R<sub>ISET</sub>", 1000, 0, "CN3058E: I = 1218 V / R_ISET, up to 1 A. Below 2.5 V it pre-charges with 10 % of the current." },
  { "IP2312 (Li-ion, switching, ISET)", 135000, "R<sub>ISET</sub>", 3000, 0, "IP2312: R_ISET = 135 kV / I (135 k \xE2\x86\x92 1 A, 45 k \xE2\x86\x92 3 A); without R_ISET it charges with about 2.1 A, as in the Power Boards." } };
void calcCharger() {
  std::vector<S> names; for (auto& c : CHARGERS) names.push_back(c.name);
  ui::beginFields(140);
  cmb("ch-chip", "Charger", names, 2);
  fld("ch-i", "Charge current", "mA");
  seriesField("ch-series");
  ui::endFields();
  const Charger& c = CHARGERS[std::clamp(sel("ch-chip"), 0, 4)];
  double i = val("ch-i") / 1000; S name = curSeries("ch-series");
  if (i > 0) {
    double r = c.k / i, up = nearest(r, name, 1), dn = nearest(r, name, -1);
    S warn = i * 1000 > c.max ? " " + cls("bad", "more than the " + str(c.max) + " mA of this charger") :
             (c.min && i * 1000 < c.min) ? " " + cls("bad", "less than the " + str(c.min) + " mA of this charger") : "";
    result(S(c.pin) + " = " + big(si(r, "\xCE\xA9")) + warn + "<br>" +
           (up == dn ? rn(up) + " is in the " + name + " series"
                     : rn(up) + " \xE2\x86\x92 " + si(c.k / up * 1000, "") + "mA, " + rn(dn) + " \xE2\x86\x92 " + si(c.k / dn * 1000, "") + "mA"));
  }
  ui::subheading("Common values");
  if (ui::beginTable("cht", 4)) {
    ui::header({ "Current", (S(c.pin) + " exact").c_str(), name.c_str(), "gives" }, { true, true, true, true });
    int row = 0;
    for (double ma : { 50, 100, 150, 200, 250, 300, 400, 500, 600, 700, 800, 1000, 1500, 2000, 2500, 3000 }) {
      if (ma > c.max || (c.min && ma < c.min)) continue;
      double r = c.k / (ma / 1000), n = nearest(r, name, 0);
      ui::rowClicked(row++);
      ui::cell(str(ma) + " mA", true); ui::cell(si(r, "\xCE\xA9"), true); ui::cell(rn(n), true); ui::cell(str(num::jsRound(c.k / n * 1000)) + " mA", true);
    }
    ui::endTable();
  }
  noteLine(c.note);
}

// ================================================================ linear regulator heat
struct Pkg { const char* n; double th; };
const Pkg PKGS[] = { { "SOT-23 / SOT-23-5", 250 }, { "SOT-89", 180 }, { "SOT-223", 90 }, { "TO-252 (DPAK)", 70 }, { "TO-220, no heatsink", 50 }, { "Other", 0 } };
void calcLdo() {
  std::vector<S> pk; for (auto& p : PKGS) pk.push_back(S(p.n) + (p.th ? " \xC2\xB7 " + str(p.th) + " \xC2\xB0" "C/W" : ""));
  ui::beginFields(140);
  fld("ldo-vin", "V<sub>in</sub>", "V"); fld("ldo-vout", "V<sub>out</sub>", "V");
  fld("ldo-i", "Load current", "mA"); fld("ldo-iq", "Quiescent current", "mA");
  if (cmb("ldo-pkg", "Package", pk)) { const Pkg& p = PKGS[sel("ldo-pkg")]; if (p.th) put("ldo-th", str(p.th)); }
  fld("ldo-th", "\xCE\xB8<sub>JA</sub>", "\xC2\xB0" "C/W"); fld("ldo-ta", "Ambient", "\xC2\xB0" "C"); fld("ldo-tj", "T<sub>J</sub> max", "\xC2\xB0" "C");
  ui::endFields();
  double vin = val("ldo-vin"), vout = val("ldo-vout"), i = val("ldo-i") / 1000, iq = val("ldo-iq") / 1000, th = val("ldo-th"), ta = val("ldo-ta"), tj = val("ldo-tj");
  if (std::isnan(iq) || iq == 0) iq = 0;
  if (vin > 0 && vout > 0 && i >= 0) {
    if (vout >= vin) result(cls("bad", "V<sub>in</sub> must be higher than V<sub>out</sub> (plus the dropout)."));
    else {
      double p = (vin - vout) * i + vin * iq, t = ta + p * th, imax = ((tj - ta) / th - vin * iq) / (vin - vout);
      S h = "Heat " + big(si(p, "W")) + ", efficiency " + fixed(vout * i / (vin * (i + iq)) * 100, 0) + " %";
      if (th > 0) h += "<br>Junction temperature about " + cls(t > tj ? "bad" : t > tj - 25 ? "warn" : "ok", fixed(t, 0) + " \xC2\xB0" "C") +
                       ", at most " + si(std::max(0.0, imax), "A") + " at " + str(tj) + " \xC2\xB0" "C";
      if (t > tj) h += "<br>Too hot: lower V<sub>in</sub>, add copper or use a switching regulator.";
      result(h);
    }
  }
  noteLine("\xCE\xB8<sub>JA</sub> depends on the copper around the part; the presets are typical datasheet values.");
}

// ================================================================ battery runtime
S dur(double h) {
  if (!std::isfinite(h)) return "forever";
  return h < 48 ? fixed(h, 1) + " hours" : h < 24 * 60 ? fixed(h / 24, 1) + " days" : fixed(h / 24 / 30.4, 1) + " months";
}
void calcBattery() {
  ui::beginFields(140);
  fld("bat-c", "Capacity", "mAh"); fld("bat-u", "Usable", "%"); fld("bat-ia", "Active current", "mA");
  fld("bat-d", "Active time", "%"); fld("bat-is", "Sleep current", "\xC2\xB5" "A"); fld("bat-ic", "Charge current", "mA");
  ui::endFields();
  double c = val("bat-c") / 1000, u = val("bat-u") / 100, ia = val("bat-ia") / 1000, d = val("bat-d") / 100, is = val("bat-is") / 1e6, ic = val("bat-ic") / 1000;
  if (!(c > 0 && u > 0 && ia >= 0 && d >= 0 && d <= 1 && is >= 0)) return;
  double avg = ia * d + is * (1 - d), h = avg > 0 ? c * u / avg : INFINITY;
  S r = "Average current " + si(avg, "A") + "<br>Runtime " + big(dur(h));
  if (h > 24 * 365) r += "<br>" + cls("warn", "The self-discharge of the battery (a few % per month) will end it first.");
  if (ic > 0) r += "<br>Charging from empty takes about " + dur(c / ic * 1.2) + " (" +
                   (c / ic > 1 ? "constant current, then the slower constant voltage phase" : "including the constant voltage phase") + ")";
  result(r);
}

// ================================================================ clearance (IPC-2221 table 6-1)
const double CLEAR[3][10] = {
  { 0.1, 0.1, 0.6, 0.6, 0.6, 1.25, 1.25, 1.25, 2.5, 0.005 },     // b2
  { 0.05, 0.05, 0.13, 0.13, 0.4, 0.4, 0.4, 0.4, 0.8, 0.00305 },  // b4
  { 0.05, 0.05, 0.1, 0.1, 0.2, 0.2, 0.2, 0.2, 0.25, 0.0025 } };  // b1
const double CL_V[] = { 15, 30, 50, 100, 150, 170, 250, 300, 500 };
void calcClearance() {
  ui::beginFields(160);
  fld("cl-v", "Voltage (DC or peak AC)", "V");
  cmb("cl-kind", "Conductors", { "Outer layer, uncoated (B2)", "Outer layer, conformal coating (B4)", "Inner layer (B1)" });
  ui::endFields();
  double v = std::fabs(val("cl-v"));
  const double* t = CLEAR[std::clamp(sel("cl-kind"), 0, 2)];
  if (std::isfinite(v)) {
    int k = -1; for (int i = 0; i < 9; i++) if (v <= CL_V[i]) { k = i; break; }
    double d = k >= 0 ? t[k] : t[8] + (v - 500) * t[9];
    result("Spacing at least " + big(fixed(d, 2) + " mm") + " (" + fixed(d / 0.0254, 1) + " mil)" +
           (d < 0.127 ? "<br>The board makers' minimum of about 0.1\xE2\x80\x93" "0.13 mm comes first." : ""));
  }
  noteLine("Up to 3050 m above sea level. For mains voltages the safety standards of the device (creepage distances, insulation) apply and ask for more; 230 V AC has a peak of 325 V.");
}

// ================================================================ LEDs
struct Led { const char* n; double vf; };
const Led LEDS[] = { { "Red", 2.0 }, { "Orange", 2.0 }, { "Yellow", 2.1 }, { "Yellow-green", 2.1 }, { "Green (true green)", 3.0 }, { "Blue", 3.0 }, { "White", 3.0 }, { "Infrared", 1.2 }, { "UV", 3.3 } };
S pkgOf(double p) {
  return p <= 0.05 ? "0402 (63 mW)" : p <= 0.08 ? "0603 (100 mW)" : p <= 0.1 ? "0805 (125 mW)" : p <= 0.2 ? "1206 (250 mW)" : p <= 0.4 ? "2010 (500 mW) or 1/2 W" : "1 W or more";
}
void calcLed() {
  std::vector<S> cols; for (auto& l : LEDS) cols.push_back(S(l.n) + " (" + fixed(l.vf, 1) + " V)"); cols.push_back("Other");
  ui::beginFields(140);
  fld("led-v", "Supply", "V");
  if (cmb("led-col", "LED colour", cols) && sel("led-col") < 9) put("led-vf", str(LEDS[sel("led-col")].vf));
  fld("led-vf", "Forward voltage V<sub>f</sub>", "V"); fld("led-n", "LEDs in series"); fld("led-i", "Current", "mA");
  seriesField("led-series");
  ui::endFields();
  double v = val("led-v"), vf = val("led-vf"), nn = num::jsRound(val("led-n")), i = val("led-i") / 1000;
  int n = std::max(1, (std::isfinite(nn) && nn != 0) ? (int)nn : 1);
  S name = curSeries("led-series");
  double drop = v - n * vf;
  if (i > 0 && v > 0) {
    if (drop <= 0) result(cls("bad", "The supply is not higher than the " + std::to_string(n) + " \xC3\x97 " + str(vf) + " V of the LEDs."));
    else {
      double r = drop / i, rs = nearest(r, name, 1), ia = drop / rs, p = drop * ia;
      result("R = " + si(r, "\xCE\xA9") + " \xE2\x86\x92 " + big(rn(rs) + " \xCE\xA9") + " (" + name + ")<br>Current " + si(ia, "A") + ", resistor " + si(p, "W") +
             " \xE2\x86\x92 at least " + pkgOf(p) + ", LED " + si(vf * ia, "W") + " each" +
             (drop < 0.15 * v ? "<br>" + cls("warn", "Little voltage left for the resistor: the current depends strongly on V<sub>f</sub> and the supply.") : ""));
    }
  }
  noteLine("Modern LEDs are bright at 1\xE2\x80\x93" "5 mA; 20 mA is the rating, not the target.");
}
struct Drv { const char* n; double vfb; };
const Drv DRIVERS[] = { { "TPS61169 (boost LED driver)", 0.204 }, { "PT4115 (buck LED driver)", 0.1 }, { "Other", 0 } };
void calcLedcc() {
  std::vector<S> d; for (auto& x : DRIVERS) d.push_back(S(x.n) + (x.vfb ? " \xC2\xB7 " + str(x.vfb * 1000) + " mV" : ""));
  ui::beginFields(140);
  if (cmb("cc-chip", "Driver", d, 2)) { const Drv& x = DRIVERS[sel("cc-chip")]; if (x.vfb) put("cc-vfb", str(x.vfb)); }
  fld("cc-vfb", "V<sub>FB</sub>", "V"); fld("cc-i", "LED current", "mA"); seriesField("cc-series");
  ui::endFields();
  double vfb = val("cc-vfb"), i = val("cc-i") / 1000; S name = curSeries("cc-series");
  if (!(vfb > 0 && i > 0)) return;
  double r = vfb / i, up = nearest(r, name, 1), dn = nearest(r, name, -1);
  result("R<sub>sense</sub> = " + big(si(r, "\xCE\xA9")) + "<br>" +
         (up == dn ? rn(up) + " \xCE\xA9 is in the " + name + " series"
                   : rn(up) + " \xCE\xA9 \xE2\x86\x92 " + si(vfb / up, "A") + ", " + rn(dn) + " \xCE\xA9 \xE2\x86\x92 " + si(vfb / dn, "A")) +
         "<br>Power in the resistor " + si(vfb * i, "W"));
}

// ================================================================ voltage divider
void calcDivider() {
  ImVec2 av = ImGui::GetContentRegionAvail();
  bool two = av.x > ui::s(760);
  float colW = two ? (av.x - ui::s(28)) * 0.5f : av.x;
  ImGui::BeginChild("##dvl", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY);
  ui::beginFields(140);
  fld("dv-vin", "V<sub>in</sub>", "V"); fld("dv-vout", "Wanted V<sub>out</sub>", "V");
  seriesField("dv-series"); cmb("dv-range", "R<sub>top</sub> + R<sub>bottom</sub>", DV_RANGE_N);
  ui::endFields();
  ui::subheading("Check");
  ui::beginFields(140);
  fld("dv-rt", "R<sub>top</sub>", "\xCE\xA9"); fld("dv-rb", "R<sub>bottom</sub>", "\xCE\xA9");
  cmb("dv-bits", "ADC", { "8 bit", "10 bit", "12 bit", "16 bit" }); fld("dv-aref", "ADC reference", "V");
  ui::endFields();
  double vin = val("dv-vin"), vout = val("dv-vout"), rt = val("dv-rt"), rb = val("dv-rb"), aref = val("dv-aref");
  const int BITS[] = { 8, 10, 12, 16 };
  int bits = BITS[std::clamp(sel("dv-bits"), 0, 3)];
  if (rt >= 0 && rb > 0 && vin > 0) {
    double v = vin * rb / (rt + rb), mx = std::pow(2, bits) - 1, adc = num::jsRound(v / aref * mx);
    S r = "V<sub>out</sub> = " + big(fixed(v, 3) + " V") + " (" + fixed(rb / (rt + rb), 4) + " \xC2\xB7 V<sub>in</sub>)<br>Current " + si(vin / (rt + rb), "A") +
          ", source impedance " + si(rt * rb / (rt + rb), "\xCE\xA9");
    if (aref > 0) r += "<br>ADC reading " + (adc > mx ? cls("bad", "over the range (" + str(adc) + ")") : str(adc) + " of " + str(mx)) +
                       ", one step = " + si(aref / mx * (rt + rb) / rb, "V") + " at the input";
    if (rt * rb / (rt + rb) > 10e3) r += "<br>" + cls("warn", "Over 10 k\xCE\xA9: put a capacitor (about 100 nF) from the ADC pin to ground.");
    result(r);
  }
  ImGui::EndChild();
  if (two) ImGui::SameLine(0, ui::s(28));
  ImGui::BeginChild("##dvr", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY);
  ui::subheading("Nearest pairs");
  ui::note("Click one to check it.");
  S name = curSeries("dv-series"); int rg = std::clamp(sel("dv-range"), 0, 3);
  std::vector<Pair> ps;
  if (vin > 0 && vout > 0 && vout < vin) { ps = ratioPairs(vin / vout - 1, name, DV_RANGE[rg][0], DV_RANGE[rg][1], true); if (ps.size() > 6) ps.resize(6); }
  pairTable("dvp", ps, [&](const Pair& p) { return vin * p.b / (p.a + p.b); }, vout, vin, true, "dv-rt", "dv-rb",
            "V<sub>out</sub> must lie between 0 and V<sub>in</sub>.");
  ImGui::EndChild();
}

// ================================================================ resistor values
void calcCombo() {
  ui::beginFields(140);
  fld("cb-r", "Wanted value", "\xCE\xA9"); seriesField("cb-series");
  ui::endFields();
  double r = val("cb-r"); S name = curSeries("cb-series");
  if (!(r > 0)) return;
  const auto& s = series(name);
  double dn = nearest(r, name, -1), up = nearest(r, name, 1);
  bool hS = false, hP = false; double sa = 0, sb = 0, sv = 0, pa = 0, pb = 0, pv = 0;
  for (double a : s) {
    if (a >= r) continue;
    double b = nearest(r - a, name, 0);
    if (std::isnan(b)) continue;
    if (!hS || std::fabs(a + b - r) < std::fabs(sv - r) || (std::fabs(a + b - r) == std::fabs(sv - r) && std::max(a, b) > std::max(sa, sb))) {
      hS = true; sa = std::max(a, b); sb = std::min(a, b); sv = a + b;
    }
  }
  for (double a : s) {
    if (a <= r) continue;
    double bi = 1 / (1 / r - 1 / a); if (!(bi > 0)) continue;
    double b = nearest(bi, name, 0), v = a * b / (a + b);
    if (!hP || std::fabs(v - r) < std::fabs(pv - r)) { hP = true; pa = std::min(a, b); pb = std::max(a, b); pv = v; }
  }
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  if (ui::beginTable("cbt", 3)) {
    ui::header({ "Choice", "Value", "Error" }, { false, true, true });
    auto row = [&](int i, const S& w, double v) { ui::rowClicked(i); ui::cell(w); ui::cell(si(v, "\xCE\xA9", 4), true); ui::cell(pct(v / r - 1), true); };
    row(0, "Next lower " + name + ": " + rn(dn), dn);
    row(1, "Next higher " + name + ": " + rn(up), up);
    if (hS) row(2, "In series: " + rn(sa) + " + " + rn(sb), sv);
    if (hP) row(3, "In parallel: " + rn(pa) + " \xE2\x88\xA5 " + rn(pb), pv);
    ui::endTable();
  }
}

// ================================================================ colour code
struct Col { const char* n; const char* c; };
const Col COLS[] = { { "black", "#1b1b1b" }, { "brown", "#7a4a1f" }, { "red", "#d0251c" }, { "orange", "#f0801a" }, { "yellow", "#f5d31c" },
                     { "green", "#2f9a3a" }, { "blue", "#2061c9" }, { "violet", "#8a3fc0" }, { "grey", "#8d8d8d" }, { "white", "#f6f6f6" } };
const Col GOLD = { "gold", "#c9a43a" }, SILVER = { "silver", "#c0c4ca" };
struct Mult { Col c; double m; };
std::vector<Mult> MULT;
struct Tol { Col c; const char* t; };
const Tol TOL[] = { { COLS[1], "1 %" }, { COLS[2], "2 %" }, { COLS[5], "0.5 %" }, { COLS[6], "0.25 %" }, { COLS[7], "0.1 %" }, { COLS[8], "0.05 %" }, { GOLD, "5 %" }, { SILVER, "10 %" } };
struct Co { int n = 4; int d[3] = { 4, 7, 0 }; int m = 2, t = 6; } co;
S coMsg;
double coValue() { int digits = co.n == 4 ? 2 : 3; double v = 0; for (int k = 0; k < digits; k++) v = v * 10 + co.d[k]; return v * MULT[co.m].m; }
void coSave() {
  app::store::set("co", std::to_string(co.n) + " " + std::to_string(co.d[0]) + " " + std::to_string(co.d[1]) + " " + std::to_string(co.d[2]) + " " +
                  std::to_string(co.m) + " " + std::to_string(co.t));
}
void coFromValue() {
  coMsg.clear();
  double v = val("co-val"); int digits = co.n == 4 ? 2 : 3;
  if (!(v > 0)) return;
  int e = (int)std::floor(std::log10(v)) - (digits - 1);
  double m = num::jsRound(v / std::pow(10, e));
  if (m >= std::pow(10, digits)) { m = num::jsRound(m / 10); e++; }
  int mi = -1;
  for (int i = 0; i < (int)MULT.size(); i++) if (std::fabs(std::log10(MULT[i].m) - e) < 1e-9) { mi = i; break; }
  if (mi < 0) { coMsg = cls("bad", "This value has no colour code with " + std::to_string(co.n) + " bands."); return; }
  char b[8]; snprintf(b, sizeof b, "%0*d", digits, (int)m);
  for (int k = 0; k < digits; k++) co.d[k] = b[k] - '0';
  co.m = mi;
  if (co.n == 5 && S(TOL[co.t].t) == "5 %") co.t = 0;
  coSave();
  double real = coValue();
  if (std::fabs(real / v - 1) > 1e-6) coMsg = "<br>" + cls("warn", "Rounded from " + si(v, "\xCE\xA9", 6) + ".");
}
void drawResistor(const std::vector<Col>& bands) {
  float W = std::min(ImGui::GetContentRegionAvail().x, ui::s(420)), sc = W / 300;
  ImVec2 p = ImGui::GetCursorScreenPos();
  ImGui::Dummy(ImVec2(W, 70 * sc + ui::s(6)));
  ImDrawList* dl = ImGui::GetWindowDrawList();
  auto P = [&](float x, float y) { return ImVec2(p.x + x * sc, p.y + y * sc); };
  ImU32 lead = ui::hex("#9aa0ad");
  dl->AddLine(P(0, 35), P(60, 35), lead, 5 * sc); dl->AddLine(P(240, 35), P(300, 35), lead, 5 * sc);
  // body: path from the SVG of the browser version (caps wider than the middle)
  dl->PathClear();
  dl->PathLineTo(P(60, 14)); dl->PathBezierCubicCurveTo(P(60, 8), P(66, 4), P(74, 4));
  dl->PathLineTo(P(96, 4)); dl->PathBezierCubicCurveTo(P(102, 4), P(104, 8), P(110, 8));
  dl->PathLineTo(P(190, 8)); dl->PathBezierCubicCurveTo(P(196, 8), P(198, 4), P(204, 4));
  dl->PathLineTo(P(226, 4)); dl->PathBezierCubicCurveTo(P(234, 4), P(240, 8), P(240, 14));
  dl->PathLineTo(P(240, 56)); dl->PathBezierCubicCurveTo(P(240, 62), P(234, 66), P(226, 66));
  dl->PathLineTo(P(204, 66)); dl->PathBezierCubicCurveTo(P(198, 66), P(196, 62), P(190, 62));
  dl->PathLineTo(P(110, 62)); dl->PathBezierCubicCurveTo(P(104, 62), P(102, 66), P(96, 66));
  dl->PathLineTo(P(74, 66)); dl->PathBezierCubicCurveTo(P(66, 66), P(60, 62), P(60, 56));
  std::vector<ImVec2> pts(dl->_Path.begin(), dl->_Path.end());
  dl->PathClear();
  dl->AddConcavePolyFilled(pts.data(), (int)pts.size(), ui::hex("#d9c49a"));
  dl->AddPolyline(pts.data(), (int)pts.size(), ui::hex("#a88f5f"), ImDrawFlags_Closed, 1.5f * sc);
  const float xs4[] = { 92, 116, 140, 202 }, xs5[] = { 86, 108, 130, 152, 206 };
  for (size_t k = 0; k < bands.size(); k++) {
    float x = co.n == 4 ? xs4[k] : xs5[k];
    bool outer = k == 0 || k == bands.size() - 1;
    float y = outer ? 5 : 9, h = outer ? 60 : 52;
    dl->AddRectFilled(P(x, y), P(x + 12, y + h), ui::hex(bands[k].c));
    dl->AddRect(P(x, y), P(x + 12, y + h), IM_COL32(0, 0, 0, 64), 0, 0, 0.6f * sc);
  }
}
void calcColour() {
  ui::beginFields(140);
  ui::nextField();
  if (ui::field("Value##co-val", V["co-val"], "\xCE\xA9", 0, bad.count("co-val") > 0)) { app::store::set("v.co-val", V["co-val"]); coFromValue(); }
  int nb = co.n == 5 ? 1 : 0;
  ui::nextField();
  if (ui::combo("Bands##co-bands", nb, { "4 bands", "5 bands" })) { co.n = nb ? 5 : 4; coFromValue(); }
  ui::endFields();
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  int digits = co.n == 4 ? 2 : 3;
  std::vector<Col> bands;
  for (int k = 0; k < digits; k++) bands.push_back(COLS[co.d[k]]);
  bands.push_back(MULT[co.m].c); bands.push_back(TOL[co.t].c);
  drawResistor(bands);
  ui::beginFields(120);
  bool ch = false;
  std::vector<S> dn; for (int i = 0; i < 10; i++) dn.push_back(std::to_string(i) + " " + COLS[i].n);
  for (int k = 0; k < digits; k++) { ui::nextField(); ch |= ui::combo(("Digit " + std::to_string(k + 1) + "##cd" + std::to_string(k)).c_str(), co.d[k], dn); }
  std::vector<S> mn; for (auto& m : MULT) { S t = si(m.m, "", 3); while (!t.empty() && t.back() == ' ') t.pop_back(); mn.push_back("\xC3\x97" + t + " " + m.c.n); }
  ui::nextField(); ch |= ui::combo("Multiplier##cm", co.m, mn);
  std::vector<S> tn; for (auto& t : TOL) tn.push_back(S(t.t) + " " + t.c.n);
  ui::nextField(); ch |= ui::combo("Tolerance##ct", co.t, tn);
  ui::endFields();
  if (ch) { coMsg.clear(); put("co-val", rn(coValue())); coSave(); }
  S names; for (size_t k = 0; k < bands.size(); k++) names += (k ? " \xE2\x80\x93 " : "") + S(bands[k].n);
  result(big(si(coValue(), "\xCE\xA9", 4)) + " \xC2\xB1 " + TOL[co.t].t + " \xC2\xB7 " + names + coMsg);
}

// ================================================================ SMD codes
const char EIA_L[] = "ZYRXSABHCDEF";
const double EIA_V[] = { 0.001, 0.01, 0.01, 0.1, 0.1, 1, 10, 10, 100, 1e3, 1e4, 1e5 };
double eiaMul(char c) { const char* p = strchr(EIA_L, c); return p ? EIA_V[p - EIA_L] : 0; }
struct Smd { bool ok = false; double v = 0; S how, tol; };
bool alldig(const S& s) { if (s.empty()) return false; for (char c : s) if (!isdigit((unsigned char)c)) return false; return true; }
Smd smdDecode(S c) {
  S t; for (char x : c) if (!isspace((unsigned char)x)) t += (char)toupper((unsigned char)x);
  c = t;
  Smd r;
  if (c.empty()) return r;
  if (c.find_first_not_of('0') == S::npos) { r.ok = true; r.v = 0; r.how = "0 \xCE\xA9 jumper"; return r; }
  if (c.size() == 3 && isdigit((unsigned char)c[0]) && isdigit((unsigned char)c[1]) && strchr("ZYXSABHCDEF", c[2]) && c[2]) {
    int n = atoi(c.substr(0, 2).c_str());
    if (n >= 1 && n <= 96) {
      r.ok = true; r.v = E96[n - 1] * 100 * eiaMul(c[2]);
      r.how = "EIA-96: " + c.substr(0, 2) + " = " + str(num::jsRound(E96[n - 1] * 100)) + ", " + c.substr(2) + " = \xC3\x97" + str(eiaMul(c[2]));
      r.tol = "1 %"; return r;
    }
  }
  size_t rp = c.find('R');
  if (rp != S::npos && c != "R" && c.find('R', rp + 1) == S::npos && (rp == 0 || alldig(c.substr(0, rp))) && (rp + 1 == c.size() || alldig(c.substr(rp + 1)))) {
    S x = c; x[rp] = '.'; r.ok = true; r.v = strtod(x.c_str(), nullptr); r.how = "R is the decimal point"; return r;
  }
  for (char L : { 'K', 'M' }) {
    size_t kp = c.find(L);
    if (kp != S::npos && c.find_first_of("KM", kp + 1) == S::npos && c.find_first_of(L == 'K' ? "M" : "K") == S::npos) {
      S a = c.substr(0, kp), b = c.substr(kp + 1);
      if ((a.empty() || alldig(a)) && (b.empty() || alldig(b)) && (!a.empty() || !b.empty())) {
        r.ok = true; r.v = strtod(((a.empty() ? "0" : a) + "." + (b.empty() ? "0" : b)).c_str(), nullptr) * (L == 'K' ? 1e3 : 1e6);
        r.how = S(1, L) + " is the decimal point"; return r;
      }
    }
  }
  if (c.size() == 3 && alldig(c)) { r.ok = true; r.v = atoi(c.substr(0, 2).c_str()) * std::pow(10, c[2] - '0'); r.how = "3 digits: " + c.substr(0, 2) + " \xC3\x97 10^" + c.substr(2); r.tol = "5 %"; return r; }
  if (c.size() == 4 && alldig(c)) { r.ok = true; r.v = atoi(c.substr(0, 3).c_str()) * std::pow(10, c[3] - '0'); r.how = "4 digits: " + c.substr(0, 3) + " \xC3\x97 10^" + c.substr(3); r.tol = "1 %"; return r; }
  return r;
}
std::vector<S> smdCodes(double v) {
  std::vector<S> out;
  if (v == 0) return { "000" };
  auto code = [&](int digits) -> S {
    if (v < std::pow(10, digits - 2)) {
      S t = str(num::roundPrec(v, digits));
      S d = t; d.erase(std::remove(d.begin(), d.end(), '.'), d.end());
      size_t nz = d.find_first_not_of('0'); d = nz == S::npos ? "" : d.substr(nz);
      if ((int)d.size() > digits) return "";
      if (t.find('.') != S::npos) { if (t.rfind("0.", 0) == 0) t = "R" + t.substr(2); else t[t.find('.')] = 'R'; return t; }
      return t + "R";
    }
    int e = (int)std::floor(std::log10(v)) - (digits - 2);
    double m = v / std::pow(10, e);
    if (std::fabs(m - num::jsRound(m)) > 1e-6 || e > 9) return "";
    return str(num::jsRound(m)) + std::to_string(e);
  };
  S c3 = code(3), c4 = code(4);
  if (c4 == c3) c4 = "";
  if (!c3.empty()) { Smd d = smdDecode(c3); if (d.ok && std::fabs(d.v / v - 1) < 1e-6) out.push_back(c3 + " (3 digits)"); }
  if (!c4.empty()) { Smd d = smdDecode(c4); if (d.ok && std::fabs(d.v / v - 1) < 1e-6) out.push_back(c4 + " (4 digits)"); }
  int e = (int)std::floor(std::log10(v));
  double mant = v / std::pow(10, e - 2);
  int idx = -1; for (int i = 0; i < 96; i++) if (std::fabs(E96[i] * 100 - mant) < 0.01) { idx = i; break; }
  if (idx >= 0) {
    double mul = std::pow(10, e - 2);
    for (int i = 0; EIA_L[i]; i++) {
      char k = EIA_L[i];
      if (std::fabs(EIA_V[i] / mul - 1) < 1e-9 && k != 'R' && k != 'S' && k != 'H') { char b[16]; snprintf(b, sizeof b, "%02d%c (EIA-96)", idx + 1, k); out.push_back(b); break; }
    }
  }
  return out;
}
S smdOut; bool smdBad = false;
S joinS(const std::vector<S>& v) { S r; for (size_t i = 0; i < v.size(); i++) r += (i ? ", " : "") + v[i]; return r; }
void calcSmdCode() {
  Smd d = smdDecode(V["smd-code"]);
  bool any = V["smd-code"].find_first_not_of(" \t") != S::npos;
  smdBad = any && !d.ok;
  if (!d.ok) { smdOut = any ? cls("bad", "Not a known code.") : ""; return; }
  put("smd-val", d.v ? rn(d.v) : "0");
  smdOut = big(si(d.v, "\xCE\xA9", 4)) + " \xC2\xB7 " + esc(d.how) + (d.tol.empty() ? "" : " \xC2\xB7 usually " + d.tol) + "<br>Codes for this value: " + joinS(smdCodes(d.v));
}
void calcSmdVal() {
  double v = val("smd-val");
  if (!(v >= 0)) { smdOut.clear(); return; }
  auto c = smdCodes(num::roundPrec(v, 6));
  put("smd-code", c.empty() ? "" : c[0].substr(0, c[0].find(' ')));
  smdBad = false;
  smdOut = big(si(v, "\xCE\xA9", 4)) + "<br>" + (c.empty() ? cls("warn", "No exact code for this value.") : "Codes: " + joinS(c));
}
void calcSmd() {
  ui::beginFields(140);
  ui::nextField();
  if (ui::field("Code on the part##smd-code", V["smd-code"], nullptr, 0, smdBad)) { app::store::set("v.smd-code", V["smd-code"]); calcSmdCode(); }
  ui::nextField();
  if (ui::field("or value##smd-val", V["smd-val"], "\xCE\xA9", 0, bad.count("smd-val") > 0)) { app::store::set("v.smd-val", V["smd-val"]); calcSmdVal(); }
  ui::endFields();
  result(smdOut);
  noteLine("EIA-96: two digits for the value (01 = 100 \xE2\x80\xA6 96 = 976) and a letter for the multiplier (Z \xC3\x97" "0.001, Y/R \xC3\x97" "0.01, X/S \xC3\x97" "0.1, A \xC3\x97" "1, B/H \xC3\x97" "10, C \xC3\x97" "100, D \xC3\x97" "1 k, E \xC3\x97" "10 k, F \xC3\x97" "100 k). R marks the decimal point: 4R7 = 4.7 \xCE\xA9.");
}

// ================================================================ UART
struct UR { bool ok; double r, b; bool hex; };
struct Uart { const char* name; const char* reg; std::function<UR(double, double)> calc; };
std::vector<Uart> UARTS;
const double BAUDS[] = { 1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600, 1000000, 2000000 };
S hx(double r) { return num::hex((long)r, r > 255 ? 4 : 2); }
const char* errCls(double e) { double a = std::fabs(e); return a <= 0.01 ? "ok" : a <= 0.02 ? "warn" : "bad"; }
void calcUart() {
  ImVec2 av = ImGui::GetContentRegionAvail();
  bool two = av.x > ui::s(760);
  float colW = two ? (av.x - ui::s(28)) * 0.5f : av.x;
  std::vector<S> names; for (auto& u : UARTS) names.push_back(u.name);
  const Uart& u = UARTS[std::clamp(sel("ua-fam"), 0, (int)UARTS.size() - 1)];
  ImGui::BeginChild("##ual", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY);
  ui::beginFields(140);
  cmb("ua-fam", "Microcontroller", names, 2);
  fld("ua-f", "Clock", "MHz"); fld("ua-b", "Baud rate");
  ui::endFields();
  double f = val("ua-f") * 1e6, b = val("ua-b");
  if (f > 0 && b > 0) {
    UR one = u.calc(f, b);
    if (one.ok) {
      double e = one.b / b - 1;
      result(S(u.reg) + " = " + big(str(one.r)) + (one.hex ? " (" + hx(one.r) + ")" : "") + "<br>Real baud rate " + str(num::jsRound(one.b)) +
             ", error " + cls(errCls(e), pct(e)));
    } else result(cls("bad", "Not possible at this clock."));
  }
  noteLine("Up to about \xC2\xB1" "2 % works. Common clocks: 1, 1.2, 4, 8, 9.6, 12, 16, 16.5, 20, 24, 48, 72, 144 MHz.");
  ImGui::EndChild();
  if (two) ImGui::SameLine(0, ui::s(28));
  ImGui::BeginChild("##uar", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY);
  ui::subheading("Common baud rates at this clock");
  if (ui::beginTable("uat", 4)) {
    ui::header({ "Baud", u.reg, "Real", "Error" }, { true, true, true, true });
    if (f > 0) for (int i = 0; i < 13; i++) {
      double bd = BAUDS[i];
      UR r = u.calc(f, bd);
      ui::rowClicked(i);
      ui::cell(str(bd), true);
      if (r.ok) { ui::cell(str(r.r) + (r.hex ? " (" + hx(r.r) + ")" : ""), true); ui::cell(str(num::jsRound(r.b)), true); ui::cell(cls(errCls(r.b / bd - 1), pct(r.b / bd - 1, 1)), true); }
      else { ui::cell("\xE2\x80\x93", true); ui::cell("", true); ui::cell("", true); }
    }
    ui::endTable();
  }
  ImGui::EndChild();
}

// ================================================================ timers
struct Timer { const char* name; std::vector<double> pre; bool any; int bits; const char* reg; bool ch55x; const char* note; };
std::vector<Timer> TIMERS;
void calcTimer() {
  std::vector<S> names; for (auto& t : TIMERS) names.push_back(t.name);
  ui::beginFields(150);
  cmb("tm-fam", "Timer", names, 2);
  fld("tm-f", "Timer clock", "MHz"); fld("tm-out", "Wanted frequency", "Hz");
  cmb("tm-mode", "Mode", { "Overflow / CTC / fast PWM: f = clk / (N \xC2\xB7 (TOP + 1))", "Phase correct PWM: f = clk / (2 \xC2\xB7 N \xC2\xB7 TOP)",
                           "Toggled pin in CTC mode: f = clk / (2 \xC2\xB7 N \xC2\xB7 (TOP + 1))" }, 2);
  ui::endFields();
  const Timer& t = TIMERS[std::clamp(sel("tm-fam"), 0, (int)TIMERS.size() - 1)];
  double clk = val("tm-f") * 1e6, fo = val("tm-out");
  int mode = sel("tm-mode");
  double mx = std::pow(2, t.bits) - 1;
  int k = mode == 0 ? 1 : 2, off = mode == 1 ? 0 : 1;
  struct Sol { double N, top, f, err; };
  std::vector<Sol> sols;
  auto one = [&](double N) {
    if (!(clk > 0 && fo > 0)) return;
    double top = num::jsRound(clk / (k * N * fo)) - off;
    if (top < 3 || top > mx) return;
    double f = clk / (k * N * (top + off));
    sols.push_back({ N, top, f, f / fo - 1 });
  };
  if (t.any) {
    if (clk > 0 && fo > 0) {
      double nmin = std::max(1.0, std::ceil(clk / (k * fo * (mx + off))));
      for (double N = nmin; N <= std::min(65536.0, nmin + 4000); N++) one(N);
    }
  } else for (double p : t.pre) one(p);
  std::stable_sort(sols.begin(), sols.end(), [](const Sol& a, const Sol& b) {
    double d = std::fabs(a.err) - std::fabs(b.err); return d != 0 ? d < 0 : b.top < a.top; });
  if (sols.size() > (t.any ? 6u : 8u)) sols.resize(t.any ? 6 : 8);
  ImGui::Dummy(ImVec2(0, ui::s(4)));
  if (ui::beginTable("tmt", 5)) {
    S topH = S("TOP") + (t.reg ? S(" (") + t.reg + ")" : "");
    ui::header({ "Prescaler N", topH.c_str(), "Frequency", "Error", "PWM" }, { true, true, true, true, true });
    for (size_t i = 0; i < sols.size(); i++) {
      const Sol& s = sols[i];
      ui::rowClicked((int)i);
      S b0 = i == 0 ? "<b>" : "", b1 = i == 0 ? "</b>" : "";
      ui::cell(b0 + str(s.N) + (t.any ? " (PSC " + str(s.N - 1) + ")" : "") + b1, true);
      ui::cell(b0 + str(s.top) + b1 + (t.ch55x ? "  <soft>RCAP2 = " + hx(65536 - (s.top + 1)) + "</soft>" : ""), true);
      ui::cell(b0 + si(s.f, "Hz", 6) + b1, true);
      ui::cell(cls(std::fabs(s.err) < 1e-3 ? "ok" : std::fabs(s.err) < 0.02 ? "warn" : "bad", pct(s.err)), true);
      ui::cell(fixed(std::log2(s.top + 1), 1) + " bit", true);
    }
    if (sols.empty()) { ui::rowClicked(0); ui::cell(clk > 0 && fo > 0 ? "This frequency cannot be reached with this timer." : ""); }
    ui::endTable();
  }
  noteLine(t.note ? t.note : "");
}
S cyOut;
void calcCycles(bool fromT) {
  double f = val("cy-f") * 1e6;
  if (!(f > 0)) { cyOut.clear(); return; }
  if (fromT) { double t = val("cy-t"); if (t >= 0) put("cy-n", str(num::jsRound(t * 1e-6 * f))); }
  else { double n = val("cy-n"); if (n >= 0) put("cy-t", str(num::roundPrec(n / f * 1e6, 6))); }
  double n2 = val("cy-n");
  cyOut = "One cycle = " + si(1 / f, "s") + (n2 >= 0 ? "<br>" + str(num::jsRound(n2)) + " cycles = " + big(si(n2 / f, "s", 5)) + " (" + si(f / std::max(1.0, n2), "Hz") + " if repeated)" : "");
}
void calcCyclesUI() {
  ui::beginFields(140);
  ui::nextField();
  if (ui::field("Clock##cy-f", V["cy-f"], "MHz", 0, bad.count("cy-f") > 0)) { app::store::set("v.cy-f", V["cy-f"]); calcCycles(false); }
  ui::nextField();
  if (ui::field("Cycles##cy-n", V["cy-n"], nullptr, 0, bad.count("cy-n") > 0)) { app::store::set("v.cy-n", V["cy-n"]); calcCycles(false); }
  ui::nextField();
  if (ui::field("Time##cy-t", V["cy-t"], "\xC2\xB5s", 0, bad.count("cy-t") > 0)) { app::store::set("v.cy-t", V["cy-t"]); calcCycles(true); }
  ui::endFields();
  result(cyOut);
}

// ================================================================ trace width and vias (IPC-2221)
const double RHO = 1.72e-8, ALPHA = 0.00393;
double ipcArea(double i, double dt, double k) { return std::pow(i / (k * std::pow(dt, 0.44)), 1 / 0.725); }
double ipcCurrent(double a, double dt, double k) { return k * std::pow(dt, 0.44) * std::pow(a, 0.725); }
void calcTrace() {
  ui::beginFields(140);
  fld("tr-i", "Current", "A"); fld("tr-dt", "Temperature rise", "\xC2\xB0" "C");
  cmb("tr-oz", "Copper", { "0.5 oz (18 \xC2\xB5m)", "1 oz (35 \xC2\xB5m)", "2 oz (70 \xC2\xB5m)" });
  cmb("tr-layer", "Layer", { "Outer layer", "Inner layer" });
  fld("tr-len", "Length", "mm"); fld("tr-amb", "Ambient", "\xC2\xB0" "C");
  ui::endFields();
  const double OZ[] = { 0.5, 1, 2 };
  double i = val("tr-i"), dt = val("tr-dt"), oz = OZ[std::clamp(sel("tr-oz"), 0, 2)], k = sel("tr-layer") == 0 ? 0.048 : 0.024, len = val("tr-len") / 1000, amb = val("tr-amb");
  double tmil = oz * 1.378, tm = oz * 34.8e-6, rho = RHO * (1 + ALPHA * ((std::isfinite(amb) ? amb : 25) + (dt > 0 ? dt : 0) - 20));
  if (i > 0 && dt > 0) {
    double a = ipcArea(i, dt, k), wmil = a / tmil, wmm = wmil * 0.0254, r = rho * len / (wmm / 1000 * tm);
    result("Width at least " + big(fixed(wmm, 2) + " mm") + " (" + fixed(wmil, 1) + " mil)" +
           (len > 0 ? "<br>Over " + str(len * 1000) + " mm: " + si(r, "\xCE\xA9") + ", drop " + si(r * i, "V") + ", loss " + si(r * i * i, "W") : "") +
           (wmm < 0.127 ? "<br>" + cls("warn", "Use at least 0.127 mm (5 mil), the minimum of most board makers.") : ""));
  }
  ui::subheading("Check a width");
  ui::beginFields(140);
  fld("tr-w", "Width", "mm");
  ui::endFields();
  double w = val("tr-w");
  if (w > 0 && dt > 0) {
    double a2 = w / 0.0254 * tmil, imax = ipcCurrent(a2, dt, k), r2 = rho * len / (w / 1000 * tm);
    result(str(w) + " mm carries " + big(fixed(imax, 2) + " A") + " at " + str(dt) + " \xC2\xB0" "C rise" + (len > 0 ? "; " + si(r2, "\xCE\xA9") + " over " + str(len * 1000) + " mm" : ""));
  }
}
void calcVia() {
  ui::beginFields(140);
  fld("via-d", "Hole diameter", "mm"); fld("via-t", "Plating", "\xC2\xB5m"); fld("via-h", "Board thickness", "mm");
  fld("via-dt", "Temperature rise", "\xC2\xB0" "C"); fld("via-i", "Current to carry", "A");
  ui::endFields();
  double d = val("via-d"), t = val("via-t") / 1000, h = val("via-h"), dt = val("via-dt"), need = val("via-i");
  if (!(d > 0 && t > 0 && dt > 0)) return;
  double amm = M_PI * (d + t) * t, amil = amm / (0.0254 * 0.0254), imax = ipcCurrent(amil, dt, 0.048), r = h > 0 ? RHO * 1.15 * (h / 1000) / (amm * 1e-6) : NAN;
  result("One via carries " + big(fixed(imax, 2) + " A") + " at " + str(dt) + " \xC2\xB0" "C rise<br>Copper cross-section " + fixed(amm, 4) + " mm\xC2\xB2, resistance " + si(r, "\xCE\xA9") +
         (need > 0 ? "<br>For " + str(need) + " A: <b>" + str(std::ceil(need / imax)) + " vias</b> (better a few more, spread over the pad)" : ""));
}

// ================================================================ DC/DC converters
struct Chip { const char* n; double f; };
const std::vector<Chip> CHIPS[3] = {
  { { "LM2596 \xC2\xB7 150 kHz", 150e3 }, { "MP2307 \xC2\xB7 340 kHz", 340e3 }, { "MP1584 \xC2\xB7 set by R_FREQ", 500e3 }, { "SD8942 \xC2\xB7 1.4 MHz", 1.4e6 }, { "MC34063 \xC2\xB7 set by C_T", 100e3 }, { "Other", 0 } },
  { { "MT3608 \xC2\xB7 1.2 MHz", 1.2e6 }, { "SX1308 \xC2\xB7 1.2 MHz", 1.2e6 }, { "XL6009 \xC2\xB7 400 kHz", 400e3 }, { "TPS61169 \xC2\xB7 1.2 MHz", 1.2e6 }, { "LM2577 \xC2\xB7 52 kHz", 52e3 }, { "MC34063 \xC2\xB7 set by C_T", 100e3 }, { "Other", 0 } },
  { { "MT3608 \xC2\xB7 1.2 MHz", 1.2e6 }, { "XL6009 \xC2\xB7 400 kHz", 400e3 }, { "Other", 0 } } };
const double L_STD[] = { 1, 1.5, 2.2, 3.3, 4.7, 6.8 };
double nextL(double l) { for (int d = -7; d <= -2; d++) for (double x : L_STD) { double v = x * std::pow(10, d); if (v >= l * 0.999) return v; } return l; }
S nospace(S s) { s.erase(std::remove(s.begin(), s.end(), ' '), s.end()); return s; }
void calcDcdc() {
  ImVec2 av = ImGui::GetContentRegionAvail();
  bool two = av.x > ui::s(760);
  float colW = two ? (av.x - ui::s(28)) * 0.45f : av.x;
  int topo = std::clamp(sel("dc-topo"), 0, 2);
  ImGui::BeginChild("##dcl", ImVec2(colW, 0), ImGuiChildFlags_AutoResizeY);
  ui::beginFields(130);
  if (cmb("dc-topo", "Type", { "Buck (step down)", "Boost (step up)", "SEPIC (up and down)" })) {
    topo = sel("dc-topo"); put("dc-chip", "0"); put("dc-f", nospace(si(CHIPS[topo][0].f, "")));
  }
  std::vector<S> cn; for (auto& c : CHIPS[topo]) cn.push_back(c.n);
  if (cmb("dc-chip", "Chip", cn)) { const Chip& c = CHIPS[topo][std::clamp(sel("dc-chip"), 0, (int)cn.size() - 1)]; if (c.f) put("dc-f", nospace(si(c.f, ""))); }
  fld("dc-vmin", "V<sub>in</sub> min", "V"); fld("dc-vmax", "V<sub>in</sub> max", "V"); fld("dc-vout", "V<sub>out</sub>", "V");
  fld("dc-iout", "I<sub>out</sub>", "A"); fld("dc-f", "Switching frequency", "Hz"); fld("dc-eff", "Efficiency", "%");
  fld("dc-r", "Inductor ripple", "%"); fld("dc-dv", "Output ripple", "mV"); fld("dc-vd", "Diode V<sub>f</sub>", "V");
  ui::endFields();
  double vmin = val("dc-vmin"), vmax = val("dc-vmax"), vout = val("dc-vout"), iout = val("dc-iout"), f = val("dc-f"),
         eff = val("dc-eff") / 100, r = val("dc-r") / 100, dv = val("dc-dv") / 1000, vd = val("dc-vd");
  bool ok = vmin > 0 && vmax >= vmin && vout > 0 && iout > 0 && f > 0 && eff > 0 && eff <= 1 && r > 0 && dv > 0 && vd >= 0;
  struct Row { S a, b, c; };
  std::vector<Row> rows; S note;
  auto add = [&](const S& a, const S& b, const S& c = "") { rows.push_back({ a, b, c }); };
  if (ok && topo == 0) {
    if (vout >= vmin) note = cls("bad", "A buck converter needs V<sub>in</sub> above V<sub>out</sub>.");
    else {
      double dmax = (vout + vd) / (vmin * eff + vd), dmin = (vout + vd) / (vmax * eff + vd);
      double dI = r * iout, L = (vmax - vout) * dmin / (f * dI), dIr = (vmax - vout) * dmin / (f * nextL(L));
      add("Duty cycle", fixed(dmin * 100, 0) + " \xE2\x80\x93 " + fixed(std::min(dmax, 1.0) * 100, 0) + " %", "at V<sub>in</sub> max \xE2\x80\x93 min");
      add("Inductor", si(L, "H") + " \xE2\x86\x92 " + si(nextL(L), "H"), "for " + fixed(r * 100, 0) + " % ripple at V<sub>in</sub> max");
      add("Inductor ripple", si(dIr, "A"), "with " + si(nextL(L), "H"));
      add("Inductor peak current", si(iout + dIr / 2, "A"), "saturation current of the inductor above this (+20 %)");
      add("Output capacitor", "\xE2\x89\xA5 " + si(dIr / (8 * f * dv), "F"), "ceramic, for " + si(dv, "V") + " ripple (more for low ESR margin)");
      add("Input capacitor ripple current", si(iout * std::sqrt(dmax * (1 - std::min(dmax, 1.0))), "A") + " RMS", "ceramic close to the chip");
      add("Diode (if not synchronous)", si(iout * (1 - dmin), "A") + " average", "Schottky, \xE2\x89\xA5 " + si(vmax * 1.25, "V"));
      if (dmax > 0.9) note = cls("warn", "The duty cycle gets close to 100 % at V<sub>in</sub> min: check the dropout in the datasheet.");
    }
  } else if (ok && topo == 1) {
    if (vout <= vmax) note = cls("bad", "A boost converter needs V<sub>out</sub> above V<sub>in</sub> max (use a SEPIC for up and down).");
    else {
      double D = 1 - vmin * eff / (vout + vd), Dmin = 1 - vmax * eff / (vout + vd), iin = vout * iout / (vmin * eff);
      double dI2 = r * iin, L2 = vmin * D / (f * dI2), dIr2 = vmin * D / (f * nextL(L2));
      add("Duty cycle", fixed(Dmin * 100, 0) + " \xE2\x80\x93 " + fixed(D * 100, 0) + " %", "at V<sub>in</sub> max \xE2\x80\x93 min");
      add("Input current (inductor)", si(iin, "A"), "average at V<sub>in</sub> min");
      add("Inductor", si(L2, "H") + " \xE2\x86\x92 " + si(nextL(L2), "H"), "for " + fixed(r * 100, 0) + " % ripple at V<sub>in</sub> min");
      add("Switch and inductor peak current", si(iin + dIr2 / 2, "A"), "below the switch limit of the chip (MT3608: 4 A)");
      add("Output capacitor", "\xE2\x89\xA5 " + si(iout * D / (f * dv), "F"), "ceramic, for " + si(dv, "V") + " ripple");
      add("Diode", si(iout, "A") + " average, " + si(iin + dIr2 / 2, "A") + " peak", "Schottky, \xE2\x89\xA5 " + si(vout * 1.25, "V"));
      if (D > 0.85) note = cls("warn", "Duty cycle over 85 %: the maximum of many boost chips is about 90 %, and the efficiency drops.");
    }
  } else if (ok && topo == 2) {
    double Ds = (vout + vd) / (vmin + vout + vd), Dsm = (vout + vd) / (vmax + vout + vd), iin3 = vout * iout / (vmin * eff);
    double dI3 = r * iin3, L3 = vmin * Ds / (f * dI3), dIr3 = vmin * Ds / (f * nextL(L3));
    double i1pk = iin3 + dIr3 / 2, i2pk = iout + dIr3 / 2;
    add("Duty cycle", fixed(Dsm * 100, 0) + " \xE2\x80\x93 " + fixed(Ds * 100, 0) + " %", "at V<sub>in</sub> max \xE2\x80\x93 min");
    add("L1 = L2 (two inductors)", si(L3, "H") + " \xE2\x86\x92 " + si(nextL(L3), "H"), "for " + fixed(r * 100, 0) + " % ripple; a coupled inductor needs half");
    add("L1 peak current", si(i1pk, "A"), "input side");
    add("L2 peak current", si(i2pk, "A"), "output side");
    add("Switch peak current", si(i1pk + i2pk, "A"), "below the switch limit of the chip (MT3608: 4 A)");
    add("Coupling capacitor", "\xE2\x89\xA5 " + si(iout * Ds / (f * 0.05 * vmin), "F") + ", \xE2\x89\xA5 " + si(vmax * 1.25, "V"),
        "ceramic, ripple current " + si(iout * std::sqrt((vout + vd) / vmin), "A") + " RMS");
    add("Output capacitor", "\xE2\x89\xA5 " + si(iout * Ds / (f * dv), "F"), "ceramic, for " + si(dv, "V") + " ripple");
    add("Diode", si(iout, "A") + " average", "Schottky, \xE2\x89\xA5 " + si((vmax + vout) * 1.25, "V"));
  }
  if (!ok) note = "Fill in all values.";
  if (!note.empty()) result(note);
  ImGui::EndChild();
  if (two) ImGui::SameLine(0, ui::s(28));
  ImGui::BeginChild("##dcr", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY);
  if (!rows.empty() && ui::beginTable("dct", 3)) {
    ImGui::TableSetupColumn("a", ImGuiTableColumnFlags_WidthStretch, 1.1f);
    ImGui::TableSetupColumn("b", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("c", ImGuiTableColumnFlags_WidthStretch, 1.5f);
    ui::header({ "Value", "", "Note" });
    for (size_t i = 0; i < rows.size(); i++) { ui::rowClicked((int)i); ui::cell(rows[i].a); ui::cell("<b>" + rows[i].b + "</b>"); ui::cell("<soft>" + rows[i].c + "</soft>"); }
    ui::endTable();
  }
  ImGui::EndChild();
}

// ================================================================ the tool
struct Calc { const char* id; const char* group; const char* title; const char* lead; std::function<void()> draw; bool wide; };
std::vector<Calc> CALCS;
const char* GROUPS[] = { "Regulators & chargers", "Resistors & LEDs", "MCU timing", "PCB & converters" };

struct Calculators : app::Tool {
  int cur = 0;
  void init() override {
    for (int i = 0; i < 96; i++) { double e = num::jsRound(std::pow(10, i / 96.0) * 100) / 100; E96.push_back(e == 9.2 ? 9.19 : e); }
    for (int i = 0; i < 10; i++) MULT.push_back({ COLS[i], std::pow(10, i) });
    MULT.push_back({ GOLD, 0.1 }); MULT.push_back({ SILVER, 0.01 });
    UARTS = {
      { "AVR (ATmega, ATtiny with USART), normal speed", "UBRR", [](double f, double b) { double r = num::jsRound(f / (16 * b)) - 1; return UR{ !(r < 0 || r > 4095), r, f / (16 * (r + 1)), false }; } },
      { "AVR (ATmega, ATtiny with USART), double speed U2X", "UBRR", [](double f, double b) { double r = num::jsRound(f / (8 * b)) - 1; return UR{ !(r < 0 || r > 4095), r, f / (8 * (r + 1)), false }; } },
      { "tinyAVR 0/1/2, megaAVR 0, AVR Dx (USART BAUD)", "BAUD", [](double f, double b) { double r = num::jsRound(64 * f / (16 * b)); return UR{ !(r < 64 || r > 65535), r, 64 * f / (16 * r), false }; } },
      { "tinyAVR 0/1/2, megaAVR 0, AVR Dx, CLK2X", "BAUD", [](double f, double b) { double r = num::jsRound(64 * f / (8 * b)); return UR{ !(r < 64 || r > 65535), r, 64 * f / (8 * r), false }; } },
      { "CH32V, CH32X, STM32, PY32 (USART BRR)", "BRR", [](double f, double b) { double r = num::jsRound(f / b); return UR{ !(r < 16 || r > 65535), r, f / r, true }; } },
      { "CH55x UART0 with timer 1, UART1 (SMOD = 1)", "TH1 / SBAUD1", [](double f, double b) { double n = num::jsRound(f / 16 / b); return UR{ !(n < 1 || n > 256), 256 - n, f / 16 / n, true }; } } };
    std::vector<double> pow2; for (int i = 0; i <= 14; i++) pow2.push_back(std::pow(2, i));
    TIMERS = {
      { "AVR 8-bit timer (Timer0, ATmega Timer2)", { 1, 8, 64, 256, 1024 }, false, 8, "OCRxA", false, "ATmega Timer2 also has the prescalers 32 and 128." },
      { "AVR 16-bit timer (Timer1, ICR1 or OCR1A as TOP)", { 1, 8, 64, 256, 1024 }, false, 16, "ICR1 / OCR1A", false, nullptr },
      { "ATtiny85 Timer1 (8 bit, prescaler 1 \xE2\x80\xA6 16384)", pow2, false, 8, "OCR1C", false, "Timer1 of the ATtiny25/45/85 can also run from the 64 MHz PLL." },
      { "tinyAVR 0/1/2 TCA0 (16 bit)", { 1, 2, 4, 8, 16, 64, 256, 1024 }, false, 16, "PER", false, nullptr },
      { "tinyAVR 0/1/2 TCB (16 bit, CLK_PER or /2)", { 1, 2 }, false, 16, "CCMP", false, "TCB can also use the clock of TCA0." },
      { "CH32V, CH32X, STM32, PY32 (16 bit, any prescaler)", {}, true, 16, "ATRLR / ARR", false, "Register values: PSC = N \xE2\x88\x92 1 and ATRLR (ARR) = TOP; the timer clock is HCLK (or the APB clock)." },
      { "CH55x Timer 2 (16 bit, Fsys/12, /4 or /1)", { 12, 4, 1 }, false, 16, "RCAP2", true, "CH55x Timer 2 counts up from RCAP2 to 0xFFFF: RCAP2 = 65536 \xE2\x88\x92 (TOP + 1). The clock is chosen with bTMR_CLK and bT2_CLK in T2MOD." } };
    // defaults of the browser version
    const char* D[][2] = {
      { "fb-chip", "0" }, { "fb-vref", "0.6" }, { "fb-vout", "12" }, { "fb-series", "2" }, { "fb-range", "1" }, { "fb-rt", "180k" }, { "fb-rb", "10k" },
      { "ch-chip", "0" }, { "ch-i", "500" }, { "ch-series", "2" },
      { "ldo-vin", "12" }, { "ldo-vout", "5" }, { "ldo-i", "100" }, { "ldo-iq", "5" }, { "ldo-pkg", "2" }, { "ldo-th", "90" }, { "ldo-ta", "25" }, { "ldo-tj", "125" },
      { "bat-c", "1000" }, { "bat-u", "80" }, { "bat-ia", "10" }, { "bat-d", "1" }, { "bat-is", "5" }, { "bat-ic", "500" },
      { "led-v", "5" }, { "led-col", "0" }, { "led-vf", "2" }, { "led-n", "1" }, { "led-i", "2" }, { "led-series", "2" },
      { "cc-chip", "0" }, { "cc-vfb", "0.204" }, { "cc-i", "20" }, { "cc-series", "2" },
      { "dv-vin", "12" }, { "dv-vout", "3.3" }, { "dv-series", "2" }, { "dv-range", "1" }, { "dv-rt", "27k" }, { "dv-rb", "10k" }, { "dv-bits", "1" }, { "dv-aref", "3.3" },
      { "cb-r", "3k" }, { "cb-series", "2" }, { "co-val", "4k7" }, { "smd-code", "472" }, { "smd-val", "" },
      { "tm-fam", "0" }, { "tm-f", "16" }, { "tm-out", "1k" }, { "tm-mode", "0" }, { "cy-f", "16" }, { "cy-n", "1000" }, { "cy-t", "" },
      { "ua-fam", "0" }, { "ua-f", "16" }, { "ua-b", "115200" },
      { "tr-i", "2" }, { "tr-dt", "10" }, { "tr-oz", "1" }, { "tr-layer", "0" }, { "tr-len", "30" }, { "tr-amb", "25" }, { "tr-w", "0.5" },
      { "via-d", "0.3" }, { "via-t", "20" }, { "via-h", "1.6" }, { "via-dt", "10" }, { "via-i", "3" },
      { "cl-v", "230" }, { "cl-kind", "0" },
      { "dc-topo", "1" }, { "dc-chip", "0" }, { "dc-vmin", "3" }, { "dc-vmax", "4.2" }, { "dc-vout", "5" }, { "dc-iout", "0.5" }, { "dc-f", "1.2M" },
      { "dc-eff", "85" }, { "dc-r", "30" }, { "dc-dv", "50" }, { "dc-vd", "0.4" } };
    for (auto& d : D) def(d[0], d[1]);
    int cn, d0, d1, d2, cm, ct;
    if (sscanf(app::store::get("co").c_str(), "%d %d %d %d %d %d", &cn, &d0, &d1, &d2, &cm, &ct) == 6) {
      co.n = cn == 5 ? 5 : 4; co.d[0] = std::clamp(d0, 0, 9); co.d[1] = std::clamp(d1, 0, 9); co.d[2] = std::clamp(d2, 0, 9);
      co.m = std::clamp(cm, 0, 11); co.t = std::clamp(ct, 0, 7);
    }
    CALCS = {
      { "feedback", GROUPS[0], "Feedback divider", "Output voltage of an adjustable regulator: V<sub>out</sub> = V<sub>ref</sub> \xC2\xB7 (1 + R<sub>top</sub> / R<sub>bottom</sub>). R<sub>top</sub> goes from the output to FB, R<sub>bottom</sub> from FB to ground.", calcFeedback, true },
      { "charger", GROUPS[0], "Charge current", "The resistor that sets the charge current of a linear Li-ion or LiFePO4 charger.", calcCharger, false },
      { "ldo", GROUPS[0], "Linear regulator heat", "A linear regulator (78xx, AMS1117, LM317, LDO) turns the voltage difference into heat: P = (V<sub>in</sub> \xE2\x88\x92 V<sub>out</sub>) \xC2\xB7 I.", calcLdo, false },
      { "battery", GROUPS[0], "Battery runtime", "Average current of a device that sleeps most of the time, how long a battery lasts and how long it charges.", calcBattery, false },
      { "led", GROUPS[1], "LED series resistor", "R = (V<sub>supply</sub> \xE2\x88\x92 n \xC2\xB7 V<sub>f</sub>) / I, rounded up to the next value of the series.", calcLed, false },
      { "ledcc", GROUPS[1], "LED driver current", "Constant current LED drivers regulate the voltage across a sense resistor: I = V<sub>FB</sub> / R<sub>sense</sub>.", calcLedcc, false },
      { "divider", GROUPS[1], "Voltage divider", "V<sub>out</sub> = V<sub>in</sub> \xC2\xB7 R<sub>bottom</sub> / (R<sub>top</sub> + R<sub>bottom</sub>), for example to measure a battery with the ADC.", calcDivider, true },
      { "combo", GROUPS[1], "Resistor values", "The nearest values of a series, and two resistors in series or parallel for a value that is not in it.", calcCombo, false },
      { "colour", GROUPS[1], "Colour code", "Choose the bands, or type a value to see its bands.", calcColour, false },
      { "smd", GROUPS[1], "SMD resistor code", "3-digit, 4-digit and EIA-96 codes printed on SMD resistors, both ways.", calcSmd, false },
      { "timer", GROUPS[2], "Timer and PWM frequency", "Prescaler and top value for a frequency, with the resolution of the PWM.", calcTimer, true },
      { "cycles", GROUPS[2], "Cycles and time", "Clock cycles of a delay loop or an interrupt routine as time, and back.", calcCyclesUI, false },
      { "uart", GROUPS[2], "UART baud rate", "Register value, real baud rate and error for a clock; up to about \xC2\xB1" "2 % works.", calcUart, true },
      { "trace", GROUPS[3], "Trace width", "Width of a copper trace for a current after IPC-2221, with resistance and voltage drop.", calcTrace, false },
      { "via", GROUPS[3], "Via current", "Current of a plated via after IPC-2221 (the barrel as conductor), and how many vias a current needs.", calcVia, false },
      { "clearance", GROUPS[3], "Clearance", "Minimum spacing between conductors for a voltage after IPC-2221 (table 6-1).", calcClearance, false },
      { "dcdc", GROUPS[3], "DC/DC converter", "Duty cycle, inductor and capacitors of a buck, boost or SEPIC converter, as a starting point before the datasheet.", calcDcdc, true } };
    S last = app::store::get("calc", "feedback");
    for (size_t i = 0; i < CALCS.size(); i++) if (last == CALCS[i].id) cur = (int)i;
    calcSmdCode(); calcCycles(false);
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--calc") { for (size_t i = 0; i < CALCS.size(); i++) if (v == CALCS[i].id) { cur = (int)i; return true; } pending = v; return true; }
    return false;
  }
  S pending;
  void frame() override {
    if (!pending.empty()) { for (size_t i = 0; i < CALCS.size(); i++) if (pending == CALCS[i].id) cur = (int)i; pending.clear(); }
    ui::beginSidebar(268);
    const char* g = nullptr;
    for (size_t i = 0; i < CALCS.size(); i++) {
      if (CALCS[i].group != g) { g = CALCS[i].group; ui::section(g, i == 0); }
      if (ui::navItem(CALCS[i].title, (int)i == cur)) { cur = (int)i; app::store::set("calc", CALCS[i].id); }
    }
    ui::endSidebar();
    ui::beginView(true, true);
    const Calc& c = CALCS[cur];
    float maxW = c.wide ? ui::s(1100) : ui::s(720);
    float w = std::min(ImGui::GetContentRegionAvail().x, maxW);
    ImGui::PushFont(app::fontReg, 13.0f);
    ImGui::TextDisabled("%s", c.group);
    ImGui::PopFont();
    ui::beginCard(c.id, c.title, c.lead, w);
    c.draw();
    ui::endCard();
    ImGui::Dummy(ImVec2(0, ui::s(10)));
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + w);
    ui::note("The results are calculated values for the design; check the limits in the datasheet of the part (maximum currents, voltages and power).");
    ImGui::PopTextWrapPos();
    ui::endView();
  }
  void status() override { ImGui::Text("%s  \xC2\xB7  %d calculators", CALCS[cur].title, (int)CALCS.size()); }
  void help() override {
    ui::rich("<b>Electronics Calculators</b> are small calculators for building the boards: regulators and chargers, resistors and LEDs, "
             "the timers and serial ports of microcontrollers, traces and DC/DC converters.");
    ImGui::Spacing();
    ui::rich("\xE2\x80\xA2 Choose a calculator on the left. Values can be typed like <code>4k7</code>, <code>4.7k</code>, <code>4R7</code>, "
             "<code>100n</code> or <code>2u2</code>; units at the end (\xCE\xA9, V, A, Hz, F, %) are ignored.<br>"
             "\xE2\x80\xA2 In the tables of resistor pairs, a click on a row puts the pair into the check fields.<br>"
             "\xE2\x80\xA2 The feedback divider has the MT3608 of the Power Boards as first regulator.<br>"
             "\xE2\x80\xA2 All values are kept between runs.<br>"
             "\xE2\x80\xA2 The results are calculated values for the design; check the limits in the datasheet of the part.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "calculators"; cfg.exe = "calculators"; cfg.title = "Electronics Calculators"; cfg.bin = "Calculators"; cfg.version = PT_VERSION;
  cfg.about = "Feedback dividers, charge current, LED and divider resistors, resistor codes, UART baud rates and timers of AVR, CH32 and CH55x, "
              "traces, vias and DC/DC converters.";
  cfg.w = 1240; cfg.h = 820;
  static Calculators tool;
  return app::run(cfg, tool, argc, argv);
}
