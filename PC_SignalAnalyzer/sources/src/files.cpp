// Signal Analyzer: sigrok sessions (.sr), VCD and CSV in both directions (port of files.js)
#include "sa.h"
#include "app.h"
#include "num.h"
#include "zipio.h"
#include <regex>
#include <algorithm>
#include <cstring>
#include <climits>
#include <ctime>
#include <utility>

namespace sa {

static double parseRate(const S& s) {
  static std::regex re(R"(([\d.]+)\s*([kMG]?)\s*Hz)", std::regex::icase);
  std::smatch m; if (!std::regex_search(s, m, re)) return 0;
  S u = m[2]; double f = u == "k" || u == "K" ? 1e3 : u == "M" ? 1e6 : u == "G" ? 1e9 : 1;
  return atof(S(m[1]).c_str()) * f;
}
static S rateText(double r) {
  if (r >= 1e9 && std::fmod(r, 1e9) == 0) return num::str(r / 1e9) + " GHz";
  if (r >= 1e6 && std::fmod(r, 1e6) == 0) return num::str(r / 1e6) + " MHz";
  if (r >= 1e3 && std::fmod(r, 1e3) == 0) return num::str(r / 1e3) + " kHz";
  return num::str(std::round(r)) + " Hz";
}
static long chunkNo(const S& n) { size_t k = n.rfind('-'); return k == S::npos ? 0 : atol(n.c_str() + k + 1); }
static int wordBytes(int bits) { return bits <= 8 ? 1 : bits <= 16 ? 2 : 4; }
static void setWord(std::vector<uint8_t>& w, int bytes, size_t i, uint32_t v) { for (int k = 0; k < bytes; k++) w[i * bytes + k] = (uint8_t)(v >> (8 * k)); }
static uint32_t getWord(const std::vector<uint8_t>& w, int bytes, size_t i) { uint32_t v = 0; for (int k = 0; k < bytes; k++) v |= (uint32_t)w[i * bytes + k] << (8 * k); return v; }

// ================================================================ sigrok session (.sr)
static std::shared_ptr<Capture> readSr(const std::vector<uint8_t>& buf, S& err) {
  std::vector<zipio::Entry> es;
  if (!zipio::read(buf, es)) { err = "Not a ZIP archive."; return nullptr; }
  std::map<S, const std::vector<uint8_t>*> files;
  for (auto& e : es) files[e.name] = &e.data;
  auto mit = files.find("metadata");
  if (mit == files.end()) { err = "This archive has no sigrok metadata."; return nullptr; }
  S meta(mit->second->begin(), mit->second->end()), sect; std::map<S, S> dev;
  size_t p = 0;
  while (p < meta.size()) {
    size_t e = meta.find('\n', p); if (e == S::npos) e = meta.size();
    S l = meta.substr(p, e - p); p = e + 1;
    if (!l.empty() && l.back() == '\r') l.pop_back();
    S t = l; while (!t.empty() && isspace((unsigned char)t.back())) t.pop_back(); while (!t.empty() && isspace((unsigned char)t[0])) t.erase(0, 1);
    if (t.size() > 2 && t[0] == '[' && t.back() == ']') { sect = t.substr(1, t.size() - 2); continue; }
    size_t eq = l.find('=');
    if (sect == "device 1" && eq != S::npos) {
      S k = l.substr(0, eq), v = l.substr(eq + 1);
      auto trim = [](S s) { size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t"); return a == S::npos ? S() : s.substr(a, b - a + 1); };
      dev[trim(k)] = trim(v);
    }
  }
  double rate = parseRate(dev["samplerate"]); if (!rate) rate = 1e6;
  int probes = atoi(dev["total probes"].c_str()), unit = std::max(1, atoi(dev["unitsize"].c_str()));
  S capf = dev.count("capturefile") ? dev["capturefile"] : "logic-1";
  std::vector<S> names;
  for (auto& f : files) if (f.first == capf || f.first.rfind(capf + "-", 0) == 0) names.push_back(f.first);
  std::sort(names.begin(), names.end(), [](const S& a, const S& b) { return chunkNo(a) < chunkNo(b); });
  std::vector<uint8_t> raw; for (auto& n : names) raw.insert(raw.end(), files[n]->begin(), files[n]->end());
  size_t n = raw.size() / unit;
  std::vector<DigitalSpec> digital; std::vector<uint8_t> words; int wb = 1;
  for (int i = 1; i <= probes; i++) { auto it = dev.find("probe" + std::to_string(i)); if (it != dev.end()) digital.push_back({ "D" + std::to_string(i - 1), it->second, i - 1 }); }
  if (!digital.empty() && n) {
    int bits = 0; for (auto& d : digital) bits = std::max(bits, d.bit + 1);
    wb = wordBytes(bits); words.assign(n * wb, 0);
    int bytes = std::min(unit, wb);
    for (size_t s = 0; s < n; s++) for (int k = 0; k < bytes; k++) words[s * wb + k] = raw[s * unit + k];
  }
  struct A { int idx; AnalogSpec a; }; std::vector<A> analog;
  static std::regex ar(R"(^analog(\d+)$)");
  for (auto& kv : dev) {
    std::smatch m; if (!std::regex_match(kv.first, m, ar)) continue;
    int idx = atoi(S(m[1]).c_str()); S pre = "analog-1-" + std::to_string(idx) + "-";
    std::vector<S> parts; for (auto& f : files) if (f.first.rfind(pre, 0) == 0) parts.push_back(f.first);
    std::sort(parts.begin(), parts.end(), [](const S& a, const S& b) { return chunkNo(a) < chunkNo(b); });
    std::vector<uint8_t> bytes; for (auto& f : parts) bytes.insert(bytes.end(), files[f]->begin(), files[f]->end());
    AnalogSpec as; as.name = kv.second; as.data.resize(bytes.size() / 4); if (!as.data.empty()) memcpy(as.data.data(), bytes.data(), as.data.size() * 4);
    analog.push_back({ idx, as });
  }
  std::sort(analog.begin(), analog.end(), [](const A& a, const A& b) { return a.idx < b.idx; });
  if (!n && !analog.empty()) n = analog[0].a.data.size();
  std::vector<AnalogSpec> av;
  for (size_t i = 0; i < analog.size(); i++) { auto a = analog[i].a; a.id = "A" + std::to_string(i); a.data.resize(n, 0); av.push_back(a); }
  if (!n) { err = "The session holds no samples."; return nullptr; }
  return std::make_shared<Capture>(rate, n, std::move(words), wb, digital, av, -1, "sigrok session");
}
bool writeSr(const Capture& cap, std::vector<uint8_t>& out, S& err) {
  std::vector<const Channel*> dig, ana;
  for (auto& c : cap.channels) (c.kind == 'd' ? dig : ana).push_back(&c);
  int bytes = std::max(1, (int)(dig.size() + 7) / 8); size_t n = cap.n;
  std::vector<uint8_t> logic(n * bytes, 0);
  for (size_t i = 0; i < dig.size(); i++) {
    const Channel& c = *dig[i]; int byte = (int)(i >> 3); uint8_t m = (uint8_t)(1 << (i & 7));
    for (size_t s = 0; s < n; s++) if ((c.ws->at(s) >> c.bit) & 1) logic[s * bytes + byte] |= m;
  }
  S meta = "[global]\nsigrok version=0.5.2\n\n[device 1]\ncapturefile=logic-1\ntotal probes=" + std::to_string(dig.size()) + "\nsamplerate=" + rateText(cap.rate) +
           "\ntotal analog=" + std::to_string(ana.size()) + "\n";
  for (size_t i = 0; i < dig.size(); i++) meta += "probe" + std::to_string(i + 1) + "=" + dig[i]->name + "\n";
  for (size_t i = 0; i < ana.size(); i++) meta += "analog" + std::to_string(dig.size() + i + 1) + "=" + ana[i]->name + "\n";
  meta += "unitsize=" + std::to_string(bytes) + "\n";
  zipio::Writer w;
  w.add("version", "2"); w.add("metadata", meta);
  if (!dig.empty()) w.add("logic-1-1", logic.data(), logic.size());
  for (size_t i = 0; i < ana.size(); i++) w.add("analog-1-" + std::to_string(dig.size() + i + 1) + "-1", ana[i]->as->data.data(), ana[i]->as->data.size() * 4);
  if (!w.finish(out)) { err = "The archive could not be written."; return false; }
  return true;
}

// ================================================================ VCD
static std::shared_ptr<Capture> readVcd(const S& text, S& err) {
  std::vector<S> tok; { size_t p = 0; while (p < text.size()) { while (p < text.size() && isspace((unsigned char)text[p])) p++; size_t q = p; while (q < text.size() && !isspace((unsigned char)text[q])) q++; if (q > p) tok.push_back(text.substr(p, q - p)); p = q; } }
  size_t i = 0; double ts = 1e-9;
  struct Var { S type; int width; S name; std::vector<std::pair<double, double>> ch; bool real = false; };
  std::map<S, Var> vars; std::vector<S> order;
  auto skipEnd = [&]() { while (i < tok.size() && tok[i++] != "$end") {} };
  while (i < tok.size()) {
    S t = tok[i++];
    if (t == "$timescale") {
      S v; while (i < tok.size() && tok[i] != "$end") v += tok[i++]; i++;
      static std::regex re(R"(^(\d+)\s*(s|ms|us|ns|ps|fs)$)"); std::smatch m;
      if (std::regex_match(v, m, re)) { S u = m[2]; double f = u == "s" ? 1 : u == "ms" ? 1e-3 : u == "us" ? 1e-6 : u == "ns" ? 1e-9 : u == "ps" ? 1e-12 : 1e-15; ts = atof(S(m[1]).c_str()) * f; }
    } else if (t == "$scope" || t == "$upscope") skipEnd();
    else if (t == "$var") {
      if (i + 3 >= tok.size()) break;
      S type = tok[i], id = tok[i + 2], name = tok[i + 3]; int width = atoi(tok[i + 1].c_str());
      skipEnd();
      if (!vars.count(id)) { vars[id] = { type, width, name, {}, false }; order.push_back(id); }
    } else if (t == "$enddefinitions") { skipEnd(); break; }
    else if (!t.empty() && t[0] == '$') skipEnd();
  }
  double time = 0; std::vector<double> times = { 0 };
  while (i < tok.size()) {
    S x = tok[i++]; if (x.empty()) continue; char c = x[0];
    if (c == '#') { time = atof(x.c_str() + 1); times.push_back(time); }
    else if (c == '0' || c == '1' || c == 'x' || c == 'X' || c == 'z' || c == 'Z') { auto it = vars.find(x.substr(1)); if (it != vars.end()) it->second.ch.push_back({ time, c == '1' ? 1.0 : 0.0 }); }
    else if (c == 'b' || c == 'B') { if (i >= tok.size()) break; S id = tok[i++]; auto it = vars.find(id); if (it != vars.end()) { S v = x.substr(1); for (auto& q : v) if (q == 'x' || q == 'X' || q == 'z' || q == 'Z') q = '0'; it->second.ch.push_back({ time, (double)strtoul(v.c_str(), nullptr, 2) }); } }
    else if (c == 'r' || c == 'R') { if (i >= tok.size()) break; S id = tok[i++]; auto it = vars.find(id); if (it != vars.end()) { it->second.real = true; it->second.ch.push_back({ time, atof(x.c_str() + 1) }); } }
    else if (c == '$') skipEnd();
  }
  double end = times.back(); long long step = 0;
  for (double t : times) { long long a = step, b = (long long)t; while (b) { long long r = a % b; a = b; b = r; } step = a; }
  if (!step) step = 1;
  long long n = (long long)(end / step) + 1;
  while (n > 32000000) { step *= 2; n = (long long)(end / step) + 1; }
  double rate = 1 / (step * ts);
  struct Dg { Var* v; int bit; S name; }; std::vector<Dg> digital; std::vector<Var*> analogVars;
  for (auto& id : order) {
    Var& v = vars[id];
    if (v.real) analogVars.push_back(&v);
    else if (v.width <= 1) digital.push_back({ &v, -1, v.name });
    else for (int b = 0; b < v.width && digital.size() < 32; b++) digital.push_back({ &v, b, v.name + "[" + std::to_string(b) + "]" });
  }
  if (digital.size() > 32) digital.resize(32);
  int wb = wordBytes((int)digital.size()); std::vector<uint8_t> words((size_t)n * wb, 0);
  for (size_t ci = 0; ci < digital.size(); ci++) {
    auto& d = digital[ci]; long long s = 0; int val = 0; uint32_t mask = 1u << ci;
    for (size_t j = 0; j <= d.v->ch.size(); j++) {
      long long at = j < d.v->ch.size() ? std::min(n, (long long)std::floor(d.v->ch[j].first / step)) : n;
      if (val) for (; s < at; s++) setWord(words, wb, (size_t)s, getWord(words, wb, (size_t)s) | mask); else s = std::max(s, at);
      if (j < d.v->ch.size()) val = d.bit < 0 ? (int)d.v->ch[j].second : ((uint32_t)d.v->ch[j].second >> d.bit) & 1;
    }
  }
  std::vector<AnalogSpec> av;
  for (size_t ai = 0; ai < analogVars.size(); ai++) {
    AnalogSpec a; a.id = "A" + std::to_string(ai); a.name = analogVars[ai]->name; a.data.assign((size_t)n, 0);
    float val = 0; long long s = 0; auto& ch = analogVars[ai]->ch;
    for (size_t j = 0; j <= ch.size(); j++) {
      long long at = j < ch.size() ? std::min(n, (long long)std::floor(ch[j].first / step)) : n;
      for (; s < at; s++) a.data[(size_t)s] = val;
      if (j < ch.size()) val = (float)ch[j].second;
    }
    av.push_back(a);
  }
  if (digital.empty() && av.empty()) { err = "The VCD file has no signals."; return nullptr; }
  std::vector<DigitalSpec> ds; for (size_t ci = 0; ci < digital.size(); ci++) ds.push_back({ "D" + std::to_string(ci), digital[ci].name, (int)ci });
  if (digital.empty()) words.clear();
  return std::make_shared<Capture>(rate, (size_t)n, std::move(words), wb, ds, av, -1, "VCD file");
}
static S vcdId(size_t i) { S s; do { s += (char)(33 + (i % 94)); i /= 94; } while (i); return s; }
static S isoDate() { time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S.000Z", gmtime(&t)); return b; }
static S nameOf(const S& n) { S o; for (char c : n) o += isspace((unsigned char)c) ? '_' : c; return o; }
static S jsNum(double v) { return num::str(v); }
bool writeVcd(Capture& cap, S& out, S& err) {
  std::vector<Channel*> dig, ana;
  for (auto& c : cap.channels) (c.kind == 'd' ? dig : ana).push_back(&c);
  double period = 1 / cap.rate, unit = period >= 1e-6 && std::fabs(period / 1e-9 - std::round(period / 1e-9)) < 1e-6 ? 1e-9 : 1e-12, per = period / unit;
  if (!ana.empty() && cap.n > 2000000) { err = "Analog channels with more than 2 million samples are too big for VCD; use .sr."; return false; }
  out = "$date " + (cap.date.empty() ? isoDate() : cap.date) + " $end\n$version Signal Analyzer by wagiminator $end\n$comment " + std::to_string(cap.n) + " samples at " + rateText(cap.rate) +
        " $end\n$timescale 1 " + (unit == 1e-9 ? "ns" : "ps") + " $end\n$scope module signals $end\n";
  for (size_t i = 0; i < dig.size(); i++) out += "$var wire 1 " + vcdId(i) + " " + nameOf(dig[i]->name) + " $end\n";
  for (size_t i = 0; i < ana.size(); i++) out += "$var real 64 " + vcdId(dig.size() + i) + " " + nameOf(ana[i]->name) + " $end\n";
  out += "$upscope $end\n$enddefinitions $end\n";
  std::vector<long long> events;
  for (size_t i = 0; i < dig.size(); i++) { const auto& e = dig[i]->ws->edges(dig[i]->bit); for (auto s : e) events.push_back((long long)s * 64 + (long long)i); }
  std::sort(events.begin(), events.end());
  out += "#0\n";
  for (size_t i = 0; i < dig.size(); i++) out += std::to_string(cap.bitAt(*dig[i], 0)) + vcdId(i) + "\n";
  std::vector<float> anaLast;
  for (size_t i = 0; i < ana.size(); i++) { out += "r" + jsNum(ana[i]->as->data[0]) + " " + vcdId(dig.size() + i) + "\n"; anaLast.push_back(ana[i]->as->data[0]); }
  long long last = 0; size_t ei = 0; long long sNext = ana.empty() ? LLONG_MAX : 1;
  while (ei < events.size() || sNext < (long long)cap.n) {
    long long es = ei < events.size() ? events[ei] / 64 : LLONG_MAX, s = std::min(es, sNext);
    if (s != last) { out += "#" + std::to_string(std::llround(s * per)) + "\n"; last = s; }
    while (ei < events.size() && events[ei] / 64 == s) { size_t ci = (size_t)(events[ei] % 64); out += std::to_string(cap.bitAt(*dig[ci], s)) + vcdId(ci) + "\n"; ei++; }
    if (s == sNext) {
      for (size_t i = 0; i < ana.size(); i++) { float v = ana[i]->as->data[(size_t)s]; if (v != anaLast[i]) { out += "r" + jsNum(v) + " " + vcdId(dig.size() + i) + "\n"; anaLast[i] = v; } }
      sNext++;
    }
  }
  out += "#" + std::to_string(std::llround(cap.n * per)) + "\n";
  return true;
}

// ================================================================ CSV
static std::shared_ptr<Capture> readCsv(const S& text, S& err) {
  std::vector<S> lines; size_t p = 0;
  while (p < text.size()) {
    size_t e = text.find('\n', p); if (e == S::npos) e = text.size();
    S l = text.substr(p, e - p); p = e + 1;
    if (!l.empty() && l.back() == '\r') l.pop_back();
    S t = l; size_t a = t.find_first_not_of(" \t"); if (a == S::npos) continue;
    if (t[a] == '#' || t[a] == ';') continue;
    lines.push_back(l);
  }
  if (lines.size() < 2) { err = "The CSV file is empty."; return nullptr; }
  size_t semi = std::count(lines[0].begin(), lines[0].end(), ';'), comma = std::count(lines[0].begin(), lines[0].end(), ',');
  char sep = semi > comma ? ';' : lines[0].find('\t') != S::npos ? '\t' : ',';
  auto split = [&](const S& l) { std::vector<S> o; size_t q = 0; while (true) { size_t k = l.find(sep, q); S x = l.substr(q, k == S::npos ? S::npos : k - q);
      size_t a = x.find_first_not_of(" \t"), b = x.find_last_not_of(" \t"); x = a == S::npos ? "" : x.substr(a, b - a + 1);
      if (!x.empty() && x[0] == '"') x.erase(0, 1); if (!x.empty() && x.back() == '"') x.pop_back(); o.push_back(x); if (k == S::npos) break; q = k + 1; } return o; };
  auto isNum = [](const S& s) { char* e; strtod(s.c_str(), &e); return e != s.c_str(); };
  std::vector<S> head = split(lines[0]); bool hasHead = false; for (auto& h : head) if (!isNum(h)) hasHead = true;
  std::vector<std::vector<S>> rows; for (size_t i = hasHead ? 1 : 0; i < lines.size(); i++) rows.push_back(split(lines[i]));
  if (!hasHead) for (size_t i = 0; i < head.size(); i++) head[i] = i ? "CH" + std::to_string(i - 1) : "Time";
  if (rows.empty()) { err = "The CSV file is empty."; return nullptr; }
  auto pf = [](const S& s) { char* e; double v = strtod(s.c_str(), &e); return e == s.c_str() ? NAN : v; };
  std::vector<double> t; for (auto& r : rows) t.push_back(pf(r.empty() ? "" : r[0]));
  double minStep = INFINITY;
  for (size_t i = 1; i < t.size(); i++) { double d = t[i] - t[i - 1]; if (d > 0 && d < minStep) minStep = d; }
  if (!std::isfinite(minStep)) minStep = 1;
  double t0 = t[0], span = t.back() - t0; long long n = (long long)std::floor(span / minStep + 1e-6) + 1;
  while (n > 32000000) { minStep *= 2; n = (long long)std::floor(span / minStep + 1e-6) + 1; }
  bool sampleCol = std::regex_search(head[0], std::regex("sample", std::regex::icase));
  double rate = sampleCol ? 1e6 : 1 / minStep;
  if (sampleCol) { minStep = 1; n = (long long)std::floor(span) + 1; }
  if (n <= 0 || !std::isfinite(span)) { err = "The time column cannot be read."; return nullptr; }
  struct Col { S name; std::vector<double> vals; bool digital; };
  std::vector<Col> cols;
  for (size_t ci = 1; ci < head.size(); ci++) {
    Col c; c.name = head[ci].empty() ? "CH" + std::to_string(ci - 1) : head[ci]; c.digital = true;
    for (auto& r : rows) { double v = ci < r.size() ? pf(r[ci]) : NAN; c.vals.push_back(v); if (!(v == 0 || v == 1 || std::isnan(v))) c.digital = false; }
    cols.push_back(c);
  }
  std::vector<Col*> dcols, acols; for (auto& c : cols) (c.digital ? dcols : acols).push_back(&c);
  if (dcols.size() > 32) dcols.resize(32);
  int wb = wordBytes((int)dcols.size()); std::vector<uint8_t> words((size_t)n * wb, 0);
  std::vector<long long> idx; for (double x : t) idx.push_back(std::min(n - 1, std::llround((x - t0) / minStep)));
  for (size_t ci = 0; ci < dcols.size(); ci++) {
    uint32_t m = 1u << ci;
    for (size_t r = 0; r < rows.size(); r++) {
      long long a = idx[r], b = r + 1 < rows.size() ? idx[r + 1] : n;
      if (dcols[ci]->vals[r] == 1) for (long long s = a; s < b; s++) setWord(words, wb, (size_t)s, getWord(words, wb, (size_t)s) | m);
    }
  }
  std::vector<AnalogSpec> av;
  for (size_t ai = 0; ai < acols.size(); ai++) {
    AnalogSpec a; a.id = "A" + std::to_string(ai); a.name = acols[ai]->name; a.data.assign((size_t)n, 0);
    for (size_t r = 0; r < rows.size(); r++) { long long s0 = idx[r], b = r + 1 < rows.size() ? idx[r + 1] : n; float v = std::isnan(acols[ai]->vals[r]) ? 0 : (float)acols[ai]->vals[r]; for (long long s = s0; s < b; s++) a.data[(size_t)s] = v; }
    av.push_back(a);
  }
  std::vector<DigitalSpec> ds; for (size_t ci = 0; ci < dcols.size(); ci++) ds.push_back({ "D" + std::to_string(ci), dcols[ci]->name, (int)ci });
  if (dcols.empty()) words.clear();
  return std::make_shared<Capture>(rate, (size_t)n, std::move(words), wb, ds, av, -1, "CSV file");
}
bool writeCsv(Capture& cap, S& out, S& err) {
  std::vector<Channel*> dig, ana;
  for (auto& c : cap.channels) (c.kind == 'd' ? dig : ana).push_back(&c);
  out = "Time [s]";
  for (auto* c : dig) out += "," + c->name;
  for (auto* c : ana) out += "," + c->name;
  out += "\n";
  double per = 1 / cap.rate; char b[64];
  auto row = [&](long long s) {
    snprintf(b, sizeof b, "%.10g", s * per); S r = b;
    for (auto* c : dig) r += "," + std::to_string(cap.bitAt(*c, s));
    for (auto* c : ana) { snprintf(b, sizeof b, "%.6g", c->as->data[(size_t)s]); r += S(",") + b; }
    out += r + "\n";
  };
  if (!ana.empty()) {
    if (cap.n > 2000000) { err = "With analog channels, CSV export is limited to 2 million samples."; return false; }
    for (size_t s = 0; s < cap.n; s++) row((long long)s);
  } else {
    std::vector<long long> ev;
    for (auto* c : dig) { const auto& e = c->ws->edges(c->bit); ev.insert(ev.end(), e.begin(), e.end()); }
    std::sort(ev.begin(), ev.end());
    row(0);
    for (size_t i = 0; i < ev.size(); i++) if (i == 0 || ev[i] != ev[i - 1]) row(ev[i]);
    row((long long)cap.n - 1);
  }
  return true;
}

// ================================================================ any file
std::shared_ptr<Capture> readFile(const S& path, S& err) {
  std::vector<uint8_t> d;
  if (!app::readFile(path, d)) { err = "the file cannot be read"; return nullptr; }
  S ext = app::extLower(path);
  if (ext == "sr" || ext == "zip" || zipio::isZip(d)) return readSr(d, err);
  S t(d.begin(), d.end());
  static std::regex vcd(R"(^\s*\$(date|version|timescale|comment|scope|var))");
  if (ext == "vcd" || std::regex_search(t.substr(0, 200), vcd)) return readVcd(t, err);
  return readCsv(t, err);
}

}  // namespace sa
