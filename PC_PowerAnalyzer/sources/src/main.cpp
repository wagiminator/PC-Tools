// Power Analyzer: control program for the ATtiny814 Power Analyzer (electronic load with two power sensors)
#include "app.h"
#include "ui.h"
#include "num.h"
#include "serial.h"
#include "pa.h"
#include "chart.h"
#include "imgui_stdlib.h"
#include <memory>
#include <map>
#include <set>
#include <ctime>
#include <cmath>
#include <regex>
#include <algorithm>
#include <utility>

using namespace pa;

namespace {

struct Run {
  S id, test, label, date, pa = "?", pb, version, input;
  bool sim = false;
  std::vector<Row> rows;
};
S isoNow() { time_t t = time(nullptr); char b[32]; strftime(b, sizeof b, "%Y-%m-%dT%H:%M:%S", gmtime(&t)); return S(b) + ".000Z"; }
S localDate(const S& iso) {
  // "2026-12-20T13:27:05.000Z" → local "2026-12-20 14:27"
  struct tm tm = {}; int y, mo, d, h, mi, s = 0;
  if (sscanf(iso.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &h, &mi, &s) < 5) return iso;
  tm.tm_year = y - 1900; tm.tm_mon = mo - 1; tm.tm_mday = d; tm.tm_hour = h; tm.tm_min = mi; tm.tm_sec = s;
#ifdef _WIN32
  time_t t = _mkgmtime(&tm);
#else
  time_t t = timegm(&tm);
#endif
  char b[32]; strftime(b, sizeof b, "%Y-%m-%d %H:%M", localtime(&t)); return b;
}
S newId() { static int n = 0; char b[32]; snprintf(b, sizeof b, "%lx%02x", (long)time(nullptr), (n++) & 255); return b; }
S lowerS(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

// the device: one worker thread talks to the analyzer, one command at a time
struct Device {
  std::shared_ptr<Link> link;
  std::thread th; std::mutex mu; std::condition_variable cv;
  std::deque<std::function<void(Link&)>> jobs;
  std::atomic<bool> alive{ false }, busy{ false }, pollOn{ true };
  std::function<void(std::vector<double>)> onMeter;
  std::function<void()> onGone;
  void start() {
    alive = true;
    th = std::thread([this]() {
      double lastPoll = 0;
      while (alive) {
        std::function<void(Link&)> j;
        { std::unique_lock<std::mutex> g(mu);
          cv.wait_for(g, std::chrono::milliseconds(100), [&] { return !jobs.empty() || !alive; });
          if (!alive) break;
          if (!jobs.empty()) { j = jobs.front(); jobs.pop_front(); } }
        if (link->dead()) { alive = false; app::runOnMain([this]() { if (onGone) onGone(); }); break; }
        if (j) { j(*link); continue; }
        if (pollOn && !busy && app::now() - lastPoll > 0.4) {
          lastPoll = app::now();
          link->send("t");
          S l; std::vector<double> v;
          if (link->line(l, 800)) {
            const char* p = l.c_str(); char* e;
            for (int i = 0; i < 4; i++) { double x = strtod(p, &e); if (e == p) { v.clear(); break; } v.push_back(x); p = e; }
            if (*p && *p != '\r') v.clear();
          }
          app::runOnMain([this, v]() { if (onMeter) onMeter(v.size() == 4 ? v : std::vector<double>()); });
        }
      }
    });
  }
  void post(std::function<void(Link&)> j) { { std::lock_guard<std::mutex> g(mu); jobs.push_back(j); } cv.notify_all(); }
  void stop() {
    alive = false; cv.notify_all();
    if (link) link->close();
    if (th.joinable()) th.join();
    jobs.clear(); link.reset();
  }
};

struct Analyzer : app::Tool {
  // connection
  std::vector<serial::PortInfo> ports; int portIdx = 0; double portsT = -10;
  Device dev; bool connected = false, sim = false, connecting = false;
  S version;
  std::vector<double> meter;
  int loadOn = 0; int loadI = 500;
  // tests and runs
  int testIdx = 0;
  std::map<S, std::map<S, int>> params;   // test id → param id → value
  S label;
  std::vector<std::shared_ptr<Run>> runs;
  S show; std::set<S> cmp;
  std::shared_ptr<Run> live; std::mutex liveMu; double liveT0 = 0; bool stopReq = false;
  S statusText; int statusKind = 0;
  S renaming; S renameText;
  S calIn[4];
  float hoverX = -1; ChartHover hover; std::shared_ptr<Run> hoverRun;
  S shotRun, pngPath;

  // ================================================================ settings and stored runs
  void init() override {
    const auto& T = tests();
    S t = app::store::get("test", "load");
    for (size_t i = 0; i < T.size(); i++) if (t == T[i].id) testIdx = (int)i;
    for (auto& x : T) for (auto& p : x.params) {
      double v = app::store::getNum(S("p.") + x.id + "." + p.id, NAN);
      if (!std::isnan(v)) params[x.id][p.id] = (int)v;
    }
    loadI = (int)app::store::getNum("loadI", 500);
    loadRuns();
    refreshPorts();
    pickLast();
    dev.onMeter = [this](std::vector<double> v) { meter = v; };
    dev.onGone = [this]() { stopReq = true; closeDev(); say("The analyzer was unplugged.", 1); };
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--test") { for (size_t i = 0; i < tests().size(); i++) if (v == tests()[i].id) { testIdx = (int)i; pickLast(); } return true; }
    if (a == "--sim") { connect(true); return true; }
    if (a == "--run") { shotRun = v; return true; }
    if (a == "--demo-runs") { demoRuns(); return true; }
    if (a == "--png") { pngPath = v; return true; }
    return false;
  }
  void shutdown() override { if (connected && !sim && dev.link) dev.link->send("r"); dev.stop(); }
  const Test& test() const { return tests()[testIdx]; }
  int param(const Test& t, const Param& p) const { auto a = params.find(t.id); if (a != params.end()) { auto b = a->second.find(p.id); if (b != a->second.end()) return b->second; } return p.def; }
  void say(const S& s, int kind = 0) { statusText = s; statusKind = kind; }

  S runsFile() const { return app::prefDir() + "runs.txt"; }
  void saveRuns() {
    S o;
    for (auto& r : runs) {
      o += "run\t" + r->id + "\t" + r->test + "\t" + r->date + "\t" + (r->sim ? "1" : "0") + "\t" + r->pa + "\t" + r->pb + "\t" + r->version + "\t" + r->label + "\n";
      for (auto& x : r->rows) { for (size_t i = 0; i < x.size(); i++) o += (i ? "\t" : "") + num::str(x[i]); o += "\n"; }
      o += "end\n";
    }
    if (!app::writeText(runsFile(), o)) say("The measurements could not be stored. Save them as CSV files.", 1);
  }
  void loadRuns() {
    S t; if (!app::readText(runsFile(), t)) return;
    std::shared_ptr<Run> cur; size_t p = 0;
    while (p < t.size()) {
      size_t e = t.find('\n', p); if (e == S::npos) e = t.size();
      S l = t.substr(p, e - p); p = e + 1;
      if (l.rfind("run\t", 0) == 0) {
        std::vector<S> f; size_t q = 0;
        while (true) { size_t k = l.find('\t', q); f.push_back(l.substr(q, k == S::npos ? S::npos : k - q)); if (k == S::npos) break; q = k + 1; }
        if (f.size() < 9 || !pa::test(f[2])) { cur.reset(); continue; }
        cur = std::make_shared<Run>(); cur->id = f[1]; cur->test = f[2]; cur->date = f[3]; cur->sim = f[4] == "1"; cur->pa = f[5]; cur->pb = f[6]; cur->version = f[7]; cur->label = f[8];
      } else if (l == "end") { if (cur && !cur->rows.empty()) runs.push_back(cur); cur.reset(); }
      else if (cur) { Row r; const char* s = l.c_str(); char* x; while (*s) { double v = strtod(s, &x); if (x == s) break; r.push_back(v); s = x; while (*s == '\t') s++; } if (!r.empty()) cur->rows.push_back(r); }
    }
  }
  std::shared_ptr<Run> shownRun() const { for (auto& r : runs) if (r->id == show) return r; return live; }
  void pickLast() {
    if (connected && dev.busy) return;
    auto s = shownRun();
    if (!s || pa::test(s->test) != &test()) {
      show.clear(); live.reset();
      for (auto& r : runs) if (r->test == test().id) show = r->id;
    }
  }
  void setTest(int i) {
    testIdx = i; app::store::set("test", test().id);
    pickLast();
    for (auto it = cmp.begin(); it != cmp.end();) { bool keep = false; for (auto& r : runs) if (r->id == *it && r->test == test().id) keep = true; it = keep ? std::next(it) : cmp.erase(it); }
  }

  // ================================================================ connecting
  void refreshPorts() {
    auto old = portIdx >= 0 && portIdx < (int)ports.size() ? ports[portIdx].path : S();
    ports = serial::list(); portsT = app::now();
    portIdx = -1;
    for (size_t i = 0; i < ports.size(); i++) if (ports[i].path == old) portIdx = (int)i;
    if (portIdx < 0) { S last = app::store::get("port"); for (size_t i = 0; i < ports.size(); i++) if (ports[i].path == last) portIdx = (int)i; }
    if (portIdx < 0) for (size_t i = 0; i < ports.size(); i++) if (ports[i].vid == 0x1A86) { portIdx = (int)i; break; }
    if (portIdx < 0 && !ports.empty()) portIdx = 0;
  }
  void connect(bool simulated) {
    if (connecting || connected) return;
    S path;
    if (!simulated) {
      if (portIdx < 0 || portIdx >= (int)ports.size()) { say("No serial port found. Plug in the analyzer and choose its port.", 2); return; }
      path = ports[portIdx].path; app::store::set("port", path);
      say("Connecting \xE2\x80\xA6");
    }
    connecting = true;
    std::thread([this, simulated, path]() {
      std::shared_ptr<Link> link; S err, ver;
      if (simulated) link = std::make_shared<SimLink>();
      else { auto s = std::make_shared<SerialLink>(); if (s->open(path, err)) link = s; }
      if (link) {
        std::this_thread::sleep_for(std::chrono::milliseconds(150)); link->flush();
        S id;
        for (int k = 0; k < 2 && id != "Power Analyzer"; k++) { link->send("i"); if (!link->line(id, 1200)) id.clear(); }
        if (id != "Power Analyzer") { link->close(); link.reset(); err = "No Power Analyzer answered on this port" + (id.empty() ? S(".") : " (it said \xE2\x80\x9C" + id.substr(0, 40) + "\xE2\x80\x9D)."); }
        else { link->send("v"); if (!link->line(ver, 1000)) ver.clear(); }
      }
      app::runOnMain([this, link, err, ver, simulated]() {
        connecting = false;
        if (!link) { say(err, 2); return; }
        dev.link = link; dev.start(); connected = true; sim = simulated; version = ver; meter.clear(); loadOn = 0;
        say("Ready.");
        if (!shotRun.empty()) { S r = shotRun; shotRun.clear(); for (size_t i = 0; i < tests().size(); i++) if (r == tests()[i].id) testIdx = (int)i; start(); }
      });
    }).detach();
  }
  void closeDev() { dev.stop(); connected = false; loadOn = 0; meter.clear(); if (live && dev.busy) {} dev.busy = false; }
  void disconnect() {
    if (!connected) return;
    if (!sim && dev.link) dev.link->send("r");
    closeDev();
    say(sim ? "Simulator stopped." : "Disconnected.");
  }
  void command(const S& c, std::function<void(bool)> done) {
    dev.post([c, done](Link& l) {
      l.flush(); l.send(c);
      S r; bool ok = l.line(r, 1500) && r == "DONE";
      app::runOnMain([done, ok]() { done(ok); });
    });
  }

  // ================================================================ running a test
  void start() {
    if (!connected || dev.busy) return;
    const Test& t = test();
    std::map<S, int> p; for (auto& x : t.params) p[x.id] = std::clamp(param(t, x), x.min, x.max);
    S cmd = S(1, t.cmd) + " " + std::to_string(p["a"]) + " " + std::to_string(p.count("b") ? p["b"] : 0);
    auto run = std::make_shared<Run>();
    run->id = newId(); run->test = t.id; run->label = label; run->date = isoNow(); run->pa = std::to_string(p["a"]);
    if (p.count("b")) run->pb = std::to_string(p["b"]);
    run->sim = sim; run->version = version;
    label.clear();
    { std::lock_guard<std::mutex> g(liveMu); live = run; }
    show.clear(); dev.busy = true; stopReq = false; loadOn = 0; liveT0 = app::now();
    say(S(t.name) + " running \xE2\x80\xA6");
    int ncols = (int)t.cols.size(); S id = t.id; int a = p["a"];
    dev.post([this, run, cmd, ncols, id, a](Link& link) {
      link.flush(); link.send(cmd);
      int gap = id == "meter" ? std::max(3000, a + 2500) : id == "bat" || id == "ripple" ? 4000 : 3000;
      S err; double lastWake = 0;
      for (;;) {
        S l;
        if (!link.line(l, run->rows.empty() ? gap + 2000 : gap)) { if (link.dead()) break; err = "The analyzer stopped answering."; break; }
        if (l == "DONE") break;
        Row v; const char* s = l.c_str(); char* e; bool bad = false;
        while (*s) { double x = strtod(s, &e); if (e == s) { bad = true; break; } v.push_back(x); s = e; while (*s == '\t' || *s == ' ' || *s == '\r') s++; }
        if (bad || (int)v.size() != ncols) continue;
        { std::lock_guard<std::mutex> g(liveMu); run->rows.push_back(v); }
        if (app::now() - lastWake > 0.12) { lastWake = app::now(); app::wake(); }
      }
      app::runOnMain([this, run, err]() { finish(run, err); });
    });
  }
  void finish(std::shared_ptr<Run> run, const S& err) {
    dev.busy = false;
    const Test& t = *pa::test(run->test);
    if (!run->rows.empty()) { runs.push_back(run); show = run->id; saveRuns(); }
    { std::lock_guard<std::mutex> g(liveMu); live.reset(); }
    S d = fmtDur(app::now() - liveT0);
    if (!err.empty()) say(err + (run->rows.empty() ? "" : " The readings so far are kept."), 2);
    else if (run->rows.empty()) say(S(t.id) == "load" || S(t.id) == "eff" || S(t.id) == "ripple" ? "No readings: the voltage was already below the stop voltage, or nothing is connected." : "No readings.", 1);
    else say(S(t.name) + " done: " + std::to_string(run->rows.size()) + " readings in " + d + ".");
  }
  void stopTest() {
    if (!dev.busy || !dev.link) return;
    stopReq = true; dev.link->send("x");
    say("Stopping \xE2\x80\xA6");
  }

  // ================================================================ files
  S paramText(const Test& t, const Run& r) const {
    S o;
    for (size_t i = 0; i < t.params.size(); i++) { S n = lowerS(t.params[i].name); o += (i ? ", " : "") + n + " " + (i == 0 ? r.pa : r.pb) + " " + t.params[i].unit; }
    return o;
  }
  S fileName(const Run& r, const S& ext) const {
    const Test& t = *pa::test(r.test);
    S base = std::regex_replace(r.label.empty() ? S(t.name) : r.label, std::regex(R"([^\w\- ]+)"), "");
    size_t a = base.find_first_not_of(' '), b = base.find_last_not_of(' '); base = a == S::npos ? "" : base.substr(a, b - a + 1);
    base = lowerS(std::regex_replace(base, std::regex(R"(\s+)"), "-"));
    if (base.empty()) base = "measurement";
    S d = r.date.substr(0, 16); S dd; for (char c : d) if (c != '-' && c != ':' && c != 'T') dd += c;
    return base + "-" + dd + "." + ext;
  }
  void exportCsv(std::shared_ptr<Run> r) {
    const Test& t = *pa::test(r->test);
    S o = "# Power Analyzer: " + S(t.name) + "\n# Label: " + r->label + "\n# Date: " + r->date + "\n# Parameters: " + paramText(t, *r) + "\n";
    for (size_t i = 0; i < t.cols.size(); i++) o += (i ? "," : "") + S(t.cols[i]);
    o += "\n";
    for (auto& x : r->rows) { for (size_t i = 0; i < x.size(); i++) o += (i ? "," : "") + num::str(x[i]); o += "\n"; }
    app::saveFile({ { "CSV file", "csv" } }, fileName(*r, "csv"), [this, o](S path) {
      if (path.empty()) return;
      if (app::extLower(path) != "csv") path += ".csv";
      if (app::writeText(path, o)) say("Saved " + app::baseName(path) + "."); else app::toast("The file could not be saved.", true);
    }, "csv");
  }
  ChartStyle lightStyle(float k) const {
    ChartStyle s; s.bg = IM_COL32_WHITE; s.grid = IM_COL32(0xe7, 0xe9, 0xef, 255); s.frame = IM_COL32(0x9a, 0xa0, 0xad, 255);
    s.ink = IM_COL32(0x2b, 0x2f, 0x36, 255); s.soft = IM_COL32(0x5d, 0x64, 0x70, 255); s.cross = IM_COL32(43, 47, 54, 115); s.axis = s.soft; s.scale = k; s.dark = false;
    return s;
  }
  void exportPng(std::shared_ptr<Run> r) {
    app::saveFile({ { "PNG picture", "png" } }, fileName(*r, "png"), [this, r](S path) {
      if (path.empty()) return;
      if (app::extLower(path) != "png") path += ".png";
      writePng(r, path);
    }, "png");
  }
  void writePng(std::shared_ptr<Run> r, const S& path) {
    {
      const Test& t = *pa::test(r->test);
      std::vector<std::pair<S, S>> list; if (!r->rows.empty()) list = t.summary(r->rows);
      const float s = 2, w = 1100, h = 640, head = 54, foot = 22 + std::ceil(list.size() / 2.0f) * 22;
      S title = r->label.empty() ? S(t.name) : r->label, sub = S(t.name) + ", " + localDate(r->date);
      ChartStyle st = lightStyle(s);
      app::renderOffscreen((int)(w * s), (int)((h + head + foot) * s), [=](ImDrawList* dl) {
        dl->AddRectFilled(ImVec2(0, 0), ImVec2(w * s, (h + head + foot) * s), IM_COL32_WHITE);
        dl->AddText(app::fontBold, 20 * s, ImVec2(16 * s, 14 * s), IM_COL32(0x00, 0x50, 0x9e, 255), title.c_str());
        float sw = app::fontReg->CalcTextSizeA(14 * s, FLT_MAX, 0, sub.c_str()).x;
        dl->AddText(app::fontReg, 14 * s, ImVec2((w - 16) * s - sw, 18 * s), IM_COL32(0x5d, 0x64, 0x70, 255), sub.c_str());
        std::vector<ChartSet> sets = { { &r->rows, title, true } };
        drawChart(dl, ImVec2(0, head * s), ImVec2(w * s, h * s), st, t, sets, -1);
        for (size_t i = 0; i < list.size(); i++) {
          S l = list[i].first + ": " + list[i].second;
          dl->AddText(app::fontReg, 14 * s, ImVec2((16 + (i % 2) * (w / 2)) * s, (head + h + 12 + (i / 2) * 22) * s), IM_COL32(0x2b, 0x2f, 0x36, 255), l.c_str());
        }
      }, [this, path](const uint32_t* px, int pw, int ph) {
        bool ok = px && app::savePng(path, px, pw, ph, pw * 4);
        if (ok) say("Saved " + app::baseName(path) + "."); else app::toast("The picture could not be saved.", true);
      });
    }
  }
  void importCsv() {
    app::openFile({ { "CSV files", "csv;txt;tsv" }, { "All files", "*" } }, [this](std::vector<S> p) {
      if (p.empty()) return;
      S txt;
      if (!app::readText(p[0], txt)) { say("Cannot read " + app::baseName(p[0]) + ".", 2); return; }
      S err; auto r = parseCsv(txt, app::baseName(p[0]), err);
      if (!r) { say("Cannot read " + app::baseName(p[0]) + ": " + err, 2); return; }
      runs.push_back(r); show = r->id; saveRuns();
      for (size_t i = 0; i < tests().size(); i++) if (r->test == tests()[i].id) testIdx = (int)i;
      say("Opened " + app::baseName(p[0]) + " as " + lowerS(pa::test(r->test)->name) + " (" + std::to_string(r->rows.size()) + " readings).");
    }, false, "csv");
  }
  std::shared_ptr<Run> parseCsv(const S& txt, const S& name, S& err) {
    const Test* t = nullptr; S lbl, date, pa_ = "?", pb_; bool haveP = false; std::vector<Row> rows;
    static std::regex rT(R"(^#\s*Power Analyzer:\s*(.+)$)"), rL(R"(^#\s*Label:\s*(.*)$)"), rD(R"(^#\s*Date:\s*(.*)$)"), rP(R"(^#\s*Parameters:\s*(.*)$)"), rN(R"(-?\d+)");
    size_t p = 0;
    while (p < txt.size()) {
      size_t e = txt.find('\n', p); if (e == S::npos) e = txt.size();
      S l = txt.substr(p, e - p); p = e + 1;
      if (!l.empty() && l.back() == '\r') l.pop_back();
      std::smatch m;
      auto trim = [](S s) { size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t"); return a == S::npos ? S() : s.substr(a, b - a + 1); };
      if (std::regex_match(l, m, rT)) { S n = trim(m[1]); for (auto& x : tests()) if (n == x.name) t = &x; }
      else if (std::regex_match(l, m, rL)) lbl = trim(m[1]);
      else if (std::regex_match(l, m, rD)) date = trim(m[1]);
      else if (std::regex_match(l, m, rP)) {
        S s = m[1]; std::vector<S> nums;
        for (std::sregex_iterator it(s.begin(), s.end(), rN), end; it != end; ++it) nums.push_back(it->str());
        if (!nums.empty()) { pa_ = nums[0]; haveP = true; if (nums.size() > 1) pb_ = nums[1]; }
      } else if (!trim(l).empty() && l[0] != '#') {
        Row v; S s = trim(l); bool ok = true; size_t q = 0;
        while (q < s.size()) {
          size_t k = s.find_first_of(",; \t", q); S tok = s.substr(q, k == S::npos ? S::npos : k - q);
          if (!tok.empty()) { char* x; double d = strtod(tok.c_str(), &x); if (*x) { ok = false; break; } v.push_back(d); }
          if (k == S::npos) break; q = k + 1;
        }
        if (ok && v.size() >= 2) rows.push_back(v);
      }
    }
    if (rows.empty()) { err = "no readings found"; return nullptr; }
    if (!t) t = guess(rows);
    std::vector<Row> keep; for (auto& r : rows) if (r.size() == t->cols.size()) keep.push_back(r);
    if (keep.empty()) { err = "no readings found"; return nullptr; }
    auto r = std::make_shared<Run>();
    r->id = newId(); r->test = t->id; r->label = lbl.empty() ? (name.rfind('.') != S::npos ? name.substr(0, name.rfind('.')) : name) : lbl;
    r->date = date.empty() ? isoNow() : date; r->rows = keep;
    if (haveP) { r->pa = pa_; r->pb = pb_; } else { r->pa = "?"; r->pb = t->params.size() > 1 ? "?" : ""; }
    return r;
  }
  // files of the Python program have no header: guess the test from the columns
  const Test* guess(const std::vector<Row>& rows) {
    size_t n = rows[0].size();
    if (n == 2) return pa::test("ripple");
    if (n == 4) return rows.back()[3] > 0 || rows[0][0] == 0 ? pa::test("bat") : pa::test("cal");
    bool inc = true; for (size_t i = 1; i < rows.size(); i++) if (rows[i][0] < rows[i - 1][0]) inc = false;
    bool notPower = true; for (auto& r : rows) if (!(std::fabs(r[2] - r[0] * r[1] / 1000) > 50 || r[0] < 100)) notPower = false;
    if (inc && rows[0][0] < 50 && rows.size() > 20 && notPower) return rows.back()[0] <= 1200 ? pa::test("reg") : pa::test("meter");
    size_t pl = 0; for (auto& r : rows) if (std::fabs(r[2] - r[0] * r[1] / 1000) <= std::max(5.0, r[2] * 0.06)) pl++;
    return pl > rows.size() * 0.7 ? pa::test("load") : pa::test("eff");
  }
  // test option: a few measurements from the simulator's models, without waiting
  void demoRuns() {
    for (const char* id : { "load", "eff", "bat" }) {
      SimLink s; const Test* t = pa::test(id);
      S cmd = S(1, t->cmd) + (S(id) == "bat" ? " 1500 3000" : " 3000 2900");
      s.send(cmd);
      auto r = std::make_shared<Run>(); r->id = newId(); r->test = id; r->date = isoNow(); r->sim = true;
      r->pa = S(id) == "bat" ? "1500" : "3000"; r->pb = S(id) == "bat" ? "3000" : "2900";
      r->label = S(id) == "load" ? "USB charger 5 V 2 A" : S(id) == "eff" ? "12 V to 5 V converter" : "Li-ion cell 2200 mAh";
      S l;
      while (s.line(l, S(id) == "bat" ? 4000 : 3000) && l != "DONE") {
        Row v; const char* p = l.c_str(); char* e; while (*p) { double x = strtod(p, &e); if (e == p) break; v.push_back(x); p = e; while (*p == '\t') p++; }
        if (v.size() == t->cols.size()) r->rows.push_back(v);
      }
      s.close();
      if (!r->rows.empty()) runs.push_back(r);
    }
    for (auto& r : runs) if (r->test == test().id) show = r->id;
  }

  // ================================================================ UI
  void menuFile() override {
    auto r = shownRun();
    if (ImGui::MenuItem("Open CSV\xE2\x80\xA6", "Ctrl+O")) importCsv();
    if (ImGui::MenuItem("Save as CSV\xE2\x80\xA6", "Ctrl+S", false, r && !r->rows.empty() && r != live)) exportCsv(r);
    if (ImGui::MenuItem("Save as picture\xE2\x80\xA6", nullptr, false, r && !r->rows.empty() && r != live)) exportPng(r);
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Analyzer")) {
      if (ImGui::MenuItem(connected && !sim ? "Disconnect" : "Connect", nullptr, false, !dev.busy && !connecting && !(connected && sim))) { if (connected) disconnect(); else connect(false); }
      if (ImGui::MenuItem(connected && sim ? "Stop simulator" : "Simulator", nullptr, false, !dev.busy && !connecting && !(connected && !sim))) { if (connected) disconnect(); else connect(true); }
      ImGui::Separator();
      if (ImGui::MenuItem("Start test", "F5", false, connected && !dev.busy)) start();
      if (ImGui::MenuItem("Stop test", "Esc", false, dev.busy && test().stop)) stopTest();
      if (ImGui::MenuItem("Switch the load off", nullptr, false, connected && !dev.busy && loadOn)) command("r", [this](bool ok) { if (ok) loadOn = 0; else say("The analyzer did not confirm \xE2\x80\x9Cr\xE2\x80\x9D.", 2); });
      ImGui::Separator();
      if (ImGui::BeginMenu("Test", !dev.busy)) {
        for (size_t i = 0; i < tests().size(); i++) if (ImGui::MenuItem(tests()[i].name, nullptr, (int)i == testIdx)) setTest((int)i);
        ImGui::EndMenu();
      }
      ImGui::EndMenu();
    }
  }
  void wiring(const Wiring& w) {
    const auto& th = app::theme();
    struct R { const char* term; const char* text; bool in; };
    std::vector<R> rows = w.cal ? std::vector<R>{ { "TEST-IN", "from PWR-OUT through the ammeter, voltmeter across", true }, { "PWR-OUT", "to TEST-IN through the ammeter", false }, { "PWR-IN", "Power supply", true } }
                                : std::vector<R>{ { "TEST-IN", w.test, true }, { "PWR-OUT", w.out, false }, { "PWR-IN", w.in, true } };
    float W = ImGui::GetContentRegionAvail().x, k = W / 300, H = (3 * 36 + 4) * k;
    ImVec2 o = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    auto P = [&](float x, float y) { return ImVec2(o.x + x * k, o.y + y * k); };
    dl->AddRectFilled(P(1, 1), P(79, H / k - 1), th.surface2, 6 * k);
    dl->AddRect(P(1, 1), P(79, H / k - 1), th.inkSoft, 6 * k);
    ImU32 acc = th.accent, accBg = ui::alpha(th.accent, th.dark ? 0.18f : 0.09f);
    for (int i = 0; i < 3; i++) {
      float y = 4 + i * 36 + 16; bool on = rows[i].text != nullptr;
      ImGui::PushFont(app::fontBold, 11 * k / ui::s(1));
      ImVec2 ts = ImGui::CalcTextSize(rows[i].term);
      dl->AddText(ImVec2(P(40, y).x - ts.x / 2, P(40, y).y - ts.y / 2), th.ink, rows[i].term);
      ImGui::PopFont();
      dl->AddCircleFilled(P(79, y), 4 * k, on ? acc : th.line);
      if (on) {
        dl->AddLine(P(84, y), P(122, y), acc, 2 * k);
        if (rows[i].in) dl->AddTriangleFilled(P(84, y), P(92, y - 5), P(92, y + 5), acc);
        else dl->AddTriangleFilled(P(122, y), P(114, y - 5), P(114, y + 5), acc);
        dl->AddRectFilled(P(124, y - 14), P(298, y + 14), accBg, 5 * k);
        dl->AddRect(P(124, y - 14), P(298, y + 14), acc, 5 * k);
        S txt = rows[i].text; std::vector<S> lines;
        if (txt.size() > 30) { size_t sp = txt.rfind(' ', 30); lines = { txt.substr(0, sp), txt.substr(sp + 1) }; } else lines = { txt };
        float fs = (lines.size() > 1 ? 10 : 11.5f) * k;
        for (size_t q = 0; q < lines.size(); q++) {
          ImVec2 s2 = app::fontReg->CalcTextSizeA(fs, FLT_MAX, 0, lines[q].c_str());
          float yy = y + (lines.size() > 1 ? (q ? 6 : -6) : 0);
          dl->AddText(app::fontReg, fs, ImVec2(P(211, yy).x - s2.x / 2, P(211, yy).y - s2.y / 2), th.dark ? th.ink : th.accentDark, lines[q].c_str());
        }
      } else {
        ImVec2 s2 = app::fontReg->CalcTextSizeA(11 * k, FLT_MAX, 0, "not connected");
        dl->AddText(app::fontReg, 11 * k, ImVec2(P(124, y).x, P(124, y).y - s2.y / 2), th.inkSoft, "not connected");
      }
    }
    ImGui::Dummy(ImVec2(W, H));
  }
  void meterBlock(const char* title, const char* sub, int ci, int cu) {
    const auto& th = app::theme();
    bool v = meter.size() == 4;
    double u = v ? meter[cu] : 0, i = v ? meter[ci] : 0, p = u * i / 1000;
    ImGui::BeginGroup();
    ImGui::PushFont(app::fontBold, 13); ImGui::TextUnformatted(title); ImGui::PopFont();
    ImGui::SameLine(); ImGui::PushFont(app::fontReg, 11.5f); ImGui::TextDisabled("%s", sub); ImGui::PopFont();
    auto val = [&](S t, const char* unit) {
      ImGui::PushFont(app::fontBold, 22);
      ImGui::PushStyleColor(ImGuiCol_Text, app::col4(v ? th.ink : th.inkSoft));
      ImGui::TextUnformatted(t.c_str());
      ImGui::PopStyleColor(); ImGui::PopFont();
      ImGui::SameLine(0, ui::s(4));
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ui::s(7));
      ImGui::TextDisabled("%s", unit);
    };
    S dash = "\xE2\x80\x93";
    val(v ? num::fixed(u / 1000, 3) : dash, "V");
    if (v && i >= 1000) val(num::fixed(i / 1000, 3), "A"); else val(v ? num::str(num::jsRound(i)) : dash, "mA");
    if (v && p >= 1000) val(num::fixed(p / 1000, 2), "W"); else val(v ? num::str(num::jsRound(p)) : dash, v ? "mW" : "W");
    ImGui::EndGroup();
  }
  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(330);
    ui::section("Analyzer", true);
    {   // connection state
      ImVec2 p = ImGui::GetCursorScreenPos(); float r = ui::s(5);
      ImU32 c = connected ? (dev.busy ? th.warn : th.ok) : connecting ? th.warn : th.line;
      ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + r, p.y + ImGui::GetTextLineHeight() / 2 + 1), r, c);
      ImGui::SetCursorScreenPos(ImVec2(p.x + 3 * r, p.y));
      S t = connected ? (sim ? S("Simulated analyzer") : S("Power Analyzer")) + (version.empty() ? "" : ", firmware " + version) : connecting ? "Connecting \xE2\x80\xA6" : "Not connected";
      ImGui::TextUnformatted(t.c_str());
    }
    if (!connected) {
      if (app::now() - portsT > 2 && !connecting) refreshPorts();
      std::vector<S> names; for (auto& p : ports) names.push_back(p.label());
      if (names.empty()) names.push_back("No serial port found");
      int idx = std::max(0, portIdx);
      ImGui::BeginDisabled(ports.empty() || connecting);
      if (ui::combo("Serial port", idx, names, -1)) portIdx = idx;
      ImGui::EndDisabled();
    }
    float bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
    ImGui::BeginDisabled(dev.busy || connecting || (connected && sim) || (!connected && ports.empty()));
    if (ui::button(connected && !sim ? "Disconnect" : "Connect", true, bw)) { if (connected) disconnect(); else connect(false); }
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(8));
    ImGui::BeginDisabled(dev.busy || connecting || (connected && !sim));
    if (ui::button(connected && sim ? "Stop simulator" : "Simulator", false, bw)) { if (connected) disconnect(); else connect(true); }
    ImGui::EndDisabled();
    ui::tooltip("A simulated analyzer with a USB charger, a DC/DC converter and a battery");
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    float half = (ImGui::GetContentRegionAvail().x - ui::s(12)) / 2;
    ImGui::BeginChild("m1", ImVec2(half, ui::s(118)), 0, ImGuiWindowFlags_NoScrollbar); meterBlock("Load", "TEST-IN", 0, 1); ImGui::EndChild();
    ImGui::SameLine(0, ui::s(12));
    ImGui::BeginChild("m2", ImVec2(half, ui::s(118)), 0, ImGuiWindowFlags_NoScrollbar); meterBlock("Supply", "PWR-IN \xE2\x86\x92 OUT", 2, 3); ImGui::EndChild();
    ui::subheading("Constant load");
    {
      float aw = ImGui::GetContentRegionAvail().x, b1 = ui::s(86), b2 = ui::s(48), fw = aw - b1 - b2 - 2 * ui::s(6);
      double v = loadI;
      if (ui::number("##load", v, 17, 5000, 500, "mA", fw)) { loadI = (int)v; app::store::setNum("loadI", loadI); }
      ImGui::SameLine(0, ui::s(6));
      ImGui::BeginDisabled(!connected || dev.busy);
      if (ui::button("Switch on", false, b1)) { int i = loadI; command("s " + std::to_string(i), [this, i](bool ok) { if (ok) { loadOn = i; say(""); } else say("The analyzer did not confirm \xE2\x80\x9Cs " + std::to_string(i) + "\xE2\x80\x9D.", 2); }); }
      ImGui::SameLine(0, ui::s(6));
      if (ui::button("Off", false, b2)) command("r", [this](bool ok) { if (ok) loadOn = 0; else say("The analyzer did not confirm \xE2\x80\x9Cr\xE2\x80\x9D.", 2); });
      ImGui::EndDisabled();
    }
    if (loadOn) ui::rich("<warn>Load on: " + std::to_string(loadOn) + " mA. Switch it off before you change the wiring.</warn>", 0, 13);
    else if (connected) ui::note("Load off.");

    ui::section("Test");
    const Test& t = test();
    std::vector<S> names; for (auto& x : tests()) names.push_back(x.name);
    int ti = testIdx;
    ImGui::BeginDisabled(dev.busy);
    if (ui::combo("##test", ti, names, -1)) setTest(ti);
    ImGui::EndDisabled();
    ui::note(S(t.info) + " Duration: " + t.duration + ".");
    wiring(t.wiring);
    ImGui::BeginDisabled(dev.busy);
    ui::beginFields(ui::s(130));
    for (auto& p : t.params) {
      ui::nextField();
      double v = param(t, p);
      if (ui::number(p.name, v, p.min, p.max, p.def, p.unit)) { params[t.id][p.id] = (int)v; app::store::setNum(S("p.") + t.id + "." + p.id, v); }
    }
    ui::endFields();
    ui::field("Label for the chart", label, nullptr, -1, false, "e.g. USB charger 5 V 2 A");
    if (label.size() > 60) label.resize(60);
    ImGui::EndDisabled();
    if (S(t.id) == "cal") calibrationPanel();
    float sw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
    ImGui::BeginDisabled(!connected || dev.busy);
    if (ui::button("Start test", true, t.stop ? sw : -1)) start();
    ImGui::EndDisabled();
    if (t.stop) {
      ImGui::SameLine(0, ui::s(8));
      ImGui::BeginDisabled(!dev.busy);
      if (ui::button("Stop", false, sw)) stopTest();
      ImGui::EndDisabled();
    }
    S st = statusText;
    if (dev.busy) {
      size_t n; { std::lock_guard<std::mutex> g(liveMu); n = live ? live->rows.size() : 0; }
      st = S(t.name) + " running: " + std::to_string(n) + " readings, " + fmtDur(app::now() - liveT0) + (stopReq ? " (stopping \xE2\x80\xA6)" : "");
      app::wakeAfter(0.5);
    }
    if (!st.empty()) { const char* tag = dev.busy ? "soft" : statusKind == 2 ? "bad" : statusKind == 1 ? "warn" : "soft"; ui::rich(S("<") + tag + ">" + esc(st) + "</" + tag + ">", 0, 13); }
    ui::endSidebar();
  }
  static S esc(const S& s) { S o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }
  void calibrationPanel() {
    ui::note("Readings of your multimeter during the calibration:");
    const char* lab[4] = { "Load current", "Load voltage", "Supply current", "Supply voltage" };
    const char* unit[4] = { "mA", "mV", "mA", "mV" };
    ui::beginFields(ui::s(130));
    for (int i = 0; i < 4; i++) { ui::nextField(); ImGui::PushID(i); ui::field(lab[i], calIn[i], unit[i]); ImGui::PopID(); }
    ui::endFields();
    auto run = shownRun();
    S out;
    if (!run || run->test != "cal" || run->rows.empty()) out = "Run the calibration first, then enter what your multimeter showed.";
    else {
      const Row& l = run->rows.back();
      out = "Averages of the analyzer: "; for (size_t i = 0; i < l.size(); i++) out += (i ? " / " : "") + num::str(l[i]);
      double m[4]; bool any = false;
      for (int i = 0; i < 4; i++) { char* e; m[i] = strtod(calIn[i].c_str(), &e); if (e == calIn[i].c_str()) m[i] = NAN; else any = true; }
      if (!any) out += "\nEnter the multimeter readings to get the calibration factors.";
      else {
        out += "\n\nPut these lines into PowerAnalyzer.ino:\n";
        const char* nm[4] = { "ILCAL1", "ULCAL1", "ILCAL2", "ULCAL2" };
        for (int i = 0; i < 4; i++) if (!std::isnan(m[i]) && l[i]) out += S("#define ") + nm[i] + "      " + num::fixed(m[i] / l[i], 4) + "\n";
        out += "\n(The factors assume the firmware was built with all of them set to 1.)";
      }
    }
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(app::theme().code));
    ImGui::BeginChild("calout", ImVec2(0, 0), ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PushFont(app::fontMono, 12.5f); ImGui::PushTextWrapPos(0); ImGui::TextUnformatted(out.c_str()); ImGui::PopTextWrapPos(); ImGui::PopFont();
    if (out.find("#define") != S::npos && ui::link("Copy")) ImGui::SetClipboardText(out.c_str());
    ImGui::EndChild();
    ImGui::PopStyleColor();
  }
  S keyResult(const Run& r) const {
    const Test* t = pa::test(r.test);
    if (!t || r.rows.empty()) return "";
    auto s = t->summary(r.rows);
    return t->keyResult < (int)s.size() ? s[t->keyResult].first + ": " + s[t->keyResult].second : "";
  }
  void chartPanel() {
    const auto& th = app::theme();
    std::shared_ptr<Run> main;
    { std::lock_guard<std::mutex> g(liveMu); main = live && dev.busy ? live : nullptr; }
    if (!main) main = shownRun();
    const Test& t = main ? *pa::test(main->test) : test();
    // toolbar: title and sub line, CSV and picture
    ui::beginToolbar();
    ImGui::PushFont(app::fontBold, 15);
    ImGui::TextUnformatted(main && !main->label.empty() ? main->label.c_str() : t.name);
    ImGui::PopFont();
    ImGui::SameLine(0, ui::s(10));
    S sub = main ? S(t.name) + " \xC2\xB7 " + paramText(t, *main) + " \xC2\xB7 " + localDate(main->date) + (main->sim ? " \xC2\xB7 simulator" : "")
                 : connected ? "Choose a test and start it." : "Connect the analyzer, or try the simulator, and start a test.";
    ImGui::TextDisabled("%s", sub.c_str());
    bool can = main && main != live && !main->rows.empty();
    float bw = ui::s(64), bw2 = ui::s(80);
    ImGui::SameLine(std::max(ImGui::GetCursorPosX() + ui::s(10), ImGui::GetWindowContentRegionMax().x - bw - bw2 - ui::s(14)));
    ImGui::BeginDisabled(!can);
    if (ui::button("CSV", false, bw)) exportCsv(main);
    ui::tooltip("Save the readings as CSV file");
    ImGui::SameLine(0, ui::s(6));
    if (ui::button("Picture", false, bw2)) exportPng(main);
    ui::tooltip("Save the chart with the results as picture");
    ImGui::EndDisabled();
    ui::endToolbar();
    // the sets
    std::vector<std::shared_ptr<Run>> setRuns;
    if (main) setRuns.push_back(main);
    for (auto& r : runs) if (cmp.count(r->id) && r != main && r->test == t.id) setRuns.push_back(r);
    std::unique_lock<std::mutex> g(liveMu);   // the live run grows in the worker thread
    std::vector<ChartSet> sets;
    for (size_t i = 0; i < setRuns.size(); i++) sets.push_back({ &setRuns[i]->rows, setRuns[i]->label.empty() ? S(pa::test(setRuns[i]->test)->name) : setRuns[i]->label, i == 0 });
    // runs panel height
    float avail = ImGui::GetContentRegionAvail().y;
    float runsH = std::min(ui::s(250), std::max(ui::s(150), avail * 0.32f));
    std::vector<std::pair<S, S>> summary;
    if (main && !main->rows.empty()) summary = t.summary(main->rows);
    int cols = 2; float colW = 0;
    float pad = ui::s(16);
    float sumH = summary.empty() ? 0 : ((summary.size() + cols - 1) / cols) * ui::s(40) + ui::s(8);
    float legendH = sets.size() > 1 ? ui::s(24) : 0;
    ImVec2 o = ImGui::GetCursorScreenPos(); float W = ImGui::GetContentRegionAvail().x;
    float chartH = std::max(ui::s(200), avail - runsH - sumH - legendH - ui::s(12));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // legend
    if (legendH > 0) {
      float x = o.x + pad, y = o.y + ui::s(6);
      for (size_t i = 0; i < sets.size(); i++) {
        ImU32 c = rgb(seriesColor(PALETTE[i % 8], th.dark));
        dl->AddLine(ImVec2(x, y + ui::s(7)), ImVec2(x + ui::s(16), y + ui::s(7)), c, ui::s(3));
        dl->AddText(ImVec2(x + ui::s(22), y), th.ink, sets[i].name.c_str());
        x += ui::s(30) + ImGui::CalcTextSize(sets[i].name.c_str()).x;
      }
      if (t.y.size() > 1) {
        S l = S("solid: ") + t.y[0].label + ", dashed: " + t.y[1].label;
        dl->AddText(ImVec2(x + ui::s(8), y), th.inkSoft, l.c_str());
      }
    }
    ImVec2 co(o.x + pad, o.y + legendH), cs(W - 2 * pad, chartH);
    ImGui::SetCursorScreenPos(co);
    ImGui::InvisibleButton("##chart", cs);
    bool hov = ImGui::IsItemHovered();
    ChartStyle st;
    st.bg = th.surface; st.grid = th.dark ? IM_COL32(0x33, 0x37, 0x40, 255) : IM_COL32(0xe7, 0xe9, 0xef, 255); st.frame = th.dark ? IM_COL32(0x5a, 0x60, 0x6c, 255) : IM_COL32(0x9a, 0xa0, 0xad, 255);
    st.ink = th.ink; st.soft = th.inkSoft; st.cross = ui::alpha(th.ink, 0.45f); st.scale = ui::s(1); st.dark = th.dark;
    dl->AddRectFilled(co, ImVec2(co.x + cs.x, co.y + cs.y), th.surface, ui::s(6));
    hover = drawChart(dl, co, cs, st, t, sets, hov ? ImGui::GetIO().MousePos.x - co.x : -1);
    hoverRun = hover.row >= 0 ? main : nullptr;
    if (hover.row >= 0) hoverRow = (*sets[0].rows)[hover.row];
    g.unlock();
    // summary
    float y = co.y + cs.y + ui::s(8);
    if (!summary.empty()) {
      colW = (W - 2 * pad) / cols;
      for (size_t i = 0; i < summary.size(); i++) {
        float x = co.x + (i % cols) * colW, yy = y + (i / cols) * ui::s(40);
        ImGui::PushFont(app::fontReg, 12.5f); dl->AddText(ImVec2(x, yy), th.inkSoft, summary[i].first.c_str()); ImGui::PopFont();
        ImGui::PushFont(app::fontBold, 15); dl->AddText(ImVec2(x, yy + ui::s(16)), th.ink, summary[i].second.c_str()); ImGui::PopFont();
      }
      if (main && !main->input.empty()) {}
    }
    ImGui::SetCursorScreenPos(ImVec2(o.x, y + sumH));
    runsPanel(runsH, t);
  }
  Row hoverRow;
  void runsPanel(float h, const Test& shownTest) {
    const auto& th = app::theme();
    ImVec2 p0 = ImGui::GetCursorScreenPos(); float W = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddLine(p0, ImVec2(p0.x + W, p0.y), th.line);
    float pad = ui::s(16);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, p0.y + ui::s(8)));
    ImGui::PushFont(app::fontBold, 15); ImGui::TextUnformatted("Measurements"); ImGui::PopFont();
    ImGui::SameLine(0, ui::s(12));
    ImGui::TextDisabled("Click a measurement to show it. Tick others of the same test to draw them into the same chart.");
    float bx = p0.x + W - pad - ui::s(100) - ui::s(90) - ui::s(6);
    ImGui::SameLine(); ImGui::SetCursorScreenPos(ImVec2(bx, p0.y + ui::s(4)));
    if (ui::button("Open CSV\xE2\x80\xA6", false, ui::s(100))) importCsv();
    ui::tooltip("Open a CSV file of this program, the browser version or the Python program");
    ImGui::SameLine(0, ui::s(6));
    ImGui::BeginDisabled(dev.busy || runs.empty());
    if (ui::button("Delete all", false, ui::s(90)))
      app::confirm("Delete all measurements?", "All " + std::to_string(runs.size()) + " stored measurements will be deleted. Save the ones you need as CSV first.", "Delete", [this]() { runs.clear(); cmp.clear(); show.clear(); saveRuns(); });
    ImGui::EndDisabled();
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, p0.y + ui::s(40)));
    ImGui::BeginChild("runs", ImVec2(W - 2 * pad, h - ui::s(44)), 0);
    if (runs.empty()) ImGui::TextDisabled("No measurements yet.");
    auto shown = shownRun();
    std::shared_ptr<Run> del;
    for (int i = (int)runs.size() - 1; i >= 0; i--) {
      auto r = runs[i]; const Test& rt = *pa::test(r->test);
      bool same = &rt == &shownTest, on = shown && r->id == shown->id;
      ImGui::PushID(r->id.c_str());
      ImVec2 a = ImGui::GetCursorScreenPos(); float rw = ImGui::GetContentRegionAvail().x, rh = ui::s(40);
      if (on) dl = ImGui::GetWindowDrawList(), dl->AddRectFilled(a, ImVec2(a.x + rw, a.y + rh), ui::alpha(th.accent, th.dark ? 0.22f : 0.12f), ui::s(4));
      else ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, a.y + rh), ImVec2(a.x + rw, a.y + rh), th.line);
      ImGui::SetCursorScreenPos(ImVec2(a.x + ui::s(6), a.y + (rh - ImGui::GetFrameHeight()) / 2));
      bool c = on || (same && cmp.count(r->id));
      ImGui::BeginDisabled(on || !same || dev.busy);
      if (ImGui::Checkbox("##cmp", &c)) { if (c) cmp.insert(r->id); else cmp.erase(r->id); }
      ImGui::EndDisabled();
      ui::tooltip(same ? "Draw into the chart" : "Only measurements of the same test can be compared");
      ImGui::SameLine(0, ui::s(10));
      float nameX = ImGui::GetCursorPosX(), y0 = a.y + ui::s(3);
      float nameW = rw * 0.34f;
      ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, y0));
      if (renaming == r->id) {
        ImGui::SetNextItemWidth(nameW);
        if (ImGui::IsWindowAppearing() || renameFocus) { ImGui::SetKeyboardFocusHere(); renameFocus = false; }
        bool enter = ImGui::InputText("##ren", &renameText, ImGuiInputTextFlags_EnterReturnsTrue);
        if (enter || (ImGui::IsItemDeactivated() && !ImGui::IsKeyPressed(ImGuiKey_Escape))) { r->label = renameText.substr(0, 60); renaming.clear(); saveRuns(); }
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) renaming.clear();
      } else {
        ImVec2 np = ImGui::GetCursorScreenPos();
        ImGui::PushClipRect(np, ImVec2(np.x + nameW, np.y + rh), true);
        ImGui::PushFont(app::fontBold, 14); ImGui::TextUnformatted((r->label.empty() ? S(rt.name) : r->label).c_str()); ImGui::PopFont();
        ImGui::SetCursorScreenPos(ImVec2(np.x, np.y + ui::s(18)));
        ImGui::PushFont(app::fontReg, 12); ImGui::TextDisabled("%s%s", localDate(r->date).c_str(), r->sim ? " \xC2\xB7 simulator" : ""); ImGui::PopFont();
        ImGui::PopClipRect();
      }
      (void)nameX;
      float tx = a.x + ui::s(36) + nameW + ui::s(10);
      ImGui::GetWindowDrawList()->AddText(ImVec2(tx, a.y + (rh - ImGui::GetFontSize()) / 2), th.inkSoft, rt.shortName);
      S key = keyResult(*r);
      float kx = tx + ui::s(90), actW = ui::s(150);
      ImGui::PushClipRect(ImVec2(kx, a.y), ImVec2(a.x + rw - actW - ui::s(8), a.y + rh), true);
      ImGui::GetWindowDrawList()->AddText(ImVec2(kx, a.y + (rh - ImGui::GetFontSize()) / 2), th.ink, key.c_str());
      ImGui::PopClipRect();
      ImGui::SetCursorScreenPos(ImVec2(a.x + rw - actW, a.y + (rh - ImGui::GetFrameHeight()) / 2));
      ImGui::BeginDisabled(dev.busy);
      if (ui::button("Rename", false, ui::s(68))) { renaming = r->id; renameText = r->label; renameFocus = true; }
      ImGui::SameLine(0, ui::s(4));
      if (ui::button("CSV", false, ui::s(44))) exportCsv(r);
      ImGui::SameLine(0, ui::s(4));
      if (ui::button("\xC3\x97", false, ui::s(28))) del = r;
      ui::tooltip("Delete");
      ImGui::EndDisabled();
      // a click elsewhere on the row shows it
      ImGui::SetCursorScreenPos(a);
      ImGui::Dummy(ImVec2(rw, rh + ui::s(2)));
      if (ImGui::IsMouseHoveringRect(a, ImVec2(a.x + rw, a.y + rh)) && ImGui::IsWindowHovered() && ImGui::IsMouseReleased(0) && !ImGui::IsAnyItemHovered() && !ImGui::IsAnyItemActive() && !dev.busy && renaming != r->id) {
        show = r->id; { std::lock_guard<std::mutex> g(liveMu); live.reset(); }
        for (size_t k = 0; k < tests().size(); k++) if (r->test == tests()[k].id && (int)k != testIdx) { testIdx = (int)k; app::store::set("test", r->test); }
        for (auto it = cmp.begin(); it != cmp.end();) { bool keep = false; for (auto& x : runs) if (x->id == *it && x->test == r->test) keep = true; it = keep ? std::next(it) : cmp.erase(it); }
      }
      ImGui::PopID();
    }
    ImGui::EndChild();
    if (del) {
      app::confirm("Delete the measurement?", "\xE2\x80\x9C" + esc(del->label.empty() ? S(pa::test(del->test)->name) : del->label) + "\xE2\x80\x9D will be deleted.", "Delete", [this, del]() {
        runs.erase(std::remove(runs.begin(), runs.end(), del), runs.end()); cmp.erase(del->id);
        if (show == del->id) show.clear();
        saveRuns();
      });
    }
  }
  bool renameFocus = false;
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) importCsv();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) { auto r = shownRun(); if (r && r != live && !r->rows.empty()) exportCsv(r); }
    if (!io.WantTextInput) {
      if (ImGui::IsKeyPressed(ImGuiKey_F5, false) && connected && !dev.busy) start();
      if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && dev.busy && test().stop) stopTest();
    }
    if (dev.busy) app::animate();
    if (!pngPath.empty() && shownRun()) { writePng(shownRun(), pngPath); pngPath.clear(); }
    sidebar();
    ui::beginView();
    chartPanel();
    ui::endView();
  }
  void status() override {
    if (hover.row >= 0 && hoverRun) {
      const Test& t = *pa::test(hoverRun->test); const Row& row = hoverRow;
      S o;
      if (t.x.c >= 0) o += S(t.x.label) + " " + num::str(std::stod(num::fixed(row[t.x.c] * t.x.scale * hover.xf, t.x.time ? 2 : 0))) + " " + hover.xu;
      else o += "Reading " + std::to_string(hover.row + 1);
      for (auto& s : t.y) o += "   " + S(s.label) + " " + num::str(std::stod(num::fixed(row[s.c] * s.scale, S(s.unit) == "V" ? 3 : S(s.unit) == "%" ? 1 : S(s.unit) == "W" ? 2 : 0))) + " " + s.unit;
      if (S(t.id) == "load" || S(t.id) == "eff") o += "   Power " + fmtW(row[0] * row[1] / 1000);
      if (S(t.id) == "bat") o += "   Capacity " + num::str(row[3]) + " mAh";
      ImGui::TextUnformatted(o.c_str());
      return;
    }
    S s = connected ? (sim ? "Simulated analyzer" : "Power Analyzer on " + (portIdx >= 0 && portIdx < (int)ports.size() ? ports[portIdx].path : S())) : "Not connected";
    ImGui::Text("%s  \xC2\xB7  %d measurements stored", s.c_str(), (int)runs.size());
  }
  void help() override {
    ui::rich("<b>Power Analyzer</b> is the control program for the ATtiny814 Power Analyzer, an electronic load with two power sensors: live readings, "
             "a constant current load and the automatic tests of power supplies, DC/DC converters and batteries, with charts that can be compared and saved.<br><br>"
             "\xE2\x80\xA2 Choose the serial port of the analyzer and connect. The CH330N/CH340N needs no driver on current Windows, macOS and Linux versions; "
             "on Linux the user must be in the <code>dialout</code> group. Close other serial monitors first.<br>"
             "\xE2\x80\xA2 The analyzer takes up to 26 V, 5 A and 25 W on the load. It switches the load off by itself when the power or the heat sink temperature is too high. Use a good heat sink with a fan.<br>"
             "\xE2\x80\xA2 All terminals and USB share one ground. A USB isolator between the analyzer and the computer prevents ground loops.<br>"
             "\xE2\x80\xA2 The load cannot go below about 17 mA. Load, efficiency and ripple tests stop by themselves at the maximum current or the stop voltage; "
             "the battery test and the multimeter can be stopped at any time (Esc).<br>"
             "\xE2\x80\xA2 Measurements are kept by the program. Save them as CSV files to keep them for good; CSV files of the browser version and of the Python program can be opened too.<br>"
             "\xE2\x80\xA2 The simulator behaves like the firmware with a USB charger on TEST-IN, a 12 V to 5 V converter for the efficiency test and a lithium-ion cell "
             "for the battery test (which runs much faster than real time).");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "power-analyzer"; cfg.exe = "poweranalyzer"; cfg.title = "Power Analyzer"; cfg.bin = "PowerAnalyzer"; cfg.version = PT_VERSION;
  cfg.about = "Control program for the ATtiny814 Power Analyzer: live readings, constant load and automatic tests with charts.";
  cfg.w = 1320; cfg.h = 880;
  static Analyzer tool;
  return app::run(cfg, tool, argc, argv);
}
