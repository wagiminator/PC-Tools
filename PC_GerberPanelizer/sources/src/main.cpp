// Gerber Panelizer: several boards or copies of one board on a panel
#include "app.h"
#include "ui.h"
#include "num.h"
#include "zipio.h"
#include "gerber.h"
#include "panel.h"
#include <thread>
#include <atomic>
#include <mutex>
#include <algorithm>
#include <regex>
#include <cstring>
#include <utility>

typedef std::string S;

namespace {

struct Board { int id; panel::DesignP design; int count, rot; };

struct Panelizer : app::Tool {
  panel::Options o;
  int side = 0, mask = 0;
  std::vector<Board> boards;
  int nextId = 1;
  std::unique_ptr<panel::Result> result;
  std::shared_ptr<gerber::Board> preview;
  std::vector<S> loadErr;
  app::Texture tex;
  double texScale = 0;
  std::atomic<int> job{ 0 }, busy{ 0 };
  std::mutex mu;
  struct Done { int job; double scale; gerber::Image img; };
  std::vector<Done> done;
  ui::PanZoom pz;
  double dirtyAt = -1;

  // ---------------------------------------------------------------- settings
  void init() override {
    using namespace app::store;
    o.perRow = (int)getNum("perRow", 0); o.gap = getNum("gap", 2); o.mode = get("mode", "tabs"); o.tabW = getNum("tabW", 3); o.perEdge = (int)getNum("perEdge", 0);
    o.bites = flag("bites", true); o.biteD = getNum("biteD", 0.5); o.bitePitch = getNum("bitePitch", 0.8); o.biteOff = getNum("biteOff", 0.25);
    o.vsOnOutline = flag("vsOnOutline", false); o.frame = get("frame", "tb"); o.rail = getNum("rail", 5); o.fiducials = flag("fiducials", true);
    o.fidD = getNum("fidD", 1); o.fidMask = getNum("fidMask", 2); o.tooling = flag("tooling", true); o.toolD = getNum("toolD", 2); o.name = get("name", "panel");
    side = (int)getNum("side", 0); mask = (int)getNum("mask", 0);
  }
  void saveOpts() {
    using namespace app::store;
    setNum("perRow", o.perRow); setNum("gap", o.gap); set("mode", o.mode); setNum("tabW", o.tabW); setNum("perEdge", o.perEdge);
    setFlag("bites", o.bites); setNum("biteD", o.biteD); setNum("bitePitch", o.bitePitch); setNum("biteOff", o.biteOff);
    setFlag("vsOnOutline", o.vsOnOutline); set("frame", o.frame); setNum("rail", o.rail); setFlag("fiducials", o.fiducials);
    setNum("fidD", o.fidD); setNum("fidMask", o.fidMask); setFlag("tooling", o.tooling); setNum("toolD", o.toolD); set("name", o.name);
    setNum("side", side); setNum("mask", mask);
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--demo") { addDemo(); return true; }
    if (a == "--copies") { if (!boards.empty()) boards.back().count = atoi(v.c_str()); update(); return true; }
    if (a == "--mode") { o.mode = v; update(); return true; }
    if (a == "--frame") { o.frame = v; update(); return true; }
    if (a == "--export") { exportTo(v); return true; }
    return false;
  }
  // ---------------------------------------------------------------- loading
  void addPaths(const std::vector<S>& paths) {
    std::vector<S> zips, loose;
    for (auto& p : paths) (app::extLower(p) == "zip" ? zips : loose).push_back(p);
    for (auto& z : zips) {
      std::vector<gerber::Raw> raws;
      S err = gerber::readInputs({ z }, raws);
      if (!err.empty()) { loadErr.push_back(app::baseName(z) + " is not a ZIP file that can be read."); continue; }
      S name = app::baseName(z); name = name.substr(0, name.size() - 4);
      name = std::regex_replace(name, std::regex("[_-]?gerbers?$", std::regex::icase), "");
      std::vector<gerber::File> fs;
      for (auto& r : raws) if (app::extLower(r.name) != "zip") fs.push_back({ r.name, S(r.data.begin(), r.data.end()), "" });
      addDesign(name, fs);
    }
    if (!loose.empty()) {
      std::vector<gerber::File> fs; std::vector<S> names;
      for (auto& p : loose) { S t; if (app::readText(p, t)) { fs.push_back({ app::baseName(p), t, "" }); names.push_back(app::baseName(p)); } }
      addDesign(commonName(names), fs);
    }
    update();
  }
  static S commonName(const std::vector<S>& names) {
    S p = names.empty() ? "board" : names[0];
    for (auto& n : names) while (!p.empty() && n.rfind(p, 0) != 0) p.pop_back();
    while (!p.empty() && strchr("._-", p.back())) p.pop_back();
    p = std::regex_replace(p, std::regex("[_-]?(gerber|gerbers)?$", std::regex::icase), "");
    return p.size() >= 2 ? p : "board";
  }
  void addDesign(const S& name, const std::vector<gerber::File>& files) {
    auto d = panel::makeDesign(name, files);
    if (d->loops.empty()) { loadErr.push_back(name + ": no board found in these files (no outline and no copper)."); return; }
    boards.push_back({ nextId++, d, boards.empty() ? 4 : 1, 0 });
  }
  void addDemo() {
    std::vector<gerber::File> fs;
    for (const char* n : { "demo-F_Cu.gbr", "demo-B_Cu.gbr", "demo-F_Mask.gbr", "demo-B_Mask.gbr", "demo-F_Silkscreen.gbr", "demo-Edge_Cuts.gbr", "demo-PTH.drl", "demo-NPTH.drl" }) {
      S t; if (app::readText(app::dataPath(S("demo/") + n), t)) fs.push_back({ n, t, "" });
    }
    addDesign("Demo board", fs);
    update();
  }
  void openDialog() {
    app::openFile({ { "Gerber files and ZIP archives", "zip;gbr;ger;drl;xln;txt;exc;gtl;gbl;gts;gbs;gto;gbo;gtp;gbp;gko;gm1;gml;g1;g2;g3;g4;cmp;sol;nc;drd" }, { "All files", "*" } },
                  [this](std::vector<S> p) { if (!p.empty()) addPaths(p); }, true, "gerber");
  }
  void drop(const S& p) override { addPaths({ p }); }

