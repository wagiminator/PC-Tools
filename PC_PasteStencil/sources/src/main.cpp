// Solder Paste Stencil: a 3D-printable paste stencil from the Gerber files
#include "app.h"
#include "ui.h"
#include "num.h"
#include "gerber.h"
#include "stencil.h"
#include <set>
#include <regex>
#include <algorithm>
#include <cmath>
#include <memory>
#include <utility>

typedef std::string S;

namespace {

S f2(double v) { return num::str(std::floor(v * 100 + 0.5) / 100); }

struct Stencil : app::Tool {
  stencil::Options o;
  int view = 0;   // 0 from above, 1 3D
  S name;
  std::unique_ptr<stencil::BoardData> board;
  std::set<int> pinSel;
  stencil::Result result; bool hasResult = false;
  std::vector<S> loadErr;
  double dirtyAt = -1;
  app::Texture tex; double texScale = 0; bool texDirty = true;
  ui::PanZoom pz;
  // 3D view
  float yaw = -0.9f, pitch = 0.75f, zoom3 = 1;
  struct Tri { float z; ImVec2 a, b, c; ImU32 col; };
  std::vector<Tri> tris;

  void init() override {
    using namespace app::store;
    o.top = get("side", "top") == "top"; o.thick = getNum("thick", 0.15); o.border = getNum("border", 10); o.offset = getNum("offset", 0); o.mark = flag("mark", true);
    o.frame = get("frame", "pocket"); o.frameH = getNum("frameH", 1.6); o.clear = getNum("clear", 0.15); o.pinClear = getNum("pinClear", 0.2); o.pinLen = getNum("pinLen", 1.2);
    view = (int)getNum("view", 0);
  }
  void saveOpts() {
    using namespace app::store;
    set("side", o.top ? "top" : "bottom"); setNum("thick", o.thick); setNum("border", o.border); setNum("offset", o.offset); setFlag("mark", o.mark);
    set("frame", o.frame); setNum("frameH", o.frameH); setNum("clear", o.clear); setNum("pinClear", o.pinClear); setNum("pinLen", o.pinLen); setNum("view", view);
  }
  bool arg(const S& a, const S& v) override {
    if (a == "--demo") { demo(); return true; }
    if (a == "--view") { view = v == "3d"; return true; }
    if (a == "--stl") { run(); if (hasResult) { auto b = stencil::stl(result.mesh, base()); app::writeFile(v, b.data(), b.size()); } return true; }
    if (a == "--svg") { run(); if (hasResult) app::writeText(v, stencil::svg(result, base())); return true; }
    return false;
  }
  // ---------------------------------------------------------------- loading
  void demo() {
    std::vector<gerber::File> fs;
    for (const char* n : { "demo-F_Paste.gbr", "demo-Edge_Cuts.gbr", "demo-NPTH.drl", "demo-PTH.drl" }) { S t; if (app::readText(app::dataPath(S("demo/") + n), t)) fs.push_back({ n, t, "" }); }
    load(fs, "demo");
  }
  void openPaths(const std::vector<S>& paths) {
    loadErr.clear();
    std::vector<gerber::File> fs; std::vector<S> names;
    for (auto& p : paths) {
      std::vector<gerber::Raw> raws;
      S err = gerber::readInputs({ p }, raws);
      if (!err.empty()) { loadErr.push_back(app::baseName(p) + " is not a ZIP file that can be read."); continue; }
      S n = app::baseName(p); size_t d = n.rfind('.'); if (d != S::npos) n = n.substr(0, d);
      names.push_back(n);
      for (auto& r : raws) if (app::extLower(r.name) != "zip") fs.push_back({ r.name, S(r.data.begin(), r.data.end()), "" });
    }
    if (!fs.empty()) load(fs, std::regex_replace(names.empty() ? S("board") : names[0], std::regex("[_-]?gerbers?$", std::regex::icase), ""));
    else update();
  }
  void load(const std::vector<gerber::File>& fs, const S& nm) {
    auto b = std::make_unique<stencil::BoardData>(stencil::readBoard(fs));
    if (!b->hasBBox) { loadErr.push_back("No board found in these files (no outline, no copper or paste layer)."); update(); return; }
    board = std::move(b);
    name.clear(); bool lb = false;
    for (char c : nm.empty() ? S("board") : nm) { bool ok = isalnum((unsigned char)c) || c == '_' || c == '.' || c == '-'; if (ok) { name += c; lb = false; } else if (!lb) { name += '_'; lb = true; } }
    if (board->paste(o.top).empty()) o.top = !board->pasteTop.empty() ? true : !board->pasteBottom.empty() ? false : o.top;
    autoPins();
    pz.fitPending = true;
    app::setTitleSuffix(name);
    update();
  }
  void autoPins() {
    pinSel.clear();
    std::vector<int> c;
    for (size_t i = 0; i < board->holes.size(); i++) if (board->holes[i].npth && board->holes[i].d >= 1.5) c.push_back((int)i);
    if (c.size() > 4) {
      std::vector<int> pick = { c[0] };
      while (pick.size() < 4) {
        int best = -1; double bd = -1;
        for (int i : c) {
          if (std::find(pick.begin(), pick.end(), i) != pick.end()) continue;
          double d = INFINITY;
          for (int p : pick) d = std::min(d, std::hypot(board->holes[p].x - board->holes[i].x, board->holes[p].y - board->holes[i].y));
          if (d > bd) { bd = d; best = i; }
        }
        pick.push_back(best);
      }
      c = pick;
    }
    for (int i : c) pinSel.insert(i);
  }
  void openDialog() {
    app::openFile({ { "Gerber files and ZIP archives", "zip;gbr;ger;gtp;gbp;gko;gm1;drl;xln;txt;exc" }, { "All files", "*" } },
                  [this](std::vector<S> p) { if (!p.empty()) openPaths(p); }, true, "gerber");
  }
  void drop(const S& p) override { openPaths({ p }); }
  // ---------------------------------------------------------------- building
  void update() { dirtyAt = app::now(); app::wakeAfter(0.06); }
  void run() {
    dirtyAt = -1; hasResult = false;
    if (board) {
      o.pins.clear();
      for (size_t i = 0; i < board->holes.size(); i++) if (pinSel.count((int)i)) o.pins.push_back(board->holes[i]);
      hasResult = stencil::build(*board, o, result);
    }
    texDirty = true; tris.clear();
  }
  void tick() override { if (dirtyAt >= 0 && app::now() - dirtyAt > 0.05) run(); }
  S base() const { return (name.empty() ? S("board") : name) + "-stencil-" + (o.top ? "top" : "bottom"); }
  void saveStl() {
    if (!hasResult) return;
    app::saveFile({ { "STL model", "stl" } }, base() + ".stl", [this](S p) {
      if (p.empty()) return; if (app::extLower(p) != "stl") p += ".stl";
      auto b = stencil::stl(result.mesh, base()); bool ok = app::writeFile(p, b.data(), b.size());
      app::toast(ok ? "Saved " + app::baseName(p) : "The file could not be saved.", !ok);
    }, "stl");
  }
  void saveSvg() {
    if (!hasResult) return;
    app::saveFile({ { "SVG drawing", "svg" } }, base() + ".svg", [this](S p) {
      if (p.empty()) return; if (app::extLower(p) != "svg") p += ".svg";
      bool ok = app::writeText(p, stencil::svg(result, base()));
      app::toast(ok ? "Saved " + app::baseName(p) : "The file could not be saved.", !ok);
    }, "svg");
  }
  // ---------------------------------------------------------------- 2D picture (plate, frame, openings, outline) in a texture
  void render2d(double s) {
    const auto& ub = result.ub; double m = o.top ? 1 : -1;
    int W = std::max(1, (int)std::lround(ub.w() * s)), H = std::max(1, (int)std::lround(ub.h() * s));
    BLImage img(W, H, BL_FORMAT_PRGB32);
    BLContext g(img);
    g.clear_all();
    g.set_transform(BLMatrix2D(s, 0, 0, -s, -ub.x0 * s, ub.y1 * s));
    auto path = [](const stencil::Ring& r, BLPath& p) { for (size_t i = 0; i < r.size(); i++) { if (i) p.line_to(r[i].x, r[i].y); else p.move_to(r[i].x, r[i].y); } p.close(); };
    BLPath plate; path(result.plate, plate);
    g.set_fill_style(BLRgba32(0xFFC9D3DE)); g.fill_path(plate);
    if (result.hasPocket && o.frame != "none") { BLPath fr; path(result.plate, fr); path(result.pocket, fr); g.set_fill_rule(BL_FILL_RULE_EVEN_ODD); g.set_fill_style(BLRgba32(0xFF93A5B8)); g.fill_path(fr); g.set_fill_rule(BL_FILL_RULE_NON_ZERO); }
    BLPath ap; for (auto& r : result.apertures) path(r, ap);
    g.set_fill_style(BLRgba32(0xFF2B2F36)); g.fill_path(ap);
    // board outline, dashed
    stencil::Ring outl; for (auto& q : board->outer) outl.push_back({ m * q.x, q.y });
    g.set_stroke_style(BLRgba32(0xFF4B5563)); g.set_stroke_width(1.2 / s);
    double dash = 4 / s, gap = 3 / s;
    for (size_t i = 0; i + 1 < outl.size() || (i < outl.size() && outl.size() > 1); i++) {
      auto a = outl[i], b = outl[(i + 1) % outl.size()];
      double len = std::hypot(b.x - a.x, b.y - a.y); if (len <= 0) continue;
      static double carry = 0; if (i == 0) carry = 0;
      for (double t = -carry; t < len; t += dash + gap) {
        double t0 = std::max(0.0, t), t1 = std::min(len, t + dash);
        if (t1 > t0) g.stroke_line(a.x + (b.x - a.x) * t0 / len, a.y + (b.y - a.y) * t0 / len, a.x + (b.x - a.x) * t1 / len, a.y + (b.y - a.y) * t1 / len);
      }
      if (i + 1 >= outl.size()) break;
    }
    g.end();
    BLImageData d; img.get_data(&d);
    tex.update((const uint32_t*)d.pixel_data, W, H, (int)d.stride, true);
    // Blend2D PRGB32 is BGRA in memory: swap to RGBA
    std::vector<uint32_t> px((size_t)W * H);
    for (int y = 0; y < H; y++) { const uint32_t* src = (const uint32_t*)((const uint8_t*)d.pixel_data + y * d.stride); for (int x = 0; x < W; x++) { uint32_t c = src[x]; px[(size_t)y * W + x] = (c & 0xFF00FF00) | ((c >> 16) & 0xFF) | ((c & 0xFF) << 16); } }
    tex.update(px.data(), W, H, W * 4, true);
    texScale = s; texDirty = false;
  }
  // ---------------------------------------------------------------- UI
  void menuFile() override {
    if (ImGui::MenuItem("Open Gerber files\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Open the demo board")) demo();
    if (ImGui::MenuItem("Save STL\xE2\x80\xA6", "Ctrl+S", false, hasResult && result.triangles)) saveStl();
    if (ImGui::MenuItem("Save SVG\xE2\x80\xA6", nullptr, false, hasResult && result.triangles)) saveSvg();
    ImGui::Separator();
  }
  void sidebar() {
    ui::beginSidebar(320);
    bool ch = false;
    ui::section("Board", true);
    float bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
    if (ui::button("Open Gerber files\xE2\x80\xA6", true, bw)) openDialog();
    ImGui::SameLine(0, ui::s(8));
    if (ui::button("Demo board", false, bw)) demo();
    if (board) {
      auto& b = board->bbox; size_t holes = board->holes.size();
      bool t = !board->pasteTop.empty(), bo = !board->pasteBottom.empty();
      ui::note(f2(b.w()) + " \xC3\x97 " + f2(b.h()) + " mm, paste layer " + (t ? "top" : "") + (t && bo ? " and " : "") + (bo ? "bottom" : "") + (!t && !bo ? "missing" : "") +
               ", " + std::to_string(holes) + (holes == 1 ? " hole." : " holes."));
    } else ui::note("The paste layer and the board outline are needed; drill files give the holes for the pins.");
    ui::subheading("Side");
    int side = o.top ? 0 : 1;
    ImGui::BeginDisabled(board && (board->pasteTop.empty() || board->pasteBottom.empty()));
    if (ui::segmented("side", side, { "Top", "Bottom" }, ImGui::GetContentRegionAvail().x)) { o.top = side == 0; ch = true; }
    ImGui::EndDisabled();

    ui::section("Plate and openings");
    ui::beginFields(120);
    ui::nextField(); ch |= ui::number("Thickness", o.thick, 0.05, 1, 0.15, "mm");
    ui::nextField(); ch |= ui::number("Border", o.border, 2, 40, 10, "mm");
    ui::nextField(2); ch |= ui::number("Openings larger by (per side)", o.offset, -0.3, 0.3, 0, "mm");
    ui::endFields();
    ui::note("Negative values make them smaller. Printers often print openings a little too small; the first test print shows how much to add.");
    ch |= ui::check("Cut corner at the top left (shows which way round)", o.mark);

    ui::section("Frame");
    int fr = o.frame == "none" ? 0 : o.frame == "pocket" ? 1 : 2;
    if (ui::segmented("frame", fr, { "None", "Around the board", "Rectangle" }, ImGui::GetContentRegionAvail().x)) { const char* F[] = { "none", "pocket", "rect" }; o.frame = F[fr]; ch = true; }
    if (o.frame != "none") {
      ImGui::Dummy(ImVec2(0, ui::s(2)));
      ui::beginFields(120);
      ui::nextField(); ch |= ui::number("Height", o.frameH, 0.4, 5, 1.6, "mm");
      ui::nextField(); ch |= ui::number("Gap to board", o.clear, 0, 1, 0.15, "mm");
      ui::endFields();
      ui::note("The frame stands on the table around the board, which lies in its pocket: with the height of the board (1.6 mm for most), the plate lies flat on the board.");
    }

    ui::section("Pins");
    if (board) ui::note(board->holes.empty() ? "The board has no holes for pins (no drill files)." :
                        std::to_string(pinSel.size()) + " of " + std::to_string(board->holes.size()) + " holes with a pin. Click holes in the view from above to put pins into them or take them away.");
    else ui::note("Click holes of the board in the view from above to put pins into them.");
    ui::beginFields(120);
    ui::nextField(); ch |= ui::number("Thinner than hole", o.pinClear, 0, 1, 0.2, "mm");
    ui::nextField(); ch |= ui::number("Length", o.pinLen, 0.3, 5, 1.2, "mm");
    ui::endFields();

    ui::section("Files");
    ui::field("Name", name);
    if (ImGui::IsItemDeactivatedAfterEdit()) { S n; bool lb = false; for (char c : name) { bool ok = isalnum((unsigned char)c) || c == '_' || c == '.' || c == '-'; if (ok) { n += c; lb = false; } else if (!lb) { n += '_'; lb = true; } } name = n.empty() ? "stencil" : n; }
    ImGui::BeginDisabled(!hasResult || !result.triangles);
    bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
    if (ui::button("Save STL\xE2\x80\xA6", true, bw)) saveStl();
    ImGui::SameLine(0, ui::s(8));
    if (ui::button("Save SVG\xE2\x80\xA6", false, bw)) saveSvg();
    ImGui::EndDisabled();
    if (hasResult) ui::note("STL: " + std::to_string(result.triangles) + " triangles, " + num::fixed(result.triangles * 50 / 1048576.0, 1) + " MB.");
    if (ch) { saveOpts(); update(); }
    ui::endSidebar();
  }
  S infoText() const {
    if (!hasResult) return board ? "Working\xE2\x80\xA6" : "";
    return "Stencil " + f2(result.W) + " \xC3\x97 " + f2(result.H) + " \xC3\x97 " + f2(result.Z) + " mm with " + std::to_string(result.openings) +
           (result.openings == 1 ? " opening" : " openings") + " (" + f2(result.area) + " mm\xC2\xB2 paste)" +
           (result.pins.empty() ? "" : " and " + std::to_string(result.pins.size()) + (result.pins.size() == 1 ? " pin" : " pins")) + ".";
  }
  void view2d(float h) {
    const auto& ub = result.ub; double m = o.top ? 1 : -1;
    pz.margin = 30;
    pz.update("##st2d", ImVec2((float)ub.w(), (float)ub.h()), ImVec2(0, h), true);
    double need = std::min(50.0, std::max(8.0, (double)pz.zoom * ImGui::GetIO().DisplayFramebufferScale.x));
    need = std::min(need, 6000 / std::max(ub.w(), ub.h()));
    if (texDirty || (need > texScale * 1.3 && !pz.dragging)) render2d(need);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(pz.origin, ImVec2(pz.origin.x + pz.size.x, pz.origin.y + pz.size.y), true);
    auto M = [&](double x, double y) { return pz.toScreen(ImVec2((float)(x - ub.x0), (float)(ub.y1 - y))); };
    dl->AddImage(tex.ref(), M(ub.x0, ub.y1), M(ub.x1, ub.y0));
    // holes of the board: grey ring, with a pin orange; click toggles
    ImVec2 mp = ImGui::GetIO().MousePos; int hover = -1; double bd = INFINITY;
    ImVec2 c0 = pz.toContent(mp); double mx = ub.x0 + c0.x, my = ub.y1 - c0.y;
    for (size_t i = 0; i < board->holes.size(); i++) {
      auto& hh = board->holes[i];
      double d = std::hypot(m * hh.x - mx, hh.y - my) - hh.d / 2;
      if (d < bd) { bd = d; hover = (int)i; }
    }
    if (bd > 0.8 || !pz.hovered) hover = -1;
    for (size_t i = 0; i < board->holes.size(); i++) {
      auto& hh = board->holes[i];
      ImVec2 c = M(m * hh.x, hh.y); float r = (float)(hh.d / 2) * pz.zoom;
      if (pinSel.count((int)i)) dl->AddCircleFilled(c, r, IM_COL32(0xe0, 0x7b, 0x00, 255), 32);
      else dl->AddCircle(c, r, IM_COL32(0x6b, 0x72, 0x80, 255), 32, 1);
      if ((int)i == hover) dl->AddCircle(c, r + ui::s(3), app::theme().accent, 32, ui::s(2));
    }
    dl->PopClipRect();
    if (hover >= 0) {
      ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (ImGui::IsMouseReleased(ImGuiMouseButton_Left) && ImGui::GetIO().MouseDragMaxDistanceSqr[0] < 9) {
        if (pinSel.count(hover)) pinSel.erase(hover); else pinSel.insert(hover);
        update();
      }
    }
  }
  void view3d(float h) {
    ImVec2 o0 = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    ImVec2 size(av.x, h);
    ImGui::InvisibleButton("##st3d", size);
    ImGuiIO& io = ImGui::GetIO();
    bool changed = tris.empty();
    if (ImGui::IsItemActive() && (io.MouseDelta.x || io.MouseDelta.y)) { yaw -= io.MouseDelta.x * 0.01f; pitch = std::clamp(pitch + io.MouseDelta.y * 0.01f, -1.5f, 1.5f); changed = true; }
    if (ImGui::IsItemHovered() && io.MouseWheel) { zoom3 = std::clamp(zoom3 * std::exp(io.MouseWheel * 0.18f), 0.2f, 6.0f); changed = true; }
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { yaw = -0.9f; pitch = 0.75f; zoom3 = 1; changed = true; }
    static ImVec2 lastSize, lastO;
    if (lastSize.x != size.x || lastSize.y != size.y || lastO.x != o0.x || lastO.y != o0.y) { changed = true; lastSize = size; lastO = o0; }
    const auto& mesh = result.mesh;
    if (changed && !mesh.empty()) {
      tris.clear();
      float b[6] = { INFINITY, INFINITY, INFINITY, -INFINITY, -INFINITY, -INFINITY };
      for (size_t i = 0; i < mesh.size(); i += 3) for (int c = 0; c < 3; c++) { b[c] = std::min(b[c], mesh[i + c]); b[c + 3] = std::max(b[c + 3], mesh[i + c]); }
      float cx = (b[0] + b[3]) / 2, cy = (b[1] + b[4]) / 2, cz = (b[2] + b[5]) / 2, r = std::sqrt((b[3] - b[0]) * (b[3] - b[0]) + (b[4] - b[1]) * (b[4] - b[1]) + (b[5] - b[2]) * (b[5] - b[2])) / 2;
      if (!r) r = 1;
      float d = r * 2.6f / zoom3;
      float ex = cx + d * std::cos(pitch) * std::cos(yaw), ey = cy + d * std::cos(pitch) * std::sin(yaw), ez = cz + d * std::sin(pitch);
      // camera basis (lookAt with up = z)
      float zx = ex - cx, zy = ey - cy, zz = ez - cz, zl = std::sqrt(zx * zx + zy * zy + zz * zz); zx /= zl; zy /= zl; zz /= zl;
      float xx = -zy, xy = zx, xz = 0, xl = std::sqrt(xx * xx + xy * xy); if (!xl) xl = 1; xx /= xl; xy /= xl;
      float yx = zy * xz - zz * xy, yy = zz * xx - zx * xz, yz = zx * xy - zy * xx;
      float f = 1 / std::tan(0.3f), asp = size.x / std::max(1.0f, size.y);
      float l1x = std::cos(yaw + 0.6f) * 0.5f, l1y = std::sin(yaw + 0.6f) * 0.5f, l1z = 0.85f, l1n = std::sqrt(l1x * l1x + l1y * l1y + l1z * l1z); l1x /= l1n; l1y /= l1n; l1z /= l1n;
      float l2x = 0.3f, l2y = -0.5f, l2z = 0.8f;
      auto proj = [&](const float* p, float& depth) {
        float px = p[0] - ex, py = p[1] - ey, pz2 = p[2] - ez;
        float vx = px * xx + py * xy + pz2 * xz, vy = px * yx + py * yy + pz2 * yz, vz = px * zx + py * zy + pz2 * zz;
        depth = -vz; float w = std::max(1e-4f, -vz);
        return ImVec2(o0.x + size.x * 0.5f * (1 + f / asp * vx / w), o0.y + size.y * 0.5f * (1 - f * vy / w));
      };
      tris.reserve(mesh.size() / 9);
      for (size_t t = 0; t + 8 < mesh.size(); t += 9) {
        const float* k = &mesh[t];
        float ax = k[3] - k[0], ay = k[4] - k[1], az = k[5] - k[2], bx = k[6] - k[0], by = k[7] - k[1], bz = k[8] - k[2];
        float nx = ay * bz - az * by, ny = az * bx - ax * bz, nz = ax * by - ay * bx, nl = std::sqrt(nx * nx + ny * ny + nz * nz); if (!nl) continue;
        nx /= nl; ny /= nl; nz /= nl;
        // back faces away from the eye are hidden (closed solid)
        float vx = (k[0] + k[3] + k[6]) / 3 - ex, vy = (k[1] + k[4] + k[7]) / 3 - ey, vz = (k[2] + k[5] + k[8]) / 3 - ez;
        if (nx * vx + ny * vy + nz * vz > 0) continue;
        float d1, d2, d3;
        ImVec2 A = proj(k, d1), B = proj(k + 3, d2), C = proj(k + 6, d3);
        float sh = std::fabs(nx * l1x + ny * l1y + nz * l1z) * 0.65f + std::max(nx * l2x + ny * l2y + nz * l2z, 0.0f) * 0.25f + 0.22f;
        int R = std::min(255, (int)(0.58f * sh * 255)), G = std::min(255, (int)(0.68f * sh * 255)), Bc = std::min(255, (int)(0.80f * sh * 255));
        tris.push_back({ (d1 + d2 + d3) / 3, A, B, C, IM_COL32(R, G, Bc, 255) });
      }
      std::sort(tris.begin(), tris.end(), [](const Tri& a, const Tri& b) { return a.z > b.z; });
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(o0, ImVec2(o0.x + size.x, o0.y + size.y), true);
    dl->AddRectFilled(o0, ImVec2(o0.x + size.x, o0.y + size.y), app::theme().dark ? IM_COL32(30, 33, 40, 255) : IM_COL32(237, 240, 245, 255));
    ImVec2 uv = ImGui::GetFontTexUvWhitePixel();
    size_t n = tris.size();
    for (size_t i = 0; i < n; i += 20000) {
      size_t m = std::min(n - i, (size_t)20000);
      dl->PrimReserve((int)(m * 3), (int)(m * 3));
      for (size_t j = 0; j < m; j++) { auto& t = tris[i + j]; dl->PrimVtx(t.a, uv, t.col); dl->PrimVtx(t.b, uv, t.col); dl->PrimVtx(t.c, uv, t.col); }
    }
    dl->PopClipRect();
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) saveStl();
    sidebar();
    ui::beginView();
    if (!board) {
      for (auto& e : loadErr) { ImGui::Dummy(ImVec2(0, ui::s(10))); ImGui::Indent(ui::s(24)); ui::rich("<bad>" + e + "</bad>"); ImGui::Unindent(ui::s(24)); }
      bool c = false;
      ui::emptyState("Open the Gerber files of a board", "The ZIP as it goes to the board house, or the single files together. The paste layer and the board outline are needed; "
                     "drill files give the holes for the pins. Or open the demo board (File menu).", "Open Gerber files\xE2\x80\xA6", &c);
      if (c) openDialog();
      ui::endView();
      return;
    }
    ui::beginToolbar();
    if (ui::segmented("view", view, { "From above", "3D, as printed" }, ui::s(250))) { saveOpts(); tris.clear(); }
    ImGui::SameLine(0, ui::s(14));
    if (view == 0 && ui::button("Fit")) pz.fit();
    if (view == 0) ImGui::SameLine(0, ui::s(14));
    ImGui::TextDisabled("%s", infoText().c_str());
    ui::endToolbar();
    std::vector<S> warns = loadErr;
    warns.insert(warns.end(), board->warnings.begin(), board->warnings.end());
    if (hasResult) warns.insert(warns.end(), result.warnings.begin(), result.warnings.end());
    S hint = !hasResult ? "" : view == 0 ? "Seen from above as it lies on the " + S(o.top ? "top" : "bottom") + " of the board. Holes of the board: grey; with a pin: orange. Click a hole to put a pin into it."
                                         : "As it lies on the print bed; turned over, it goes onto the board. Drag to turn, scroll to zoom, double-click to reset.";
    float wh = ui::richSize(hint, ImGui::GetContentRegionAvail().x - ui::s(40), 13.5f).y + ui::s(4);
    for (auto& w : warns) wh += ui::richSize(w, ImGui::GetContentRegionAvail().x - ui::s(40), 13.5f).y + ui::s(2);
    wh = std::min(wh + ui::s(24), ImGui::GetContentRegionAvail().y * 0.35f);
    float h = ImGui::GetContentRegionAvail().y - wh;
    if (hasResult) { if (view == 0) view2d(h); else view3d(h); } else ImGui::Dummy(ImVec2(0, h));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(app::theme().surface));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(20), ui::s(8)));
    ImGui::BeginChild("##notes", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding);
    ui::rich("<soft>" + hint + "</soft>", 0, 13.5f);
    for (auto& w : warns) ui::rich("<warn>\xE2\x9A\xA0 " + w + "</warn>", 0, 13.5f);
    ImGui::EndChild();
    ImGui::PopStyleVar(); ImGui::PopStyleColor();
    ui::endView();
  }
  void status() override {
    if (!board) { ImGui::TextUnformatted("No board  \xC2\xB7  open the Gerber files of a board"); return; }
    ImGui::Text("%s  \xC2\xB7  %s", name.c_str(), infoText().c_str());
  }
  void help() override {
    ui::rich("<b>Solder Paste Stencil</b> makes a solder paste stencil to print yourself from the Gerber files of a board: the paste openings in a thin plate, "
             "a frame that holds the board in place and pins that go into its holes. As STL for the 3D printer, or as SVG for a laser cutter or cutting plotter.<br><br>"
             "\xE2\x80\xA2 <b>Printing:</b> the STL lies as it is printed, the plate flat on the bed and frame and pins upwards; turned over, it goes onto the board. "
             "A resin printer gives the finest openings (down to about 0.3 mm); with a filament printer, a thin nozzle and a plate of two layers, pitches from about 0.8 mm work.<br>"
             "\xE2\x80\xA2 <b>Thickness:</b> 0.10 to 0.15 mm for fine pitch, up to 0.2 mm for larger parts. A thicker plate gives more paste.<br>"
             "\xE2\x80\xA2 <b>Openings</b> come from the paste layer of the Gerber files, smoothed to the size the printer can make. Openings narrower than 0.25 mm are pointed out.<br>"
             "\xE2\x80\xA2 <b>Frame and pins:</b> the frame with a pocket in the shape of the board holds it in place; pins in mounting holes or other holes keep the stencil from moving. "
             "Pins need holes without paste. Click holes in the view from above to add or remove pins.<br>"
             "\xE2\x80\xA2 <b>Bottom side:</b> the stencil is made as seen from the bottom, mirrored against the top view of the board.<br>"
             "\xE2\x80\xA2 <b>SVG:</b> the plate outline and the openings in millimetres at 1:1, for cutting Kapton or Mylar foil.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "stencil"; cfg.exe = "pastestencil"; cfg.title = "Solder Paste Stencil"; cfg.bin = "PasteStencil"; cfg.version = PT_VERSION;
  cfg.about = "A 3D-printable paste stencil from the Gerber files: openings from the paste layer, a frame that holds the board and pins for its holes. STL, or SVG for laser cutters.";
  static Stencil tool;
  return app::run(cfg, tool, argc, argv);
}
