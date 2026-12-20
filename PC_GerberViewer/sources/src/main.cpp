// Gerber Viewer: top and bottom side of a PCB from its Gerber and drill files
#include "app.h"
#include "ui.h"
#include "num.h"
#include "gerber.h"
#include <thread>
#include <atomic>
#include <mutex>
#include <memory>
#include <algorithm>
#include <utility>

typedef std::string S;

namespace {

struct Rendered { int job; bool top; double scale; gerber::Image img; };

struct Viewer : app::Tool {
  std::vector<gerber::File> files;
  std::shared_ptr<gerber::Board> board;
  S base = "pcb", fileLabel, error;
  int mask = 0, silk = 0, finish = 0, dpiIdx = 1, side = 2;   // side: 0 top, 1 bottom, 2 both
  app::Texture tex[2];
  double texScale[2] = { 0, 0 };
  std::atomic<int> job{ 0 };
  std::atomic<int> busy{ 0 };
  std::mutex mu;
  std::vector<Rendered> done;
  ui::PanZoom pz;
  double wantScale = 0, lastZoomT = 0;
  bool exporting = false;
  S shotSide;

  void init() override {
    mask = (int)app::store::getNum("mask", 0); silk = (int)app::store::getNum("silk", 0);
    finish = (int)app::store::getNum("finish", 0); dpiIdx = (int)app::store::getNum("dpi", 1); side = (int)app::store::getNum("side", 2);
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--side") { side = v == "top" ? 0 : v == "bottom" ? 1 : 2; return true; }
    if (a == "--mask") { for (int i = 0; i < 7; i++) if (v == gerber::MASK_COLORS[i].key) { mask = i; silk = gerber::MASK_COLORS[i].silk; } return true; }
    if (a == "--finish") { for (int i = 0; i < 3; i++) if (v == gerber::FINISHES[i].key) finish = i; return true; }
    return false;
  }
  // ---------------------------------------------------------------- loading
  void open() {
    app::openFile({ { "Gerber files and ZIP archives", "zip;gbr;ger;gtl;gbl;gts;gbs;gto;gbo;gko;gm1;drl;xln;txt;exc;nc" }, { "All files", "*" } },
                  [this](std::vector<S> p) { if (!p.empty()) load(p); }, true, "gerber");
  }
  void drop(const S& p) override { load({ p }); }
  void load(const std::vector<S>& paths) {
    std::vector<gerber::Raw> raws;
    S err = gerber::readInputs(paths, raws);
    if (!err.empty()) { error = err; return; }
    auto fs = gerber::classify(raws);
    bool any = false;
    for (auto& f : fs) if (f.type == "top-copper" || f.type == "bottom-copper" || f.type == "outline" || f.type == "drill") any = true;
    if (!any) {
      error = paths.size() == 1 ? "No Gerber or drill files were found in \xE2\x80\x9C" + app::baseName(paths[0]) + "\xE2\x80\x9D. Choose a ZIP archive with Gerber files or the Gerber files themselves."
                                : "No Gerber or drill files were found. Choose a ZIP archive with Gerber files or the Gerber files themselves.";
      return;
    }
    files = std::move(fs);
    if (paths.size() == 1) { base = app::baseName(paths[0]); size_t d = base.rfind('.'); if (d != S::npos) base = base.substr(0, d); fileLabel = app::baseName(paths[0]); }
    else { base = "pcb"; fileLabel = std::to_string(paths.size()) + " files"; }
    error.clear();
    build();
  }
  void build() {
    auto b = std::make_shared<gerber::Board>(gerber::buildBoard(files));
    if (!b->bbox.valid()) { error = "The files contain no drawing that could be shown. Check the layer assignment."; board.reset(); return; }
    board = b;
    tex[0].release(); tex[1].release(); texScale[0] = texScale[1] = 0;
    pz.fitPending = true;
    app::setTitleSuffix(fileLabel);
    redraw(previewScale());
  }
  double previewScale() const {
    const auto& bb = board->bbox; double lng = std::max(bb.w(), bb.h());
    return std::max(4.0, std::min(80.0, 2400 / lng));
  }
  // render both sides in a worker thread
  void redraw(double scale) {
    if (!board) return;
    int j = ++job;
    busy++;
    auto b = board;
    gerber::RenderOpts o; o.mask = mask; o.silk = silk; o.finish = finish; o.scale = scale;
    std::thread([this, b, o, j]() {
      for (int s = 0; s < 2; s++) {
        if (job != j) break;
        gerber::RenderOpts oo = o; oo.top = s == 0;
        Rendered r{ j, oo.top, o.scale, gerber::render(*b, oo) };
        std::lock_guard<std::mutex> l(mu);
        done.push_back(std::move(r));
        app::wake();
      }
      busy--;
      app::wake();
    }).detach();
  }
  void tick() override {
    std::vector<Rendered> d;
    { std::lock_guard<std::mutex> l(mu); d.swap(done); }
    for (auto& r : d) {
      if (r.job != job) continue;
      int i = r.top ? 0 : 1;
      tex[i].update(r.img.px.data(), r.img.w, r.img.h, r.img.w * 4);
      texScale[i] = r.scale;
      app::wake();
    }
  }
  double exportScale() const {
    const auto& bb = board->bbox;
    const double dpis[] = { 300, 600, 1200 };
    double s = dpis[std::clamp(dpiIdx, 0, 2)] / 25.4, mx = std::sqrt(50e6 / std::max(1.0, bb.w() * bb.h()));
    return std::min(s, mx);
  }
  void save(bool top) {
    if (!board) return;
    app::saveFile({ { "PNG picture", "png" } }, base + (top ? "_top.png" : "_bottom.png"), [this, top](S path) {
      if (path.empty()) return;
      if (app::extLower(path) != "png") path += ".png";
      exporting = true;
      auto b = board;
      gerber::RenderOpts o; o.mask = mask; o.silk = silk; o.finish = finish; o.scale = exportScale(); o.top = top;
      std::thread([this, b, o, path]() {
        gerber::Image img = gerber::render(*b, o);
        bool ok = app::savePng(path, img.px.data(), img.w, img.h, img.w * 4);
        app::runOnMain([this, ok, path]() { exporting = false; app::toast(ok ? "Saved " + app::baseName(path) : "The picture could not be saved.", !ok); });
      }).detach();
    }, "png");
  }
  // ---------------------------------------------------------------- UI
  void menuFile() override {
    if (ImGui::MenuItem("Open Gerber files\xE2\x80\xA6", "Ctrl+O")) open();
    if (ImGui::MenuItem("Save top side as PNG\xE2\x80\xA6", nullptr, false, board != nullptr)) save(true);
    if (ImGui::MenuItem("Save bottom side as PNG\xE2\x80\xA6", nullptr, false, board != nullptr)) save(false);
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Board")) {
      if (ImGui::MenuItem("Top side", "1", side == 0)) setSide(0);
      if (ImGui::MenuItem("Bottom side", "2", side == 1)) setSide(1);
      if (ImGui::MenuItem("Both sides", "3", side == 2)) setSide(2);
      ImGui::Separator();
      if (ImGui::MenuItem("Fit to window", "0")) pz.fit();
      ImGui::EndMenu();
    }
  }
  void setSide(int s) { side = s; app::store::setNum("side", s); pz.fitPending = true; }
  void optionsChanged() {
    app::store::setNum("mask", mask); app::store::setNum("silk", silk); app::store::setNum("finish", finish);
    if (board) redraw(std::max(texScale[0], previewScale()));
  }
  void sidebar() {
    ui::beginSidebar(300);
    ui::section("Files", true);
    if (ui::button("Open Gerber files\xE2\x80\xA6", true, -1)) open();
    if (!fileLabel.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().inkSoft)); ImGui::TextWrapped("%s", fileLabel.c_str()); ImGui::PopStyleColor(); }
    ui::section("PCB");
    ui::subheading("Solder mask color");
    {
      float r = ui::s(13), gap = ui::s(7);
      ImVec2 p = ImGui::GetCursorScreenPos();
      ImDrawList* dl = ImGui::GetWindowDrawList();
      for (int i = 0; i < 7; i++) {
        const auto& c = gerber::MASK_COLORS[i];
        ImVec2 cpos(p.x + r + i * (2 * r + gap), p.y + r + 2);
        ImGui::SetCursorScreenPos(ImVec2(cpos.x - r, cpos.y - r));
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##m", ImVec2(2 * r, 2 * r))) { mask = i; silk = c.silk; optionsChanged(); }
        ui::tooltip(c.name);
        ImGui::PopID();
        dl->AddCircleFilled(cpos, r, IM_COL32(c.bare[0], c.bare[1], c.bare[2], 255), 32);
        dl->AddCircle(cpos, r, ui::alpha(app::theme().ink, 0.25f), 32, 1);
        if (i == mask) dl->AddCircle(cpos, r + ui::s(3.5f), app::theme().accent, 32, ui::s(2.2f));
      }
      ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + 2 * r + ui::s(8)));
      ImGui::TextDisabled("%s", gerber::MASK_COLORS[mask].name);
    }
    ui::subheading("Silkscreen");
    if (ui::segmented("silk", silk, { "White", "Black" }, ImGui::GetContentRegionAvail().x)) optionsChanged();
    ui::subheading("Surface finish");
    if (ui::segmented("fin", finish, { "HASL", "ENIG", "Copper" }, ImGui::GetContentRegionAvail().x)) optionsChanged();
    ui::note("Solder mask and silkscreen colors as offered by JLCPCB. ENIG = gold, HASL = tin.");
    ui::section("Export");
    if (ui::combo("Resolution", dpiIdx, { "300 dpi", "600 dpi", "1200 dpi" })) app::store::setNum("dpi", dpiIdx);
    if (board) {
      const auto& bb = board->bbox; double s = exportScale();
      int w = (int)std::ceil(bb.w() * s), h = (int)std::ceil(bb.h() * s), dpi = (int)num::jsRound(s * 25.4);
      const int dpis[] = { 300, 600, 1200 };
      ui::note("Picture size " + std::to_string(w) + " \xC3\x97 " + std::to_string(h) + " px" +
               (dpi < dpis[dpiIdx] ? " (limited to " + std::to_string(dpi) + " dpi)" : "") + ", transparent background.");
      ImGui::BeginDisabled(exporting);
      float bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
      if (ui::button("Save top\xE2\x80\xA6", false, bw)) save(true);
      ImGui::SameLine(0, ui::s(8));
      if (ui::button("Save bottom\xE2\x80\xA6", false, bw)) save(false);
      ImGui::EndDisabled();
    }
    if (!files.empty()) {
      ui::section("Layers");
      ui::note("Recognized from the file names. Correct the assignment if a layer is missing or wrong.");
      std::vector<S> names; for (auto& l : gerber::LAYERS) names.push_back(l.second);
      for (size_t i = 0; i < files.size(); i++) {
        auto& f = files[i];
        int idx = 0; for (size_t k = 0; k < gerber::LAYERS.size(); k++) if (gerber::LAYERS[k].first == f.type) idx = (int)k;
        ImGui::PushID((int)i);
        bool shown = gerber::shownType(f.type);
        ImGui::PushFont(app::fontMono, 12.5f);
        ImGui::PushStyleColor(ImGuiCol_Text, app::col4(shown ? app::theme().ink : app::theme().inkSoft));
        ImGui::TextUnformatted(f.name.c_str());
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ImGui::SetNextItemWidth(-1);
        if (ui::combo("##t", idx, names)) { f.type = gerber::LAYERS[idx].first; build(); }
        ImGui::PopID();
      }
    }
    if (board) {
      ui::section("Board");
      const auto& b = *board; const auto& bb = b.bbox;
      int top = 0, bot = 0, shown = 0;
      for (auto& f : files) { top += f.type == "top-copper"; bot += f.type == "bottom-copper"; shown += gerber::shownType(f.type); }
      S cu = top && bot ? "top, bottom" : top ? "top" : bot ? "bottom" : "none";
      S outline = b.noOutline ? "not found, extents used" : std::to_string(b.loops.size()) + " contour" + (b.loops.size() > 1 ? "s" : "");
      std::vector<std::pair<S, S>> rows = { { "Size", num::fixed(bb.w(), 2) + " \xC3\x97 " + num::fixed(bb.h(), 2) + " mm" }, { "Outline", outline },
        { "Copper", cu }, { "Holes", std::to_string(b.holes) }, { "Files", std::to_string(files.size()) + " (" + std::to_string(shown) + " shown)" } };
      if (ImGui::BeginTable("facts", 2, ImGuiTableFlags_SizingStretchProp)) {
        for (auto& r : rows) {
          ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextDisabled("%s", r.first.c_str());
          ImGui::TableNextColumn(); ImGui::TextWrapped("%s", r.second.c_str());
        }
        ImGui::EndTable();
      }
      for (size_t i = 0; i < b.warnings.size() && i < 8; i++) ui::rich("<warn>" + b.warnings[i] + "</warn>", 0, 13);
    }
    ui::endSidebar();
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) open();
    if (!io.WantTextInput && board) {
      if (ImGui::IsKeyPressed(ImGuiKey_1, false)) setSide(0);
      if (ImGui::IsKeyPressed(ImGuiKey_2, false)) setSide(1);
      if (ImGui::IsKeyPressed(ImGuiKey_3, false)) setSide(2);
    }
    sidebar();
    ui::beginView();
    if (!board) {
      if (!error.empty()) { ImGui::Dummy(ImVec2(0, ui::s(20))); ImGui::Indent(ui::s(24)); ui::rich("<bad>" + error + "</bad>"); ImGui::Unindent(ui::s(24)); }
      bool c = false;
      ui::emptyState("Open a Gerber ZIP file", "Drop a ZIP archive or the Gerber and drill files on this window, or choose them. "
                     "The top and bottom side of the board appear with the solder mask, silkscreen and surface finish of your choice.",
                     "Open Gerber files\xE2\x80\xA6", &c);
      if (c) open();
      ui::endView();
      return;
    }
    ui::beginToolbar();
    if (ui::segmented("side", side, { "Top", "Bottom", "Both sides" }, ui::s(270))) setSide(side);
    ImGui::SameLine(0, ui::s(14));
    if (ui::button("Fit")) pz.fit();
    ImGui::SameLine();
    ImGui::TextDisabled("%d %%", (int)num::jsRound(pz.zoom * 100 / (ImGui::GetStyle().FontScaleDpi * 96 / 25.4)));
    if (busy > 0 || exporting) { ImGui::SameLine(); ui::spinner(ui::s(8)); ImGui::SameLine(); ImGui::TextDisabled(exporting ? "Saving\xE2\x80\xA6" : "Drawing\xE2\x80\xA6"); }
    ui::toolbarHint("Wheel: zoom  \xC2\xB7  drag: move  \xC2\xB7  double click: fit");
    ui::endToolbar();
    // content in mm: one side, or both next to each other
    const auto& bb = board->bbox;
    float W = (float)bb.w(), H = (float)bb.h(), gap = std::max(W * 0.06f, 4.0f);
    float labelH = 7;   // mm above each side for its caption (scaled with the view)
    ImVec2 cs = side == 2 ? ImVec2(2 * W + gap, H) : ImVec2(W, H);
    ImGui::SetCursorPos(ImVec2(0, ImGui::GetCursorPosY()));
    pz.margin = 40;
    pz.update("##board", cs);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(pz.origin, ImVec2(pz.origin.x + pz.size.x, pz.origin.y + pz.size.y), true);
    auto drawSide = [&](int s, float x0) {
      ImVec2 a = pz.toScreen(ImVec2(x0, 0)), b = pz.toScreen(ImVec2(x0 + W, H));
      if (tex[s].tex) dl->AddImage(tex[s].ref(), a, b);
      const char* cap = s == 0 ? "Top side" : "Bottom side (seen from below)";
      ImGui::PushFont(app::fontBold, 13.5f);
      dl->AddText(ImVec2(a.x, a.y - ImGui::GetFontSize() - ui::s(8)), app::theme().inkSoft, cap);
      ImGui::PopFont();
      (void)labelH;
    };
    if (side == 0 || side == 2) drawSide(0, 0);
    if (side == 1) drawSide(1, 0);
    if (side == 2) drawSide(1, W + gap);
    // hover: coordinates in mm (board coordinates, y up)
    if (pz.hovered) {
      ImVec2 c = pz.toContent(io.MousePos);
      bool bottom = side == 1 || (side == 2 && c.x > W + gap * 0.5f);
      float lx = side == 2 && c.x > W + gap * 0.5f ? c.x - (W + gap) : c.x;
      if (lx >= 0 && lx <= W && c.y >= 0 && c.y <= H) {
        double mx = bottom ? bb.x1 - lx : bb.x0 + lx, my = bb.y1 - c.y;
        hoverText = "X " + num::fixed(mx, 2) + " mm   Y " + num::fixed(my, 2) + " mm";
      } else hoverText.clear();
    } else hoverText.clear();
    dl->PopClipRect();
    // sharper picture after zooming in: draw again at the screen resolution once the zoom rests
    double need = std::min(80.0, std::max(previewScale(), (double)pz.zoom * io.DisplayFramebufferScale.x * 1.1));
    double lng = std::max(W, H);
    need = std::min(need, 8000 / lng);
    if (need > texScale[0] * 1.35 && busy == 0) {
      if (wantScale != need) { wantScale = need; lastZoomT = app::now(); app::wakeAfter(0.35); }
      else if (app::now() - lastZoomT > 0.3) { redraw(need); wantScale = 0; }
    }
    ui::endView();
  }
  S hoverText;
  void status() override {
    if (!board) { ImGui::TextUnformatted("No board loaded  \xC2\xB7  drop Gerber files on the window"); return; }
    const auto& bb = board->bbox;
    ImGui::Text("%s  \xC2\xB7  %s \xC3\x97 %s mm  \xC2\xB7  %d holes%s%s", fileLabel.c_str(), num::fixed(bb.w(), 2).c_str(), num::fixed(bb.h(), 2).c_str(), board->holes,
                hoverText.empty() ? "" : "  \xC2\xB7  ", hoverText.c_str());
  }
  void help() override {
    ui::rich("<b>Gerber Viewer</b> shows the top and bottom side of a printed circuit board from its Gerber and drill files, with the solder mask color, "
             "silkscreen and surface finish of your choice.<br><br>"
             "\xE2\x80\xA2 Open a ZIP archive from the board maker export, or the Gerber and drill files themselves (File \xE2\x80\xBA Open, Ctrl+O, or drop them on the window).<br>"
             "\xE2\x80\xA2 The layers are recognized from the file names and Gerber X2 attributes; correct the assignment in the sidebar if one is wrong.<br>"
             "\xE2\x80\xA2 Mouse wheel zooms, dragging moves the board, a double click fits it into the window. Keys 1, 2, 3 choose top, bottom or both sides.<br>"
             "\xE2\x80\xA2 Save each side as a PNG picture with a transparent background at 300, 600 or 1200 dpi (limited to about 50 megapixels).<br>"
             "\xE2\x80\xA2 Supported: RS-274X with apertures C/R/O/P, aperture macros, arcs, regions, polarity, step and repeat; Excellon drill files with slots.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "gerber-viewer"; cfg.exe = "gerberviewer"; cfg.title = "Gerber Viewer"; cfg.bin = "GerberViewer"; cfg.version = PT_VERSION;
  cfg.about = "Shows both sides of a PCB from its Gerber and drill files in the solder mask color of your choice.";
  static Viewer tool;
  return app::run(cfg, tool, argc, argv);
}