  // ---------------------------------------------------------------- building
  void update() { dirtyAt = app::now(); app::wakeAfter(0.06); }
  void run() {
    dirtyAt = -1;
    std::vector<panel::Item> items;
    for (auto& b : boards) for (int i = 0; i < b.count; i++) items.push_back({ b.design, b.rot });
    result.reset(); preview.reset();
    if (!items.empty()) result = panel::build(items, o);
    if (result) {
      std::vector<gerber::File> fs;
      for (auto& f : result->files) fs.push_back({ f.name, f.text, f.type == "vscore" ? "ignore" : f.type });
      preview = std::make_shared<gerber::Board>(gerber::buildBoard(fs));
      if (!preview->bbox.valid()) preview.reset();
    }
    pz.fitPending = pz.fitPending || !tex.tex;
    draw(0);
  }
  double baseScale() const { const auto& b = preview->bbox; double s = std::min(24.0, 2400 / std::max(b.w(), b.h())); if (b.w() * s * b.h() * s > 9e6) s = std::sqrt(9e6 / (b.w() * b.h())); return s; }
  void draw(double scale) {
    if (!preview) { tex.release(); return; }
    if (scale <= 0) scale = std::max(baseScale(), texScale > 0 ? std::min(texScale, baseScale() * 3) : 0.0);
    int j = ++job; busy++;
    auto b = preview;
    gerber::RenderOpts ro; ro.top = side == 0; ro.scale = scale; ro.mask = mask; ro.silk = gerber::MASK_COLORS[mask].silk; ro.finish = 1;
    std::thread([this, b, ro, j]() {
      gerber::Image img = gerber::render(*b, ro);
      { std::lock_guard<std::mutex> l(mu); done.push_back({ j, ro.scale, std::move(img) }); }
      busy--; app::wake();
    }).detach();
  }
  void tick() override {
    if (dirtyAt >= 0 && app::now() - dirtyAt > 0.05) run();
    std::vector<Done> d; { std::lock_guard<std::mutex> l(mu); d.swap(done); }
    for (auto& r : d) if (r.job == job) { tex.update(r.img.px.data(), r.img.w, r.img.h, r.img.w * 4); texScale = r.scale; app::wake(); }
  }
  bool exportTo(const S& path) {
    if (dirtyAt >= 0) run();
    if (!result) return false;
    zipio::Writer z;
    for (auto& f : result->files) z.add(f.name, f.text);
    std::vector<uint8_t> out;
    bool ok = z.finish(out) && app::writeFile(path, out.data(), out.size());
    app::toast(ok ? "Saved " + app::baseName(path) : "The ZIP file could not be saved.", !ok);
    return ok;
  }
  void save() {
    if (!result) return;
    app::saveFile({ { "ZIP archive", "zip" } }, (o.name.empty() ? "panel" : o.name) + "-gerber.zip", [this](S p) {
      if (p.empty()) return;
      if (app::extLower(p) != "zip") p += ".zip";
      exportTo(p);
    }, "zip");
  }

