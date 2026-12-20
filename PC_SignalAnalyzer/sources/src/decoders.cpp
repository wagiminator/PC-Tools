// Signal Analyzer: protocol decoders (port of decoders.js)
#include "sa.h"
#include "num.h"
#include <algorithm>
#include <cstring>
#include <climits>
#include <utility>

namespace sa {

typedef std::map<S, S> M;
static S get(const M& m, const char* k) { auto it = m.find(k); return it == m.end() ? S() : it->second; }
static S hex(uint32_t v, int n = 2) { char b[16]; snprintf(b, sizeof b, "%08X", v); return S("0x") + (b + 8 - n); }
static S hexN(uint32_t v, int n) { char b[16]; snprintf(b, sizeof b, "%08X", v); return S(b + 8 - n); }
static S bin(uint32_t v, int bits) { S s; for (int i = bits - 1; i >= 0; i--) s += (v >> i) & 1 ? '1' : '0'; return s; }
static S fmtVal(uint32_t v, const S& f, int bits = 8) {
  if (f == "dec") return std::to_string(v);
  if (f == "bin") return bin(v, bits);
  S h = hex(v, (bits + 3) / 4);
  if (f == "ascii") return v >= 32 && v < 127 ? h + " '" + S(1, (char)v) + "'" : h;
  return h;
}
static S shortVal(uint32_t v, const S& f, int bits = 8) {
  if (f == "dec") return std::to_string(v);
  if (f == "bin") return bin(v, bits);
  if (f == "ascii" && v >= 32 && v < 127) return "'" + S(1, (char)v) + "'";
  return hexN(v, (bits + 3) / 4);
}
static Ann ann(double s, double e, const S& t, const S& sh, int k = 0, int col = -1) {
  long long a = std::llround(s), b = std::max(std::llround(e), a + 1);
  return { a, b, t, sh, k, col };
}
static Ann ann(double s, double e, const S& t) { return ann(s, e, t, t, 0); }
// the edges of several channels merged into one sorted list of (sample, which)
static std::vector<std::pair<long long, int>> merge(const std::vector<const std::vector<int32_t>*>& lists) {
  std::vector<size_t> idx(lists.size(), 0); std::vector<std::pair<long long, int>> out;
  for (;;) {
    int best = -1; long long bs = LLONG_MAX;
    for (size_t i = 0; i < lists.size(); i++) if (lists[i] && idx[i] < lists[i]->size() && (*lists[i])[idx[i]] < bs) { bs = (*lists[i])[idx[i]]; best = (int)i; }
    if (best < 0) break;
    out.push_back({ bs, best }); idx[best]++;
  }
  return out;
}
static bool within(double x, double ref, double tol = 0.3) { return std::fabs(x - ref) <= ref * tol; }
static S cut(const S& t, size_t max, size_t keep) { return t.size() > max ? t.substr(0, keep) + " \xE2\x80\xA6" : t; }   // byte based, like JS for ASCII
static S plural(long long n, const S& one, const S& many) { return std::to_string(n) + " " + (n == 1 ? one : many); }
static const DecOpt FMT = { "fmt", "Show as", 's', { { "hex", "hex" }, { "dec", "decimal" }, { "bin", "binary" }, { "ascii", "hex and text" } }, "hex" };

// ================================================================ UART
static const int BAUDS[] = { 300, 600, 1200, 2400, 4800, 9600, 14400, 19200, 28800, 31250, 38400, 57600, 74880, 115200, 128000, 230400, 250000, 256000,
                             460800, 500000, 921600, 1000000, 1500000, 2000000, 3000000 };
static double autoBaud(const std::vector<int32_t>& e, double rate) {
  std::vector<long long> d;
  for (size_t i = 1; i < e.size() && i < 4000; i++) if (e[i] - e[i - 1] >= 2) d.push_back(e[i] - e[i - 1]);
  if (d.empty()) return 0;
  std::sort(d.begin(), d.end());
  double m = (double)d[(size_t)std::floor(d.size() * 0.03)], sum = 0; int c = 0;
  for (auto x : d) if (x < m * 1.3) { sum += x; c++; }
  double b = rate / (sum / c);
  for (int bb : BAUDS) if (std::fabs(bb - b) <= bb * 0.05) return bb;
  return std::round(b);
}
static void uartLine(const Signal& sig, const S& id, const M& o, Result& R, int r0, const S& label) {
  const auto& e = sig.edges(id); double rate = sig.rate(); int inv = get(o, "invert") == "1" ? 1 : 0;
  S bo = get(o, "baud"); double bset = atof(bo.c_str());
  bool autoB = bo == "auto" || !bset;
  double baud = autoB ? autoBaud(e, rate) : bset;
  if (!baud) { R.log.push_back(label + ": no data."); return; }
  if (autoB) R.log.push_back(label + ": " + num::str(baud) + " baud (detected).");
  double T = rate / baud;
  if (T < 3) R.log.push_back(label + ": the sample rate is too low for " + num::str(baud) + " baud; use at least " + fmtRate(baud * 4) + ".");
  int nb = atoi(get(o, "bits").c_str()), par = get(o, "parity") == "none" ? 0 : 1; double stop = atof(get(o, "stop").c_str()); bool msb = get(o, "order") == "msb";
  S fmt = get(o, "fmt");
  auto lv = [&](double s) { return sig.at(id, std::llround(s)) ^ inv; };
  auto& data = R.rows[r0]; auto& text = R.rows[r0 + 1];
  double next = 0; int errs = 0;
  struct Run { double s, e; S t; size_t chars = 0; }; bool haveRun = false; Run run{};
  auto flush = [&]() {
    if (!haveRun) return;
    text.push_back(ann(run.s, run.e, run.t, run.t, 3));
    R.list.push_back(ann(run.s, run.e, label + " \xE2\x80\x9C" + run.t + "\xE2\x80\x9D", label + " \xE2\x80\x9C" + run.t + "\xE2\x80\x9D", 3));
    haveRun = false;
  };
  for (size_t i = 0; i < e.size(); i++) {
    double s = e[i];
    if (s < next) continue;
    if (lv(s) != 0) continue;
    if (lv(s + T / 2) != 0) continue;
    uint32_t v = 0; int p = 0;
    for (int b = 0; b < nb; b++) { int bit = lv(s + (1.5 + b) * T); v |= (uint32_t)bit << (msb ? nb - 1 - b : b); p ^= bit; }
    bool perr = false;
    if (par) { int pb = lv(s + (1.5 + nb) * T); perr = get(o, "parity") == "even" ? (p ^ pb) != 0 : (p ^ pb) != 1; }
    bool ferr = lv(s + (1.5 + nb + par) * T) != 1;
    double end = s + (1 + nb + par + stop) * T;
    S err = perr ? "parity error" : ferr ? "framing error" : "";
    if (!err.empty()) errs++;
    data.push_back(ann(s, end, fmtVal(v, fmt, nb) + (err.empty() ? "" : " (" + err + ")"), shortVal(v, fmt, nb), err.empty() ? 0 : 2));
    S ch = v == 10 ? "\xE2\x8F\x8E" : v == 13 ? "" : v >= 32 && v < 127 ? S(1, (char)v) : v == 9 ? " " : "\xC2\xB7";
    if (haveRun && s - run.e > 20 * T) flush();
    if (!haveRun) { run = { s, end, "", 0 }; haveRun = true; }
    run.t += ch; run.e = end; if (!ch.empty()) run.chars++;
    if (v == 10 || run.chars >= 200) flush();
    next = s + (1 + nb + par + 0.5) * T;
  }
  flush();
  if (errs) R.log.push_back(label + ": " + plural(errs, "frame", "frames") + " with errors. Check baud rate and format.");
}

// ================================================================ 1-Wire tables
static const char* owRom(int b) {
  switch (b) { case 0x33: return "Read ROM"; case 0x55: return "Match ROM"; case 0xCC: return "Skip ROM"; case 0xF0: return "Search ROM"; case 0xEC: return "Alarm search";
    case 0x3C: return "Overdrive skip ROM"; case 0x69: return "Overdrive match ROM"; case 0xA5: return "Resume"; default: return nullptr; }
}
static const char* owFn(int b) {
  switch (b) { case 0x44: return "Convert T"; case 0xBE: return "Read scratchpad"; case 0x4E: return "Write scratchpad"; case 0x48: return "Copy scratchpad"; case 0xB8: return "Recall EEPROM";
    case 0xB4: return "Read power supply"; case 0xF0: return "Read memory"; case 0x0F: return "Write scratchpad"; case 0xAA: return "Read scratchpad"; case 0x55: return "Copy scratchpad";
    case 0xA5: return "Read data/generate CRC"; default: return nullptr; }
}

// ================================================================ IR
typedef std::vector<std::pair<long long, long long>> Marks;
static Marks irPulses(const Signal& sig, const S& id, bool activeLow) {
  const auto& e = sig.edges(id); double us = sig.rate() / 1e6; Marks out;
  int on = activeLow ? 0 : 1; long long start = -1;
  if (sig.at(id, 0) == on) start = 0;
  for (auto s : e) { int v = sig.at(id, s); if (v == on && start < 0) start = s; else if (v != on && start >= 0) { out.push_back({ start, s }); start = -1; } }
  if (start >= 0) out.push_back({ start, sig.n() });
  Marks m;
  for (auto& x : out) { if (!m.empty() && (x.first - m.back().second) / us < 150) m.back().second = x.second; else m.push_back(x); }
  return m;
}
struct IrBit { double s, e; int b; };
struct IrRes { S proto; bool repeat = false; std::vector<IrBit> bits; double s = 0, e = 0; bool hasLead = false; double lead0 = 0, lead1 = 0; int bytes[4] = { 0, 0, 0, 0 }; int n = 0; long value = 0; int toggle = 0, addr = 0, cmd = 0; };
static bool decodeNecLike(const Marks& fr, double us, double l0, double l1, const S& name, IrRes& r) {
  double m0 = (fr[0].second - fr[0].first) / us;
  if (!within(m0, l0, 0.3) || fr.size() < 2) return false;
  double s0 = (fr[1].first - fr[0].second) / us;
  if (name == "NEC" && within(s0, 2250, 0.3)) { r = IrRes(); r.proto = "NEC"; r.repeat = true; r.s = fr[0].first; r.e = fr[1].second; return true; }
  if (!within(s0, l1, 0.3) || fr.size() < 33) return false;
  r = IrRes(); r.proto = name;
  for (size_t i = 1; i <= 32; i++) {
    double nxt = i + 1 < fr.size() ? fr[i + 1].first : fr[i].second + 2000 * us, sp = (nxt - fr[i].second) / us; int b = sp > 1125 ? 1 : 0;
    r.bits.push_back({ (double)fr[i].first, i + 1 < fr.size() ? (double)fr[i + 1].first : (double)fr[i].second, b });
    r.bytes[(i - 1) >> 3] |= b << ((i - 1) & 7);
  }
  r.s = fr[0].first; r.e = fr[std::min<size_t>(33, fr.size() - 1)].second; r.hasLead = true; r.lead0 = fr[0].first; r.lead1 = fr[1].first;
  return true;
}
static bool decodeSirc(const Marks& fr, double us, IrRes& r) {
  if (!within((fr[0].second - fr[0].first) / us, 2400, 0.25)) return false;
  r = IrRes(); long v = 0;
  for (size_t i = 1; i < fr.size() && r.bits.size() < 20; i++) {
    double w = (fr[i].second - fr[i].first) / us; int b = within(w, 1200, 0.35) ? 1 : within(w, 600, 0.45) ? 0 : -1;
    if (b < 0) return false;
    v |= (long)b << r.bits.size();
    r.bits.push_back({ (double)fr[i].first, fr[i].second + 600 * us, b });
  }
  size_t nb = r.bits.size();
  if (nb != 12 && nb != 15 && nb != 20) return false;
  r.proto = "SIRC"; r.n = (int)nb; r.value = v; r.s = fr[0].first; r.e = fr.back().second; r.hasLead = fr.size() > 1; r.lead0 = fr[0].first; r.lead1 = fr.size() > 1 ? fr[1].first : fr[0].second;
  return true;
}
static bool decodeRc5(const Marks& fr, double us, IrRes& r) {
  const double T = 889; std::vector<int> half = { 0 };
  for (size_t i = 0; i < fr.size(); i++) {
    double mk = (fr[i].second - fr[i].first) / us; int n = within(mk, T, 0.35) ? 1 : within(mk, 2 * T, 0.3) ? 2 : 0;
    if (!n) return false;
    for (int k = 0; k < n; k++) half.push_back(1);
    if (i + 1 < fr.size()) {
      double sp = (fr[i + 1].first - fr[i].second) / us; int m = within(sp, T, 0.35) ? 1 : within(sp, 2 * T, 0.3) ? 2 : 0;
      if (!m) return false;
      for (int k = 0; k < m; k++) half.push_back(0);
    }
  }
  if (half.size() % 2) half.push_back(0);
  if (half.size() != 28) return false;
  r = IrRes(); double t0 = fr[0].first - T * us; std::vector<int> b;
  for (int j = 0; j < 28; j += 2) { if (half[j] == half[j + 1]) return false; r.bits.push_back({ t0 + j * T * us, t0 + (j + 2) * T * us, half[j + 1] }); b.push_back(half[j + 1]); }
  auto val = [&](int a, int n) { int v = 0; for (int q = a; q < a + n; q++) v = v * 2 + b[q]; return v; };
  r.proto = "RC-5"; r.toggle = b[2]; r.addr = val(3, 5); r.cmd = val(8, 6) + (b[1] ? 0 : 64); r.s = t0; r.e = fr.back().second;
  return true;
}

// ================================================================ C64 serial bus
static S iecCommand(int b) {
  if (b == 0x3F) return "UNLISTEN";
  if (b == 0x5F) return "UNTALK";
  if (b >= 0x20 && b < 0x3F) return "LISTEN " + std::to_string(b & 0x1F);
  if (b >= 0x40 && b < 0x5F) return "TALK " + std::to_string(b & 0x1F);
  if ((b & 0xF0) == 0x60) return "DATA " + std::to_string(b & 0x0F);
  if ((b & 0xF0) == 0xE0) return "CLOSE " + std::to_string(b & 0x0F);
  if ((b & 0xF0) == 0xF0) return "OPEN " + std::to_string(b & 0x0F);
  return "command " + hex(b);
}
static S petscii(int b) {
  if (b >= 0x41 && b <= 0x5A) return S(1, (char)b);
  if (b >= 0xC1 && b <= 0xDA) return S(1, (char)(b - 0x80 + 0x20));
  if ((b >= 0x20 && b < 0x41) || b == 0x5B || b == 0x5D) return S(1, (char)b);
  if (b == 0x0D) return "\xE2\x8F\x8E";
  return "\xC2\xB7";
}
static S hex4(int v) { char b[8]; snprintf(b, sizeof b, "$%04X", v & 0xFFFF); return b; }

// ================================================================ the decoders
static std::vector<Decoder> make() {
  std::vector<Decoder> L;
  std::vector<std::pair<S, S>> baudList = { { "auto", "auto" } };
  for (int b : BAUDS) baudList.push_back({ std::to_string(b), std::to_string(b) });

  L.push_back({ "uart", "UART", "UART", "Asynchronous serial data, e.g. Serial.print, a USB-to-serial converter or a GPS module.",
    { { "rx", "RX", false }, { "tx", "TX", true } },
    { { "baud", "Baud rate", 'c', baudList, "auto" },
      { "bits", "Data bits", 's', { { "5", "5" }, { "6", "6" }, { "7", "7" }, { "8", "8" }, { "9", "9" } }, "8" },
      { "parity", "Parity", 's', { { "none", "none" }, { "even", "even" }, { "odd", "odd" } }, "none" },
      { "stop", "Stop bits", 's', { { "1", "1" }, { "1.5", "1.5" }, { "2", "2" } }, "1" },
      { "order", "Bit order", 's', { { "lsb", "LSB first" }, { "msb", "MSB first" } }, "lsb" },
      { "invert", "Inverted (idle low)", 'k', {}, "0" }, FMT },
    { "RX", "RX text", "TX", "TX text" },
    [](const Signal& sig, const M& ch, const M& o) {
      Result R; R.rows.resize(4);
      if (!get(ch, "rx").empty()) uartLine(sig, get(ch, "rx"), o, R, 0, "RX");
      if (!get(ch, "tx").empty()) uartLine(sig, get(ch, "tx"), o, R, 2, "TX");
      std::stable_sort(R.list.begin(), R.list.end(), [](const Ann& a, const Ann& b) { return a.s < b.s; });
      return R;
    } });

  L.push_back({ "i2c", "I\xC2\xB2" "C", "I\xC2\xB2" "C", "Two-wire bus for sensors, displays (SSD1306 OLED), EEPROMs and the INA219.",
    { { "scl", "SCL", false }, { "sda", "SDA", false } },
    { { "addr", "Address shown as", 's', { { "7", "7 bit (0x3C)" }, { "8", "8 bit (0x78)" } }, "7" }, FMT },
    { "Bytes", "Transfers" },
    [](const Signal& sig, const M& ch, const M& o) {
      Result R; R.rows.resize(2); S scl = get(ch, "scl"), sda = get(ch, "sda"), fmt = get(o, "fmt");
      auto ev = merge({ &sig.edges(scl), &sig.edges(sda) });
      bool inFrame = false, isAddr = false; int bits = 0, rw = 0, nacks = 0; uint32_t val = 0; long long first = 0, tStart = 0, lastFall = 0;
      S tText; std::vector<S> tBytes;
      auto endTransfer = [&](long long s) {
        if (tText.empty()) return;
        S t = tText; if (!tBytes.empty()) { t += ":"; for (auto& b : tBytes) t += " " + b; }
        Ann a = ann((double)tStart, (double)s, t.size() > 120 ? t.substr(0, 118) + " \xE2\x80\xA6" : t, tText, 3);
        R.rows[1].push_back(a); R.list.push_back(a);
        tText.clear(); tBytes.clear();
      };
      for (auto& ev1 : ev) {
        long long s = ev1.first; int which = ev1.second;
        if (which == 1) {
          bool sclHigh = sig.at(scl, s) && sig.at(scl, s - 1);
          if (!sclHigh) continue;
          if (sig.at(sda, s) == 0) {
            if (inFrame) endTransfer(s);
            long long w = s - lastFall; if (!w) w = 2;
            R.rows[0].push_back(ann((double)s, (double)(s + std::max(2LL, w)), inFrame ? "Repeated start" : "Start", inFrame ? "Sr" : "S", 1));
            inFrame = true; bits = 0; val = 0; isAddr = true; tStart = s;
          } else if (inFrame) {
            R.rows[0].push_back(ann((double)s, (double)(s + std::max(2LL, s - lastFall)), "Stop", "P", 1));
            endTransfer(s); inFrame = false;
          }
        } else {
          int up = sig.at(scl, s);
          if (!up) { lastFall = s; continue; }
          if (!inFrame) continue;
          int bit = sig.at(sda, s);
          if (bits < 8) { if (!bits) first = lastFall ? lastFall : s; val = (val << 1) | bit; bits++; }
          else {
            bool ack = bit == 0; double half = (s - first) / 18.0, end = s + half; S txt, sh;
            if (isAddr) {
              rw = val & 1; uint32_t ad = get(o, "addr") == "8" ? val & 0xFE : val >> 1;
              txt = S(rw ? "Read " : "Write ") + hex(ad) + (ack ? "" : " NACK"); sh = S(rw ? "R " : "W ") + hex(ad);
              tText = S(rw ? "Read " : "Write ") + hex(ad);
              R.rows[0].push_back(ann((double)first, end, txt, sh, ack ? 1 : 2));
              isAddr = false;
            } else {
              txt = fmtVal(val, fmt) + (ack ? "" : " NACK");
              R.rows[0].push_back(ann((double)first, end, txt, shortVal(val, fmt), rw ? 3 : 0));
              tBytes.push_back(shortVal(val, fmt == "ascii" ? "hex" : fmt));
            }
            if (!ack) nacks++;
            bits = 0; val = 0;
          }
        }
      }
      if (inFrame) endTransfer(sig.n() - 1);
      if (nacks) R.log.push_back(plural(nacks, "byte", "bytes") + " without ACK (normal for the last byte of a read).");
      return R;
    } });

  L.push_back({ "spi", "SPI", "SPI", "Serial bus with clock, MOSI, MISO and chip select: nRF24L01+, SD cards, flash memory, displays.",
    { { "clk", "CLK", false }, { "mosi", "MOSI", true }, { "miso", "MISO", true }, { "cs", "CS", true } },
    { { "mode", "Mode", 's', { { "0", "0 (CPOL 0, CPHA 0)" }, { "1", "1 (CPOL 0, CPHA 1)" }, { "2", "2 (CPOL 1, CPHA 0)" }, { "3", "3 (CPOL 1, CPHA 1)" } }, "0" },
      { "order", "Bit order", 's', { { "msb", "MSB first" }, { "lsb", "LSB first" } }, "msb" },
      { "bits", "Word size", 's', { { "8", "8 bits" }, { "16", "16 bits" }, { "24", "24 bits" }, { "32", "32 bits" }, { "4", "4 bits" }, { "9", "9 bits" }, { "12", "12 bits" } }, "8" },
      { "cspol", "CS active", 's', { { "low", "low" }, { "high", "high" } }, "low" }, FMT },
    { "MOSI", "MISO", "Transfers" },
    [](const Signal& sig, const M& ch, const M& o) {
      Result R; R.rows.resize(3);
      S clk = get(ch, "clk"), mosi = get(ch, "mosi"), miso = get(ch, "miso"), cs = get(ch, "cs"), fmt = get(o, "fmt");
      int mode = atoi(get(o, "mode").c_str()); bool sampleRise = (((mode >> 1) ^ (mode & 1)) == 0); int nb = atoi(get(o, "bits").c_str()); bool msb = get(o, "order") == "msb";
      int csAct = get(o, "cspol") == "high" ? 1 : 0;
      auto ev = merge({ &sig.edges(clk), cs.empty() ? nullptr : &sig.edges(cs) });
      bool active = cs.empty() || sig.at(cs, 0) == csAct; int bits = 0; uint64_t mo = 0, mi = 0; long long ws = 0, last = -1, per = 0, tS = 0;
      std::vector<S> tMo, tMi;
      auto closeTransfer = [&](long long s) {
        if (tMo.empty() && tMi.empty()) return;
        S t;
        if (!mosi.empty()) { t += "MOSI"; for (auto& x : tMo) t += " " + x; }
        if (!mosi.empty() && !miso.empty()) t += " \xC2\xB7 ";
        if (!miso.empty()) { t += "MISO"; for (auto& x : tMi) t += " " + x; }
        Ann a = ann((double)tS, (double)s, t.size() > 140 ? t.substr(0, 138) + " \xE2\x80\xA6" : t, !tMo.empty() ? tMo[0] : !tMi.empty() ? tMi[0] : "", 3);
        R.rows[2].push_back(a); R.list.push_back(a);
        tMo.clear(); tMi.clear();
      };
      for (auto& e1 : ev) {
        long long s = e1.first; int which = e1.second;
        if (which == 1) {
          bool now = sig.at(cs, s) == csAct;
          if (now && !active) { tS = s; bits = 0; mo = mi = 0; }
          if (!now && active) { if (bits) R.rows[0].push_back(ann((double)ws, (double)s, "incomplete word (" + std::to_string(bits) + " bits)", "?", 2)); closeTransfer(s); bits = 0; }
          active = now; continue;
        }
        if (!active) continue;
        if ((sig.at(clk, s) == 1) != sampleRise) continue;
        if (cs.empty() && bits && per && s - last > 8 * per) bits = 0;
        if ((last >= 0 && s - last < per * 4) || !per) per = last >= 0 ? s - last : 0;
        if (cs.empty() && !bits && last >= 0 && s - last > 8 * (per ? per : 1)) { closeTransfer(last); tS = s; }
        if (!bits) { ws = s; mo = mi = 0; }
        int bmo = !mosi.empty() ? sig.at(mosi, s) : 0, bmi = !miso.empty() ? sig.at(miso, s) : 0, pos = msb ? nb - 1 - bits : bits;
        mo |= (uint64_t)bmo << pos; mi |= (uint64_t)bmi << pos;
        bits++; last = s;
        if (bits == nb) {
          double p = nb > 1 ? (s - ws) / (double)(nb - 1) : (per ? per : 2), a = ws - p / 2, b = s + p / 2;
          S f2 = fmt == "ascii" ? "hex" : fmt;
          if (!mosi.empty()) { R.rows[0].push_back(ann(a, b, fmtVal((uint32_t)mo, fmt, nb), shortVal((uint32_t)mo, fmt, nb), 0)); tMo.push_back(shortVal((uint32_t)mo, f2, nb)); }
          if (!miso.empty()) { R.rows[1].push_back(ann(a, b, fmtVal((uint32_t)mi, fmt, nb), shortVal((uint32_t)mi, fmt, nb), 3)); tMi.push_back(shortVal((uint32_t)mi, f2, nb)); }
          bits = 0;
        }
      }
      closeTransfer(last >= 0 ? last + per : sig.n() - 1);
      if (mosi.empty() && miso.empty()) R.log.push_back("Assign MOSI and/or MISO.");
      return R;
    } });

  L.push_back({ "onewire", "1-Wire", "1-Wire", "One-wire bus: DS18B20 temperature sensors, iButtons and EEPROMs. Use 1 MS/s or more.",
    { { "owr", "DQ", false } }, {}, { "Bits and bytes", "Commands" },
    [](const Signal& sig, const M& ch, const M&) {
      Result R; R.rows.resize(2); double us = sig.rate() / 1e6; S id = get(ch, "owr"); const auto& e = sig.edges(id);
      if (sig.rate() < 2e5) R.log.push_back("The sample rate is low for 1-Wire; use 1 MS/s or more.");
      S state = "idle"; int bits = 0, val = 0, tripN = 0, fn = -1; double bStart = 0, dStart = 0, tripS = 0;
      std::vector<int> rom, trip, data;
      auto cmd = [&](double s, double en, const S& t, int k) { Ann a = ann(s, en, t, t, k); R.rows[1].push_back(a); R.list.push_back(a); };
      auto romText = [](const std::vector<int>& b) { S t = "0x"; char x[4]; for (int j = (int)b.size() - 1; j >= 0; j--) { snprintf(x, sizeof x, "%02x", b[j]); t += x; } return t; };
      auto flushData = [&](double s) {
        if (data.empty()) return;
        S t = "Data:"; char x[4]; for (int b : data) { snprintf(x, sizeof x, "%02X", b); t += S(" ") + x; }
        cmd(dStart, s, t, 3); data.clear();
      };
      for (size_t i = 0; i < e.size(); i++) {
        long long s = e[i];
        if (sig.at(id, s) != 0) continue;
        long long rise = i + 1 < e.size() ? e[i + 1] : sig.n(); double low = (rise - s) / us;
        if (low >= 380) {
          flushData((double)s);
          R.rows[0].push_back(ann((double)s, (double)rise, "Reset", "R", 1));
          long long f = i + 2 < e.size() ? e[i + 2] : -1; bool pres = false;
          if (f >= 0 && (f - rise) / us < 120) {
            long long r2 = i + 3 < e.size() ? e[i + 3] : sig.n(); double pl = (r2 - f) / us;
            if (pl >= 30 && pl <= 400) { R.rows[0].push_back(ann((double)f, (double)r2, "Presence", "P", 1)); pres = true; i += 2; }
          }
          if (!pres) R.rows[0].push_back(ann((double)rise, rise + 60 * us, "No presence", "\xE2\x80\x93", 2));
          state = "rom"; bits = 0; val = 0; rom.clear(); fn = -1;
          continue;
        }
        if (state == "idle") continue;
        int bit = sig.at(id, s + std::llround(15 * us));
        if (state == "search") {
          if (trip.empty()) tripS = (double)s;
          trip.push_back(bit);
          if (trip.size() == 3) {
            if (tripN % 8 == 0) bStart = tripS;
            val |= trip[2] << (tripN % 8);
            tripN++;
            if (tripN % 8 == 0) { R.rows[0].push_back(ann(bStart, rise + 30 * us, "ROM byte " + hex(val), hex(val), 0)); rom.push_back(val); val = 0; }
            trip.clear();
            if (tripN == 64) { cmd(dStart, (double)rise, "ROM " + romText(rom), 3); state = "func"; bits = 0; val = 0; }
          }
          continue;
        }
        if (!bits) bStart = (double)s;
        val |= bit << bits; bits++;
        if (bits < 8) continue;
        int b = val; double end = rise + 45 * us;
        R.rows[0].push_back(ann(bStart, end, hex(b), hex(b), state == "rom" ? 1 : 0));
        bits = 0; val = 0;
        if (state == "rom") {
          const char* nm = owRom(b);
          cmd(bStart, end, nm ? nm : "ROM command " + hex(b), nm ? 1 : 2);
          if (b == 0xF0 || b == 0xEC) { state = "search"; tripN = 0; trip.clear(); rom.clear(); dStart = end; }
          else if (b == 0x33 || b == 0x55 || b == 0x69) { state = "romcode"; rom.clear(); dStart = end; }
          else state = "func";
        } else if (state == "romcode") {
          rom.push_back(b);
          if (rom.size() == 8) { cmd(dStart, end, "ROM " + romText(rom), 3); state = "func"; }
        } else if (state == "func") {
          if (fn < 0) { fn = b; const char* nm = owFn(b); cmd(bStart, end, nm ? nm : "Function " + hex(b), 1); dStart = end; }
          else { if (data.empty()) dStart = bStart; data.push_back(b); }
        }
      }
      flushData((double)(sig.n() - 1));
      return R;
    } });

  L.push_back({ "ws2812", "WS2812 (NeoPixel)", "WS2812", "Addressable RGB LEDs: WS2812B, SK6812, WS2811. Use 4 MS/s or more.",
    { { "din", "DIN", false } },
    { { "order", "Colour order", 's', { { "GRB", "GRB (WS2812B)" }, { "RGB", "RGB (WS2811)" }, { "GRBW", "GRBW (SK6812 RGBW)" }, { "RGBW", "RGBW" } }, "GRB" } },
    { "LEDs", "Frames" },
    [](const Signal& sig, const M& ch, const M& o) {
      Result R; R.rows.resize(2); double us = sig.rate() / 1e6; S id = get(ch, "din"); const auto& e = sig.edges(id); S order = get(o, "order");
      int nb = (int)order.size() * 8, bits = 0, led = 0; double val = 0; long long ls = 0, fStart = -1, lastFall = 0;
      if (sig.rate() < 3.9e6) R.log.push_back("WS2812 needs 4 MS/s or more to tell 0 and 1 bits apart.");
      auto endFrame = [&](long long s) {
        if (fStart >= 0 && led) R.rows[1].push_back(ann((double)fStart, (double)s, plural(led, "LED", "LEDs"), std::to_string(led), 1));
        fStart = -1;
      };
      for (size_t i = 0; i < e.size(); i++) {
        long long s = e[i];
        if (sig.at(id, s) != 1) { lastFall = s; continue; }
        if (lastFall && (s - lastFall) / us > 50) { endFrame(lastFall); R.rows[1].push_back(ann((double)lastFall, (double)s, "Reset", "R", 0)); led = 0; bits = 0; val = 0; }
        long long fall = i + 1 < e.size() ? e[i + 1] : sig.n(); double high = (fall - s) / us;
        if (high > 5) continue;
        if (!bits) ls = s;
        if (fStart < 0) fStart = s;
        val = val * 2 + (high > 0.6 ? 1 : 0); bits++;
        if (bits == nb) {
          std::map<char, int> c;
          for (size_t k = 0; k < order.size(); k++) c[order[k]] = (int)std::fmod(std::floor(val / std::pow(2, 8 * (order.size() - 1 - k))), 256);
          char rgb[16]; snprintf(rgb, sizeof rgb, "#%02X%02X%02X", c['R'], c['G'], c['B']);
          S t = "LED " + std::to_string(led + 1) + " " + rgb + (c.count('W') ? " W" + std::to_string(c['W']) : "");
          Ann a = ann((double)ls, fall + 0.45 * us, t, std::to_string(led + 1), 0, c['R'] << 16 | c['G'] << 8 | c['B']);
          R.rows[0].push_back(a); R.list.push_back(a);
          led++; bits = 0; val = 0;
        }
      }
      endFrame(lastFall);
      return R;
    } });

  L.push_back({ "ir", "IR remote control", "IR", "Infrared remote controls after an IR receiver (TSOP, VS1838) or with the raw 38 kHz carrier: NEC, Samsung, Sony SIRC, Philips RC-5.",
    { { "ir", "IR", false } },
    { { "proto", "Protocol", 's', { { "auto", "automatic" }, { "NEC", "NEC" }, { "Samsung", "Samsung" }, { "SIRC", "Sony SIRC" }, { "RC-5", "Philips RC-5" } }, "auto" },
      { "pol", "Signal", 's', { { "low", "active low (IR receiver)" }, { "high", "active high" } }, "low" } },
    { "Bits", "Frames" },
    [](const Signal& sig, const M& ch, const M& o) {
      Result R; R.rows.resize(2); double us = sig.rate() / 1e6;
      if (sig.rate() < 2e4) R.log.push_back("The sample rate is low for IR signals; use 50 kS/s or more.");
      Marks marks = irPulses(sig, get(ch, "ir"), get(o, "pol") == "low");
      std::vector<Marks> frames; Marks cur;
      for (auto& m : marks) { if (!cur.empty() && (m.first - cur.back().second) / us > 8000) { frames.push_back(cur); cur.clear(); } cur.push_back(m); }
      if (!cur.empty()) frames.push_back(cur);
      int unknown = 0; S p = get(o, "proto");
      for (auto& fr : frames) {
        IrRes r; bool ok = false;
        if (p == "auto" || p == "NEC") ok = decodeNecLike(fr, us, 9000, 4500, "NEC", r);
        if (!ok && (p == "auto" || p == "Samsung")) ok = decodeNecLike(fr, us, 4500, 4500, "Samsung", r);
        if (!ok && (p == "auto" || p == "SIRC")) ok = decodeSirc(fr, us, r);
        if (!ok && (p == "auto" || p == "RC-5")) ok = decodeRc5(fr, us, r);
        if (!ok) {
          unknown++;
          Ann a = ann((double)fr[0].first, (double)fr.back().second, "Unknown frame (" + std::to_string(fr.size()) + " pulses)", "?", 2);
          R.rows[1].push_back(a); R.list.push_back(a);
          continue;
        }
        if (r.hasLead) R.rows[0].push_back(ann(r.lead0, r.lead1, "Start", "S", 1));
        for (auto& b : r.bits) R.rows[0].push_back(ann(b.s, b.e, std::to_string(b.b), std::to_string(b.b), 0));
        S t;
        if (r.repeat) t = "NEC repeat";
        else if (r.proto == "NEC" || r.proto == "Samsung") {
          const int* B = r.bytes; S ad = (B[0] ^ B[1]) == 0xFF || r.proto == "Samsung" ? hex(B[0]) : hex(B[0] | (B[1] << 8), 4);
          t = r.proto + " address " + ad + " command " + hex(B[2]) + ((B[2] ^ B[3]) == 0xFF ? "" : " (check byte wrong)");
        } else if (r.proto == "SIRC") {
          long cmdv = r.value & 0x7F, adv = r.value >> 7;
          t = "SIRC-" + std::to_string(r.n) + " address " + (r.n == 20 ? std::to_string(adv & 0x1F) + " extended " + std::to_string(adv >> 5) : std::to_string(adv)) + " command " + std::to_string(cmdv);
        } else t = "RC-5 address " + std::to_string(r.addr) + " command " + std::to_string(r.cmd) + " toggle " + std::to_string(r.toggle);
        Ann a = ann(r.s, r.e, t, r.proto, r.repeat ? 0 : 3);
        R.rows[1].push_back(a); R.list.push_back(a);
      }
      if (unknown) R.log.push_back(plural(unknown, "frame", "frames") + " not recognised. Try the other signal polarity or another protocol.");
      if (frames.empty()) R.log.push_back("No IR signal found.");
      return R;
    } });

  L.push_back({ "iec", "C64 serial bus (IEC)", "IEC", "The serial bus between a C64 and its floppy drives: ATN, CLK and DATA. Standard KERNAL protocol with file names, DOS commands and status (channel 15), LOAD addresses and missing devices; no fast loaders.",
    { { "atn", "ATN", false }, { "clk", "CLK", false }, { "data", "DATA", false } }, {}, { "Bytes", "Commands and data" },
    [](const Signal& sig, const M& ch, const M&) {
      Result R; R.rows.resize(2); double us = sig.rate() / 1e6;
      if (sig.rate() < 1e5) R.log.push_back("The sample rate is low for the serial bus; use 200 kS/s or more.");
      S A = get(ch, "atn"), Cl = get(ch, "clk"), D = get(ch, "data");
      const auto& eAtn = sig.edges(A); const auto& eClk = sig.edges(Cl); const auto& eData = sig.edges(D);
      auto ev = merge({ &eAtn, &eClk, &eData });
      S state = "wait"; int bits = 0, val = 0; long long bStart = 0, lastRise = 0; bool dataReady = false, eoi = false, atn = sig.at(A, 0) == 0;
      struct Run { long long s, e; std::vector<int> b; S label; }; bool haveRun = false; Run run{};
      struct Ctx { S prim; int dev = 0; S sec; int ch = 0; } ctx; int noDev = 0, noAck = 0;
      long long win = std::llround(1000 * us);
      auto nextEdge = [&](const std::vector<int32_t>& e, long long s) -> long long { size_t i = lowerBound(e, s + 1); return i < e.size() ? e[i] : sig.n(); };
      auto error = [&](long long s, const S& t, const S& sh) { Ann a = ann((double)s, (double)(s + win), t, sh, 2); R.rows[1].push_back(a); R.list.push_back(a); };
      auto runLabel = [&]() -> S {
        S dc = std::to_string(ctx.dev) + "," + std::to_string(ctx.ch);
        if (ctx.prim == "L" && ctx.sec == "O") return ctx.ch == 15 ? "Command" : "File name " + dc;
        if (ctx.prim == "L" && ctx.sec == "D") return ctx.ch == 15 ? "Command" : "Write " + dc;
        if (ctx.prim == "T" && ctx.sec == "D") return ctx.ch == 15 ? "Status" : "Read " + dc;
        return "Data";
      };
      auto memCmd = [](const std::vector<int>& b) -> S {
        if (b.size() < 5 || b[0] != 0x4D || b[1] != 0x2D) return "";
        char op = (char)b[2]; S adr = hex4(b[3] | b[4] << 8);
        if (op == 'W' && b.size() >= 6) return "M-W " + adr + ", " + std::to_string(b[5]) + " byte" + (b[5] == 1 ? "" : "s");
        if (op == 'R') return "M-R " + adr + (b.size() >= 6 ? ", " + std::to_string(b[5]) + " byte" + (b[5] == 1 ? "" : "s") : "");
        if (op == 'E') return "M-E " + adr;
        return "";
      };
      auto flush = [&]() {
        if (!haveRun) return;
        S t; for (int x : run.b) t += petscii(x);
        // the text is cut at 100 characters (counting multi-byte characters as one)
        size_t chars = 0, pos = 0; while (pos < t.size() && chars < 98) { unsigned char c = t[pos]; pos += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; chars++; }
        size_t total = 0; for (size_t q = 0; q < t.size();) { unsigned char c = t[q]; q += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; total++; }
        S cutT = total > 100 ? t.substr(0, pos) + " \xE2\x80\xA6" : t;
        S n = std::to_string(run.b.size()) + " byte" + (run.b.size() > 1 ? "s" : "");
        S mem = run.label == "Command" ? memCmd(run.b) : ""; S txt;
        bool isLoad = run.label.rfind("Read ", 0) == 0 && run.label.size() > 5 && run.label.substr(run.label.size() - 2) == ",0" && run.b.size() >= 2;
        if (!mem.empty()) txt = "Command " + mem;
        else if (isLoad) txt = "Load " + run.label.substr(5) + " to " + hex4(run.b[0] | run.b[1] << 8) + " (" + n + "): \xE2\x80\x9C" + cutT + "\xE2\x80\x9D";
        else txt = run.label + " \xE2\x80\x9C" + cutT + "\xE2\x80\x9D (" + n + ")";
        Ann a = ann((double)run.s, (double)run.e, txt, mem.empty() ? cutT : mem, 3); R.rows[1].push_back(a); R.list.push_back(a);
        haveRun = false;
      };
      auto checkAck = [&](long long s) {
        long long f = nextEdge(eClk, s);
        if (f >= sig.n() || sig.at(Cl, f) != 0) return;
        long long r = sig.at(D, f) == 1 ? f : nextEdge(eData, f);
        if (r >= sig.n() || r - f > win) return;
        long long a = nextEdge(eData, r);
        if (a - r > win && (a < sig.n() || sig.n() - r > win)) { error(r, "Byte not acknowledged (no listener)", "no ack"); noAck++; }
      };
      for (auto& e1 : ev) {
        long long s = e1.first; int w = e1.second;
        if (w == 0) {
          atn = sig.at(A, s) == 0;
          if (atn) {
            flush();
            if (sig.at(D, s) == 1) { long long d = nextEdge(eData, s); if (d - s > win && (d < sig.n() || sig.n() - s > win)) { error(s, "No device answered ATN (device not present)", "no device"); noDev++; } }
          }
          state = "wait"; bits = 0; continue;
        }
        bool clkHigh = sig.at(Cl, s) == 1, dataHigh = sig.at(D, s) == 1;
        if (w == 1) {
          if (state == "bits" && clkHigh) {
            if (bits && (s - lastRise) / us > 2000) { state = "wait"; bits = 0; }
            else {
              val |= (dataHigh ? 1 : 0) << bits; bits++; lastRise = s;
              if (bits == 8) {
                double end = s + 60 * us;
                if (atn) {
                  S c = iecCommand(val);
                  R.rows[0].push_back(ann((double)bStart, end, hex(val) + " " + c, c, 1));
                  Ann a = ann((double)bStart, end, c, c, 1); R.rows[1].push_back(a); R.list.push_back(a);
                  if (val == 0x3F || val == 0x5F) { ctx.prim.clear(); ctx.sec.clear(); }
                  else if (val >= 0x20 && val < 0x5F) { ctx.prim = val < 0x40 ? "L" : "T"; ctx.dev = val & 0x1F; ctx.sec.clear(); }
                  else if ((val & 0xF0) == 0x60 || (val & 0xF0) >= 0xE0) { ctx.sec = (val & 0xF0) == 0x60 ? "D" : (val & 0xF0) == 0xE0 ? "C" : "O"; ctx.ch = val & 0x0F; }
                } else {
                  R.rows[0].push_back(ann((double)bStart, end, hex(val) + " " + petscii(val) + (eoi ? " EOI" : ""), shortVal(val, "hex"), eoi ? 3 : 0));
                  if (!haveRun) { run = { bStart, (long long)end, {}, runLabel() }; haveRun = true; }
                  run.b.push_back(val); run.e = std::llround(end);
                  if (eoi) flush();
                }
                checkAck(s);
                state = "wait"; bits = 0;
              }
            }
          } else if (state == "wait" && clkHigh) { state = "rts"; dataReady = dataHigh; eoi = false; }
          else if (state == "rts" && !clkHigh) {
            if (dataHigh) { state = "bits"; bits = 0; val = 0; bStart = s; lastRise = s; }
            else state = "wait";
          }
        } else if (state == "rts" && clkHigh) {
          if (dataHigh) dataReady = true;
          else if (dataReady) eoi = true;
        }
      }
      flush();
      if (R.rows[0].empty()) R.log.push_back("No bytes found. Check that ATN, CLK and DATA are assigned correctly.");
      if (noDev) R.log.push_back(std::to_string(noDev) + " time" + (noDev > 1 ? "s" : "") + " no device answered ATN: is the device switched on and is the device number right?");
      if (noAck) R.log.push_back(std::to_string(noAck) + (noAck > 1 ? " bytes were" : " byte was") + " not acknowledged by a listener.");
      return R;
    } });
  return L;
}
const std::vector<Decoder>& decoders() { static std::vector<Decoder> L = make(); return L; }
const Decoder* decoderById(const S& id) { for (auto& d : decoders()) if (id == d.id) return &d; return nullptr; }
std::map<S, S> decoderDefaults(const Decoder& d) { std::map<S, S> o; for (auto& x : d.opts) o[x.id] = x.def; return o; }

}  // namespace sa
