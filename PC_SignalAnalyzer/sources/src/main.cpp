// Signal Analyzer: a logic analyzer for a Raspberry Pi Pico, a CH32X033 board, the FX2 analyzers or the sound card
#include "app.h"
#include "ui.h"
#include "num.h"
#include "sa.h"
#include "view.h"
#include "sources.h"
#include "imgui_stdlib.h"
#include <thread>
#include <mutex>
#include <set>
#include <ctime>
#include <algorithm>
#include <utility>

using namespace sa;

namespace {

const int HUES[8] = { 205, 28, 145, 285, 345, 95, 245, 175 };
const double SAMPLES[] = { 1e3, 2e3, 5e3, 1e4, 2e4, 5e4, 1e5, 2e5, 5e5, 1e6, 2e6, 5e6, 1e7, 2e7, 5e7, 1e8 };
const double SOUND_RATES[] = { 44100, 48000, 96000, 192000 };
const char* SRC_IDS[3] = { "pico", "fx2", "sound" };
const char* NOTES[3] = {
  "Raspberry Pi Pico with the sigrok-pico firmware, or the CH32X033 board with its logic analyzer firmware, over USB serial.",
  "The small \xE2\x80\x9C" "24 MHz 8 channel\xE2\x80\x9D analyzers and FX2 boards. The firmware is loaded automatically.",
  "Two analog channels from the microphone or line input." };

struct DecInst { int uid; S type; std::map<S, S> ch, opts; int hue; std::set<int> hide; Result result; bool has = false; };
struct Item { const Ann* a; S n; int hue; };

S lower(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
S esc(const S& s) { S o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }
std::vector<S> split(const S& s, char sep) { std::vector<S> o; if (s.empty()) return o; size_t p = 0; while (true) { size_t k = s.find(sep, p); o.push_back(s.substr(p, k == S::npos ? S::npos : k - p)); if (k == S::npos) break; p = k + 1; } return o; }

struct Analyzer : app::Tool {
  std::shared_ptr<Capture> cap; S ctx;
  std::vector<DecInst> decs; int uid = 1;
  std::vector<Item> items;
  View view;
  // hardware
  Pico pico; FX2 fx2; Sound sound;
  int src = 0; bool on[3] = { false, false, false }; S info[3];
  std::vector<serial::PortInfo> ports; int portIdx = -1; double portsT = -10;
  std::vector<std::pair<unsigned, S>> audioDevs;
  bool running = false, connecting = false; std::atomic<bool> stopFlag{ false };
  S statusText; int statusKind = 0; S capWarn;
  // view state
  S filter; bool scrollToRow = false;
  int popRow = -1; S popName; char popLvl[32] = "", popHy[32] = "";
  bool dragCursor = false; int dragCurIdx = 0; bool dragPan = false; float dragX = 0; double dragStart = 0; bool dragMoved = false;
  S shotDemo, shotPng; bool shotPop = false;

  Source* source() { return src == 0 ? (Source*)&pico : src == 1 ? (Source*)&fx2 : (Source*)&sound; }
  S key(const S& k) const { return S("sa.") + SRC_IDS[src] + "." + k; }
  S opt(const S& k, const S& d) const { return app::store::get(key(k), d); }
  void setOpt(const S& k, const S& v) { app::store::set(key(k), v); }
  void say(const S& t, int kind = 0) { statusText = t; statusKind = kind; }

  // ================================================================ settings
  void init() override {
    S s = app::store::get("sa.src", "pico"); for (int i = 0; i < 3; i++) if (s == SRC_IDS[i]) src = i;
    view.light = app::store::get("sa.bg", "dark") == "light";
    refreshPorts();
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--demo") { shotDemo = v; loadDemo(v); return true; }
    if (a == "--open") { openFile(v); return true; }
    if (a == "--src") { for (int i = 0; i < 3; i++) if (v == SRC_IDS[i]) src = i; return true; }
    if (a == "--bg") { view.light = v == "light"; return true; }
    if (a == "--zoom") { double x, y; if (sscanf(v.c_str(), "%lf,%lf", &x, &y) == 2 && cap) { zoomPending[0] = x; zoomPending[1] = y; } return true; }
    if (a == "--cursors") { double x, y; if (sscanf(v.c_str(), "%lf,%lf", &x, &y) == 2 && cap) { view.cur[0] = x * cap->rate; view.cur[1] = y * cap->rate; } return true; }
    if (a == "--png") { shotPng = v; return true; }
    if (a == "--save") { savePending = v; return true; }
    if (a == "--popup") { shotPop = true; return true; }
    return false;
  }
  double zoomPending[2] = { -1, -1 }; S savePending;
  void shutdown() override { stopFlag = true; pico.disconnect(); fx2.disconnect(); sound.disconnect(); }

  // ================================================================ captures and decoders
  std::map<S, S> nameOf(const S& id) {
    auto f = split(opt("name." + id, ""), '\t'); std::map<S, S> m;
    if (f.size() >= 3) { m["name"] = f[0]; m["color"] = f[1]; m["hidden"] = f[2]; }
    return m;
  }
  void rememberChannel(const Channel& c) {
    if (ctx != "hw") return;
    char col[16]; snprintf(col, sizeof col, "%06x", c.color);
    setOpt("name." + c.id, c.name + "\t" + col + "\t" + (c.visible ? "0" : "1"));
  }
  void rememberThresholds() {
    if (ctx != "hw" || !cap) return;
    S o; for (auto& c : cap->channels) if (!c.from.empty()) o += (o.empty() ? "" : ";") + c.from + ":" + num::str(c.level) + ":" + num::str(c.hyst);
    setOpt("thr", o);
  }
  void saveDecoders() {
    if (ctx != "hw") return;
    S o;
    for (auto& d : decs) {
      S chs, ops;
      for (auto& kv : d.ch) chs += (chs.empty() ? "" : ",") + kv.first + "=" + kv.second;
      for (auto& kv : d.opts) ops += (ops.empty() ? "" : ",") + kv.first + "=" + kv.second;
      o += (o.empty() ? "" : ";") + d.type + "|" + chs + "|" + ops;
    }
    app::store::set("sa.decoders", o);
  }
  std::vector<DemoDec> storedDecoders() {
    std::vector<DemoDec> out;
    for (auto& d : split(app::store::get("sa.decoders", ""), ';')) {
      auto f = split(d, '|'); if (f.empty() || !decoderById(f[0])) continue;
      DemoDec x; x.type = f[0];
      if (f.size() > 1) for (auto& kv : split(f[1], ',')) { size_t e = kv.find('='); if (e != S::npos) x.ch[kv.substr(0, e)] = kv.substr(e + 1); }
      if (f.size() > 2) for (auto& kv : split(f[2], ',')) { size_t e = kv.find('='); if (e != S::npos) x.opts[kv.substr(0, e)] = kv.substr(e + 1); }
      out.push_back(x);
    }
    return out;
  }
  static S chanSig(const Capture* c) { S s; if (c) for (auto& x : c->channels) s += S(1, x.kind) + x.id + x.name + "|"; return s; }
  void setCapture(std::shared_ptr<Capture> c, const S& context, const std::vector<DemoDec>* demoDecs = nullptr) {
    bool keep = cap && context == "hw" && ctx == "hw"; S oldSig = chanSig(cap.get()), oldCtx = ctx;
    cap = c; ctx = context;
    if (ctx == "hw") {
      for (auto& ch : cap->channels) { auto n = nameOf(ch.id); if (!n.empty()) { if (!n["name"].empty()) ch.name = n["name"]; if (!n["color"].empty()) ch.color = (unsigned)strtoul(n["color"].c_str(), nullptr, 16); ch.visible = n["hidden"] != "1"; } }
      for (auto& t : split(opt("thr", ""), ';')) {
        auto f = split(t, ':'); if (f.size() < 3 || !cap->channel(f[0])) continue;
        Channel* ch = cap->addThreshold(f[0], (float)atof(f[1].c_str()), (float)atof(f[2].c_str()));
        if (ch) { auto n = nameOf(ch->id); if (!n["name"].empty()) ch->name = n["name"]; }
      }
      app::store::setFlag("sa.hw", true);
      if (oldCtx != "hw") setDecoders(storedDecoders());
    } else if (demoDecs) setDecoders(*demoDecs);
    else if (oldCtx == "demo") setDecoders({});
    (void)oldSig;
    view.hover = -1; view.hoverRow = -1; popRow = -1;
    view.setCapture(cap.get(), keep);
    decodeAll();
  }
  void setDecoders(const std::vector<DemoDec>& list) {
    decs.clear();
    for (size_t i = 0; i < list.size(); i++) {
      const Decoder* def = decoderById(list[i].type); if (!def) continue;
      DecInst d; d.uid = uid++; d.type = list[i].type; d.ch = list[i].ch; d.opts = decoderDefaults(*def);
      for (auto& kv : list[i].opts) d.opts[kv.first] = kv.second;
      d.hue = HUES[i % 8];
      decs.push_back(d);
    }
  }
  void decode(DecInst& d) {
    const Decoder* def = decoderById(d.type);
    if (!cap) { d.has = false; return; }
    Signal sig{ cap.get() }; std::map<S, S> ch; std::vector<S> missing;
    for (auto& c : def->ch) { auto it = d.ch.find(c.id); if (it != d.ch.end() && !it->second.empty() && sig.has(it->second)) ch[c.id] = it->second; else if (!c.opt) missing.push_back(c.name); }
    d.has = true;
    if (!missing.empty()) {
      d.result = Result(); d.result.rows.resize(def->rows.size());
      S m; for (size_t i = 0; i < missing.size(); i++) m += (i ? " and " : "") + missing[i];
      d.result.log.push_back("Choose the channel for " + m + ".");
      return;
    }
    d.result = def->run(sig, ch, d.opts);
  }
  void decodeAll() { for (auto& d : decs) decode(d); refresh(); }
  void refresh() { buildRows(); buildItems(); }
  void buildRows() {
    view.rows.clear();
    if (!cap) return;
    float k = ui::s(1);
    for (auto& ch : cap->channels) if (ch.visible) { Row r; r.kind = ch.kind; r.ch = &ch; r.name = ch.name; r.color = ch.color; r.h = (ch.kind == 'a' ? 100 : 30) * k; view.rows.push_back(r); }
    for (size_t di = 0; di < decs.size(); di++) {
      auto& d = decs[di]; if (!d.has) continue;
      const Decoder* def = decoderById(d.type);
      std::vector<int> shown;
      for (size_t i = 0; i < d.result.rows.size(); i++) if (!d.result.rows[i].empty() && !d.hide.count((int)i)) shown.push_back((int)i);
      if (shown.empty() && !d.hide.count(0)) shown.push_back(0);
      for (int i : shown) { Row r; r.kind = 'x'; r.dec = (int)di; r.ri = i; r.list = &d.result.rows[i]; r.name = S(def->shortName) + " " + def->rows[i]; r.hue = d.hue; r.color = hsl(d.hue, 60, 58); r.h = 24 * k; view.rows.push_back(r); }
    }
  }
  void buildItems() {
    items.clear();
    for (auto& d : decs) {
      if (!d.has) continue;
      S n = decoderById(d.type)->name; size_t p = n.find(" ("); if (p != S::npos) n = n.substr(0, p);
      for (auto& a : d.result.list) items.push_back({ &a, n, d.hue });
    }
    std::stable_sort(items.begin(), items.end(), [](const Item& x, const Item& y) { return x.a->s < y.a->s; });
  }
  void addDecoder(const Decoder& def) {
    std::vector<Channel*> dig; if (cap) for (auto& c : cap->channels) if (c.kind == 'd') dig.push_back(&c);
    std::set<S> used; std::map<S, S> ch;
    auto letters = [](S s) { S o; for (char c : s) if (isalpha((unsigned char)c)) o += (char)toupper((unsigned char)c); return o; };
    for (auto& c : def.ch) for (auto* x : dig) if (!used.count(x->id) && letters(x->name).find(letters(c.name)) != S::npos) { ch[c.id] = x->id; used.insert(x->id); break; }
    for (auto& c : def.ch) if (!ch.count(c.id) && !c.opt) for (auto* x : dig) if (!used.count(x->id)) { ch[c.id] = x->id; used.insert(x->id); break; }
    std::set<int> usedH; for (auto& d : decs) usedH.insert(d.hue);
    int hue = HUES[decs.size() % 8]; for (int h : HUES) if (!usedH.count(h)) { hue = h; break; }
    DecInst d; d.uid = uid++; d.type = def.id; d.ch = ch; d.opts = decoderDefaults(def); d.hue = hue;
    decs.push_back(d); decode(decs.back()); refresh(); saveDecoders();
  }
  void loadDemo(const S& id) {
    std::vector<DemoDec> dd; auto c = makeDemo(id, dd);
    if (c) { capWarn.clear(); setCapture(c, "demo", &dd); }
  }
  void openFile(const S& path) {
    S err; auto c = readFile(path, err);
    if (!c) { say("Cannot read " + app::baseName(path) + ": " + err + ".", 2); return; }
    c->source = app::baseName(path); capWarn.clear();
    setCapture(c, "file"); say("");
  }
  void openDialog() {
    app::openFile({ { "Captures (sigrok session, VCD, CSV)", "sr;zip;vcd;csv;txt" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) openFile(p[0]); }, false, "cap");
  }
  void drop(const S& p) override { dropped = p; app::wake(); }
  S dropped;
  S baseName() const { time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "capture-%Y%m%d-%H%M", localtime(&t)); return b; }
  void saveAs(const char* ext) {
    if (!cap) return;
    S e = ext;
    app::saveFile({ { e == "sr" ? "sigrok session" : e == "vcd" ? "VCD file" : e == "csv" ? "CSV file" : e == "png" ? "PNG picture" : "Text file", ext } },
                  baseName() + (e == "txt" ? "-decoded.txt" : "." + e), [this, e](S path) { if (!path.empty()) writeAs(e, path); }, "save");
  }
  void writeAs(const S& e, S path) {
    if (app::extLower(path).empty()) path += "." + e;
    S err; bool ok = false;
    if (e == "sr") { std::vector<uint8_t> d; ok = writeSr(*cap, d, err) && app::writeFile(path, d.data(), d.size()); }
    else if (e == "vcd") { S t; ok = writeVcd(*cap, t, err) && app::writeText(path, t); }
    else if (e == "csv") { S t; ok = writeCsv(*cap, t, err) && app::writeText(path, t); }
    else if (e == "txt") {
      S t = "time [s]\tdecoder\tdata\n"; char b[32];
      for (auto& x : items) { snprintf(b, sizeof b, "%.9f", x.a->s / cap->rate); t += S(b) + "\t" + x.n + "\t" + x.a->t + "\n"; }
      ok = app::writeText(path, t);
    } else if (e == "png") { writePng(path); return; }
    if (ok) say("Saved " + app::baseName(path) + ".", 3); else say(err.empty() ? "The file could not be written." : err, 2);
  }
  void writePng(const S& path) {
    float k = 2, W = view.W / ui::s(1), rulerH = 26;
    View v = view; v.k = k; v.W = W * k; v.lw = view.lw / ui::s(1) * k;
    v.spp = view.spp * ui::s(1) / k;
    for (auto& r : v.rows) r.h = r.h / ui::s(1) * k;
    float H = v.rowsH();
    app::renderOffscreen((int)(W * k), (int)(rulerH * k + H), [v, rulerH, k, H](ImDrawList* dl) mutable {
      v.hover = -1; v.hoverRow = -1;
      v.drawRuler(dl, ImVec2(0, 0), rulerH * k);
      v.drawRows(dl, ImVec2(0, rulerH * k), 0, rulerH * k + H, "");
    }, [this, path](const uint32_t* px, int w, int h) {
      bool ok = px && app::savePng(path, px, w, h, w * 4);
      say(ok ? "Saved " + app::baseName(path) + "." : "The picture could not be saved.", ok ? 3 : 2);
    });
  }

  // ================================================================ hardware
  void refreshPorts() {
    S old = portIdx >= 0 && portIdx < (int)ports.size() ? ports[portIdx].path : app::store::get("sa.port");
    ports = serial::list(); portsT = app::now(); portIdx = -1;
    for (size_t i = 0; i < ports.size(); i++) if (ports[i].path == old) portIdx = (int)i;
    if (portIdx < 0) for (size_t i = 0; i < ports.size(); i++) if (ports[i].vid == 0x2E8A || (ports[i].vid == 0x16C0 && ports[i].pid == 0x27DD)) { portIdx = (int)i; break; }
    if (portIdx < 0 && !ports.empty()) portIdx = 0;
  }
  void connect() {
    int s = src;
    if (on[s]) { source()->disconnect(); on[s] = false; say("Disconnected."); return; }
    if (connecting) return;
    if (s == 0 && (portIdx < 0 || portIdx >= (int)ports.size())) { say("No serial port found. Plug in the Pico or the CH32X033 board and choose its port.", 2); return; }
    connecting = true; say("Connecting \xE2\x80\xA6");
    S path; int vid = -1, pid = -1; if (s == 0) { path = ports[portIdx].path; vid = ports[portIdx].vid; pid = ports[portIdx].pid; app::store::set("sa.port", path); }
    unsigned devId = (unsigned)atol(opt("dev", "0").c_str()); int rate = atoi(app::store::get("sa.sound.rate", "48000").c_str());
    S fwDir = app::dataPath("fw/");
    std::thread([this, s, path, vid, pid, devId, rate, fwDir]() {
      S text, err; bool ok = false;
      auto st = [this](const S& t) { app::runOnMain([this, t]() { say(t); }); };
      if (s == 0) ok = pico.connect(path, vid, pid, st, text, err);
      else if (s == 1) ok = fx2.connect(fwDir, st, text, err);
      else ok = sound.connect(devId, rate, text, err);
      app::runOnMain([this, s, ok, text, err]() {
        connecting = false;
        if (!ok) { say(err, 2); return; }
        on[s] = true; info[s] = text;
        if (s == 2) audioDevs = Sound::devices();
        say("Ready. Set the sample rate and press Capture.");
      });
    }).detach();
  }
  struct CfgCh { S id, name; char kind; int bit = 0, index = 0; };
  std::vector<CfgCh> cfgChannels() {
    std::vector<DigitalSpec> d; std::vector<AnalogSpec> a; source()->channels(d, a);
    std::vector<CfgCh> out;
    auto nm = [&](const S& id, const S& def) { auto n = nameOf(id); return n.count("name") && !n["name"].empty() ? n["name"] : def; };
    if (src == 0) {
      int nd = atoi(opt("dig", "8").c_str());
      for (int i = 0; i < nd && i < (int)d.size(); i++) out.push_back({ d[i].id, nm(d[i].id, d[i].name), 'd', d[i].bit });
      int idx = 0; for (auto& s : split(opt("ana", ""), ',')) { int k2 = atoi(s.c_str()); if (k2 < (int)a.size()) out.push_back({ a[k2].id, nm(a[k2].id, a[k2].name), 'a', 0, idx++ }); }
    } else if (src == 1) { int nd = atoi(opt("dig", "8").c_str()); for (int i = 0; i < nd && i < (int)d.size(); i++) out.push_back({ d[i].id, nm(d[i].id, d[i].name), 'd', d[i].bit }); }
    else for (size_t i = 0; i < a.size(); i++) out.push_back({ a[i].id, nm(a[i].id, a[i].name), 'a', 0, (int)i });
    return out;
  }
  std::vector<int> anaList() { std::vector<int> v; for (auto& s : split(opt("ana", ""), ',')) if (!s.empty()) v.push_back(atoi(s.c_str())); std::sort(v.begin(), v.end()); return v; }
  std::vector<double> rateList() {
    if (src == 2) { if (on[2]) return { sound.rate }; return std::vector<double>(SOUND_RATES, SOUND_RATES + 4); }
    return source()->rates(atoi(opt("dig", "8").c_str()), src == 0 ? anaList() : std::vector<int>());
  }
  double curRate() {
    auto l = rateList(); if (l.empty()) return 0;
    double cur = src == 2 ? (on[2] ? sound.rate : atof(app::store::get("sa.sound.rate", "48000").c_str())) : app::store::getNum(key("rate"), src == 0 ? 1e6 : 4e6);
    double best = l[0]; for (double x : l) if (std::fabs(x - cur) < std::fabs(best - cur)) best = x;
    return best;
  }
  std::vector<double> sampleList() {
    double mx = source()->maxSamples(); std::vector<double> sl; for (double x : SAMPLES) if (x <= mx) sl.push_back(x);
    if (src == 2) { for (double x : { 48000.0, 96000.0, 240000.0, 480000.0 }) sl.push_back(x); std::sort(sl.begin(), sl.end()); }
    return sl;
  }
  double curSamples() {
    auto sl = sampleList(); double n = app::store::getNum(key("samples"), src == 2 ? 96000 : src == 1 ? 2e6 : 2e5);
    double best = sl[0]; for (double x : sl) if (std::fabs(x - n) < std::fabs(best - n)) best = x;
    return best;
  }
  void run() {
    int s = src;
    if (!on[s] || running) return;
    auto chs = cfgChannels(); S tid = opt("trig", ""); CapCfg cfg;
    cfg.rate = curRate(); cfg.n = (long long)curSamples(); cfg.digital = 0; for (auto& c : chs) if (c.kind == 'd') cfg.digital++;
    cfg.analog = src == 0 ? anaList() : std::vector<int>(); cfg.pre = 0;
    for (auto& c : chs) if (c.id == tid) {
      if (c.kind == 'd') { cfg.trig.kind = 'd'; cfg.trig.bit = c.bit; cfg.trig.type = opt("ttype", "fall"); }
      else { cfg.trig.kind = 'a'; cfg.trig.index = c.index; cfg.trig.type = opt("ttype", "rise"); cfg.trig.level = (float)atof(opt("tlevel", "0").c_str()); }
      cfg.pre = atof(opt("pre", "0.1").c_str());
    }
    if (!cfg.digital && cfg.analog.empty() && s != 2) { say("Choose at least one channel.", 1); return; }
    running = true; stopFlag = false;
    bool repeat = app::store::flag("sa.repeat", false);
    std::thread([this, s, cfg, repeat]() {
      Source* sc = s == 0 ? (Source*)&pico : s == 1 ? (Source*)&fx2 : (Source*)&sound;
      for (;;) {
        CapResult r = sc->capture(cfg, [this](const S& t) { app::runOnMain([this, t]() { say(t); }); }, stopFlag);
        bool again = repeat && !stopFlag && r.err.empty() && r.warn.empty();
        app::runOnMain([this, r, s]() {
          if (r.capture) { capWarn = r.warn; setCapture(r.capture, "hw"); }
          if (!r.err.empty()) { say(r.err, 2); if (!sourceOf(s)->connected()) on[s] = false; }
          else if (r.noTrigger && !r.capture) say("Stopped. The trigger did not come.", 1);
          else if (!r.warn.empty()) say(r.warn, 1);
          else say(r.noTrigger ? "Stopped before the trigger came." : stopFlag ? "Stopped." : "Done.");
        });
        if (!again) break;
      }
      app::runOnMain([this]() { running = false; });
    }).detach();
  }
  Source* sourceOf(int s) { return s == 0 ? (Source*)&pico : s == 1 ? (Source*)&fx2 : (Source*)&sound; }

  // ================================================================ UI: sidebar
  void menuFile() override {
    if (ImGui::MenuItem("Open\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Save as sigrok session (.sr)\xE2\x80\xA6", "Ctrl+S", false, cap != nullptr)) saveAs("sr");
    if (ImGui::BeginMenu("Export", cap != nullptr)) {
      if (ImGui::MenuItem("VCD\xE2\x80\xA6")) saveAs("vcd");
      if (ImGui::MenuItem("CSV\xE2\x80\xA6")) saveAs("csv");
      if (ImGui::MenuItem("Decoded data (text)\xE2\x80\xA6")) saveAs("txt");
      if (ImGui::MenuItem("Picture (PNG)\xE2\x80\xA6")) saveAs("png");
      ImGui::EndMenu();
    }
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Capture")) {
      for (int i = 0; i < 3; i++) if (ImGui::MenuItem(i == 0 ? "Pico / CH32X033" : i == 1 ? "FX2 logic analyzer" : "Sound card", nullptr, src == i, !running)) { src = i; app::store::set("sa.src", SRC_IDS[i]); }
      ImGui::Separator();
      if (ImGui::MenuItem(on[src] ? "Disconnect" : "Connect", nullptr, false, !running && !connecting)) connect();
      if (ImGui::MenuItem("Capture", "Space", false, on[src] && !running)) run();
      if (ImGui::MenuItem("Stop", nullptr, false, running)) stopFlag = true;
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Demo")) {
      for (auto& d : DEMOS) if (ImGui::MenuItem(d.name)) loadDemo(d.id);
      ImGui::EndMenu();
    }
  }
  void statusLine() {
    if (statusText.empty()) return;
    const char* tag = statusKind == 2 ? "bad" : statusKind == 3 ? "ok" : statusKind == 1 ? "warn" : "soft";
    ui::rich(S("<") + tag + ">" + esc(statusText) + "</" + tag + ">", 0, 13);
  }
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(340);
    ui::section("Capture", true);
    int s = src;
    ImGui::BeginDisabled(running);
    if (ui::segmented("src", s, { "Pico", "FX2", "Sound card" }, ImGui::GetContentRegionAvail().x)) { src = s; app::store::set("sa.src", SRC_IDS[s]); say(""); }
    ImGui::EndDisabled();
    ui::note(NOTES[src]);
    {
      ImVec2 p = ImGui::GetCursorScreenPos(); float r = ui::s(5);
      ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + r, p.y + ImGui::GetTextLineHeight() / 2 + 1), r, on[src] ? th.ok : connecting ? th.warn : th.line);
      ImGui::SetCursorScreenPos(ImVec2(p.x + 3 * r, p.y));
      ImGui::PushTextWrapPos(0); ImGui::TextUnformatted(on[src] ? info[src].c_str() : connecting ? "Connecting \xE2\x80\xA6" : "Not connected"); ImGui::PopTextWrapPos();
    }
    if (src == 0 && !on[0]) {
      if (app::now() - portsT > 2 && !connecting) refreshPorts();
      std::vector<S> names; for (auto& p : ports) names.push_back(p.label());
      if (names.empty()) names.push_back("No serial port found");
      int idx = std::max(0, portIdx);
      ImGui::BeginDisabled(ports.empty() || connecting);
      if (ui::combo("Serial port", idx, names, -1)) portIdx = idx;
      ImGui::EndDisabled();
    }
    if (src == 2 && !on[2]) {
      std::vector<double> rl(SOUND_RATES, SOUND_RATES + 4); std::vector<S> rn; int ri = 1;
      double cr = atof(app::store::get("sa.sound.rate", "48000").c_str());
      for (size_t i = 0; i < rl.size(); i++) { rn.push_back(fmtRate(rl[i])); if (rl[i] == cr) ri = (int)i; }
      if (ui::combo("Sample rate of the input", ri, rn, -1)) app::store::set("sa.sound.rate", num::str(rl[ri]));
    }
    ImGui::BeginDisabled(running || connecting || (src == 0 && !on[0] && ports.empty()));
    if (ui::button(on[src] ? "Disconnect" : "Connect", !on[src], -1)) connect();
    ImGui::EndDisabled();
    // source options
    ImGui::BeginDisabled(running);
    if (src == 0) {
      int max = pico.haveInfo ? pico.info.digital : 21, na = pico.haveInfo ? pico.info.analog : 3, nd = std::min(atoi(opt("dig", "8").c_str()), max);
      std::vector<int> counts;
      if (!pico.names.empty()) for (int i = 0; i <= max; i++) counts.push_back(i);
      else { for (int x : { 0, 1, 2, 4, 8, 12, 16, 21 }) if (x < max) counts.push_back(x); counts.push_back(max); }
      if (std::find(counts.begin(), counts.end(), nd) == counts.end()) { int b = 0; for (int x : counts) if (x <= nd) b = x; nd = b; setOpt("dig", std::to_string(nd)); }
      std::vector<S> names; int ci = 0;
      for (size_t i = 0; i < counts.size(); i++) {
        int x = counts[i]; if (x == nd) ci = (int)i;
        S first = !pico.names.empty() ? pico.names[0] : pico.ch32 ? "PA0" : "GP2", last = x ? (!pico.names.empty() ? pico.names[x - 1] : pico.ch32 ? "PA" + std::to_string(x - 1) : "GP" + std::to_string(x + 1)) : "";
        names.push_back(x ? std::to_string(x) + " (" + first + (x > 1 ? "\xE2\x80\x93" + last : "") + ")" : "none");
      }
      if (ui::combo("Digital channels", ci, names, -1)) setOpt("dig", std::to_string(counts[ci]));
      if (na) {
        ui::label("Analog inputs");
        auto an = anaList();
        for (int a = 0; a < na; a++) {
          bool c = std::find(an.begin(), an.end(), a) != an.end();
          S l = "ADC" + std::to_string(a);
          if (a) ImGui::SameLine();
          bool chg = ImGui::Checkbox(l.c_str(), &c);
          ui::tooltip(("GP" + std::to_string(26 + a)).c_str());
          if (chg) { if (c) an.push_back(a); else an.erase(std::remove(an.begin(), an.end(), a), an.end()); S o; for (int x : an) o += (o.empty() ? "" : ",") + std::to_string(x); setOpt("ana", o); }
        }
      }
    } else if (src == 1) {
      if (fx2.prof && fx2.prof->wide) { int c = opt("dig", "8") == "16" ? 1 : 0; if (ui::combo("Channels", c, { "8 (up to 24 MS/s)", "16 (up to 12 MS/s)" }, -1)) setOpt("dig", c ? "16" : "8"); }
    } else if (on[2]) {
      std::vector<S> names = { "Default input" }; int di = 0; unsigned cur = (unsigned)atol(opt("dev", "0").c_str());
      for (size_t i = 0; i < audioDevs.size(); i++) { names.push_back(audioDevs[i].second); if (audioDevs[i].first == cur) di = (int)i + 1; }
      if (ui::combo("Input", di, names, -1)) {
        setOpt("dev", di ? std::to_string(audioDevs[di - 1].first) : "0");
        sound.disconnect(); S t, e; if (sound.connect(di ? audioDevs[di - 1].first : 0, (int)sound.rate, t, e)) info[2] = t; else { on[2] = false; say(e, 2); }
      }
    }
    // rate, samples
    ui::beginFields(ui::s(140));
    double cr = curRate();
    if (src != 2) {
      ui::nextField();
      auto rl = rateList(); std::vector<S> rn; int ri = 0;
      for (size_t i = 0; i < rl.size(); i++) { rn.push_back(fmtRate(rl[i])); if (rl[i] == cr) ri = (int)i; }
      if (ui::combo("Sample rate", ri, rn)) app::store::setNum(key("rate"), rl[ri]);
    }
    ui::nextField();
    auto sl = sampleList(); double cs = curSamples(); std::vector<S> sn; int si = 0;
    for (size_t i = 0; i < sl.size(); i++) { sn.push_back(grouped((long long)sl[i])); if (sl[i] == cs) si = (int)i; }
    if (ui::combo("Samples", si, sn)) app::store::setNum(key("samples"), sl[si]);
    ui::endFields();
    if (cr > 0) ui::note("That is " + fmtTime(curSamples() / curRate()) + " of signal.");
    // trigger
    ui::label("Trigger");
    auto chs = cfgChannels(); S tcur = opt("trig", "");
    std::vector<S> tn = { "none: start at once" }; int ti = 0; const CfgCh* tc = nullptr;
    for (size_t i = 0; i < chs.size(); i++) { tn.push_back(chs[i].name); if (chs[i].id == tcur) { ti = (int)i + 1; tc = &chs[i]; } }
    if (!tc && !tcur.empty()) setOpt("trig", "");
    if (ui::combo("##trigch", ti, tn, -1)) { setOpt("trig", ti ? chs[ti - 1].id : ""); tc = ti ? &chs[ti - 1] : nullptr; }
    ImGui::BeginDisabled(!tc);
    ui::beginFields(ui::s(100));
    ui::nextField();
    std::vector<std::pair<S, S>> types = tc && tc->kind == 'a' ? std::vector<std::pair<S, S>>{ { "rise", "rises above" }, { "fall", "falls below" }, { "edge", "crosses" } }
                                                              : std::vector<std::pair<S, S>>{ { "fall", "falling edge" }, { "rise", "rising edge" }, { "edge", "any edge" }, { "low", "is low" }, { "high", "is high" } };
    S ty = opt("ttype", "fall"); std::vector<S> tyn; int tyi = 0; for (size_t i = 0; i < types.size(); i++) { tyn.push_back(types[i].second); if (types[i].first == ty) tyi = (int)i; }
    if (ui::combo("When", tyi, tyn)) setOpt("ttype", types[tyi].first);
    if (tc && tc->kind == 'a') { ui::nextField(); double lv = atof(opt("tlevel", "0").c_str()); if (ui::number("Level", lv, -1000, 1000, 0)) setOpt("tlevel", num::str(lv)); }
    ui::nextField();
    const double pres[] = { 0, 0.1, 0.25, 0.5, 0.75, 0.9 }; std::vector<S> pn = { "0 %", "10 %", "25 %", "50 %", "75 %", "90 %" }; int pi = 1;
    double cp = atof(opt("pre", "0.1").c_str()); for (int i = 0; i < 6; i++) if (std::fabs(pres[i] - cp) < 1e-9) pi = i;
    if (ui::combo("Before", pi, pn)) setOpt("pre", num::str(pres[pi]));
    ui::endFields();
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    // run
    float bw = (ImGui::GetContentRegionAvail().x - ui::s(16)) / 3;
    ImGui::BeginDisabled(!on[src] || running);
    if (ui::button("Capture", true, bw)) run();
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(8));
    ImGui::BeginDisabled(!running);
    if (ui::button("Stop", false, bw)) { stopFlag = true; say("Stopping \xE2\x80\xA6"); }
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(8));
    bool rep = app::store::flag("sa.repeat", false);
    if (ImGui::Checkbox("Repeat", &rep)) app::store::setFlag("sa.repeat", rep);
    ui::tooltip("Capture again and again, like an oscilloscope");
    if (running) { ui::spinner(ui::s(7)); ImGui::SameLine(); }
    statusLine();
    decodersPanel();
    ui::endSidebar();
  }
  void decodersPanel() {
    ui::section("Decoders");
    std::vector<S> names = { "Add a decoder \xE2\x80\xA6" }; for (auto& d : decoders()) names.push_back(d.name);
    int add = 0;
    if (ui::combo("##add", add, names, -1) && add > 0) addDecoder(decoders()[add - 1]);
    int remove = -1;
    for (size_t di = 0; di < decs.size(); di++) {
      auto& d = decs[di]; const Decoder* def = decoderById(d.type);
      ImGui::PushID(d.uid);
      ImVec2 p0 = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->ChannelsSplit(2); dl->ChannelsSetCurrent(1);
      ImGui::SetCursorScreenPos(ImVec2(p0.x + ui::s(10), p0.y + ui::s(6)));
      ImGui::BeginGroup();
      ImGui::PushFont(app::fontBold, 14); ImGui::TextUnformatted(def->name); ImGui::PopFont();
      ui::tooltip(def->info);
      ImGui::SameLine(w - ui::s(36));
      if (ui::button("\xC3\x97", false, ui::s(24))) remove = (int)di;
      ui::tooltip("Remove");
      bool changed = false;
      ImGui::PushItemWidth(w - ui::s(20));
      ui::beginFields(ui::s(120));
      std::vector<S> dn = { "\xE2\x80\x93" }; std::vector<S> did = { "" };
      if (cap) for (auto& c : cap->channels) if (c.kind == 'd') { dn.push_back(c.name); did.push_back(c.id); }
      for (auto& c : def->ch) {
        ui::nextField();
        int ci = 0; S curId = d.ch.count(c.id) ? d.ch[c.id] : "";
        for (size_t i = 0; i < did.size(); i++) if (did[i] == curId) ci = (int)i;
        if (!curId.empty() && !ci) { dn.push_back(curId); did.push_back(curId); ci = (int)did.size() - 1; }
        S lab = S(c.name) + (c.opt ? " (optional)" : "");
        if (ui::combo(lab.c_str(), ci, dn)) { d.ch[c.id] = did[ci]; changed = true; }
      }
      for (auto& o : def->opts) {
        ui::nextField();
        S& v = d.opts[o.id];
        if (o.type == 'k') { bool b = v == "1" || v == "true"; if (ui::check(o.name, b)) { v = b ? "1" : "0"; changed = true; } }
        else if (o.type == 'c') { if (ui::editCombo(o.name, v, o.list)) changed = true;
        } else {
          int idx = 0; std::vector<S> ln; for (size_t i = 0; i < o.list.size(); i++) { ln.push_back(o.list[i].second); if (o.list[i].first == v) idx = (int)i; }
          if (ui::combo(o.name, idx, ln)) { v = o.list[idx].first; changed = true; }
        }
      }
      ui::endFields();
      ImGui::PopItemWidth();
      if (cap && d.has) {
        bool ok = d.result.log.empty() || (d.result.log.size() == 1 && d.result.log[0].find("detected") != S::npos);
        S t; if (d.result.log.empty()) t = std::to_string(d.result.list.size()) + (d.result.list.size() == 1 ? " item" : " items") + " found.";
        else for (auto& l : d.result.log) t += (t.empty() ? "" : " ") + l;
        ui::rich(S(ok ? "<ok>" : "<warn>") + esc(t) + (ok ? "</ok>" : "</warn>"), w - ui::s(20), 12.5f);
      }
      ImGui::EndGroup();
      float y1 = ImGui::GetItemRectMax().y + ui::s(6);
      dl->ChannelsSetCurrent(0);
      dl->AddRectFilled(p0, ImVec2(p0.x + w, y1), app::theme().surface, ui::s(6));
      dl->AddRect(p0, ImVec2(p0.x + w, y1), app::theme().line, ui::s(6));
      dl->AddRectFilled(ImVec2(p0.x, p0.y + ui::s(4)), ImVec2(p0.x + ui::s(4), y1 - ui::s(4)), col32(hsl(d.hue, 55, 48)), ui::s(2));
      dl->ChannelsMerge();
      ImGui::SetCursorScreenPos(ImVec2(p0.x, y1 + ui::s(8)));
      ImGui::Dummy(ImVec2(w, 0));
      ImGui::PopID();
      if (changed) { decode(d); refresh(); saveDecoders(); }
    }
    if (remove >= 0) { decs.erase(decs.begin() + remove); refresh(); saveDecoders(); }
  }

  // ================================================================ UI: view
  void toolbar() {
    ui::beginToolbar();
    if (ui::button("Open\xE2\x80\xA6", false, ui::s(70))) openDialog();
    ui::tooltip("Open a sigrok session (.sr), VCD or CSV file");
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(!cap);
    if (ui::button("Save .sr\xE2\x80\xA6", false, ui::s(84))) saveAs("sr");
    ui::tooltip("Save as sigrok session for PulseView");
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Export \xE2\x96\xBE", false, ui::s(80))) ImGui::OpenPopup("export");
    ImGui::EndDisabled();
    if (ImGui::BeginPopup("export")) {
      if (ImGui::MenuItem("VCD\xE2\x80\xA6")) saveAs("vcd");
      if (ImGui::MenuItem("CSV\xE2\x80\xA6")) saveAs("csv");
      if (ImGui::MenuItem("Decoded data (text)\xE2\x80\xA6")) saveAs("txt");
      if (ImGui::MenuItem("Picture (PNG)\xE2\x80\xA6")) saveAs("png");
      ImGui::EndPopup();
    }
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Demo \xE2\x96\xBE", false, ui::s(76))) ImGui::OpenPopup("demo");
    ui::tooltip("Generated signals to try the program without hardware");
    if (ImGui::BeginPopup("demo")) { for (auto& d : DEMOS) if (ImGui::MenuItem(d.name)) loadDemo(d.id); ImGui::EndPopup(); }
    ImGui::SameLine(0, ui::s(14));
    ImGui::BeginDisabled(!cap);
    if (ui::button("\xE2\x88\x92", false, ui::s(28))) view.zoomAt(2);
    ui::tooltip("Zoom out (\xE2\x88\x92)");
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("+", false, ui::s(28))) view.zoomAt(0.5);
    ui::tooltip("Zoom in (+)");
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("All", false, ui::s(40))) view.fit();
    ui::tooltip("Show everything (F)");
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(!(view.cur[0] >= 0 && view.cur[1] >= 0));
    if (ui::button("A\xE2\x80\x93" "B", false, ui::s(44))) view.showRange(std::min(view.cur[0], view.cur[1]), std::max(view.cur[0], view.cur[1]));
    ImGui::EndDisabled();
    ui::tooltip("Zoom to cursors A and B");
    int hidden = 0; if (cap) for (auto& c : cap->channels) if (!c.visible) hidden++;
    if (hidden) { ImGui::SameLine(0, ui::s(4)); S l = "Show " + std::to_string(hidden) + " hidden"; if (ui::button(l.c_str())) { for (auto& c : cap->channels) { c.visible = true; rememberChannel(c); } refresh(); } }
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(14));
    int bg = view.light ? 1 : 0;
    if (ui::segmented("bg", bg, { "Black", "White" }, ui::s(116))) { view.light = bg == 1; app::store::set("sa.bg", view.light ? "light" : "dark"); }
    ui::tooltip("Background of the chart (white for printing and pictures)");
    ui::endToolbar();
  }
  void waveView(float h) {
    ImGuiIO& io = ImGui::GetIO();
    float pad = ui::s(12), overH = ui::s(20), rulerH = ui::s(26);
    ImVec2 o(ImGui::GetCursorScreenPos().x + pad, ImGui::GetCursorScreenPos().y + pad * 0.5f);
    float W = ImGui::GetContentRegionAvail().x - 2 * pad;
    view.k = ui::s(1); view.W = W; view.lw = (W < ui::s(560) ? 84 : 128) * ui::s(1);
    if (zoomPending[0] >= 0 && cap) { view.showRange(zoomPending[0] * cap->rate, zoomPending[1] * cap->rate, 0); zoomPending[0] = -1; }
    view.clampView();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // overview: click or drag moves the view
    ImGui::SetCursorScreenPos(o);
    ImGui::InvisibleButton("##over", ImVec2(W, overH));
    if (ImGui::IsItemActive() && cap) view.center((io.MousePos.x - o.x - view.lw) / view.plotW() * cap->n);
    view.drawOver(dl, o, overH);
    view.drawRuler(dl, ImVec2(o.x, o.y + overH), rulerH);
    // the rows in a scrolling child
    float top = o.y + overH + rulerH, rowsAreaH = h - overH - rulerH - pad * 0.5f;
    ImGui::SetCursorScreenPos(ImVec2(o.x, top));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0, 0, 0, 0));
    ImGui::BeginChild("rows", ImVec2(W, rowsAreaH), 0, ImGuiWindowFlags_NoScrollWithMouse);
    float H = view.rowsH(), scrollY = ImGui::GetScrollY();
    ImVec2 ro = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##rows", ImVec2(W, std::max(H, rowsAreaH - 1)));
    bool hov = ImGui::IsItemHovered(); ImDrawList* cdl = ImGui::GetWindowDrawList();
    float mx = io.MousePos.x - ro.x, my = io.MousePos.y - ro.y;
    // wheel: zoom over the waves, scroll over the labels
    if (hov && cap) {
      if (mx >= view.lw) {
        if (io.MouseWheel != 0) { if (io.KeyShift) view.pan(-io.MouseWheel * 80 * ui::s(1)); else view.zoomAt(std::pow(1.2, -io.MouseWheel), mx); }
        if (io.MouseWheelH != 0) view.pan(-io.MouseWheelH * 80 * ui::s(1));
      } else if (io.MouseWheel != 0) ImGui::SetScrollY(scrollY - io.MouseWheel * ui::s(60));
    }
    if (cap) {
      if (ImGui::IsItemActivated()) {
        dragCursor = false; dragPan = false; dragMoved = false; dragX = mx;
        if (mx >= view.lw) {
          for (int i = 0; i < 2; i++) if (view.cur[i] >= 0 && std::fabs(view.xOf(view.cur[i]) - mx) < 6 * ui::s(1)) { dragCursor = true; dragCurIdx = i; }
          if (!dragCursor) { dragPan = true; dragStart = view.start; }
        }
      }
      if (ImGui::IsItemActive()) {
        if (std::fabs(mx - dragX) > 4) dragMoved = true;
        if (dragCursor) { int ri = view.rowAt(my); view.cur[dragCurIdx] = std::max(0.0, std::min((double)cap->n, view.snap(ri >= 0 ? &view.rows[ri] : nullptr, view.sampleAt(mx)))); }
        else if (dragPan && dragMoved) { view.start = dragStart - (mx - dragX) * view.spp; view.clampView(); }
      }
      if (ImGui::IsItemDeactivated()) {
        if (!dragMoved && !dragCursor) {
          float rowY; int ri = view.rowAt(my, &rowY);
          if (mx < view.lw) { if (ri >= 0) openPop(ri); }
          else {
            double s = std::max(0.0, std::min((double)cap->n, view.snap(ri >= 0 ? &view.rows[ri] : nullptr, view.sampleAt(mx))));
            view.cur[io.KeyShift || io.KeyAlt ? 1 : 0] = s;
          }
        }
        dragCursor = dragPan = false;
      }
      if (hov && ImGui::IsMouseDoubleClicked(0) && mx >= view.lw) view.zoomAt(0.4, mx);
      if (hov) {
        view.hover = mx >= view.lw ? view.sampleAt(mx) : -1; view.hoverRow = view.rowAt(my);
        bool nearCur = false; for (int i = 0; i < 2; i++) if (view.cur[i] >= 0 && std::fabs(view.xOf(view.cur[i]) - mx) < 6 * ui::s(1)) nearCur = true;
        ImGui::SetMouseCursor(mx < view.lw ? ImGuiMouseCursor_Hand : nearCur ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_Arrow);
      } else if (!ImGui::IsItemActive()) { view.hover = -1; view.hoverRow = -1; }
    }
    ImVec2 wp = ImGui::GetWindowPos();
    view.drawRows(cdl, ro, wp.y, wp.y + rowsAreaH, "Connect the hardware and press Capture, open a file, or try one of the demos.");
    if (shotPop && cap && !view.rows.empty()) { shotPop = false; for (size_t i = 0; i < view.rows.size(); i++) if (view.rows[i].kind == 'a') { ImGui::SetNextWindowPos(ImVec2(ro.x + view.lw, ro.y + view.rows[0].h)); openPop((int)i); break; } }
    popup();
    ImGui::EndChild();
    ImGui::PopStyleColor(); ImGui::PopStyleVar();
    ImGui::SetCursorScreenPos(ImVec2(o.x, top + rowsAreaH + ui::s(4)));
  }
  void openPop(int ri) {
    popRow = ri; Row& r = view.rows[ri];
    if (r.kind != 'x') {
      popName = r.ch->name;
      if (r.ch->kind == 'a') {
        Channel* ex = cap->channel(r.ch->id + "~"); float lo = r.ch->as->min, hi = r.ch->as->max;
        snprintf(popLvl, sizeof popLvl, "%.3g", ex ? ex->level : (lo + hi) / 2); snprintf(popHy, sizeof popHy, "%.2g", ex ? ex->hyst : (hi - lo) / 10);
      }
    }
    ImGui::OpenPopup("chpop");
  }
  void popup() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(14), ui::s(12)));
    bool open = ImGui::BeginPopup("chpop");
    ImGui::PopStyleVar();
    if (!open) return;
    if (popRow < 0 || popRow >= (int)view.rows.size() || !cap) { ImGui::EndPopup(); return; }
    Row r = view.rows[popRow]; bool close = false;
    ImGui::PushTextWrapPos(ui::s(300));
    if (r.kind == 'x') {
      DecInst& d = decs[r.dec]; const Decoder* def = decoderById(d.type);
      ImGui::PushFont(app::fontBold, 14); ImGui::TextUnformatted(r.name.c_str()); ImGui::PopFont();
      ui::note(def->info);
      if (ui::button("Hide this row")) { d.hide.insert(r.ri); refresh(); close = true; }
      ImGui::SameLine();
      if (ui::button("Remove decoder")) { decs.erase(decs.begin() + r.dec); refresh(); saveDecoders(); close = true; }
    } else {
      Channel* ch = r.ch; S id = ch->id;
      ImGui::PushFont(app::fontBold, 14); S t = id + (ch->from.empty() ? "" : " (from " + ch->from + ")"); ImGui::TextUnformatted(t.c_str()); ImGui::PopFont();
      if (ui::field("Name", popName, nullptr, ui::s(280))) {
        if (popName.size() > 24) popName.resize(24);
        ch->name = popName.empty() ? ch->id : popName; rememberChannel(*ch); refresh();
      }
      ui::label("Colour");
      for (int i = 0; i < 10; i++) {
        ImGui::PushID(i);
        if (i) ImGui::SameLine(0, ui::s(4));
        ImVec2 p = ImGui::GetCursorScreenPos(); float s = ui::s(22);
        if (ImGui::InvisibleButton("##c", ImVec2(s, s))) { ch->color = COLOURS[i]; rememberChannel(*ch); refresh(); }
        ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + s, p.y + s), col32(COLOURS[i]), ui::s(4));
        if (ch->color == COLOURS[i]) ImGui::GetWindowDrawList()->AddRect(ImVec2(p.x - 2, p.y - 2), ImVec2(p.x + s + 2, p.y + s + 2), app::theme().accent, ui::s(5), 0, ui::s(2));
        ImGui::PopID();
      }
      if (ch->kind == 'a') {
        ui::note("A digital channel from this one, for the decoders:");
        ui::beginFields(ui::s(120));
        S lv = popLvl, hy = popHy;
        ui::nextField(); if (ui::field("Threshold", lv)) snprintf(popLvl, sizeof popLvl, "%s", lv.c_str());
        ui::nextField(); if (ui::field("Hysteresis", hy)) snprintf(popHy, sizeof popHy, "%s", hy.c_str());
        ui::endFields();
        bool ex = cap->channel(id + "~") != nullptr;
        if (ui::button(ex ? "Update" : "Make digital channel", true)) {
          char* e; double l = strtod(popLvl, &e);
          if (e != popLvl) {
            double h2 = std::max(0.0, atof(popHy));
            Channel* nc = cap->addThreshold(id, (float)l, (float)h2);
            S nm = nc ? nc->name : "";
            rememberThresholds(); decodeAll(); close = true;
            say("\xE2\x80\x9C" + nm + "\xE2\x80\x9D can now be used by the decoders.");
          }
        }
      }
      ImGui::Dummy(ImVec2(0, ui::s(4)));
      if (ui::button("Hide channel")) { if (Channel* c2 = cap->channel(id)) { c2->visible = false; rememberChannel(*c2); } refresh(); close = true; }
      if (!ch->from.empty()) { ImGui::SameLine(); if (ui::button("Remove")) { cap->removeChannel(id); rememberThresholds(); decodeAll(); close = true; } }
    }
    ImGui::PopTextWrapPos();
    if (close) { ImGui::CloseCurrentPopup(); popRow = -1; }
    ImGui::EndPopup();
  }
  void readout() {
    ImGui::Indent(ui::s(12));
    S c;
    if (!cap || (view.cur[0] < 0 && view.cur[1] < 0)) c = "<soft>Click to place cursor A, Shift+click for B. Wheel zooms, drag moves.</soft>";
    else {
      if (view.cur[0] >= 0) c += "<b>A</b> " + esc(fmtTime(view.timeOf(view.cur[0]))) + "   ";
      if (view.cur[1] >= 0) c += "<b>B</b> " + esc(fmtTime(view.timeOf(view.cur[1]))) + "   ";
      if (view.cur[0] >= 0 && view.cur[1] >= 0) {
        double dt = std::fabs(view.cur[1] - view.cur[0]) / cap->rate;
        c += "<b>\xCE\x94</b> " + esc(fmtTime(dt)) + (dt > 0 ? " = " + esc(fmtFreq(1 / dt)) : "") + " (" + grouped((long long)std::llround(std::fabs(view.cur[1] - view.cur[0]))) + " samples)";
      }
    }
    ui::rich(c, 0, 13);
    S inf;
    if (!capWarn.empty()) inf = "<warn>" + esc(capWarn) + "</warn>";
    else if (cap) inf = "<soft>" + esc(cap->source + ": " + grouped((long long)cap->n) + " samples at " + fmtRate(cap->rate) + ", " + fmtTime(cap->duration()) +
                                       (cap->trigger >= 0 ? ", trigger at " + fmtTime(cap->trigger / cap->rate) : "") + ".") + "</soft>";
    if (!inf.empty()) ui::rich(inf, 0, 12.5f);
    ImGui::Unindent(ui::s(12));
  }
  void results(float h) {
    const auto& th = app::theme();
    ImVec2 p0 = ImGui::GetCursorScreenPos(); float W = ImGui::GetContentRegionAvail().x, pad = ui::s(12);
    ImGui::GetWindowDrawList()->AddLine(p0, ImVec2(p0.x + W, p0.y), th.line);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, p0.y + ui::s(6)));
    ImGui::PushFont(app::fontBold, 14); ImGui::TextUnformatted("Decoded data"); ImGui::PopFont();
    ImGui::SameLine(0, ui::s(12));
    ImGui::SetNextItemWidth(ui::s(220));
    ImGui::InputTextWithHint("##filter", "Filter", &filter);
    S q = lower(filter);
    std::vector<int> shown;
    for (size_t i = 0; i < items.size(); i++) if (q.empty() || lower(items[i].a->t + " " + items[i].n).find(q) != S::npos) shown.push_back((int)i);
    ImGui::SameLine(0, ui::s(12));
    if (items.empty()) ImGui::TextDisabled("%s", cap ? "Add a decoder in the sidebar to read the data." : "");
    else ImGui::TextDisabled("%s%s items", q.empty() ? "" : (std::to_string(shown.size()) + " of ").c_str(), grouped((long long)items.size()).c_str());
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, ImGui::GetCursorScreenPos().y + ui::s(2)));
    if (ImGui::BeginTable("res", 3, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp, ImVec2(W - 2 * pad, std::max(ui::s(60), h - ui::s(44))))) {
      ImGui::TableSetupColumn("Time", ImGuiTableColumnFlags_WidthFixed, ui::s(110));
      ImGui::TableSetupColumn("Decoder", ImGuiTableColumnFlags_WidthFixed, ui::s(110));
      ImGui::TableSetupColumn("Data");
      ImGuiListClipper clip; clip.Begin((int)shown.size());
      while (clip.Step()) for (int r = clip.DisplayStart; r < clip.DisplayEnd; r++) {
        const Item& x = items[shown[r]];
        ImGui::TableNextRow(); ImGui::TableNextColumn();
        ImGui::PushID(r);
        ImGui::PushFont(app::fontMono, 12.5f);
        if (ImGui::Selectable(fmtTime(view.timeOf((double)x.a->s), 3).c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) {
          double w = (double)(x.a->e - x.a->s); view.showRange(x.a->s - w * 2, x.a->e + w * 2, 0.05); view.cur[0] = (double)x.a->s;
        }
        ImGui::PopFont();
        ImGui::TableNextColumn();
        ImGui::PushStyleColor(ImGuiCol_Text, app::col4(col32(hsl(x.hue, 50, th.dark ? 62 : 38)))); ImGui::TextUnformatted(x.n.c_str()); ImGui::PopStyleColor();
        ImGui::TableNextColumn();
        if (x.a->col >= 0) { ImVec2 p = ImGui::GetCursorScreenPos(); float s = ImGui::GetTextLineHeight() - 2; ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(p.x, p.y + 1), ImVec2(p.x + s, p.y + 1 + s), col32((unsigned)x.a->col), 2); ImGui::Dummy(ImVec2(s + 4, s)); ImGui::SameLine(); }
        ImGui::PushStyleColor(ImGuiCol_Text, app::col4(x.a->k == 2 ? th.bad : th.ink)); ImGui::TextUnformatted(x.a->t.c_str()); ImGui::PopStyleColor();
        ImGui::PopID();
      }
      ImGui::EndTable();
    }
  }
  void keys() {
    ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || io.KeyCtrl || !cap) return;
    float w = view.plotW();
    if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow)) view.pan(-w * (io.KeyShift ? 0.5f : 0.1f));
    if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) view.pan(w * (io.KeyShift ? 0.5f : 0.1f));
    if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd) || ImGui::IsKeyPressed(ImGuiKey_UpArrow)) view.zoomAt(0.6);
    if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract) || ImGui::IsKeyPressed(ImGuiKey_DownArrow)) view.zoomAt(1 / 0.6);
    if (ImGui::IsKeyPressed(ImGuiKey_F, false) || ImGui::IsKeyPressed(ImGuiKey_0, false)) view.fit();
    if (ImGui::IsKeyPressed(ImGuiKey_Home, false)) { view.start = 0; view.clampView(); }
    if (ImGui::IsKeyPressed(ImGuiKey_End, false)) { view.start = (double)cap->n; view.clampView(); }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { view.cur[0] = view.cur[1] = -1; }
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false)) { if (running) stopFlag = true; else run(); }
  }
  bool started = false;
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (!started) { started = true; if (!cap) { if (app::store::flag("sa.hw", false)) setDecoders(storedDecoders()); else loadDemo("i2c"); } }
    if (!dropped.empty()) { S d = dropped; dropped.clear(); openFile(d); }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false) && cap) saveAs("sr");
    keys();
    sidebar();
    ui::beginView();
    toolbar();
    // the chart takes what its rows need (at least half), the decoded data gets the rest
    float avail = ImGui::GetContentRegionAvail().y, readH = ui::s(48), minRes = ui::s(140);
    float want = ui::s(12 + 20 + 26 + 8) + std::max(view.rowsH(), ui::s(120));
    float waveH = std::max(std::min(want, avail - minRes - readH), std::min(avail * 0.5f, avail - minRes - readH));
    float resH = avail - waveH - readH;
    waveView(waveH);
    readout();
    ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, ImGui::GetWindowPos().y + ImGui::GetWindowHeight() - resH));
    results(resH);
    ui::endView();
    if (!shotPng.empty() && cap) { writePng(shotPng); shotPng.clear(); }
    if (!savePending.empty() && cap) { S p = savePending; savePending.clear(); writeAs(app::extLower(p), p); }
  }
  void status() override {
    if (cap && view.hover >= 0 && view.hoverRow >= 0 && view.hover < cap->n) {
      const Row& r = view.rows[view.hoverRow]; double s = view.hover, rate = cap->rate;
      S t = r.name + " at " + fmtTime(view.timeOf(s)) + ": ";
      if (r.kind == 'd') {
        View::Pulse m; if (view.measure(r.ch, s, m)) {
          t += m.level ? "high" : "low";
          if (m.width > 0) t += ", pulse " + fmtTime(m.width / rate);
          if (m.period > 0) t += ", period " + fmtTime(m.period / rate) + " = " + fmtFreq(rate / m.period) + ", duty " + std::to_string((int)std::lround(100.0 * m.high / m.period)) + " %";
        }
      } else if (r.kind == 'a') { char b[32]; snprintf(b, sizeof b, "%.4g", r.ch->as->data[(size_t)s]); t += S(b) + (r.ch->unit.empty() ? "" : " " + r.ch->unit); }
      else { const Ann* a = view.annAt(r, s); if (!a) t.clear(); else t = r.name + " " + a->t + " (" + fmtTime((a->e - a->s) / rate) + ")"; }
      ImGui::TextUnformatted(t.c_str());
      return;
    }
    S s = on[src] ? info[src] : S("Not connected");
    if (running) s += "  \xC2\xB7  capturing";
    ImGui::TextUnformatted(s.c_str());
  }
  void help() override {
    ui::rich("<b>Signal Analyzer</b> is a logic analyzer for hardware that costs a few euros: a Raspberry Pi Pico or a CH32X033 board, one of the small FX2 logic analyzers, "
             "or simply the sound card. Decoders read UART, I\xC2\xB2" "C, SPI, 1-Wire, NeoPixels, IR remote controls and the C64 serial bus.<br><br>"
             "<b>Raspberry Pi Pico:</b> hold BOOTSEL, plug the Pico in and copy the sigrok-pico UF2 file onto it. Inputs are GP2 to GP22 (3.3 V only, use a level shifter for 5 V) and the ADC inputs GP26 to GP28. "
             "Without a trigger the Pico samples into its memory at up to 120 MS/s; with a trigger the data is streamed, which works up to a few hundred kS/s.<br><br>"
             "<b>CH32X033 board:</b> with the logic analyzer firmware the board is an 8-channel logic analyzer on PA0 to PA7 (3.3 V and 5 V logic) that speaks the protocol of sigrok-pico; choose it under \xE2\x80\x9CPico\xE2\x80\x9D. "
             "Without a trigger up to 16,384 samples go into its memory at up to 4 MS/s; longer captures and captures with a trigger are streamed (up to about 1 MS/s). PC3 puts out a 1 kHz test signal. "
             "Firmware that answers the command \xE2\x80\x9Cn\xE2\x80\x9D with channel names gets its channels named that way.<br><br>"
             "<b>FX2 logic analyzers:</b> the small \xE2\x80\x9C" "24 MHz 8 channel\xE2\x80\x9D boxes and the Cypress FX2 mini boards. The fx2lafw firmware is loaded into them each time they are plugged in. "
             "They have no memory of their own, so the computer must take the data as fast as it comes; 8 to 12 MS/s is usually safe. On Windows install the WinUSB driver with Zadig once, as for PulseView; "
             "on Linux the user needs access to the USB device (udev rule, e.g. <code>SUBSYSTEM==\"usb\", ATTRS{idVendor}==\"0925\", MODE=\"0666\"</code> and the same for 04b4 and 1d50).<br><br>"
             "<b>Sound card:</b> a microphone or line input records two analog channels at 44.1 to 192 kHz. The input only passes alternating signals of about \xC2\xB1" "1 V: use a resistor divider and a capacitor in front of it. "
             "Click a channel name and make a digital channel from it to use the decoders.<br><br>"
             "<b>View:</b> wheel zooms (Shift+wheel moves), dragging moves, the overview bar jumps. Keys: arrows, + and \xE2\x88\x92, F for everything, Space captures. "
             "Click places cursor A, Shift+click cursor B; both snap to nearby edges. Hovering a digital channel measures the pulse under the pointer. "
             "Click a channel name to rename, recolour or hide it. Files: sigrok sessions (.sr) from PulseView and sigrok-cli, VCD and CSV.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "signal-analyzer"; cfg.exe = "signalanalyzer"; cfg.title = "Signal Analyzer"; cfg.bin = "SignalAnalyzer"; cfg.version = PT_VERSION;
  cfg.about = "Logic analyzer for the Raspberry Pi Pico, the CH32X033 board, FX2 analyzers and the sound card, with protocol decoders.";
  cfg.w = 1440; cfg.h = 920;
  static Analyzer tool;
  return app::run(cfg, tool, argc, argv);
}