  // ---------------------------------------------------------------- UI
  void menuFile() override {
    if (ImGui::MenuItem("Add a board\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Add the demo board")) addDemo();
    if (ImGui::MenuItem("Save panel as ZIP\xE2\x80\xA6", "Ctrl+S", false, result != nullptr)) save();
    if (ImGui::MenuItem("Remove all boards", nullptr, false, !boards.empty())) { boards.clear(); update(); }
    ImGui::Separator();
  }
  void sidebar() {
    ui::beginSidebar(330);
    bool ch = false;
    ui::section("Boards", true);
    float bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
    if (ui::button("Add a board\xE2\x80\xA6", true, bw)) openDialog();
    ImGui::SameLine(0, ui::s(8));
    if (ui::button("Demo board", false, bw)) addDemo();
    ui::note("Or drop a ZIP or the files of one board on the window.");
    int del = -1;
    for (size_t i = 0; i < boards.size(); i++) {
      auto& b = boards[i]; auto& d = *b.design;
      ImGui::PushID(b.id);
      ImGui::Dummy(ImVec2(0, ui::s(4)));
      ImVec2 p0 = ImGui::GetCursorScreenPos();
      ImGui::GetWindowDrawList()->AddLine(ImVec2(p0.x, p0.y - ui::s(3)), ImVec2(p0.x + ImGui::GetContentRegionAvail().x, p0.y - ui::s(3)), ui::alpha(app::theme().line, 0.7f));
      ImGui::PushFont(app::fontBold, 14.5f);
      ImGui::TextUnformatted(d.name.c_str());
      ImGui::PopFont();
      ImGui::SameLine(ImGui::GetContentRegionAvail().x + ImGui::GetCursorPosX() - ui::s(22));
      if (ImGui::SmallButton("\xC3\x97")) del = (int)i;
      ui::tooltip("Remove this board");
      ui::note(panel::fmtN(d.w, 2) + " \xC3\x97 " + panel::fmtN(d.h, 2) + " mm, " + std::to_string(d.layerCount) + " copper layers, " +
               std::to_string(d.pth.size() + d.npth.size()) + " holes" + (d.rect ? "" : ", not a plain rectangle"));
      ui::beginFields(90);
      ui::nextField(1);
      if (ui::integer("Copies", b.count, 0, 200, 1)) ch = true;
      ui::nextField(2);
      int r = b.rot / 90;
      ImGui::PushFont(app::fontBold, 13.0f); ui::rich("Rotation", 0, 13.0f); ImGui::PopFont();
      ImGui::SetCursorPosY(ImGui::GetCursorPosY() - ui::s(5));
      if (ui::segmented("rot", r, { "0\xC2\xB0", "90\xC2\xB0", "180\xC2\xB0", "270\xC2\xB0" }, ImGui::GetContentRegionAvail().x)) { b.rot = r * 90; ch = true; }
      ui::endFields();
      for (auto& w : d.warnings) ui::rich("<warn>" + w + "</warn>", 0, 13);
      ImGui::PopID();
    }
    if (del >= 0) { boards.erase(boards.begin() + del); ch = true; }

    ui::section("Arrangement");
    ui::beginFields(120);
    ui::nextField(); ch |= ui::integer("Boards per row", o.perRow, 0, 50, 0, 0, "auto");
    ui::nextField(); ImGui::BeginDisabled(o.mode == "vscore"); ch |= ui::number("Spacing", o.gap, 0.5, 20, 2, "mm"); ImGui::EndDisabled();
    ui::endFields();
    int sep = o.mode == "vscore";
    if (ui::segmented("sep", sep, { "Tabs", "V-score" }, ImGui::GetContentRegionAvail().x)) { o.mode = sep ? "vscore" : "tabs"; ch = true; }
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    if (o.mode == "tabs") {
      ui::beginFields(120);
      ui::nextField(); ch |= ui::number("Tab width", o.tabW, 1, 20, 3, "mm");
      ui::nextField(); int pe = o.perEdge; if (ui::combo("Tabs per edge", pe, { "Automatic", "1", "2", "3", "4" })) { o.perEdge = pe; ch = true; }
      ui::endFields();
      ch |= ui::check("Mouse bites (rows of small holes)", o.bites);
      if (o.bites) {
        ui::beginFields(80);
        ui::nextField(); ch |= ui::number("Hole", o.biteD, 0.2, 1.5, 0.5, "mm");
        ui::nextField(); ch |= ui::number("Pitch", o.bitePitch, 0.4, 3, 0.8, "mm");
        ui::nextField(); ch |= ui::number("Into board", o.biteOff, -0.5, 1, 0.25, "mm");
        ui::endFields();
      }
    } else {
      ui::note("The boards touch each other; the score lines run straight across the panel between them. They go into a file of their own.");
      ch |= ui::check("Draw the score lines on the outline layer too", o.vsOnOutline);
    }

    ui::section("Frame");
    int fr = o.frame == "none" ? 0 : o.frame == "tb" ? 1 : o.frame == "lr" ? 2 : 3;
    if (ui::segmented("frame", fr, { "None", "Top, bottom", "Left, right", "All round" }, ImGui::GetContentRegionAvail().x)) {
      const char* F[] = { "none", "tb", "lr", "all" }; o.frame = F[fr]; ch = true;
    }
    if (o.frame != "none") {
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      ui::beginFields(120);
      ui::nextField(); ch |= ui::number("Rail width", o.rail, 2, 30, 5, "mm");
      ui::endFields();
      ch |= ui::check("Fiducials (three, for the assembly machine)", o.fiducials);
      if (o.fiducials) {
        ui::beginFields(120);
        ui::nextField(); ch |= ui::number("Copper", o.fidD, 0.5, 3, 1, "mm");
        ui::nextField(); ch |= ui::number("Mask opening", o.fidMask, 1, 5, 2, "mm");
        ui::endFields();
      }
      ch |= ui::check("Tooling holes (four, not plated)", o.tooling);
      if (o.tooling) { ui::beginFields(120); ui::nextField(); ch |= ui::number("Diameter", o.toolD, 1, 5, 2, "mm"); ui::endFields(); }
    }

    ui::section("Files");
    ui::nextField();
    if (ui::field("Name", o.name) ) {}
    if (ImGui::IsItemDeactivatedAfterEdit()) {
      S n; bool lb = false;
      for (char c : o.name) { bool ok = isalnum((unsigned char)c) || c == '_' || c == '.' || c == '-'; if (ok) { n += c; lb = false; } else if (!lb) { n += '_'; lb = true; } }
      while (!n.empty() && (n.front() == '_' )) n.erase(0, 1);
      o.name = n.empty() ? "panel" : n; ch = true;
    }
    ImGui::BeginDisabled(!result);
    if (ui::button("Save ZIP\xE2\x80\xA6", true, -1)) save();
    ImGui::EndDisabled();
    if (result) {
      for (auto& f : result->files) {
        S sz = f.text.size() < 1024 ? std::to_string(f.text.size()) + " B" : f.text.size() < 1048576 ? num::fixed(f.text.size() / 1024.0, 1) + " KB" : num::fixed(f.text.size() / 1048576.0, 2) + " MB";
        ImGui::PushFont(app::fontMono, 12.5f); ImGui::TextUnformatted(f.name.c_str()); ImGui::PopFont();
        ImGui::SameLine(); ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(sz.c_str()).x);
        ImGui::TextDisabled("%s", sz.c_str());
      }
    }
    if (ch) { saveOpts(); update(); }
    ui::endSidebar();
  }
  S infoText() const {
    if (!result) return boards.empty() ? "" : "No copies on the panel.";
    S t = "Panel " + panel::fmtN(result->L.W, 2) + " \xC3\x97 " + panel::fmtN(result->L.H, 2) + " mm with " + std::to_string(result->boards) +
          (result->boards == 1 ? " board" : " boards") + ", " + std::to_string(result->layerCount) + " copper layers";
    if (o.mode == "vscore") t += ", " + std::to_string(result->vlines.size()) + " score lines";
    else t += ", " + std::to_string(result->tabs.size()) + " tabs" + (result->bites.empty() ? "" : " and " + std::to_string(result->bites.size()) + " mouse-bite holes");
    return t + ".";
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) save();
    sidebar();
    ui::beginView();
    if (boards.empty()) {
      bool a = false;
      ui::emptyState("Add a board", "Add the Gerber files of a board: a ZIP as it goes to the board house, or the single files together. "
                     "Or try the demo board (File menu).", "Add a board\xE2\x80\xA6", &a);
      if (a) openDialog();
      ui::endView();
      return;
    }
    ui::beginToolbar();
    if (ui::segmented("side", side, { "Top", "Bottom" }, ui::s(160))) { saveOpts(); draw(texScale); }
    ImGui::SameLine(0, ui::s(14));
    ImGui::SetNextItemWidth(ui::s(110));
    std::vector<S> mc; for (auto& m : gerber::MASK_COLORS) mc.push_back(m.name);
    if (ui::combo("##mask", mask, mc, ui::s(110))) { saveOpts(); draw(texScale); }
    ImGui::SameLine(0, ui::s(14));
    if (ui::button("Fit")) pz.fit();
    if (busy > 0) { ImGui::SameLine(); ui::spinner(ui::s(8)); }
    ImGui::SameLine(0, ui::s(14));
    ImGui::TextDisabled("%s", infoText().c_str());
    ui::endToolbar();
    // warnings at the bottom of the view
    std::vector<S> warns = loadErr;
    if (result) warns.insert(warns.end(), result->warnings.begin(), result->warnings.end());
    float wh = 0;
    for (auto& w : warns) wh += ui::richSize(w, ImGui::GetContentRegionAvail().x - ui::s(40), 13.5f).y + ui::s(2);
    if (wh > 0) wh = std::min(wh + ui::s(24), ImGui::GetContentRegionAvail().y * 0.35f);
    if (preview) {
      const auto& bb = preview->bbox;
      pz.margin = 40;
      pz.update("##panel", ImVec2((float)bb.w(), (float)bb.h()), ImVec2(0, ImGui::GetContentRegionAvail().y - wh));
      ImDrawList* dl = ImGui::GetWindowDrawList();
      dl->PushClipRect(pz.origin, ImVec2(pz.origin.x + pz.size.x, pz.origin.y + pz.size.y), true);
      ImVec2 a = pz.toScreen(ImVec2(0, 0)), b = pz.toScreen(ImVec2((float)bb.w(), (float)bb.h()));
      if (tex.tex) dl->AddImage(tex.ref(), a, b);
      // score lines are not part of the board picture: draw them dashed
      if (result && !result->vlines.empty()) {
        bool top = side == 0;
        auto X = [&](double x) { return (float)(top ? x - bb.x0 : bb.x1 - x); };
        auto Y = [&](double y) { return (float)(bb.y1 - y); };
        float lw = std::max(1.0f, 0.25f * pz.zoom), dash = 2 * pz.zoom, gapd = 1.2f * pz.zoom;
        for (auto& l : result->vlines) {
          ImVec2 p = pz.toScreen(ImVec2(X(l.x0), Y(l.y0))), q = pz.toScreen(ImVec2(X(l.x1), Y(l.y1)));
          float len = std::hypot(q.x - p.x, q.y - p.y), ux = (q.x - p.x) / len, uy = (q.y - p.y) / len;
          for (float t = 0; t < len; t += dash + gapd) { float e = std::min(len, t + dash); dl->AddLine(ImVec2(p.x + ux * t, p.y + uy * t), ImVec2(p.x + ux * e, p.y + uy * e), IM_COL32(255, 80, 60, 230), lw); }
        }
      }
      dl->PopClipRect();
      double need = std::min(60.0, std::max(baseScale(), (double)pz.zoom * io.DisplayFramebufferScale.x * 1.1));
      need = std::min(need, 8000 / std::max(bb.w(), bb.h()));
      if (need > texScale * 1.35 && busy == 0 && !pz.dragging) { static double t0 = 0, last = 0; if (last != need) { last = need; t0 = app::now(); app::wakeAfter(0.35); } else if (app::now() - t0 > 0.3) { draw(need); last = 0; } }
    } else ImGui::Dummy(ImVec2(0, ImGui::GetContentRegionAvail().y - wh));
    if (wh > 0) {
      ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(app::theme().surface));
      ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(20), ui::s(8)));
      ImGui::BeginChild("##warn", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
      for (auto& w : warns) ui::rich("<warn>\xE2\x9A\xA0 " + w + "</warn>", 0, 13.5f);
      ImGui::EndChild();
      ImGui::PopStyleVar(); ImGui::PopStyleColor();
    }
    ui::endView();
  }
  void status() override {
    if (!result) { ImGui::TextUnformatted(boards.empty() ? "No boards  \xC2\xB7  add the Gerber files of a board" : "No copies on the panel"); return; }
    ImGui::Text("%s  \xC2\xB7  %d files  \xC2\xB7  picture drawn from the generated files", infoText().c_str(), (int)result->files.size());
  }
  void help() override {
    ui::rich("<b>Gerber Panelizer</b> puts several boards, or many copies of one board, onto a panel: held by tabs with mouse bites or separated by V-score, "
             "with a frame, fiducials and tooling holes. The result is a ZIP with Gerber and Excellon files for the board house.<br><br>"
             "\xE2\x80\xA2 <b>Files:</b> Gerber RS-274X and X2 from KiCad, EasyEDA, Eagle, Altium and others, with Excellon drill files. The layers are found by name and by the X2 attributes; "
             "plated and not plated holes stay apart. Inner layers of multilayer boards are kept.<br>"
             "\xE2\x80\xA2 <b>Tabs</b> join the boards with each other and with the frame across the milled gap. The board house mills along the outline, which runs around boards, tabs and frame. "
             "2 mm spacing is what most board houses mill.<br>"
             "\xE2\x80\xA2 <b>Mouse bites</b> are rows of small holes where a tab meets a board, so it breaks cleanly. \xE2\x80\x9CInto board\xE2\x80\x9D moves them a little inside the board edge.<br>"
             "\xE2\x80\xA2 <b>V-score</b> needs rectangular boards of the same size: the board house cuts V-grooves from both sides along straight lines. Ask your board house which layer it wants the score lines on.<br>"
             "\xE2\x80\xA2 <b>Frame:</b> rails for handling and for the assembly machine, with fiducials (bare copper dots) and tooling holes.<br>"
             "\xE2\x80\xA2 <b>Ordering:</b> board houses often count each design on a panel and may charge extra for panels made by the customer; check their rules before you order.<br>"
             "\xE2\x80\xA2 The picture is drawn from the files that go into the ZIP, read back with the parser of the Gerber Viewer.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "panelizer"; cfg.exe = "gerberpanelizer"; cfg.title = "Gerber Panelizer"; cfg.bin = "GerberPanelizer"; cfg.version = PT_VERSION;
  cfg.about = "Several boards or copies of one board on a panel: tabs with mouse bites or V-score, frame, fiducials and tooling holes, Gerber and Excellon files as ZIP.";
  static Panelizer tool;
  return app::run(cfg, tool, argc, argv);
}
