// Interactive BOM: the bill of materials next to a picture of the board, for soldering by hand
#include "app.h"
#include "ui.h"
#include "num.h"
#include "http.h"
#include "zipio.h"
#include "gerber.h"
#include "ibom.h"
#include "imgui_stdlib.h"
#include <thread>
#include <mutex>
#include <memory>
#include <regex>
#include <set>
#include <ctime>
#include <cmath>
#include <algorithm>
#include <SDL3/SDL_filesystem.h>
#include <array>
#include <utility>

typedef std::string S;

namespace {

const char* TRY[] = { "wagiminator/CH552-USB-OLED", "wagiminator/CH32X035-USB-PD-Adapter", "wagiminator/ATtiny814-Power-Analyzer" };
const char* SORTS[] = { "BOM order", "Small parts first", "Most parts first", "By designator" };
const ImU32 C_LIT = IM_COL32(0x4c, 0xc2, 0xff, 255), C_FOCUS = IM_COL32(0xff, 0xd1, 0x66, 255), C_SNAP = IM_COL32(0x7e, 0xe7, 0x87, 255);
const ImU32 C_DIM = IM_COL32(14, 17, 24, 168), C_PLACED = IM_COL32(46, 160, 67, 217), C_LABEL = IM_COL32(14, 17, 24, 184);

S lower(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
S fileOf(const S& p) { size_t k = p.find_last_of("/\\"); return k == S::npos ? p : p.substr(k + 1); }
S stripExt(const S& p) { size_t k = p.rfind('.'); return k == S::npos ? p : p.substr(0, k); }
S urlEnc(const S& s) {
  S o; char b[4];
  for (unsigned char c : s) { if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') o += (char)c; else { snprintf(b, sizeof b, "%%%02X", c); o += b; } }
  return o;
}
S rawUrl(const S& repo, const S& branch, const S& path) {
  S o = "https://raw.githubusercontent.com/" + repo + "/" + urlEnc(branch) + "/";
  size_t p = 0;
  while (true) { size_t e = path.find('/', p); o += urlEnc(path.substr(p, e == S::npos ? S::npos : e - p)); if (e == S::npos) break; o += "/"; p = e + 1; }
  return o;
}

// ---------------------------------------------------------------- the pick-and-place data that comes with the app
struct Bundled {
  struct Entry { S file, csv; };
  struct Board { S gerber, bom; };
  struct Repo { S branch; std::vector<Board> boards; };
  std::map<S, Entry> byId;
  std::map<S, Repo> repos;     // key: lower-case name
  std::map<S, S> repoName;     // lower-case -> as written
  std::vector<S> projects;     // suggestions: wagiminator/<name>
  bool loaded = false;
  void load() {
    if (loaded) return;
    loaded = true;
    S t;
    if (app::readText(app::dataPath("cpl-data.txt"), t)) {
      size_t p = 0; Entry* cur = nullptr; Repo* rep = nullptr;
      while (p < t.size()) {
        size_t e = t.find('\n', p); if (e == S::npos) e = t.size();
        S l = t.substr(p, e - p); p = e + 1;
        if (!l.empty() && l.back() == '\r') l.pop_back();
        if (l.empty() || l[0] == '#') continue;
        if (cur) { if (l == "end") cur = nullptr; else if (l[0] == ' ') cur->csv += l.substr(1) + "\n"; continue; }
        std::vector<S> f; size_t q = 0;
        while (true) { size_t k = l.find('\t', q); f.push_back(l.substr(q, k == S::npos ? S::npos : k - q)); if (k == S::npos) break; q = k + 1; }
        if (f[0] == "id" && f.size() >= 3) { cur = &byId[f[1]]; cur->file = f[2]; }
        else if (f[0] == "repo" && f.size() >= 3) { rep = &repos[lower(f[1])]; rep->branch = f[2]; repoName[lower(f[1])] = f[1]; }
        else if (f[0] == "board" && rep && f.size() >= 2) rep->boards.push_back({ f[1], f.size() > 2 ? f[2] : "" });
      }
    }
    if (app::readText(app::dataPath("projects.txt"), t)) {
      size_t p = 0;
      while (p < t.size()) { size_t e = t.find('\n', p); if (e == S::npos) e = t.size(); S l = t.substr(p, e - p); p = e + 1; if (!l.empty() && l.back() == '\r') l.pop_back(); if (!l.empty()) projects.push_back(l); }
    }
  }
} bundled;

// ---------------------------------------------------------------- input files
struct Entry { S name; std::vector<uint8_t> data; };
struct Classified {
  std::vector<gerber::File> gerbers;
  struct T { S name; ibom::Table t; S kind; std::vector<uint8_t> data; bool bundled = false; };
  std::vector<T> boms, cpls;
};
Classified classify(const std::vector<Entry>& es) {
  static std::regex skip(R"(\.(pdf|png|jpe?g|gif|bmp|step|stp|wrl|stl|3mf|xlsx?|docx?|kicad_pcb|kicad_sch|sch|brd|json|zip)$)", std::regex::icase);
  Classified c;
  for (auto& e : es) {
    if (std::regex_search(e.name, skip) || e.data.size() > 64000000) continue;
    S head(e.data.begin(), e.data.begin() + std::min<size_t>(e.data.size(), 200000));
    S type = gerber::identify(e.name, head);
    if (type != "ignore" || gerber::isGerber(head)) {
      if (type == "ignore") continue;
      gerber::File f; f.name = e.name; f.text.assign(e.data.begin(), e.data.end()); f.type = type;
      c.gerbers.push_back(std::move(f));
      continue;
    }
    ibom::Table t = ibom::table(ibom::decode(e.data));
    S k = ibom::kind(t);
    if (k == "bom") c.boms.push_back({ e.name, t, k, e.data });
    else if (k == "cpl" || k == "cpl-eagle") c.cpls.push_back({ e.name, t, k, {} });
  }
  return c;
}

struct Pos { double x, y; S side; double rot; };
struct Source { S zipName, from; std::vector<uint8_t> zip; };

struct Ibom : app::Tool {
  // board
  S key, name, bomName, cplName, alignMsg, ghDir;
  std::shared_ptr<gerber::Board> board;
  std::vector<gerber::File> files;
  std::vector<ibom::Pad> pads[2];
  std::vector<ibom::Line> lines;
  std::vector<uint8_t> bomData;
  struct Info { int line; };
  std::map<S, Info> info;
  std::vector<S> order;
  std::map<S, ibom::Part> cpl;
  int cplCount = 0; bool cplBundled = false;
  double off[2] = { 0, 0 };
  std::map<S, Pos> taught;
  std::set<S> placed;
  Source src;
  // state of the work
  int sel = -1; S focus;
  bool teach = false; S tref;
  struct Hist { S ref; bool had; Pos prev; };
  std::vector<Hist> hist;
  S filter; bool hidePlaced = false; int sortMode = 0;
  bool scrollToSel = false;
  // view
  int side = 0, mask = 0;
  bool labels = false, showPlaced = true;
  ui::PanZoom pz;
  app::Texture tex[2];
  double texScale = 0;
  int job = 0, busy = 0, sheetBusy = 0;
  S hoverRef;
  struct Preview { double x, y; bool snapped; std::vector<ibom::Pad> pads; bool on = false; } preview;
  // messages
  S statusText; int statusKind = 0;   // 0 normal, 1 warn, 2 error
  // GitHub
  S ghText; int ghBusy = 0;
  struct GhBoard { S name, dir, gerber, bom, cpl; };
  S ghRepo, ghBranch; std::vector<GhBoard> ghBoards; int ghIdx = 0;
  // test options
  S shotSel, shotSheet, shotRepo, shotPlace; bool shotTeach = false;

  // ================================================================ settings
  void init() override {
    mask = (int)app::store::getNum("mask", 0); sortMode = (int)app::store::getNum("sort", 0);
    labels = app::store::flag("labels", false); showPlaced = app::store::flag("placedMarks", true);
    mask = std::clamp(mask, 0, 6); sortMode = std::clamp(sortMode, 0, 3);
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--open") { std::vector<S> ps; size_t p = 0; while (true) { size_t e = v.find(',', p); ps.push_back(v.substr(p, e == S::npos ? S::npos : e - p)); if (e == S::npos) break; p = e + 1; } openLocal(ps); return true; }
    if (a == "--repo") { shotRepo = v; ghText = v; openRepo(v); return true; }
    if (a == "--select") { shotSel = v; applySelectArg(); return true; }
    if (a == "--side") { setSide(v == "bottom" ? 1 : 0); return true; }
    if (a == "--mask") { for (int i = 0; i < 7; i++) if (v == gerber::MASK_COLORS[i].key) setMask(i); return true; }
    if (a == "--sort") { for (int i = 0; i < 4; i++) if (lower(v) == lower(S(SORTS[i]).substr(0, v.size()))) sortMode = i; return true; }
    if (a == "--teach") { shotTeach = true; if (board) startTeach(); return true; }
    if (a == "--labels") { labels = v != "0"; return true; }
    if (a == "--hide-placed") { hidePlaced = true; return true; }
    if (a == "--place") { shotPlace = v; for (auto& r : ibom::designators(v)) placed.insert(r); return true; }
    if (a == "--sheet") { shotSheet = v; if (board) writeSheet(v); return true; }
    return false;
  }
  void applySelectArg() {
    if (shotSel.empty() || lines.empty()) return;
    auto it = info.find(shotSel);
    if (it != info.end()) select(it->second.line, shotSel);
    else { int i = atoi(shotSel.c_str()) - 1; if (i >= 0 && i < (int)lines.size()) select(i, ""); }
  }
  void say(const S& t, int kind = 0) { statusText = t; statusKind = kind; }

  // per-board state: placed parts, taught positions, offset
  S boardFile() const {
    uint64_t h = 1469598103934665603ULL; for (unsigned char c : key) { h ^= c; h *= 1099511628211ULL; }
    char b[32]; snprintf(b, sizeof b, "%016llx.txt", (unsigned long long)h);
    return app::prefDir() + "boards/" + b;
  }
  void save() {
    if (key.empty()) return;
    S d = app::prefDir() + "boards";
    SDL_CreateDirectory(d.c_str());
    S o = "key\t" + key + "\noff\t" + num::str(off[0]) + "\t" + num::str(off[1]) + "\nplaced";
    for (auto& r : placed) o += "\t" + r;
    o += "\n";
    for (auto& t : taught) o += "taught\t" + t.first + "\t" + num::str(t.second.x) + "\t" + num::str(t.second.y) + "\t" + t.second.side + "\n";
    app::writeText(boardFile(), o);
  }
  bool loadSaved(double* offOut) {
    taught.clear(); placed.clear();
    S t; if (!app::readText(boardFile(), t)) return false;
    bool haveOff = false; size_t p = 0;
    while (p < t.size()) {
      size_t e = t.find('\n', p); if (e == S::npos) e = t.size();
      S l = t.substr(p, e - p); p = e + 1;
      std::vector<S> f; size_t q = 0;
      while (true) { size_t k = l.find('\t', q); f.push_back(l.substr(q, k == S::npos ? S::npos : k - q)); if (k == S::npos) break; q = k + 1; }
      if (f[0] == "off" && f.size() >= 3) { offOut[0] = atof(f[1].c_str()); offOut[1] = atof(f[2].c_str()); haveOff = true; }
      else if (f[0] == "placed") for (size_t i = 1; i < f.size(); i++) { if (!f[i].empty()) placed.insert(f[i]); }
      else if (f[0] == "taught" && f.size() >= 5) taught[f[1]] = { atof(f[2].c_str()), atof(f[3].c_str()), f[4], 0 };
    }
    return haveOff;
  }

  // ================================================================ opening
  void openDialog() {
    app::openFile({ { "Gerber ZIP, BOM and pick-and-place files", "zip;gbr;ger;gtl;gbl;gts;gbs;gto;gbo;gko;gm1;drl;xln;tsv;csv;txt;pos;mnt;mnb" }, { "All files", "*" } },
                  [this](std::vector<S> p) { if (!p.empty()) openLocal(p); }, true, "files");
  }
  void drop(const S& p) override { dropped.push_back(p); app::wake(); }
  std::vector<S> dropped;
  void openLocal(const std::vector<S>& paths) {
    std::vector<Entry> es; S zipPath; std::vector<uint8_t> zipBytes; S keyS;
    std::vector<S> names;
    for (auto& p : paths) {
      std::vector<uint8_t> d;
      if (!app::readFile(p, d)) { say("Cannot read the files: \xE2\x80\x9C" + fileOf(p) + "\xE2\x80\x9D could not be read.", 2); return; }
      keyS += (keyS.empty() ? "" : "|") + fileOf(p) + ":" + std::to_string(d.size());
      names.push_back(fileOf(p));
      if (app::extLower(p) == "zip" || zipio::isZip(d)) {
        std::vector<zipio::Entry> z;
        if (!zipio::read(d, z)) { say("Cannot read the files: \xE2\x80\x9C" + fileOf(p) + "\xE2\x80\x9D is not a valid ZIP archive.", 2); return; }
        for (auto& e : z) es.push_back({ e.name, std::move(e.data) });
        if (zipPath.empty()) { zipPath = p; zipBytes = d; }
      } else es.push_back({ fileOf(p), std::move(d) });
    }
    std::vector<S> sortedNames; { size_t p = 0; S k = keyS; while (true) { size_t e = k.find('|', p); sortedNames.push_back(k.substr(p, e == S::npos ? S::npos : e - p)); if (e == S::npos) break; p = e + 1; } }
    std::sort(sortedNames.begin(), sortedNames.end());
    S k = "file:"; for (size_t i = 0; i < sortedNames.size(); i++) k += (i ? "|" : "") + sortedNames[i];
    S gz = zipPath.empty() ? fileOf(paths[0]) : fileOf(zipPath);
    S nm = std::regex_replace(std::regex_replace(gz, std::regex(R"(\.zip$)", std::regex::icase), ""), std::regex(R"([_-]?gerber)", std::regex::icase), "", std::regex_constants::format_first_only);
    if (nm.empty()) nm = "Board";
    S from; for (size_t i = 0; i < names.size(); i++) from += (i ? ", " : "") + names[i];
    Source s; s.from = from; if (!zipPath.empty()) { s.zipName = fileOf(zipPath); s.zip = std::move(zipBytes); }
    bool hasGerber = !classify(es).gerbers.empty();
    if (hasGerber) open(es, k, nm, std::move(s)); else open(es, key, name, src);
  }
  const Bundled::Entry* bundledFor(const std::vector<gerber::File>& gs) {
    static std::regex id(R"(G04 ([0-9a-f]{32}),[0-9a-f]{32})");
    std::vector<S> ids;
    for (auto& g : gs) { std::smatch m; S h = g.text.substr(0, 3000); if (std::regex_search(h, m, id) && std::find(ids.begin(), ids.end(), S(m[1])) == ids.end()) ids.push_back(m[1]); }
    if (ids.empty()) return nullptr;
    bundled.load();
    for (auto& i : ids) { auto it = bundled.byId.find(i); if (it != bundled.byId.end()) return &it->second; }
    return nullptr;
  }
  void open(const std::vector<Entry>& es, const S& k, const S& nm, Source s) {
    Classified c = classify(es);
    if (!c.gerbers.empty() && c.cpls.empty()) {
      if (auto* b = bundledFor(c.gerbers)) {
        ibom::Table t = ibom::table(b->csv);
        if (t.ok) { Classified::T x; x.name = fileOf(b->file); x.t = t; x.kind = ibom::kind(t); x.bundled = true; c.cpls.push_back(std::move(x)); }
      }
    }
    if (c.gerbers.empty() && !board) {
      say(!c.boms.empty() || !c.cpls.empty() ? "Open the Gerber files (ZIP) together with the BOM: the board picture comes from them." : "No Gerber files, BOM or pick-and-place file found.", 2);
      return;
    }
    double savedOff[2] = { 0, 0 }; bool haveOff = false;
    if (!c.gerbers.empty()) {
      auto b = std::make_shared<gerber::Board>(gerber::buildBoard(c.gerbers));
      if (!b->bbox.valid() || !(b->bbox.x1 > b->bbox.x0)) { say("The Gerber files contain no board outline or copper.", 2); return; }
      key = k; name = nm; src = std::move(s);
      files = std::move(c.gerbers);
      lines.clear(); cpl.clear(); cplCount = 0; off[0] = off[1] = 0; sel = -1; focus.clear(); bomName.clear(); bomData.clear();
      cplBundled = false; teach = false; hist.clear(); ghDir.clear();
      haveOff = loadSaved(savedOff);
      board = b;
      for (int sd = 0; sd < 2; sd++) {
        S pre = sd == 0 ? "top" : "bottom";
        std::vector<const gerber::Layer*> ls;
        auto it = board->layers.find(pre + "-mask");
        if (it != board->layers.end()) for (auto& l : it->second) ls.push_back(&l);
        std::vector<gerber::Layer> paste;
        if (ls.empty()) { for (auto& f : files) if (f.type == pre + "-paste") paste.push_back(gerber::parseGerber(f.text)); for (auto& l : paste) ls.push_back(&l); }
        pads[sd] = ibom::findPads(*board, ls);
      }
      pz.fitPending = true;
      tex[0].release(); tex[1].release();
      app::setTitleSuffix(name);
      renderBoard();
    }
    if (!c.boms.empty()) { lines = ibom::readBom(c.boms[0].t); bomName = c.boms[0].name; bomData = c.boms[0].data; }
    if (!c.cpls.empty()) {
      cpl = ibom::readCpl(c.cpls[0].t, c.cpls[0].kind, cplCount); cplName = c.cpls[0].name; cplBundled = c.cpls[0].bundled;
      align();
    }
    if (lines.empty() && cplCount) linesFromCpl();
    info.clear(); order.clear();
    for (size_t i = 0; i < lines.size(); i++) {
      auto& l = lines[i]; double ln, wd; ibom::size(l.footprint, ln, wd); l.r = std::hypot(ln, wd) / 2 + 0.35;
      for (auto& r : l.refs) { info[r] = { (int)i }; order.push_back(r); }
    }
    if (haveOff && c.cpls.empty()) { off[0] = savedOff[0]; off[1] = savedOff[1]; }
    int have = 0; for (auto& r : order) if (hasPos(r)) have++;
    S msg = name + ": " + std::to_string(lines.size()) + " BOM lines, " + std::to_string(order.size()) + " parts";
    if (lines.empty()) msg = name + ": no BOM yet. Add the BOM file (drop it on the window).";
    if (!order.empty()) msg += have == (int)order.size() ? ", all positions known" : have ? ", " + std::to_string(have) + " positions known, " + std::to_string(order.size() - have) + " missing"
                                                                                          : ", no positions: add the pick-and-place file, or teach them";
    if (cplBundled && have) msg += ", positions from the pick-and-place data that comes with this app";
    say(msg + (alignMsg.empty() ? "" : ". " + alignMsg) + ".", !order.empty() && have < (int)order.size() ? 1 : 0);
    if (!shotPlace.empty()) for (auto& r : ibom::designators(shotPlace)) placed.insert(r);
    if (shotTeach && board) startTeach();
    applySelectArg();
    if (!shotSheet.empty() && board) writeSheet(shotSheet);
  }
  void linesFromCpl() {
    std::vector<S> refs; for (auto& p : cpl) refs.push_back(p.first);
    std::stable_sort(refs.begin(), refs.end(), ibom::natLess);
    std::vector<S> keys; std::map<S, ibom::Line> groups;
    for (auto& r : refs) {
      auto& p = cpl[r]; S k = p.value + "|" + p.footprint;
      if (!groups.count(k)) { keys.push_back(k); groups[k].value = p.value; groups[k].footprint = p.footprint; }
      groups[k].refs.push_back(r);
    }
    lines.clear();
    for (auto& k : keys) { auto g = groups[k]; g.qty = (int)g.refs.size(); lines.push_back(g); }
  }
  // pick-and-place files sometimes use another origin than the Gerber files: move them onto the board
  void align() {
    alignMsg.clear();
    const auto& b = board->bbox;
    auto inside = [&](double dx, double dy) { int n = 0; for (auto& p : cpl) { double x = p.second.x + dx, y = p.second.y + dy; if (x >= b.x0 - 1 && x <= b.x1 + 1 && y >= b.y0 - 1 && y <= b.y1 + 1) n++; } return n; };
    if (cpl.empty() || inside(0, 0) >= cpl.size() * 0.8) return;
    double x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
    for (auto& p : cpl) { x0 = std::min(x0, p.second.x); x1 = std::max(x1, p.second.x); y0 = std::min(y0, p.second.y); y1 = std::max(y1, p.second.y); }
    double dx = (b.x0 + b.x1) / 2 - (x0 + x1) / 2, dy = (b.y0 + b.y1) / 2 - (y0 + y1) / 2;
    if (inside(dx, dy) > inside(0, 0)) {
      off[0] = dx; off[1] = dy;
      alignMsg = "The pick-and-place positions did not fit the board and were moved by " + num::fixed(dx, 2) + " / " + num::fixed(dy, 2) + " mm";
    }
  }
  bool pos(const S& ref, Pos& p) const {
    auto t = taught.find(ref);
    if (t != taught.end()) { p = t->second; return true; }
    auto c = cpl.find(ref);
    if (c == cpl.end()) return false;
    p = { c->second.x + off[0], c->second.y + off[1], c->second.side, c->second.rot };
    return true;
  }
  bool hasPos(const S& ref) const { Pos p; return pos(ref, p); }

  // board pictures of both sides, in a worker thread
  void renderBoard() {
    if (!board) return;
    int j = ++job; busy++;
    auto b = board; int m = mask;
    double s = std::min(32.0, 3200 / std::max(b->bbox.w(), b->bbox.h()));
    std::thread([this, b, m, s, j]() {
      gerber::Image im[2];
      for (int sd = 0; sd < 2; sd++) { gerber::RenderOpts o; o.top = sd == 0; o.scale = s; o.mask = m; o.silk = gerber::MASK_COLORS[m].silk; o.finish = 0; im[sd] = gerber::render(*b, o); }
      auto sh = std::make_shared<std::array<gerber::Image, 2>>(); (*sh)[0] = std::move(im[0]); (*sh)[1] = std::move(im[1]);
      app::runOnMain([this, sh, s, j]() {
        busy--;
        if (j != job) return;
        for (int sd = 0; sd < 2; sd++) tex[sd].update((*sh)[sd].px.data(), (*sh)[sd].w, (*sh)[sd].h, (*sh)[sd].w * 4);
        texScale = s;
      });
    }).detach();
  }

  // ---------------------------------------------------------------- GitHub
  static S repoName(const S& s) {
    std::smatch m;
    static std::regex a(R"(github\.com/([\w.-]+/[\w.-]+))", std::regex::icase), b(R"(^\s*([\w.-]+/[\w.-]+)\s*$)");
    S r;
    if (std::regex_search(s, m, a)) r = m[1]; else if (std::regex_match(s, m, b)) r = m[1]; else return "";
    if (r.size() > 4 && r.substr(r.size() - 4) == ".git") r = r.substr(0, r.size() - 4);
    return r;
  }
  struct RepoResult { S error, branch; std::vector<GhBoard> boards; };
  static S stem(const S& p) {
    S s = lower(stripExt(fileOf(p)));
    s = std::regex_replace(s, std::regex(R"((gerber|bom|cpl|pick.?and.?place|pickandplace|pick_place|pos|placement))"), "");
    s = std::regex_replace(s, std::regex(R"([_\-. ]+)"), "_");
    s = std::regex_replace(s, std::regex(R"(^_|_$)"), "");
    return s;
  }
  static S dirOf(const S& p) { size_t k = p.rfind('/'); return k == S::npos ? "" : p.substr(0, k + 1); }
  static S boardTitle(const S& g) {
    S n = std::regex_replace(fileOf(g), std::regex(R"([_-]?gerber)", std::regex::icase), "", std::regex_constants::format_first_only);
    n = std::regex_replace(n, std::regex(R"(\.zip$)", std::regex::icase), "");
    std::replace(n.begin(), n.end(), '_', ' ');
    return n;
  }
  // the boards of a repository from the GitHub API (blocking, in a worker thread)
  static RepoResult repoBoards(const S& repo) {
    RepoResult r;
    std::vector<S> h = { "Accept: application/vnd.github+json" };
    auto getJson = [&](const S& url, json::Value& v) -> bool {
      http::Response res = http::get(url, h);
      if (res.status == 403 || res.status == 429) { r.error = "GitHub allows only a few requests per hour without login. Try again later or open the files from your computer."; return false; }
      if (res.status != 200) { r.error = res.status == 404 ? "This repository was not found." : res.status ? "GitHub answered " + std::to_string(res.status) + "." : "No connection to GitHub" + (res.error.empty() ? S(".") : " (" + res.error + ")."); return false; }
      bool ok; v = json::parse(S(res.body.begin(), res.body.end()), &ok);
      if (!ok) { r.error = "GitHub sent an answer that cannot be read."; return false; }
      return true;
    };
    json::Value info, tree;
    if (!getJson("https://api.github.com/repos/" + repo, info)) return r;
    r.branch = info["default_branch"].str("main");
    if (!getJson("https://api.github.com/repos/" + repo + "/git/trees/" + urlEnc(r.branch) + "?recursive=1", tree)) return r;
    std::vector<S> fs;
    for (auto& x : tree["tree"].a) if (x["type"].str() == "blob") fs.push_back(x["path"].str());
    static std::regex gz(R"(gerber.*\.zip$|\.zip$)", std::regex::icase), gw("gerber", std::regex::icase), bomRe(R"(bom[^/]*\.(tsv|csv|txt)$)", std::regex::icase),
      cplRe(R"((cpl|pick.?and.?place|pickandplace|pick_place|placement)[^/]*\.(tsv|csv|txt)$|\.pos$)", std::regex::icase);
    std::vector<S> gerbers, boms, cpls;
    for (auto& p : fs) {
      if (std::regex_search(p, gz) && std::regex_search(p, gw)) gerbers.push_back(p);
      if (std::regex_search(fileOf(p), bomRe)) boms.push_back(p);
      if (std::regex_search(fileOf(p), cplRe)) cpls.push_back(p);
    }
    auto match = [&](const std::vector<S>& list, const S& g) -> S {
      std::vector<S> same; for (auto& p : list) if (dirOf(p) == dirOf(g)) same.push_back(p);
      for (auto& p : same) if (stem(p) == stem(g)) return p;
      return same.size() == 1 ? same[0] : "";
    };
    for (auto& g : gerbers) r.boards.push_back({ boardTitle(g), dirOf(g), g, match(boms, g), match(cpls, g) });
    return r;
  }
  static bool indexBoards(const S& repo, RepoResult& r) {
    std::smatch m; static std::regex re(R"(^wagiminator/(.+)$)", std::regex::icase);
    if (!std::regex_match(repo, m, re)) return false;
    bundled.load();
    auto it = bundled.repos.find(lower(m[1]));
    if (it == bundled.repos.end()) return false;
    r.error.clear(); r.branch = it->second.branch; r.boards.clear();
    for (auto& b : it->second.boards) r.boards.push_back({ boardTitle(b.gerber), dirOf(b.gerber), b.gerber, b.bom, "" });
    return true;
  }
  void openRepo(const S& text, const S& wanted = "") {
    S repo = repoName(text);
    if (repo.empty()) { say("Enter a repository as owner/name, e.g. wagiminator/CH552-USB-OLED.", 2); return; }
    ghText = repo;
    say("Looking into " + repo + " \xE2\x80\xA6");
    ghBusy++;
    bundled.load();
    std::thread([this, repo, wanted]() {
      RepoResult r = repoBoards(repo);
      if (!r.error.empty()) indexBoards(repo, r);
      app::runOnMain([this, repo, wanted, r]() {
        ghBusy--;
        if (!r.error.empty()) { say(r.error, 2); return; }
        ghRepo = repo; ghBranch = r.branch; ghBoards = r.boards;
        if (ghBoards.empty()) { say("No Gerber ZIP found in " + repo + ".", 2); return; }
        ghIdx = 0; for (size_t i = 0; i < ghBoards.size(); i++) if (ghBoards[i].gerber == wanted) ghIdx = (int)i;
        loadBoard(ghIdx);
      });
    }).detach();
  }
  void loadBoard(int i) {
    if (i < 0 || i >= (int)ghBoards.size()) return;
    GhBoard b = ghBoards[i]; S repo = ghRepo, branch = ghBranch; size_t nb = ghBoards.size();
    say("Loading " + b.name + " from GitHub \xE2\x80\xA6");
    ghBusy++;
    std::thread([this, b, repo, branch, nb]() {
      S err; std::vector<Entry> es; std::vector<uint8_t> zip;
      auto get = [&](const S& p, std::vector<uint8_t>& out) -> bool {
        http::Response res = http::get(rawUrl(repo, branch, p));
        if (res.status != 200) { err = p + ": " + (res.status ? std::to_string(res.status) : res.error.empty() ? S("no connection") : res.error); return false; }
        out = std::move(res.body); return true;
      };
      if (get(b.gerber, zip)) {
        std::vector<zipio::Entry> z;
        if (!zipio::read(zip, z)) err = b.gerber + " is not a valid ZIP archive";
        for (auto& e : z) es.push_back({ e.name, std::move(e.data) });
        std::vector<uint8_t> d;
        if (err.empty() && !b.bom.empty()) { if (get(b.bom, d)) es.push_back({ fileOf(b.bom), d }); }
        if (err.empty() && !b.cpl.empty()) { if (get(b.cpl, d)) es.push_back({ fileOf(b.cpl), d }); }
      }
      auto shared = std::make_shared<std::vector<Entry>>(std::move(es));
      auto zp = std::make_shared<std::vector<uint8_t>>(std::move(zip));
      app::runOnMain([this, b, repo, nb, err, shared, zp]() {
        ghBusy--;
        if (!err.empty()) { say("Cannot load the board: " + err, 2); return; }
        S slash = repo.substr(repo.find('/') + 1);
        Source s; s.zipName = fileOf(b.gerber); s.zip = std::move(*zp); s.from = "github.com/" + repo + "/" + b.dir;
        open(*shared, "gh:" + repo + ":" + b.gerber, slash + (nb > 1 ? " \xC2\xB7 " + b.name : ""), std::move(s));
        ghDir = b.dir;
      });
    }).detach();
  }

  // ================================================================ the parts list
  bool done(int i) const { for (auto& r : lines[i].refs) if (!placed.count(r)) return false; return true; }
  std::vector<int> sortedLines() const {
    std::vector<int> idx(lines.size()); for (size_t i = 0; i < idx.size(); i++) idx[i] = (int)i;
    if (sortMode == 1) std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return lines[a].r < lines[b].r; });
    else if (sortMode == 2) std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return lines[a].refs.size() > lines[b].refs.size(); });
    else if (sortMode == 3) std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) { return ibom::natLess(lines[a].refs[0], lines[b].refs[0]); });
    return idx;
  }
  std::vector<int> visibleLines() const {
    S q = lower(filter); size_t a = q.find_first_not_of(' '), b = q.find_last_not_of(' '); q = a == S::npos ? "" : q.substr(a, b - a + 1);
    std::vector<int> out;
    for (int i : sortedLines()) {
      if (hidePlaced && done(i)) continue;
      if (!q.empty()) {
        auto& l = lines[i]; S t = l.value + " " + l.footprint; for (auto& r : l.refs) t += " " + r; t += " " + l.mpn + " " + l.lcsc;
        if (lower(t).find(q) == S::npos) continue;
      }
      out.push_back(i);
    }
    return out;
  }
  // which parts light up
  bool lit(const S& ref) const {
    if (teach) return ref == tref;
    if (sel >= 0) { for (auto& r : lines[sel].refs) if (r == ref) return true; return false; }
    return !focus.empty() && ref == focus;
  }
  void select(int i, const S& f, bool scroll = false) {
    sel = i; focus = f;
    std::vector<Pos> here; bool anyHere = false; S other;
    for (auto& r : order) { Pos p; if (lit(r) && pos(r, p)) { if ((p.side == "bottom") == (side == 1)) anyHere = true; else if (other.empty()) other = p.side; } }
    if (!anyHere && !other.empty()) setSide(other == "bottom" ? 1 : 0);
    showLit = true;
    if (scroll) scrollToSel = true;
  }
  bool showLit = false;
  void next() {
    auto v = visibleLines(); int cur = -1;
    for (size_t k = 0; k < v.size(); k++) if (v[k] == sel) cur = (int)k;
    int n = (int)v.size();
    for (int k = 1; k <= n; k++) { int i = v[((cur + k) % n + n) % n]; if (!done(i)) { select(i, "", true); return; } }
    select(-1, "");
  }
  void toggleLine(int i, bool on) { for (auto& r : lines[i].refs) { if (on) placed.insert(r); else placed.erase(r); } save(); }

  // ---------------------------------------------------------------- teaching positions
  S missing(const S& after) const {
    size_t start = 0;
    if (!after.empty()) { auto it = std::find(order.begin(), order.end(), after); start = it == order.end() ? 0 : (it - order.begin()) + 1; }
    for (size_t k = 0; k < order.size(); k++) { const S& r = order[(start + k) % order.size()]; if (!hasPos(r) && r != after) return r; }
    return "";
  }
  void startTeach() {
    if (!board || order.empty()) { say(board ? "Open the BOM first: it says which parts to teach." : "Open a board first.", 1); return; }
    teach = true; tref = missing(""); if (tref.empty()) tref = order[0]; sel = -1; focus.clear();
  }
  void teachAt(double x, double y) {
    if (tref.empty()) return;
    auto it = taught.find(tref);
    hist.push_back({ tref, it != taught.end(), it != taught.end() ? it->second : Pos{ 0, 0, "", 0 } });
    taught[tref] = { std::round(x * 10000) / 10000, std::round(y * 10000) / 10000, side == 1 ? "bottom" : "top", 0 };
    save();
    S n = missing(tref); if (!n.empty()) tref = n;
  }
  void undo() {
    if (hist.empty()) return;
    auto h = hist.back(); hist.pop_back();
    if (h.had) taught[h.ref] = h.prev; else taught.erase(h.ref);
    tref = h.ref; save();
  }

  // ================================================================ export
  S baseName() const {
    S b;
    if (!src.zipName.empty()) b = std::regex_replace(std::regex_replace(src.zipName, std::regex(R"(\.zip$)", std::regex::icase), ""), std::regex(R"([_-]?gerber.*$)", std::regex::icase), "");
    if (b.empty()) b = std::regex_replace(name.empty() ? S("board") : name, std::regex(R"([^\w.-]+)"), "_");
    return b;
  }
  std::vector<ibom::PlacedPart> cplList() const {
    std::vector<ibom::PlacedPart> l;
    for (auto& r : order) { Pos p; if (pos(r, p)) l.push_back({ r, p.x, p.y, p.side, p.rot }); }
    return l;
  }
  S cplFileName() const {
    if (!bomName.empty()) {
      S st = stripExt(fileOf(bomName)), b = std::regex_replace(st, std::regex("bom", std::regex::icase), "CPL", std::regex_constants::format_first_only);
      if (b == st) b += "_CPL";
      return b + ".csv";
    }
    return baseName() + "_CPL.csv";
  }
  void saveBytes(const S& defName, const char* filterName, const char* ext, std::function<std::vector<uint8_t>()> make, const S& okText = "") {
    app::saveFile({ { filterName, ext } }, defName, [this, make, ext, okText](S path) {
      if (path.empty()) return;
      if (app::extLower(path).empty()) path += S(".") + ext;
      auto d = make();
      bool ok = app::writeFile(path, d.data(), d.size());
      if (ok) say(okText.empty() ? "Saved " + app::baseName(path) + "." : okText);
      else app::toast("The file could not be saved.", true);
    }, "save");
  }
  void saveGerber() {
    if (!board) return;
    if (!src.zip.empty()) { auto z = src.zip; saveBytes(src.zipName, "ZIP archive", "zip", [z]() { return z; }); return; }
    auto fs = files;
    saveBytes(baseName() + "_gerber.zip", "ZIP archive", "zip", [fs]() {
      zipio::Writer w; for (auto& f : fs) w.add(fileOf(f.name), f.text);
      std::vector<uint8_t> out; w.finish(out); return out;
    });
  }
  void saveBom() {
    if (lines.empty()) return;
    if (!bomData.empty()) { auto d = bomData; saveBytes(fileOf(bomName), "Bill of materials", stripExt(fileOf(bomName)) == fileOf(bomName) ? "csv" : app::extLower(bomName) == "tsv" ? "tsv" : "csv", [d]() { return d; }); return; }
    auto esc = [](const S& v) { if (v.find_first_of("\",\n") == S::npos) return v; S o = "\""; for (char c : v) { if (c == '"') o += '"'; o += c; } return o + "\""; };
    S o = "Comment,Designator,Footprint,Quantity,LCSC\r\n";
    for (auto& l : lines) { S refs; for (size_t i = 0; i < l.refs.size(); i++) refs += (i ? "," : "") + l.refs[i]; o += esc(l.value) + "," + esc(refs) + "," + esc(l.footprint) + "," + std::to_string(l.refs.size()) + "," + esc(l.lcsc) + "\r\n"; }
    saveBytes(baseName() + "_BOM.csv", "CSV file", "csv", [o]() { return std::vector<uint8_t>(o.begin(), o.end()); });
  }
  void saveCpl() {
    auto l = cplList(); if (l.empty()) return;
    S t = ibom::writeCpl(l), n = cplFileName();
    S okText = "Saved " + n + " with " + std::to_string(l.size()) + " positions" +
               (teach ? (!ghDir.empty() ? ". Put it into " + ghDir + " of the repository; it is found there next time." : ". Open it together with the Gerber ZIP and the BOM next time.") : S(".") );
    saveBytes(n, "CSV file", "csv", [t]() { return std::vector<uint8_t>(t.begin(), t.end()); }, okText);
  }
  // the data for the A4 sheet (copied, so that it can be made in a worker thread)
  struct SheetJob { std::vector<ibom::Line> lines; std::map<S, Pos> pos; ibom::SheetData d; std::shared_ptr<gerber::Board> board; };
  std::shared_ptr<SheetJob> sheetJob() const {
    auto j = std::make_shared<SheetJob>();
    for (int i : sortedLines()) j->lines.push_back(lines[i]);
    for (auto& r : order) { Pos p; if (pos(r, p)) j->pos[r] = p; }
    j->board = board;
    const auto& b = board->bbox;
    int miss = (int)order.size() - (int)j->pos.size();
    j->d.title = name.empty() ? "Board" : name;
    j->d.info = std::to_string(order.size()) + " parts in " + std::to_string(lines.size()) + " lines \xC2\xB7 board " + num::fixed(b.w(), 1) + " \xC3\x97 " + num::fixed(b.h(), 1) + " mm" +
                (miss ? " \xC2\xB7 " + std::to_string(miss) + " without position" : "");
    j->d.source = src.from;
    time_t t = time(nullptr); char buf[16]; strftime(buf, sizeof buf, "%Y-%m-%d", localtime(&t)); j->d.date = buf;
    j->d.board = j->board.get();
    for (auto& l : j->lines) j->d.lines.push_back(&l);
    SheetJob* raw = j.get();
    j->d.pos = [raw](const S& r, double& x, double& y, S& sd) { auto it = raw->pos.find(r); if (it == raw->pos.end()) return false; x = it->second.x; y = it->second.y; sd = it->second.side; return true; };
    return j;
  }
  void writeSheet(const S& path) {
    auto j = sheetJob(); auto pdf = ibom::sheet(j->d);
    app::writeFile(path, pdf.data(), pdf.size());
  }
  void saveSheet() {
    if (!board) return;
    S n = baseName() + "_soldering_sheet.pdf";
    app::saveFile({ { "PDF document", "pdf" } }, n, [this](S path) {
      if (path.empty()) return;
      if (app::extLower(path) != "pdf") path += ".pdf";
      auto j = sheetJob(); sheetBusy++;
      say("Making the A4 sheet \xE2\x80\xA6");
      std::thread([this, j, path]() {
        auto pdf = ibom::sheet(j->d);
        bool ok = app::writeFile(path, pdf.data(), pdf.size());
        app::runOnMain([this, ok, path]() { sheetBusy--; if (ok) say("Saved " + app::baseName(path) + "."); else say("Cannot make the sheet: the file could not be written.", 2); });
      }).detach();
    }, "save");
  }

  // ================================================================ UI
  void menuFile() override {
    if (ImGui::MenuItem("Open files\xE2\x80\xA6", "Ctrl+O")) openDialog();
    ImGui::Separator();
    if (ImGui::MenuItem("Save Gerber ZIP\xE2\x80\xA6", nullptr, false, board != nullptr)) saveGerber();
    if (ImGui::MenuItem("Save BOM\xE2\x80\xA6", nullptr, false, board && !lines.empty())) saveBom();
    if (ImGui::MenuItem("Save CPL file\xE2\x80\xA6", nullptr, false, board && !cplList().empty())) saveCpl();
    if (ImGui::MenuItem("Save A4 soldering sheet (PDF)\xE2\x80\xA6", "Ctrl+P", false, board != nullptr)) saveSheet();
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Board")) {
      if (ImGui::MenuItem("Top side", "T", side == 0, board != nullptr)) setSide(0);
      if (ImGui::MenuItem("Bottom side", "B", side == 1, board != nullptr)) setSide(1);
      ImGui::Separator();
      if (ImGui::MenuItem("Zoom in", "+", false, board != nullptr)) zoomCenter(1.5f);
      if (ImGui::MenuItem("Zoom out", "\xE2\x88\x92", false, board != nullptr)) zoomCenter(1 / 1.5f);
      if (ImGui::MenuItem("Fit to window", "F", false, board != nullptr)) pz.fit();
      ImGui::Separator();
      if (ImGui::MenuItem("Designators", "L", labels)) { labels = !labels; app::store::setFlag("labels", labels); }
      if (ImGui::MenuItem("Mark placed parts", nullptr, showPlaced)) { showPlaced = !showPlaced; app::store::setFlag("placedMarks", showPlaced); }
      if (ImGui::BeginMenu("Solder mask")) {
        for (int i = 0; i < 7; i++) if (ImGui::MenuItem(gerber::MASK_COLORS[i].name, nullptr, mask == i)) setMask(i);
        ImGui::EndMenu();
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Teach positions", nullptr, teach, board && !order.empty())) { if (teach) teach = false; else startTeach(); }
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Parts")) {
      if (ImGui::MenuItem("Next line", "N", false, !lines.empty())) next();
      if (ImGui::MenuItem("Tick the line", "Space", false, sel >= 0)) toggleLine(sel, !done(sel));
      if (ImGui::MenuItem("Clear the selection", "Esc", false, sel >= 0 || !focus.empty())) select(-1, "");
      ImGui::Separator();
      for (int i = 0; i < 4; i++) if (ImGui::MenuItem(SORTS[i], nullptr, sortMode == i)) { sortMode = i; app::store::setNum("sort", i); }
      ImGui::Separator();
      if (ImGui::MenuItem("Hide placed lines", nullptr, hidePlaced)) hidePlaced = !hidePlaced;
      if (ImGui::MenuItem("Untick all parts", nullptr, false, !placed.empty())) { placed.clear(); save(); }
      ImGui::EndMenu();
    }
  }
  void setSide(int s) { if (side != s) { side = s; pz.fitPending = true; preview.on = false; hoverRef.clear(); } }
  void setMask(int m) { mask = m; app::store::setNum("mask", m); if (board) renderBoard(); }
  void zoomCenter(float f) { pz.zoomBy(f, ImVec2(pz.origin.x + pz.size.x / 2, pz.origin.y + pz.size.y / 2)); }

  // ---------------------------------------------------------------- sidebar: loading and the parts list
  void sidebar() {
    ui::beginSidebar(430);
    ui::section("Board", true);
    if (ui::button("Open files\xE2\x80\xA6", !board, -1)) openDialog();
    if (!board) ui::note("Gerber ZIP, BOM and pick-and-place file, or drop them on the window.");
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    ui::subheading("Project on GitHub");
    float bw = ui::s(70), aw = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(aw - bw - ui::s(8) - ImGui::GetFrameHeight());
    bool enter = ImGui::InputTextWithHint("##gh", "owner/repository", &ghText, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine(0, 0);
    if (ImGui::ArrowButton("##ghlist", ImGuiDir_Down)) { bundled.load(); ImGui::OpenPopup("projects"); }
    ui::tooltip("Projects of wagiminator");
    ImGui::SameLine(0, ui::s(8));
    ImGui::BeginDisabled(ghBusy > 0);
    if (ui::button("Load", false, bw) || enter) openRepo(ghText);
    ImGui::EndDisabled();
    ImGui::SetNextWindowSizeConstraints(ImVec2(aw, 0), ImVec2(aw, ui::s(320)));
    if (ImGui::BeginPopup("projects")) {
      S q = lower(ghText);
      for (auto& p : bundled.projects) {
        if (!q.empty() && lower(p).find(q) == S::npos) continue;
        if (ImGui::Selectable(p.c_str())) { ghText = p; openRepo(p); }
      }
      ImGui::EndPopup();
    }
    if (ghBoards.size() > 1) {
      std::vector<S> names; for (auto& b : ghBoards) names.push_back(b.name);
      ImGui::SetNextItemWidth(-1);
      if (ui::combo("Board", ghIdx, names)) loadBoard(ghIdx);
    }
    if (!board) {
      ImGui::TextDisabled("Try:");
      for (auto* r : TRY) { ImGui::SameLine(); if (ui::link(S(r).substr(12).c_str())) { ghText = r; openRepo(r); } }
    }
    if (ghBusy > 0) { ui::spinner(ui::s(7)); ImGui::SameLine(); ImGui::TextDisabled("Loading \xE2\x80\xA6"); }
    if (!statusText.empty()) {
      const char* tag = statusKind == 2 ? "bad" : statusKind == 1 ? "warn" : "soft";
      ui::rich(S("<") + tag + ">" + esc(statusText) + "</" + tag + ">", 0, 13);
    }
    partsPanel();
    ui::endSidebar();
  }
  static S esc(const S& s) { S o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }
  void partsPanel() {
    ui::section("Parts");
    const auto& th = app::theme();
    int total = (int)order.size(), np = 0, ld = 0;
    for (auto& r : order) np += placed.count(r) ? 1 : 0;
    for (size_t i = 0; i < lines.size(); i++) ld += done((int)i);
    if (total) {
      ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x, h = ui::s(6);
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), th.line, h / 2);
      if (np) dl->AddRectFilled(p, ImVec2(p.x + w * np / total, p.y + h), th.ok, h / 2);
      ImGui::Dummy(ImVec2(w, h + ui::s(3)));
      ImGui::TextDisabled("%d of %d parts, %d of %d lines", np, total, ld, (int)lines.size());
    }
    float aw = ImGui::GetContentRegionAvail().x;
    ImGui::SetNextItemWidth(aw);
    ImGui::InputTextWithHint("##filter", "Filter: value, R5, 0603 \xE2\x80\xA6", &filter);
    ImGui::SetNextItemWidth(aw * 0.5f);
    std::vector<S> sorts(SORTS, SORTS + 4);
    if (ui::combo("##sort", sortMode, sorts, aw * 0.5f)) app::store::setNum("sort", sortMode);
    ImGui::SameLine();
    ImGui::Checkbox("Hide placed", &hidePlaced);
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - ui::s(56));
    ImGui::BeginDisabled(lines.empty());
    if (ui::button("Next", false, ui::s(56))) next();
    ImGui::EndDisabled();
    ui::tooltip("Next line that is not placed yet (N)");
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    if (lines.empty()) {
      ui::note(board ? "No BOM yet. Add the BOM file (drop it on the window)." : "The bill of materials appears here once a board is open.");
      return;
    }
    // the lines: a scrolling list
    float footH = 0; int miss = 0;
    for (auto& r : order) if (!hasPos(r)) miss++;
    S foot = miss ? std::to_string(miss) + " part" + (miss > 1 ? "s have" : " has") + " no position (dashed). Teach them on the board or add the pick-and-place file." : "";
    if (!foot.empty()) footH = ui::richSize("<soft>" + foot + "</soft>", aw, 12.5f).y + ui::s(8);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.surface));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui::s(6));
    ImGui::BeginChild("bom", ImVec2(0, std::max(ui::s(160), ImGui::GetContentRegionAvail().y - footH - ImGui::GetStyle().ItemSpacing.y - 1)), ImGuiChildFlags_Borders);
    ImGui::PopStyleVar();
    auto v = visibleLines();
    if (v.empty()) { ImGui::Dummy(ImVec2(0, ui::s(8))); ImGui::TextDisabled("No line matches the filter."); }
    for (int i : v) bomRow(i);
    ImGui::EndChild();
    ImGui::PopStyleColor();
    if (!foot.empty()) ui::rich("<soft>" + foot + "</soft>", 0, 12.5f);
  }
  void bomRow(int i) {
    const auto& th = app::theme();
    auto& l = lines[i];
    bool d = done(i), isSel = sel == i;
    ImGui::PushID(i);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float W = ImGui::GetContentRegionAvail().x, pad = ui::s(6);
    dl->ChannelsSplit(2); dl->ChannelsSetCurrent(1);
    ImGui::SetCursorScreenPos(ImVec2(p0.x + pad, p0.y + pad));
    ImGui::BeginGroup();
    // line 1: tick box, count, value, footprint
    bool on = d;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(ui::s(2), ui::s(2)));
    if (ImGui::Checkbox("##placed", &on)) toggleLine(i, on);
    ImGui::PopStyleVar();
    ui::tooltip("Placed");
    ImGui::SameLine(0, ui::s(8));
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.inkSoft));
    ImGui::Text("%d\xC3\x97", (int)l.refs.size());
    ImGui::PopStyleColor();
    ImGui::SameLine(0, ui::s(8));
    float x0 = ImGui::GetCursorPosX();
    ImGui::PushFont(app::fontBold, 0);
    ImGui::PushStyleColor(ImGuiCol_Text, app::col4(d ? th.inkSoft : th.ink));
    S val = l.value.empty() ? "\xE2\x80\x93" : l.value;
    float right = ImGui::GetWindowContentRegionMax().x - pad;
    S fp = l.footprint;
    ImGui::PushFont(app::fontReg, 12.5f); float fpw = fp.empty() ? 0 : ImGui::CalcTextSize(fp.c_str()).x; ImGui::PopFont();
    float maxFp = (right - x0) * 0.45f;
    if (fpw > maxFp) fpw = maxFp;
    float valMax = right - x0 - fpw - ui::s(10);
    ImVec2 vp = ImGui::GetCursorScreenPos();
    ImGui::PushClipRect(vp, ImVec2(vp.x + valMax, vp.y + ImGui::GetFontSize() + 4), true);
    ImGui::TextUnformatted(val.c_str());
    ImGui::PopClipRect();
    ImGui::PopStyleColor();
    ImGui::PopFont();
    if (!fp.empty()) {
      ImGui::SameLine(); ImGui::SetCursorPosX(right - fpw);
      ImGui::PushFont(app::fontReg, 12.5f);
      ImVec2 fpp = ImGui::GetCursorScreenPos(); fpp.y += ui::s(1.5f);
      ImGui::SetCursorScreenPos(fpp);
      ImGui::PushClipRect(fpp, ImVec2(fpp.x + fpw, fpp.y + ImGui::GetFontSize() + 4), true);
      ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.inkSoft));
      ImGui::TextUnformatted(fp.c_str());
      ImGui::PopStyleColor();
      ImGui::PopClipRect();
      ImGui::PopFont();
      if (ImGui::IsItemHovered() && ImGui::CalcTextSize(fp.c_str()).x > fpw) ui::tooltip(fp.c_str());
    }
    // line 2: the designators as chips, the part number and LCSC link
    float cx = x0, chipH = ui::s(20), gap = ui::s(4);
    ImGui::SetCursorPosX(cx);
    ImGui::PushFont(app::fontMono, 12.5f);
    float lineY = ImGui::GetCursorPosY(), xx = cx;
    for (auto& r : l.refs) {
      Pos p; bool hp = pos(r, p);
      float w = ImGui::CalcTextSize(r.c_str()).x + ui::s(10);
      if (xx > cx && xx + w > right) { xx = cx; lineY += chipH + gap; }
      ImGui::SetCursorPos(ImVec2(xx, lineY));
      ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + w, a.y + chipH);
      bool clicked = ImGui::InvisibleButton(r.c_str(), ImVec2(w, chipH));
      bool hov = ImGui::IsItemHovered();
      bool foc = (teach ? tref == r : focus == r);
      bool pl = placed.count(r) > 0;
      ImU32 bg = foc ? C_FOCUS : hov ? ui::mix(th.surface2, th.accent, 0.18f) : th.surface2;
      ImU32 fg = foc ? IM_COL32(14, 17, 24, 255) : pl ? th.inkSoft : hp && p.side == "bottom" ? th.accent : th.ink;
      dl->AddRectFilled(a, b, bg, ui::s(4));
      if (!hp) {   // dashed frame: no position known
        float dash = ui::s(3);
        for (float t = a.x + 1; t < b.x - 1; t += 2 * dash) { dl->AddLine(ImVec2(t, a.y + 0.5f), ImVec2(std::min(t + dash, b.x - 1), a.y + 0.5f), th.inkSoft); dl->AddLine(ImVec2(t, b.y - 0.5f), ImVec2(std::min(t + dash, b.x - 1), b.y - 0.5f), th.inkSoft); }
        for (float t = a.y + 1; t < b.y - 1; t += 2 * dash) { dl->AddLine(ImVec2(a.x + 0.5f, t), ImVec2(a.x + 0.5f, std::min(t + dash, b.y - 1)), th.inkSoft); dl->AddLine(ImVec2(b.x - 0.5f, t), ImVec2(b.x - 0.5f, std::min(t + dash, b.y - 1)), th.inkSoft); }
      }
      ImVec2 ts = ImGui::CalcTextSize(r.c_str());
      dl->AddText(ImVec2(a.x + (w - ts.x) / 2, a.y + (chipH - ts.y) / 2), fg, r.c_str());
      if (pl && !foc) dl->AddLine(ImVec2(a.x + ui::s(4), (a.y + b.y) / 2), ImVec2(b.x - ui::s(4), (a.y + b.y) / 2), ui::alpha(th.inkSoft, 0.7f), 1);
      if (hov) ui::tooltip(((hp ? (p.side == "bottom" ? "Bottom side" : "Top side") : "Position unknown") + S(pl ? ", placed" : "")).c_str());
      if (clicked) { if (teach) tref = r; else select(i, r); }
      xx += w + gap;
    }
    ImGui::PopFont();
    ImGui::SetCursorPos(ImVec2(cx, lineY + chipH + ui::s(3)));
    S extra = l.mpn != l.value ? l.mpn : "";
    if (!extra.empty() || !l.lcsc.empty()) {
      ImGui::PushFont(app::fontReg, 12.5f);
      if (!extra.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.inkSoft)); ImGui::TextUnformatted(extra.c_str()); ImGui::PopStyleColor(); if (!l.lcsc.empty()) ImGui::SameLine(); }
      if (!l.lcsc.empty() && ui::link(l.lcsc.c_str())) app::openUrl("https://www.lcsc.com/product-detail/" + l.lcsc + ".html");
      if (!l.lcsc.empty()) ui::tooltip("Open the part at LCSC");
      ImGui::PopFont();
    }
    ImGui::EndGroup();
    ImVec2 g1 = ImGui::GetItemRectMax();
    ImVec2 p1(p0.x + W, g1.y + pad);
    dl->ChannelsSetCurrent(0);
    if (isSel) { dl->AddRectFilled(p0, p1, ui::alpha(th.accent, th.dark ? 0.22f : 0.12f)); dl->AddRectFilled(p0, ImVec2(p0.x + ui::s(3), p1.y), th.accent); }
    else if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p0, p1)) dl->AddRectFilled(p0, p1, ui::alpha(th.ink, 0.04f));
    if (d) dl->AddRectFilled(p0, p1, ui::alpha(th.ok, 0.07f));
    dl->AddLine(ImVec2(p0.x, p1.y), p1, th.line);
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(p0);
    ImGui::Dummy(ImVec2(W, p1.y - p0.y + 1));
    // a click on the row (not on a control) chooses the line
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(p0, p1) && ImGui::IsMouseReleased(0) && !ImGui::IsAnyItemHovered() &&
        ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 16) {
      if (teach) { S t; for (auto& r : l.refs) if (!hasPos(r)) { t = r; break; } tref = t.empty() ? l.refs[0] : t; }
      else select(sel == i && focus.empty() ? -1 : i, "");
    }
    if (isSel && scrollToSel) { ImGui::SetScrollHereY(0.3f); scrollToSel = false; }
    ImGui::PopID();
  }

  // ---------------------------------------------------------------- the board view
  float rad(double r) const { return std::max(ui::s(9), (float)(r * pz.zoom)); }
  ImVec2 scr(double x, double y) const { const auto& b = board->bbox; return pz.toScreen(ImVec2((float)(side == 0 ? x - b.x0 : b.x1 - x), (float)(b.y1 - y))); }
  void toBoard(ImVec2 sp, double& x, double& y) const { const auto& b = board->bbox; ImVec2 c = pz.toContent(sp); x = side == 0 ? b.x0 + c.x : b.x1 - c.x; y = b.y1 - c.y; }
  struct VP { S ref; double x, y, r; bool placed; };
  std::vector<VP> partsHere() const {
    std::vector<VP> v;
    for (auto& r : order) { Pos p; if (pos(r, p) && (p.side == "bottom") == (side == 1)) v.push_back({ r, p.x, p.y, lines[info.at(r).line].r, placed.count(r) > 0 }); }
    return v;
  }
  // the board picture again inside a circle: undims the selected parts
  void texCircle(ImDrawList* dl, ImVec2 c, float r, ImVec2 a, ImVec2 b) {
    int n = std::clamp((int)(r * 0.6f), 16, 64);
    ImTextureRef t = tex[side].ref();
    dl->PushTexture(t);
    dl->PrimReserve(n * 3, n + 1);
    ImU32 col = IM_COL32_WHITE;
    auto uv = [&](ImVec2 p) { return ImVec2((p.x - a.x) / (b.x - a.x), (p.y - a.y) / (b.y - a.y)); };
    ImDrawIdx base = (ImDrawIdx)dl->_VtxCurrentIdx;
    dl->PrimWriteVtx(c, uv(c), col);
    for (int k = 0; k < n; k++) { float ang = 2 * 3.14159265f * k / n; ImVec2 p(c.x + r * std::cos(ang), c.y + r * std::sin(ang)); dl->PrimWriteVtx(p, uv(p), col); }
    for (int k = 0; k < n; k++) { dl->PrimWriteIdx(base); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + k)); dl->PrimWriteIdx((ImDrawIdx)(base + 1 + (k + 1) % n)); }
    dl->PopTexture();
  }
  void dashedCircle(ImDrawList* dl, ImVec2 c, float r, ImU32 col, float w) {
    int n = std::max(12, (int)(2 * 3.14159265f * r / ui::s(9)));
    for (int k = 0; k < n; k++) { float a0 = 2 * 3.14159265f * k / n, a1 = a0 + 2 * 3.14159265f / n * 0.55f; dl->PathArcTo(c, r, a0, a1, 6); dl->PathStroke(col, 0, w); }
  }
  void label(ImDrawList* dl, ImVec2 s, float r, const S& t, bool strong, bool foc) {
    ImGui::PushFont(app::fontBold, 12);
    ImVec2 ts = ImGui::CalcTextSize(t.c_str());
    float w = ts.x + ui::s(8), h = ui::s(16), y = s.y - r - (strong ? ui::s(11) : 0);
    dl->AddRectFilled(ImVec2(s.x - w / 2, y - h / 2), ImVec2(s.x + w / 2, y + h / 2), strong ? (foc ? C_FOCUS : C_LIT) : C_LABEL, ui::s(2));
    dl->AddText(ImVec2(s.x - ts.x / 2, y - ts.y / 2), strong ? IM_COL32(14, 17, 24, 255) : IM_COL32_WHITE, t.c_str());
    ImGui::PopFont();
  }
  void boardView() {
    ImGuiIO& io = ImGui::GetIO();
    const auto& th = app::theme();
    ui::beginToolbar();
    if (ui::segmented("side", side, { "Top", "Bottom" }, ui::s(150))) { int s = side; side = -1; setSide(s); }
    ImGui::SameLine(0, ui::s(12));
    if (ui::button("\xE2\x88\x92", false, ui::s(30))) zoomCenter(1 / 1.5f);
    ui::tooltip("Zoom out (\xE2\x88\x92)");
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("+", false, ui::s(30))) zoomCenter(1.5f);
    ui::tooltip("Zoom in (+)");
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Fit")) pz.fit();
    ui::tooltip("Fit the board into the window (F)");
    ImGui::SameLine(0, ui::s(12));
    ImGui::BeginDisabled(order.empty());
    if (ui::button(teach ? "Teaching \xE2\x80\xA6" : "Teach positions", teach)) { if (teach) teach = false; else startTeach(); }
    ImGui::EndDisabled();
    ui::tooltip("Show where the parts are by clicking them on the board");
    ImGui::SameLine(0, ui::s(12));
    ImGui::BeginDisabled(sheetBusy > 0);
    if (ui::button("A4 sheet (PDF)\xE2\x80\xA6", !teach)) saveSheet();
    ImGui::EndDisabled();
    ui::tooltip("Board picture with numbered parts and the parts list on one A4 page, for soldering without a computer");
    if (busy > 0 || sheetBusy > 0) { ImGui::SameLine(); ui::spinner(ui::s(8)); }
    ui::toolbarHint("Wheel: zoom  \xC2\xB7  drag: move  \xC2\xB7  click a part to find its line");
    ui::endToolbar();
    if (teach) teachBar();
    const auto& bb = board->bbox;
    float W = (float)bb.w(), H = (float)bb.h();
    ImGui::SetCursorPos(ImVec2(0, ImGui::GetCursorPosY()));
    pz.margin = 24;
    bool wasDrag = pz.dragging;
    pz.update("##board", ImVec2(W, H));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(pz.origin, ImVec2(pz.origin.x + pz.size.x, pz.origin.y + pz.size.y), true);
    ImVec2 a = pz.toScreen(ImVec2(0, 0)), b = pz.toScreen(ImVec2(W, H));
    auto here = partsHere();
    std::vector<const VP*> litList;
    for (auto& p : here) if (lit(p.ref)) litList.push_back(&p);
    if (tex[side].tex) {
      dl->AddImage(tex[side].ref(), a, b);
      // dim the board, the selected parts stay bright
      if (!litList.empty()) {
        dl->AddRectFilled(a, b, C_DIM);
        dl->PushClipRect(a, b, true);
        for (auto* p : litList) texCircle(dl, scr(p->x, p->y), rad(p->r), a, b);
        dl->PopClipRect();
      }
    } else { dl->AddRect(a, b, th.line); ui::spinner(ui::s(10)); }
    // placed parts
    if (showPlaced) for (auto& p : here) {
      if (!p.placed || lit(p.ref)) continue;
      ImVec2 s = scr(p.x, p.y); float r = std::max(ui::s(3), std::min(ui::s(9), rad(p.r) * 0.45f));
      dl->AddCircleFilled(s, r, C_PLACED, 24);
      if (r > ui::s(5)) { ImVec2 pts[3] = { ImVec2(s.x - r * 0.45f, s.y), ImVec2(s.x - r * 0.1f, s.y + r * 0.38f), ImVec2(s.x + r * 0.5f, s.y - r * 0.4f) }; dl->AddPolyline(pts, 3, IM_COL32_WHITE, 0, ui::s(1.6f)); }
    }
    // rings around the selected parts
    S foc = teach ? tref : focus;
    for (auto* p : litList) { bool f = foc == p->ref; dl->AddCircle(scr(p->x, p->y), rad(p->r), f ? C_FOCUS : C_LIT, 48, ui::s(f ? 3 : 2.2f)); }
    if (labels || teach) for (auto& p : here) if (!lit(p.ref)) label(dl, scr(p.x, p.y), 0, p.ref, false, false);
    for (auto* p : litList) label(dl, scr(p->x, p->y), rad(p->r), p->ref, true, foc == p->ref);
    // hover, teach preview
    S newHover;
    bool released = pz.hovered && ImGui::IsMouseReleased(0) && !wasDrag && io.MouseDragMaxDistanceSqr[0] < 16;
    if (pz.hovered && !pz.dragging) {
      if (teach) {
        double x, y; toBoard(io.MousePos, x, y);
        ibom::Snap sn = io.KeyAlt ? ibom::Snap() : ibom::snap(pads[side], x, y);
        preview.on = true; preview.snapped = sn.ok; preview.x = sn.ok ? sn.x : x; preview.y = sn.ok ? sn.y : y; preview.pads = sn.pads;
        if (released) teachAt(preview.x, preview.y);
      } else {
        float bd = INFINITY; const VP* best = nullptr;
        for (auto& p : here) { ImVec2 s = scr(p.x, p.y); float d = std::hypot(s.x - io.MousePos.x, s.y - io.MousePos.y); if (d < rad(p.r) && d < bd) { bd = d; best = &p; } }
        if (best) { newHover = best->ref; ImGui::SetMouseCursor(ImGuiMouseCursor_Hand); }
        if (released) {
          if (!best) { if (sel >= 0 || !focus.empty()) select(-1, ""); }
          else { int i = info[best->ref].line; if (hidePlaced && done(i)) hidePlaced = false; filter.clear(); select(i, best->ref, true); }
        }
      }
    } else preview.on = false;
    hoverRef = newHover;
    if (!teach && !hoverRef.empty() && !lit(hoverRef)) for (auto& p : here) if (p.ref == hoverRef) dl->AddCircle(scr(p.x, p.y), rad(p.r), IM_COL32(255, 255, 255, 230), 48, ui::s(1.5f));
    if (teach && preview.on && !tref.empty()) {
      ImVec2 ps = scr(preview.x, preview.y); float pr = std::max(ui::s(8), (float)(lines[info[tref].line].r * pz.zoom));
      ImU32 c = preview.snapped ? C_SNAP : C_FOCUS;
      if (preview.snapped) dl->AddCircle(ps, pr, c, 48, ui::s(2)); else dashedCircle(dl, ps, pr, c, ui::s(2));
      float k = ui::s(6);
      dl->AddLine(ImVec2(ps.x - k, ps.y), ImVec2(ps.x + k, ps.y), c, ui::s(2)); dl->AddLine(ImVec2(ps.x, ps.y - k), ImVec2(ps.x, ps.y + k), c, ui::s(2));
      for (auto& d : preview.pads) { ImVec2 p0 = scr(d.x0, d.y1), p1 = scr(d.x1, d.y0); dl->AddRect(ImVec2(std::min(p0.x, p1.x), p0.y), ImVec2(std::max(p0.x, p1.x), p1.y), C_SNAP, 0, 0, ui::s(1.2f)); }
      ImGui::SetMouseCursor(ImGuiMouseCursor_Arrow);
    }
    dl->PopClipRect();
    // bring the selected parts into view
    if (showLit) {
      showLit = false;
      if (!litList.empty()) {
        float x0 = INFINITY, x1 = -INFINITY, y0 = INFINITY, y1 = -INFINITY;
        for (auto* p : litList) { ImVec2 s = scr(p->x, p->y); x0 = std::min(x0, s.x); x1 = std::max(x1, s.x); y0 = std::min(y0, s.y); y1 = std::max(y1, s.y); }
        float m = ui::s(60);
        ImVec2 o = pz.origin, sz = pz.size;
        if (x0 < o.x + m || y0 < o.y + m || x1 > o.x + sz.x - m || y1 > o.y + sz.y - m) { pz.ox += o.x + sz.x / 2 - (x0 + x1) / 2; pz.oy += o.y + sz.y / 2 - (y0 + y1) / 2; app::wake(); }
      }
    }
  }
  void teachBar() {
    const auto& th = app::theme();
    ImVec2 p = ImGui::GetCursorScreenPos(); float w = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->ChannelsSplit(2); dl->ChannelsSetCurrent(1);
    float pad = ui::s(12);
    ImGui::SetCursorScreenPos(ImVec2(p.x + pad, p.y + ui::s(8)));
    ImGui::BeginGroup();
    int have = 0; for (auto& r : order) have += hasPos(r);
    S q;
    if (!tref.empty()) {
      auto& l = lines[info[tref].line];
      q = "Click <code>" + esc(tref) + "</code> <b>" + esc(l.value) + "</b>" + (l.footprint.empty() ? "" : ", " + esc(l.footprint)) + " on the " + (side == 0 ? "top" : "bottom") +
          " side. <soft>(" + std::to_string(have) + " of " + std::to_string(order.size()) + " positions)</soft>";
    } else q = "All " + std::to_string(order.size()) + " parts have a position. Save the CPL file to keep them.";
    ui::rich(q, w - 2 * pad);
    ImGui::BeginDisabled(tref.empty()); if (ui::button("Skip")) { S n = missing(tref); if (!n.empty()) tref = n; } ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(6)); ImGui::BeginDisabled(hist.empty()); if (ui::button("Undo")) undo(); ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(6)); ImGui::BeginDisabled(tref.empty() || !taught.count(tref)); if (ui::button("Forget")) { taught.erase(tref); save(); } ImGui::EndDisabled();
    ui::tooltip("Forget the taught position of this part");
    ImGui::SameLine(0, ui::s(6)); ImGui::BeginDisabled(!have); if (ui::button("Save CPL file\xE2\x80\xA6", true)) saveCpl(); ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(6)); if (ui::button("Done")) teach = false;
    ui::note("Click the middle of the part; the click snaps to its pads (Alt+click: no snapping). Click a designator in the list to teach that one next.");
    ImGui::EndGroup();
    float y1 = ImGui::GetItemRectMax().y + ui::s(8);
    dl->ChannelsSetCurrent(0);
    dl->AddRectFilled(p, ImVec2(p.x + w, y1), ui::alpha(C_FOCUS, th.dark ? 0.12f : 0.18f));
    dl->AddLine(ImVec2(p.x, y1), ImVec2(p.x + w, y1), th.line);
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(ImVec2(p.x, y1 + 1));
  }

  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (!dropped.empty()) { auto d = dropped; dropped.clear(); openLocal(d); }
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_P, false) && board) saveSheet();
    if (!io.WantTextInput && !io.KeyCtrl && !io.KeyAlt) keys();
    sidebar();
    ui::beginView();
    if (!board) {
      bool c = false;
      ui::emptyState("No board yet", "Open the Gerber ZIP together with the BOM and the pick-and-place file, or drop them on this window. "
                     "Projects on GitHub load by their name, e.g. wagiminator/CH552-USB-OLED. "
                     "Choose a line and its parts light up on the board; tick them off as you solder.",
                     "Open files\xE2\x80\xA6", &c);
      if (c) openDialog();
    } else boardView();
    ui::endView();
  }
  void keys() {
    auto v = visibleLines();
    if ((ImGui::IsKeyPressed(ImGuiKey_DownArrow) || ImGui::IsKeyPressed(ImGuiKey_UpArrow)) && !v.empty()) {
      bool down = ImGui::IsKeyPressed(ImGuiKey_DownArrow);
      int cur = -1; for (size_t k = 0; k < v.size(); k++) if (v[k] == sel) cur = (int)k;
      int n = down ? (cur < 0 ? 0 : std::min((int)v.size() - 1, cur + 1)) : (cur < 0 ? (int)v.size() - 1 : std::max(0, cur - 1));
      select(v[n], "", true);
    }
    if (ImGui::IsKeyPressed(ImGuiKey_Space, false) && sel >= 0) toggleLine(sel, !done(sel));
    if (ImGui::IsKeyPressed(ImGuiKey_N, false) && !lines.empty()) next();
    if (board) {
      if (ImGui::IsKeyPressed(ImGuiKey_T, false)) setSide(0);
      if (ImGui::IsKeyPressed(ImGuiKey_B, false)) setSide(1);
      if (ImGui::IsKeyPressed(ImGuiKey_Equal) || ImGui::IsKeyPressed(ImGuiKey_KeypadAdd)) zoomCenter(1.5f);
      if (ImGui::IsKeyPressed(ImGuiKey_Minus) || ImGui::IsKeyPressed(ImGuiKey_KeypadSubtract)) zoomCenter(1 / 1.5f);
      if (ImGui::IsKeyPressed(ImGuiKey_F, false)) pz.fit();
    }
    if (ImGui::IsKeyPressed(ImGuiKey_L, false)) { labels = !labels; app::store::setFlag("labels", labels); }
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) { if (teach) teach = false; else select(-1, ""); }
  }
  void status() override {
    if (!board) { ImGui::TextUnformatted("No board loaded  \xC2\xB7  drop the Gerber ZIP, BOM and pick-and-place file on the window"); return; }
    if (!hoverRef.empty()) {
      auto& l = lines[info[hoverRef].line];
      ImGui::Text("%s  %s%s%s%s", hoverRef.c_str(), l.value.c_str(), l.footprint.empty() ? "" : "  \xC2\xB7  ", l.footprint.c_str(), placed.count(hoverRef) ? "  \xC2\xB7  placed" : "");
      return;
    }
    if (teach && preview.on) { ImGui::Text("X %s mm   Y %s mm%s", num::fixed(preview.x, 2).c_str(), num::fixed(preview.y, 2).c_str(), preview.snapped ? "  \xC2\xB7  snapped to the pads" : ""); return; }
    const auto& bb = board->bbox;
    ImGui::Text("%s  \xC2\xB7  %s \xC3\x97 %s mm  \xC2\xB7  click a part on the board to find it in the list", name.c_str(), num::fixed(bb.w(), 1).c_str(), num::fixed(bb.h(), 1).c_str());
  }
  void help() override {
    ui::rich("<b>Interactive BOM</b> puts the bill of materials next to a picture of the board made from its Gerber files, for soldering a board by hand. "
             "Choose a line and its parts light up on the board; tick them off as you go.<br><br>"
             "\xE2\x80\xA2 <b>Files:</b> the Gerber files (as ZIP or single files), the BOM (EasyEDA .tsv, KiCad .csv, JLCPCB .csv) and the pick-and-place file "
             "(EasyEDA, JLCPCB CPL, KiCad .pos/.csv, Eagle .mnt). Open them together (Ctrl+O) or drop them on the window.<br>"
             "\xE2\x80\xA2 <b>GitHub:</b> enter a repository as owner/name; the Gerber ZIP, BOM and CPL files are looked up there. For the boards of wagiminator's projects "
             "the part positions come with the program; they are found by the EasyEDA id in the Gerber files, also for files from your computer.<br>"
             "\xE2\x80\xA2 <b>Without pick-and-place file</b> the positions are unknown. Choose <i>Teach positions</i> and click each part once on the board; "
             "save the result as CPL file next to the BOM.<br>"
             "\xE2\x80\xA2 <b>Soldering:</b> choose a line (N: the next one), its parts light up. Tick the line when it is done; the progress is kept for each board. "
             "\xE2\x80\x9CSmall parts first\xE2\x80\x9D is a good order for hand soldering.<br>"
             "\xE2\x80\xA2 <b>View:</b> wheel zooms, dragging moves, double click fits. Click a part on the board to find its line.<br>"
             "\xE2\x80\xA2 <b>Keys:</b> \xE2\x86\x91/\xE2\x86\x93 choose the line, Space ticks it, N next line, T and B switch the side, +/\xE2\x88\x92 zoom, F fits, L designators, Esc clears.<br>"
             "\xE2\x80\xA2 <b>A4 sheet:</b> a PDF with the board picture, the parts numbered by line and the parts list with boxes to tick, for the workbench without a computer. "
             "It uses the order chosen above the list.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "interactive-bom"; cfg.exe = "interactivebom"; cfg.title = "Interactive BOM"; cfg.bin = "InteractiveBOM"; cfg.version = PT_VERSION;
  cfg.about = "The bill of materials next to a picture of the board made from its Gerber files, for soldering by hand.";
  cfg.w = 1360; cfg.h = 860;
  static Ibom tool;
  return app::run(cfg, tool, argc, argv);
}
