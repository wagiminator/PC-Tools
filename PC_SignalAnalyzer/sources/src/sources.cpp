#include "sources.h"
#include "app.h"
#include "num.h"
#include <SDL3/SDL.h>
#include <regex>
#include <chrono>
#include <thread>
#include <cstring>
#include <algorithm>
#include <utility>

namespace sa {

static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static double nowS() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// ================================================================ recorder with trigger
Recorder::Recorder(long long nn, int b, bool words, size_t analog, const Trig& t, double p)
  : n(nn), wb(b), hasWords(words), na(analog), trig(t) {
  if (words) W.assign((size_t)n * wb, 0);
  A.assign(na, std::vector<float>((size_t)n));
  pre = trig.kind ? (long long)std::floor(n * p) : 0;
  fired = !trig.kind;
  if (trig.kind && pre) { if (words) rW.assign((size_t)pre, 0); rA.assign(na, std::vector<float>((size_t)pre)); }
}
bool Recorder::push(const uint32_t* words, const std::vector<const float*>& analog, size_t len) {
  size_t i = 0;
  if (!fired) {
    if (trig.kind == 'd') {
      int b = trig.bit; const S& ty = trig.type;
      for (; i < len; i++) {
        int v = (words[i] >> b) & 1; bool hit = false;
        if (ty == "high") hit = v == 1; else if (ty == "low") hit = v == 0;
        else if (prevD >= 0) hit = ty == "rise" ? prevD == 0 && v == 1 : ty == "fall" ? prevD == 1 && v == 0 : prevD != v;
        if (hit) break;
        prevD = v;
        if (pre) { size_t k = (size_t)(seen % pre); if (hasWords) rW[k] = words[i]; for (size_t a = 0; a < na; a++) rA[a][k] = analog[a][i]; }
        seen++;
      }
    } else {
      const float* ch = analog[trig.index]; float lev = trig.level;
      for (; i < len; i++) {
        float x = ch[i]; bool h2 = false;
        if (prevA == prevA) h2 = trig.type == "rise" ? prevA < lev && x >= lev : trig.type == "fall" ? prevA > lev && x <= lev : (prevA < lev) != (x < lev);
        if (h2) break;
        prevA = x;
        if (pre) { size_t k = (size_t)(seen % pre); if (hasWords) rW[k] = words[i]; for (size_t a = 0; a < na; a++) rA[a][k] = analog[a][i]; }
        seen++;
      }
    }
    if (i >= len) return false;
    fired = true;
    long long have = std::min(pre, seen), first = seen - have;
    for (long long j = 0; j < have; j++) {
      size_t src = (size_t)((first + j) % (pre ? pre : 1));
      if (hasWords) for (int k = 0; k < wb; k++) W[(size_t)j * wb + k] = (uint8_t)(rW[src] >> (8 * k));
      for (size_t a = 0; a < na; a++) A[a][(size_t)j] = rA[a][src];
    }
    count = have; at = have;
  }
  long long take = std::min((long long)(len - i), n - count);
  if (take > 0) {
    if (hasWords) for (long long j = 0; j < take; j++) { uint32_t w = words[i + j]; uint8_t* p = &W[(size_t)(count + j) * wb]; for (int k = 0; k < wb; k++) p[k] = (uint8_t)(w >> (8 * k)); }
    for (size_t a = 0; a < na; a++) memcpy(&A[a][(size_t)count], analog[a] + i, (size_t)take * sizeof(float));
    count += take;
  }
  return done();
}
std::shared_ptr<Capture> Recorder::capture(double rate, const std::vector<DigitalSpec>& digital, const std::vector<AnalogSpec>& analog, const S& source) {
  if (!count) return nullptr;
  if (hasWords) W.resize((size_t)count * wb);
  std::vector<AnalogSpec> av = analog;
  for (size_t a = 0; a < av.size() && a < A.size(); a++) { A[a].resize((size_t)count); av[a].data = std::move(A[a]); }
  return std::make_shared<Capture>(rate, (size_t)count, hasWords ? std::move(W) : std::vector<uint8_t>(), wb, hasWords ? digital : std::vector<DigitalSpec>(), av, at, source);
}

// ================================================================ Pico (sigrok-pico) and CH32X033
S Pico::readFor(int ms, size_t count) {
  double end = nowS() + ms / 1000.0; uint8_t b[4096];
  while (true) {
    if (count && rx.size() >= count) break;
    double left = end - nowS(); if (left <= 0) break;
    int k = port.read(b, sizeof b, std::max(1, (int)(left * 1000)));
    if (k < 0) break;
    rx.insert(rx.end(), b, b + k);
  }
  S s(rx.begin(), rx.end()); rx.clear();
  return s;
}
bool Pico::ack(const S& cmd, S& err) {
  flush(); write(cmd);
  S r = readFor(1000, 1);
  if (r.empty() || r[0] != '*') { size_t a = cmd.find_first_not_of(" \n"), b = cmd.find_last_not_of(" \n"); err = S("The ") + (ch32 ? "board" : "Pico") + " did not accept \xE2\x80\x9C" + cmd.substr(a, b - a + 1) + "\xE2\x80\x9D."; return false; }
  return true;
}
bool Pico::connect(const S& path, int vid, int pid, Status status, S& text, S& err) {
  if (!port.open(path, 115200, err)) return false;
  ch32 = vid == 0x16C0 && pid == 0x27DD;
  S who = ch32 ? "CH32X033 board" : "Pico";
  status("Asking the " + who + " who it is \xE2\x80\xA6");
  haveInfo = false;
  static std::regex re(R"(SRPICO,A(\d\d)(\d)D(\d\d),(\d\d))");
  for (int tries = 0; tries < 2 && !haveInfo; tries++) {
    write("*"); sleepMs(120); flush();
    write("i\n");
    S r = readFor(400, 17); std::smatch m;
    if (std::regex_search(r, m, re)) { info = { atoi(S(m[1]).c_str()), atoi(S(m[2]).c_str()), atoi(S(m[3]).c_str()), m[4] }; haveInfo = true; }
  }
  if (!haveInfo) { port.close(); err = ch32 ? "This serial port does not answer like a CH32X033 board with the logic analyzer firmware." : "This serial port does not answer like a Pico with the sigrok-pico firmware."; return false; }
  names.clear();
  if (ch32) {
    flush(); write("n\n");
    S nr = readFor(250); size_t a = nr.find_first_not_of(" \r\n\t"), b = nr.find_last_not_of(" \r\n\t"); nr = a == S::npos ? "" : nr.substr(a, b - a + 1);
    static std::regex ok(R"(^[A-Za-z0-9_+\-]+(,[A-Za-z0-9_+\-]+)*$)");
    if (std::regex_match(nr, ok)) { std::vector<S> nl; size_t q = 0; while (true) { size_t k = nr.find(',', q); nl.push_back(nr.substr(q, k == S::npos ? S::npos : k - q)); if (k == S::npos) break; q = k + 1; } if ((int)nl.size() == info.digital) names = nl; }
    if (!names.empty()) { S j; for (size_t i = 0; i < names.size(); i++) j += (i ? ", " : "") + names[i]; text = "CH32X033 board: " + std::to_string(info.digital) + " channels (" + j + ")"; }
    else text = "CH32X033 logic analyzer: " + std::to_string(info.digital) + " channels (PA0\xE2\x80\x93PA" + std::to_string(info.digital - 1) + ")";
    return true;
  }
  text = "Pico with sigrok-pico firmware: " + std::to_string(info.digital) + " digital, " + std::to_string(info.analog) + " analog channels";
  return true;
}
std::vector<double> Pico::rates(int, const std::vector<int>& analog) const {
  if (ch32) return { 5e3, 10e3, 20e3, 50e3, 100e3, 200e3, 250e3, 500e3, 1e6, 2e6, 3e6, 4e6 };
  std::vector<double> list = { 5e3, 10e3, 20e3, 50e3, 100e3, 200e3, 250e3, 500e3, 1e6, 2e6, 4e6, 5e6, 10e6, 20e6, 25e6, 40e6, 50e6, 100e6, 120e6 };
  size_t a = analog.size();
  if (a) { const double lim[] = { 0, 500e3, 250e3, 160e3 }; std::vector<double> o; for (double r : list) if (r <= lim[std::min<size_t>(a, 3)] && std::fmod(24e6, r) == 0) o.push_back(r); return o; }
  return list;
}
void Pico::channels(std::vector<DigitalSpec>& d, std::vector<AnalogSpec>& a) const {
  Info i = haveInfo ? info : Info();
  for (int k = 0; k < i.digital; k++) d.push_back({ "D" + std::to_string(k), !names.empty() ? names[k] : ch32 ? "PA" + std::to_string(k) : "GP" + std::to_string(k + 2), k });
  for (int k = 0; k < i.analog; k++) { AnalogSpec s; s.id = "A" + std::to_string(k); s.name = "ADC" + std::to_string(k); s.unit = "V"; a.push_back(s); }
}
CapResult Pico::capture(const CapCfg& cfg, Status status, std::atomic<bool>& stop) {
  CapResult R; S err;
  int nd = std::min(cfg.digital, info.digital), asz = info.asize;
  std::vector<int> aEn; for (int k : cfg.analog) if (k < info.analog) aEn.push_back(k);
  write("*"); sleepMs(60); flush();
  for (int a = 0; a < info.analog; a++) if (!ack("A" + S(std::find(aEn.begin(), aEn.end(), a) != aEn.end() ? "1" : "0") + std::to_string(a) + "\n", R.err)) return R;
  for (int d = 0; d < info.digital; d++) if (!ack("D" + S(d < nd ? "1" : "0") + std::to_string(d) + "\n", R.err)) return R;
  if (!ack("L" + std::to_string(cfg.n) + "\n", R.err)) return R;
  std::vector<double> scale(info.analog), off(info.analog);
  static std::regex sr(R"((-?\d+)x(-?\d+))");
  for (int a = 0; a < info.analog; a++) {
    flush(); write("a" + std::to_string(a) + "\n");
    S r = readFor(150); std::smatch m;
    if (std::regex_search(r, m, sr)) { scale[a] = atof(S(m[1]).c_str()) / 1e6; off[a] = atof(S(m[2]).c_str()) / 1e6; } else { scale[a] = 0.0257; off[a] = 0; }
  }
  flush(); write("R" + std::to_string((long long)cfg.rate) + "\n");
  S rr = readFor(300, 1);
  if (rr.empty() || rr[0] != '*') { S t = rr; while (!t.empty() && isspace((unsigned char)t.back())) t.pop_back(); R.err = S("The ") + (ch32 ? "board" : "Pico") + " refused the sample rate" + (t.empty() ? "." : ": " + t); return R; }
  sleepMs(30); flush();
  int wb = nd <= 8 ? 1 : nd <= 16 ? 2 : 4;
  Recorder rec(cfg.n, wb, nd > 0, aEn.size(), cfg.trig, cfg.pre);
  std::vector<int> aList = aEn; std::sort(aList.begin(), aList.end());
  bool d4 = aList.empty() && nd <= 4; uint32_t dmask = nd ? (nd >= 32 ? 0xFFFFFFFFu : (1u << nd) - 1) : 0;
  std::vector<int> groups; for (int g = 0; g < info.digital; g += 7) if ((dmask >> g) & 0x7F) groups.push_back(g);
  size_t slice = aList.size() * asz + groups.size();
  uint32_t last = 0; std::vector<float> lastA(aList.size(), 0); std::vector<uint8_t> rest;
  bool ended = false, aborted = false, stopSent = false, finished = false; S endText; long long bytes = 0;
  const size_t cap = 65536; std::vector<uint32_t> oW(cap); std::vector<std::vector<float>> oA(aList.size(), std::vector<float>(cap)); size_t cnt = 0;
  auto flushOut = [&]() {
    if (!cnt) return;
    if (!rec.done()) { std::vector<const float*> ap; for (auto& v : oA) ap.push_back(v.data()); rec.push(oW.data(), ap, cnt); }
    cnt = 0;
  };
  auto emit = [&](uint32_t w, long long times) {
    while (times > 0) {
      if (cnt == cap) flushOut();
      size_t k = (size_t)std::min<long long>(times, (long long)(cap - cnt));
      std::fill(oW.begin() + cnt, oW.begin() + cnt + k, w);
      for (size_t q = 0; q < oA.size(); q++) std::fill(oA[q].begin() + cnt, oA[q].begin() + cnt + k, lastA[q]);
      cnt += k; times -= (long long)k;
    }
  };
  auto stopDevice = [&]() { if (!stopSent && cfg.trig.kind) { stopSent = true; write("+"); } };
  write(cfg.trig.kind ? "C\n" : "F\n");
  status(cfg.trig.kind ? "Waiting for the trigger \xE2\x80\xA6" : "Capturing \xE2\x80\xA6");
  uint8_t buf[16384]; double lastUi = 0;
  while (!finished) {
    if (stop) { stopDevice(); if (!cfg.trig.kind) { write("*"); break; } }
    int k = port.read(buf, sizeof buf, 100);
    if (k < 0) { R.err = S("The ") + (ch32 ? "board" : "Pico") + " was unplugged."; port.close(); return R; }
    if (k == 0) continue;
    if (ended) { endText.append((const char*)buf, k); if (endText.find('+') != S::npos) finished = true; continue; }
    std::vector<uint8_t> b; b.reserve(rest.size() + k); b.insert(b.end(), rest.begin(), rest.end()); b.insert(b.end(), buf, buf + k);
    size_t i = 0, L = b.size();
    while (i < L) {
      uint8_t c = b[i];
      if (d4) {
        if (c >= 48 && c <= 127) { emit(last, (c - 47) * 8); i++; bytes++; continue; }
        if (c >= 0x80) { emit(last, (c & 0x70) >> 4); last = c & 0xF; emit(last, 1); i++; bytes++; continue; }
      } else {
        if (c >= 0x30 && c < 0x80) { emit(last, c <= 79 ? c - 47 : (c - 78) * 32); i++; bytes++; continue; }
        if (c >= 0x80) {
          if (i + slice > L) break;
          uint32_t w = 0; size_t p = i;
          for (int g : groups) w |= (uint32_t)(b[p++] & 0x7F) << g;
          for (size_t ai = 0; ai < aList.size(); ai++) { int v = 0; for (int z = 0; z < asz; z++) v += (b[p++] - 0x80) << (7 * z); lastA[ai] = (float)(v * scale[aList[ai]] + off[aList[ai]]); }
          last = w & dmask;
          emit(last, 1);
          bytes += slice; i = p;
          continue;
        }
      }
      ended = true;
      if (c != 36) aborted = true;
      endText.assign((const char*)b.data() + i, L - i);
      break;
    }
    rest.clear();
    if (!ended && i < L) rest.assign(b.begin() + i, b.end());
    flushOut();
    if (rec.done()) stopDevice();
    if (nowS() - lastUi > 0.15) { lastUi = nowS(); status(rec.fired ? "Receiving: " + std::to_string((int)std::lround(100.0 * rec.count / rec.n)) + " %" : "Waiting for the trigger \xE2\x80\xA6"); }
    if (ended && endText.find('+') != S::npos) finished = true;
    if (aborted) finished = true;
  }
  flushOut();
  static std::regex endRe(R"(\$(\d+)\+)"); std::smatch m2;
  if (aborted) R.warn = S("The ") + (ch32 ? "board" : "Pico") + " stopped early: it could not " + (ch32 ? "take or send the samples" : "send the data") +
                       " fast enough. Use a lower sample rate, fewer channels or no trigger" + (ch32 ? " (without trigger, up to 16384 samples are taken into its memory at full speed)." : ".");
  else if (std::regex_search(endText, m2, endRe) && atoll(S(m2[1]).c_str()) != bytes) R.warn = "Some data got lost on the way (" + S(m2[1]) + " bytes sent, " + std::to_string(bytes) + " received).";
  std::vector<DigitalSpec> d; std::vector<AnalogSpec> a; channels(d, a);
  d.resize(std::min<size_t>(d.size(), nd));
  std::vector<AnalogSpec> av; for (int k : aList) av.push_back(a[k]);
  R.capture = rec.capture(cfg.rate, d, av, ch32 ? (!names.empty() ? "CH32X033 board" : "CH32X033 logic analyzer") : "Raspberry Pi Pico");
  R.noTrigger = !rec.fired;
  return R;
}

// ================================================================ FX2 logic analyzers (fx2lafw)
const std::vector<FX2::Prof> FX2::IDS = {
  { 0x0925, 0x3881, "fx2lafw-saleae-logic.fw", "Saleae Logic compatible (8 channels)", false },
  { 0x04B4, 0x8613, "fx2lafw-cypress-fx2.fw", "Cypress FX2 board (16 channels)", true },
  { 0x1D50, 0x608C, "fx2lafw-sigrok-fx2-8ch.fw", "sigrok FX2 (8 channels)", false },
  { 0x1D50, 0x608D, "fx2lafw-sigrok-fx2-16ch.fw", "sigrok FX2 (16 channels)", true } };
static const FX2::Prof* fx2Prof(int vid, int pid) { for (auto& p : FX2::IDS) if (p.vid == vid && p.pid == pid) return &p; return nullptr; }
bool FX2::connect(const S& fwDir, Status status, S& text, S& err) {
  if (!usb::init(err)) return false;
  std::vector<std::pair<int, int>> ids; for (auto& p : IDS) ids.push_back({ p.vid, p.pid });
  auto list = usb::find(ids, true);
  const usb::Device* pick = nullptr;
  for (auto& d : list) if (d.product == "fx2lafw") { pick = &d; break; }
  if (!pick && !list.empty()) pick = &list[0];
  if (!pick) { usb::freeList(list); err = "No FX2 logic analyzer found. Plug in the analyzer (USB IDs 0925:3881, 04b4:8613, 1d50:608c, 1d50:608d)."; return false; }
  prof = fx2Prof(pick->vid, pick->pid);
  bool hasFw = pick->manufacturer == "sigrok" && pick->product == "fx2lafw";
  if (!h.open(*pick, err)) { usb::freeList(list); return false; }
  usb::freeList(list);
  if (!hasFw) {
    status("Loading the fx2lafw firmware into the analyzer \xE2\x80\xA6");
    std::vector<uint8_t> fw;
    if (!app::readFile(fwDir + prof->fw, fw)) { h.close(); err = S("The firmware file ") + prof->fw + " is missing."; return false; }
    S e2; h.claim(0, e2);
    std::vector<usb::Segment> segs; for (size_t off = 0; off < fw.size(); off += 4096) segs.push_back({ (int)off, std::vector<uint8_t>(fw.begin() + off, fw.begin() + std::min(fw.size(), off + 4096)) });
    bool ok = usb::fx2Load(h, segs, err);
    h.close();
    if (!ok) return false;
    status("Firmware loaded. Waiting for the analyzer to come back \xE2\x80\xA6");
    bool found = false;
    for (int t = 0; t < 40 && !found; t++) {
      sleepMs(150);
      auto l2 = usb::find(ids, true);
      for (auto& d : l2) if (d.product == "fx2lafw") { prof = fx2Prof(d.vid, d.pid) ? fx2Prof(d.vid, d.pid) : prof; if (h.open(d, err)) found = true; break; }
      usb::freeList(l2);
    }
    if (!found) { if (err.empty()) err = "The analyzer did not come back after loading the firmware. Plug it in again."; return false; }
  }
  if (!h.claim(0, err)) { h.close(); err = "Cannot use the analyzer: " + err + " Close other programs like PulseView."; return false; }
  uint8_t v[2] = { 0, 0 };
  if (h.vendorIn(0xB0, 0, 0, v, 2) != 2) { err = usb::errorText(h.lastError); h.close(); return false; }
  if (v[0] != 1) { err = "Unexpected firmware version " + std::to_string(v[0]) + "." + std::to_string(v[1]) + "."; h.close(); return false; }
  text = S(prof->name) + ", fx2lafw " + std::to_string(v[0]) + "." + std::to_string(v[1]);
  return true;
}
std::vector<double> FX2::rates(int digital, const std::vector<int>&) const {
  std::vector<double> list = { 20e3, 25e3, 50e3, 100e3, 200e3, 250e3, 500e3, 1e6, 2e6, 3e6, 4e6, 6e6, 8e6, 12e6, 16e6, 24e6 };
  if (digital > 8) { std::vector<double> o; for (double r : list) if (r <= 12e6) o.push_back(r); return o; }
  return list;
}
void FX2::channels(std::vector<DigitalSpec>& d, std::vector<AnalogSpec>&) const {
  int n = prof && prof->wide ? 16 : 8;
  for (int k = 0; k < n; k++) d.push_back({ "D" + std::to_string(k), "CH" + std::to_string(k + 1), k });
}
CapResult FX2::capture(const CapCfg& cfg, Status status, std::atomic<bool>& stop) {
  CapResult R; double rate = cfg.rate; bool wide = cfg.digital > 8 && prof && prof->wide;
  int flags = 0; long delay = 0;
  if (std::fmod(48e6, rate) == 0) { flags = 1 << 6; delay = (long)(48e6 / rate) - 1; if (delay > 1536) delay = 0; }
  if (delay == 0 && std::fmod(30e6, rate) == 0) { flags = 0; delay = (long)(30e6 / rate) - 1; }
  if (delay < 0 || delay > 1536) { R.err = "The analyzer cannot sample at this rate."; return R; }
  if (wide) flags |= 1 << 5;
  double bpms = rate / 1000 * (wide ? 2 : 1); int size = std::max(512, (int)std::ceil(10 * bpms / 512) * 512);
  int num = std::max(2, std::min(32, (int)std::floor(500 * bpms / size)));
  Recorder rec(cfg.n, wide ? 2 : 1, true, 0, cfg.trig, cfg.pre);
  double t0 = nowS(), lastUi = 0; long long got = 0; std::vector<uint32_t> words; int empty = 0; uint8_t odd = 0; bool haveOdd = false;
  S err2;
  int r = h.stream(2, size, num, [&](const uint8_t* d, int n) -> bool {
    if (stop) return false;
    got += n;
    words.clear();
    if (wide) {
      int i = 0;
      if (haveOdd && n) { words.push_back(odd | d[0] << 8); i = 1; haveOdd = false; }
      for (; i + 1 < n; i += 2) words.push_back(d[i] | d[i + 1] << 8);
      if (i < n) { odd = d[i]; haveOdd = true; }
    } else { words.resize(n); for (int i = 0; i < n; i++) words[i] = d[i]; }
    bool done = rec.push(words.data(), {}, words.size());
    if (nowS() - lastUi > 0.15) { lastUi = nowS(); status(rec.fired ? "Capturing: " + std::to_string((int)std::lround(100.0 * rec.count / rec.n)) + " %" : "Waiting for the trigger \xE2\x80\xA6"); }
    return !done;
  }, [&]() {
    uint8_t c[3] = { (uint8_t)flags, (uint8_t)((delay >> 8) & 0xFF), (uint8_t)(delay & 0xFF) };
    if (!h.vendorOut(0xB1, 0, 0, c, 3)) err2 = usb::errorText(h.lastError);
    status(cfg.trig.kind ? "Waiting for the trigger \xE2\x80\xA6" : "Capturing \xE2\x80\xA6");
  });
  (void)empty;
  if (!err2.empty()) { R.err = err2; return R; }
  if (r) { R.err = usb::errorText(r); if (r == -4) h.close(); return R; }
  double secs = nowS() - t0;
  if (rec.fired && got / secs < 0.8 * bpms * 1000 && secs > 0.3) R.warn = "The computer received the data slower than it was sampled; parts of the capture may be missing. Try a lower sample rate.";
  std::vector<DigitalSpec> d; std::vector<AnalogSpec> a; channels(d, a); d.resize(std::min<size_t>(d.size(), wide ? 16 : 8));
  R.capture = rec.capture(rate, d, {}, "FX2 logic analyzer");
  R.noTrigger = !rec.fired;
  return R;
}

// ================================================================ sound card (SDL3 audio recording)
std::vector<std::pair<unsigned, S>> Sound::devices() {
  std::vector<std::pair<unsigned, S>> out;
  if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) return out;
  int n = 0; SDL_AudioDeviceID* ids = SDL_GetAudioRecordingDevices(&n);
  for (int i = 0; ids && i < n; i++) { const char* nm = SDL_GetAudioDeviceName(ids[i]); out.push_back({ ids[i], nm ? nm : "Input" }); }
  SDL_free(ids);
  return out;
}
bool Sound::connect(unsigned deviceId, int wantRate, S& text, S& err) {
  if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) { err = S("Audio is not available: ") + SDL_GetError(); return false; }
  SDL_AudioDeviceID id = deviceId ? deviceId : SDL_AUDIO_DEVICE_DEFAULT_RECORDING;
  SDL_AudioSpec nat; int frames = 0;
  stereo = true;
  if (SDL_GetAudioDeviceFormat(id, &nat, &frames)) stereo = nat.channels >= 2;
  SDL_AudioSpec spec; spec.format = SDL_AUDIO_F32; spec.channels = 2; spec.freq = wantRate;
  stream = SDL_OpenAudioDeviceStream(id, &spec, nullptr, nullptr);
  if (!stream) { err = S("The audio input cannot be opened: ") + SDL_GetError(); return false; }
  dev = SDL_GetAudioStreamDevice(stream); rate = wantRate;
  SDL_PauseAudioStreamDevice(stream);
  const char* nm = SDL_GetAudioDeviceName(dev);
  text = S(nm ? nm : "Audio input") + ", " + num::str(rate / 1000) + " kHz, " + (stereo ? "stereo" : "mono");
  return true;
}
void Sound::channels(std::vector<DigitalSpec>&, std::vector<AnalogSpec>& a) const {
  if (!stereo) { AnalogSpec s; s.id = "L"; s.name = "Input"; s.hasFixed = true; s.fixedMin = -1; s.fixedMax = 1; a.push_back(s); return; }
  AnalogSpec l; l.id = "L"; l.name = "Left"; l.hasFixed = true; l.fixedMin = -1; l.fixedMax = 1;
  AnalogSpec r = l; r.id = "R"; r.name = "Right";
  a.push_back(l); a.push_back(r);
}
CapResult Sound::capture(const CapCfg& cfg, Status status, std::atomic<bool>& stop) {
  CapResult R;
  std::vector<DigitalSpec> d; std::vector<AnalogSpec> an; channels(d, an); size_t na = an.size();
  Recorder rec(cfg.n, 1, false, na, cfg.trig, cfg.pre);
  SDL_ClearAudioStream(stream);
  SDL_ResumeAudioStreamDevice(stream);
  status(cfg.trig.kind ? "Waiting for the trigger \xE2\x80\xA6" : "Recording \xE2\x80\xA6");
  std::vector<float> buf(2 * 4096), L(4096), Rr(4096); double lastUi = 0;
  while (!rec.done() && !stop) {
    int got = SDL_GetAudioStreamData(stream, buf.data(), (int)(buf.size() * sizeof(float)));
    if (got < 0) { R.err = S("The audio input stopped: ") + SDL_GetError(); break; }
    int frames = got / (int)(2 * sizeof(float));
    if (!frames) { sleepMs(10); continue; }
    for (int i = 0; i < frames; i++) { L[i] = buf[2 * i]; Rr[i] = buf[2 * i + 1]; }
    std::vector<const float*> ap = { L.data() }; if (na > 1) ap.push_back(Rr.data());
    rec.push(nullptr, ap, frames);
    if (nowS() - lastUi > 0.15) { lastUi = nowS(); status(rec.fired ? "Recording: " + std::to_string((int)std::lround(100.0 * rec.count / rec.n)) + " %" : "Waiting for the trigger \xE2\x80\xA6"); }
  }
  SDL_PauseAudioStreamDevice(stream);
  R.capture = rec.capture(rate, {}, an, "Sound card");
  R.noTrigger = !rec.fired;
  return R;
}
void Sound::disconnect() { if (stream) SDL_DestroyAudioStream(stream); stream = nullptr; dev = 0; }

}  // namespace sa
