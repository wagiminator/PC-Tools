// Display Converter: pictures, icons, animations and fonts as C arrays or MicroPython for small displays
#include "app.h"
#include "ui.h"
#include "num.h"
#include "dc.h"
#include <SDL3/SDL.h>
#include "misc/imgui_stdlib.h"
#include <functional>
#include <cstring>
#include <thread>
#include <mutex>
#include <atomic>
#include <map>
#include <set>
#include <algorithm>
#include <cmath>
#include <utility>

typedef std::string S;

namespace {

struct Preset { const char* id; const char* label; int w, h; const char* fmt; const char* look; };
const Preset PRESETS[] = {
  { "picture", "Size of the picture", 0, 0, nullptr, nullptr }, { "own", "Own size", 0, 0, nullptr, nullptr },
  { "g", "OLED, monochrome", 0, 0, nullptr, nullptr },
  { "oled128x64", "128 \xC3\x97 64 SSD1306, SH1106 (0.96\", 1.3\")", 128, 64, "mono", "white" }, { "oled128x32", "128 \xC3\x97 32 SSD1306 (0.91\")", 128, 32, "mono", "white" },
  { "oled72x40", "72 \xC3\x97 40 SSD1306 (0.42\")", 72, 40, "mono", "white" }, { "oled64x48", "64 \xC3\x97 48 SSD1306 (0.66\")", 64, 48, "mono", "white" },
  { "oled64x32", "64 \xC3\x97 32 SSD1306 (0.49\")", 64, 32, "mono", "white" }, { "oled96x16", "96 \xC3\x97 16 SSD1306", 96, 16, "mono", "white" },
  { "g", "OLED, greyscale", 0, 0, nullptr, nullptr },
  { "ssd1327", "128 \xC3\x97 128 SSD1327 (1.5\")", 128, 128, "grey4", "white" }, { "ssd1322", "256 \xC3\x97 64 SSD1322 (2.8\")", 256, 64, "grey4", "yellow" },
  { "g", "LCD and e-paper, monochrome", 0, 0, nullptr, nullptr },
  { "pcd8544", "84 \xC3\x97 48 PCD8544 (Nokia 5110)", 84, 48, "mono", "lcd" }, { "st7565", "128 \xC3\x97 64 ST7565, ST7567, ST7920", 128, 64, "mono", "lcd" },
  { "epd154", "200 \xC3\x97 200 e-paper (1.54\")", 200, 200, "mono", "paper" }, { "epd213", "250 \xC3\x97 122 e-paper (2.13\")", 250, 122, "mono", "paper" },
  { "epd290", "296 \xC3\x97 128 e-paper (2.9\")", 296, 128, "mono", "paper" },
  { "g", "TFT, colour", 0, 0, nullptr, nullptr },
  { "st7735a", "160 \xC3\x97 80 ST7735 (0.96\")", 160, 80, "rgb565", nullptr }, { "st7735b", "128 \xC3\x97 128 ST7735 (1.44\")", 128, 128, "rgb565", nullptr },
  { "st7735c", "160 \xC3\x97 128 ST7735 (1.8\")", 160, 128, "rgb565", nullptr }, { "st7789a", "240 \xC3\x97 135 ST7789 (1.14\")", 240, 135, "rgb565", nullptr },
  { "st7789b", "240 \xC3\x97 240 ST7789 (1.3\", 1.54\")", 240, 240, "rgb565", nullptr }, { "st7789c", "320 \xC3\x97 170 ST7789 (1.9\")", 320, 170, "rgb565", nullptr },
  { "ili9341", "320 \xC3\x97 240 ILI9341 (2.4\", 2.8\")", 320, 240, "rgb565", nullptr },
  { "g", "Icons and sprites", 0, 0, nullptr, nullptr },
  { "i8", "8 \xC3\x97 8", 8, 8, nullptr, nullptr }, { "i16", "16 \xC3\x97 16", 16, 16, nullptr, nullptr }, { "i24", "24 \xC3\x97 24", 24, 24, nullptr, nullptr },
  { "i32", "32 \xC3\x97 32", 32, 32, nullptr, nullptr }, { "i48", "48 \xC3\x97 48", 48, 48, nullptr, nullptr }, { "i64", "64 \xC3\x97 64", 64, 64, nullptr, nullptr } };
struct Look { const char* key; const char* name; int bg[3], on[3], top[3]; bool hasTop, dark; };
const Look LOOKS[] = {
  { "white", "White OLED", { 0, 0, 0 }, { 236, 242, 255 }, {}, false, false }, { "blue", "Blue OLED", { 0, 0, 0 }, { 62, 182, 255 }, {}, false, false },
  { "yellowblue", "Yellow and blue OLED", { 0, 0, 0 }, { 62, 182, 255 }, { 255, 208, 42 }, true, false },
  { "yellow", "Yellow OLED", { 0, 0, 0 }, { 255, 196, 32 }, {}, false, false },
  { "lcd", "Green LCD", { 168, 187, 132 }, { 28, 40, 22 }, {}, false, true }, { "paper", "E-paper", { 233, 231, 225 }, { 26, 26, 26 }, {}, false, true } };
const int NLOOKS = 6;
int lookIdx(const S& k) { for (int i = 0; i < NLOOKS; i++) if (k == LOOKS[i].key) return i; return 0; }

// installed fonts (scanned in the background)
struct FontFile { S family, style, path; int weight; bool italic; };
struct FontLib {
  std::mutex mu; std::vector<FontFile> list; std::atomic<bool> done{ false }, started{ false };
  void scan() {
    if (started.exchange(true)) return;
    std::thread([this]() {
      std::vector<S> dirs;
#ifdef _WIN32
      if (const char* w = SDL_getenv("WINDIR")) dirs.push_back(S(w) + "\\Fonts");
      if (const char* l = SDL_getenv("LOCALAPPDATA")) dirs.push_back(S(l) + "\\Microsoft\\Windows\\Fonts");
#elif defined(__APPLE__)
      dirs = { "/System/Library/Fonts", "/Library/Fonts" }; if (const char* h = SDL_getenv("HOME")) dirs.push_back(S(h) + "/Library/Fonts");
#else
      dirs = { "/usr/share/fonts", "/usr/local/share/fonts", "/run/host/fonts", "/run/host/user-fonts" };
      if (const char* h = SDL_getenv("HOME")) { dirs.push_back(S(h) + "/.fonts"); dirs.push_back(S(h) + "/.local/share/fonts"); }
#endif
      std::vector<FontFile> out;
      std::function<void(const S&, int)> walk = [&](const S& d, int depth) {
        if (depth > 6) return;
        int n = 0; char** items = SDL_GlobDirectory(d.c_str(), nullptr, 0, &n);
        if (!items) return;
        for (int i = 0; i < n; i++) {
          S p = d + "/" + items[i];
          SDL_PathInfo info; if (!SDL_GetPathInfo(p.c_str(), &info)) continue;
          if (info.type == SDL_PATHTYPE_DIRECTORY) { walk(p, depth + 1); continue; }
          S e = app::extLower(p); if (e != "ttf" && e != "otf" && e != "ttc") continue;
          BLFontFace f; if (f.create_from_file(p.c_str()) != BL_SUCCESS) continue;
          out.push_back({ f.family_name().data(), f.subfamily_name().data(), p, (int)f.weight(), f.style() != BL_FONT_STYLE_NORMAL });
        }
        SDL_free(items);
      };
      for (auto& d : dirs) walk(d, 0);
      std::sort(out.begin(), out.end(), [](const FontFile& a, const FontFile& b) { return a.family != b.family ? a.family < b.family : a.weight < b.weight; });
      { std::lock_guard<std::mutex> l(mu); list = std::move(out); }
      done = true; app::wake();
    }).detach();
  }
  std::vector<S> families() { std::lock_guard<std::mutex> l(mu); std::vector<S> f; for (auto& x : list) if (f.empty() || f.back() != x.family) f.push_back(x.family); return f; }
  S pick(const S& fam, bool bold, bool italic) {
    std::lock_guard<std::mutex> l(mu); S best; int bs = 1 << 30;
    for (auto& x : list) if (x.family == fam) { int s = std::abs(x.weight - (bold ? 700 : 400)) + (x.italic != italic ? 1000 : 0); if (s < bs) { bs = s; best = x.path; } }
    return best;
  }
} fontLib;

struct Converter : app::Tool {
  // settings (as in the browser version)
  S mode = "image", look = "white", sample = "Hello World! 0123456789"; int zoom = 0; bool grid = true;
  struct Img { S preset = "oled128x64"; int w = 128, h = 64; S fit = "contain"; int rotate = 0; bool flipH = false, flipV = false, smooth = true, bgWhite = false; S fmt = "mono", dither = "fs"; int thr = 128, bri = 0, con = 0; bool invert = false, tiles = false; int tileW = 16, tileH = 16; S name; } I;
  struct Font { S family = "DejaVu Sans Mono", file; int size = 16, thr = 128; bool bold = false, italic = false; S set = "ascii", custom = "0123456789:. ", fmode = "fixed"; bool autoCell = true; int cw = 6, ch = 8, base = 7, xoff = 0; bool centre = false; int spacing = 0, yadv = 0; S name = "font"; } F;
  struct Out { S lang = "c", layout = "vlsb", order = "be"; bool word16 = false, progmem = false, sizebytes = false; int perline = 16; bool upper = false; } O;
  // state
  std::vector<dc::Pic> sources; S srcName, srcInfo, fontInfo, importText;
  std::vector<dc::Frame> frames; int frameIdx = 0;
  std::map<int, std::vector<int8_t>> edits; S editKey;
  std::vector<dc::Glyph> gl; std::map<uint32_t, dc::Glyph> gEdits; S fontKey; int yAdvance = 0; S fontLabel;
  dc::Output result; std::vector<S> codeLines;
  bool dirty = true;
  app::Texture tex, texS, texG;
  bool playing = false; int fps = 8; double playT = 0;
  int paintVal = -1;
  // glyph grid layout for editing
  struct GL { int GW, GH, cols, cw, chh, gap; std::vector<int> map; } gLay{};

  void init() override {
    using namespace app::store;
    mode = get("mode", mode); look = get("look", look); zoom = (int)getNum("zoom", 0); grid = flag("grid", true); sample = get("sample", sample);
    I.preset = get("i.preset", I.preset); I.w = (int)getNum("i.w", I.w); I.h = (int)getNum("i.h", I.h); I.fit = get("i.fit", I.fit); I.rotate = (int)getNum("i.rotate", 0);
    I.flipH = flag("i.flipH", false); I.flipV = flag("i.flipV", false); I.smooth = flag("i.smooth", true); I.bgWhite = flag("i.bgWhite", false);
    I.fmt = get("i.fmt", I.fmt); I.dither = get("i.dither", I.dither); I.thr = (int)getNum("i.thr", 128); I.bri = (int)getNum("i.bri", 0); I.con = (int)getNum("i.con", 0);
    I.invert = flag("i.invert", false); I.tiles = flag("i.tiles", false); I.tileW = (int)getNum("i.tileW", 16); I.tileH = (int)getNum("i.tileH", 16);
    F.family = get("f.family", F.family); F.size = (int)getNum("f.size", 16); F.thr = (int)getNum("f.thr", 128); F.bold = flag("f.bold", false); F.italic = flag("f.italic", false);
    F.set = get("f.set", F.set); F.custom = get("f.custom", F.custom); F.fmode = get("f.mode", F.fmode); F.autoCell = flag("f.auto", true);
    F.cw = (int)getNum("f.cw", 6); F.ch = (int)getNum("f.ch", 8); F.base = (int)getNum("f.base", 7); F.xoff = (int)getNum("f.xoff", 0); F.centre = flag("f.centre", false);
    F.spacing = (int)getNum("f.spacing", 0); F.yadv = (int)getNum("f.yadv", 0); F.name = get("f.name", "font");
    O.lang = get("o.lang", "c"); O.layout = get("o.layout", "vlsb"); O.order = get("o.order", "be"); O.word16 = flag("o.word16", false); O.progmem = flag("o.progmem", false);
    O.sizebytes = flag("o.sizebytes", false); O.perline = (int)getNum("o.perline", 16); O.upper = flag("o.upper", false);
    if (mode == "font") fontLib.scan();
  }
  void save() {
    using namespace app::store;
    set("mode", mode); set("look", look); setNum("zoom", zoom); setFlag("grid", grid); set("sample", sample);
    set("i.preset", I.preset); setNum("i.w", I.w); setNum("i.h", I.h); set("i.fit", I.fit); setNum("i.rotate", I.rotate); setFlag("i.flipH", I.flipH); setFlag("i.flipV", I.flipV);
    setFlag("i.smooth", I.smooth); setFlag("i.bgWhite", I.bgWhite); set("i.fmt", I.fmt); set("i.dither", I.dither); setNum("i.thr", I.thr); setNum("i.bri", I.bri); setNum("i.con", I.con);
    setFlag("i.invert", I.invert); setFlag("i.tiles", I.tiles); setNum("i.tileW", I.tileW); setNum("i.tileH", I.tileH);
    if (F.file.empty()) set("f.family", F.family);
    setNum("f.size", F.size); setNum("f.thr", F.thr); setFlag("f.bold", F.bold); setFlag("f.italic", F.italic); set("f.set", F.set); set("f.custom", F.custom);
    set("f.mode", F.fmode); setFlag("f.auto", F.autoCell); setNum("f.cw", F.cw); setNum("f.ch", F.ch); setNum("f.base", F.base); setNum("f.xoff", F.xoff); setFlag("f.centre", F.centre);
    setNum("f.spacing", F.spacing); setNum("f.yadv", F.yadv); set("f.name", F.name);
    set("o.lang", O.lang); set("o.layout", O.layout); set("o.order", O.order); setFlag("o.word16", O.word16); setFlag("o.progmem", O.progmem); setFlag("o.sizebytes", O.sizebytes);
    setNum("o.perline", O.perline); setFlag("o.upper", O.upper);
  }
  void changed() { save(); dirty = true; }
  bool arg(const S& a, const S& v) override {
    if (a == "--mode") { mode = v; if (mode == "font") fontLib.scan(); dirty = true; return true; }
    if (a == "--preset") { applyPreset(v); return true; }
    if (a == "--fmt") { I.fmt = v; dirty = true; return true; }
    if (a == "--out") { run(); app::writeText(v, result.text); return true; }
    return false;
  }
  // ---------------------------------------------------------------- loading
  void openPictures() {
    app::openFile({ { "Pictures", "png;jpg;jpeg;gif;bmp;tga;svg" }, { "All files", "*" } }, [this](std::vector<S> p) { if (!p.empty()) openFiles(p); }, true, "pictures");
  }
  void openFiles(std::vector<S> paths) {
    std::sort(paths.begin(), paths.end(), [](const S& a, const S& b) { return SDL_strcasecmp(a.c_str(), b.c_str()) < 0; });
    std::vector<dc::Pic> out; S err;
    for (auto& p : paths) { std::vector<dc::Pic> one; if (dc::loadPictures(p, one, err)) { if (paths.size() > 1 && one.size() > 1) one.resize(1); out.insert(out.end(), one.begin(), one.end()); } }
    if (out.empty()) { srcInfo = err; return; }
    sources = std::move(out);
    srcName = paths.size() == 1 ? app::baseName(paths[0]) : std::to_string(paths.size()) + " files";
    I.name = dc::ident(app::baseName(paths[0]), "image");
    frameIdx = 0;
    afterSource(err);
  }
  void afterSource(const S& err = "") {
    auto& s0 = sources[0];
    srcInfo = (srcName.empty() ? "" : srcName + ": ") + std::to_string(s0.w) + " \xC3\x97 " + std::to_string(s0.h) + " pixels" + (sources.size() > 1 ? ", " + std::to_string(sources.size()) + " frames" : "") + (err.empty() ? "" : ". " + err);
    if (I.preset == "picture") { I.w = s0.w; I.h = s0.h; }
    dirty = true;
  }
  void openFont() {
    app::openFile({ { "Fonts", "ttf;otf;ttc" } }, [this](std::vector<S> p) {
      if (p.empty()) return;
      BLFontFace f; if (f.create_from_file(p[0].c_str()) != BL_SUCCESS) { fontInfo = app::baseName(p[0]) + " cannot be read as a font."; return; }
      F.file = p[0]; F.family = f.family_name().data(); fontInfo = app::baseName(p[0]); F.name = dc::ident(app::baseName(p[0]), "font"); changed();
    }, false, "fonts");
  }
  void drop(const S& p) override {
    S e = app::extLower(p);
    if (e == "ttf" || e == "otf" || e == "ttc") { mode = "font"; BLFontFace f; if (f.create_from_file(p.c_str()) == BL_SUCCESS) { F.file = p; F.family = f.family_name().data(); fontInfo = app::baseName(p); F.name = dc::ident(app::baseName(p), "font"); } changed(); return; }
    mode = "image"; openFiles({ p });
  }
  void pasteImage() {
    size_t n = 0; void* d = SDL_GetClipboardData("image/png", &n);
    if (!d || !n) { if (d) SDL_free(d); app::toast("The clipboard holds no picture.", true); return; }
    S tmp = app::prefDir() + "pasted.png"; app::writeFile(tmp, d, n); SDL_free(d);
    openFiles({ tmp }); srcName = "pasted picture"; I.name = "pasted"; afterSource();
  }
  void importArray() {
    auto nums = dc::parseNumbers(importText);
    if (nums.empty()) { srcInfo = "No numbers found in the text."; return; }
    if (I.preset == "picture") { srcInfo = "Choose a display or an own size first: the size of the array is not in the numbers."; return; }
    std::vector<uint8_t> bytes;
    for (long n : nums) { if (n > 255) { bytes.push_back(n & 255); bytes.push_back((n >> 8) & 255); } else bytes.push_back((uint8_t)n); }
    if (O.sizebytes && bytes.size() >= 2) bytes.erase(bytes.begin(), bytes.begin() + 2);
    size_t per = dc::frameBytes(I.w, I.h, I.fmt, O.layout), count = std::max<size_t>(1, bytes.size() / per);
    sources.clear();
    for (size_t k = 0; k < std::min<size_t>(count, 500); k++) {
      std::vector<uint8_t> part(bytes.begin() + std::min(bytes.size(), k * per), bytes.begin() + std::min(bytes.size(), (k + 1) * per));
      dc::Frame f = dc::unpack(part, I.w, I.h, I.fmt, { O.layout, O.order });
      dc::Pic p; p.w = I.w; p.h = I.h; p.px.resize((size_t)I.w * I.h);
      for (size_t i = 0; i < p.px.size(); i++) { int c[3]; dc::toRGB(I.fmt, f.v[i], c); if (I.invert) for (int& x : c) x = 255 - x; p.px[i] = 0xFF000000u | (c[2] << 16) | (c[1] << 8) | c[0]; }
      sources.push_back(p);
    }
    srcName = "array"; frameIdx = 0;
    I.dither = "none"; I.smooth = false; I.bri = 0; I.con = 0; I.thr = 128; I.fit = "stretch"; I.rotate = 0; I.flipH = I.flipV = false;
    srcInfo = "Array: " + std::to_string(bytes.size()) + " bytes, " + std::to_string(count) + " frame" + (count > 1 ? "s" : "") + " of " + std::to_string(I.w) + " \xC3\x97 " + std::to_string(I.h) +
              (bytes.size() % per ? " (" + std::to_string(bytes.size() % per) + " bytes left over)" : "");
    changed();
  }
  void applyPreset(const S& id) {
    const Preset* p = nullptr; for (auto& x : PRESETS) if (id == x.id) p = &x;
    if (!p || S(p->id) == "g") return;
    I.preset = p->id;
    if (I.preset == "picture" && !sources.empty()) { I.w = sources[0].w; I.h = sources[0].h; }
    else if (p->w) { I.w = p->w; I.h = p->h; }
    if (p->fmt) I.fmt = p->fmt;
    if (p->look) { look = p->look; I.invert = LOOKS[lookIdx(look)].dark; I.bgWhite = LOOKS[lookIdx(look)].dark; }
    if (p->fmt && S(p->fmt) == "rgb565") { O.order = "be"; I.invert = false; I.bgWhite = false; }
    if (I.fmt == "mono" && (I.preset.rfind("st7565", 0) == 0 || I.preset.rfind("pcd8544", 0) == 0 || I.preset.rfind("oled", 0) == 0)) O.layout = "vlsb";
    if (I.preset.rfind("epd", 0) == 0) O.layout = "hmsb";
    changed();
  }
  std::vector<S> ditherList() const {
    if (I.fmt == "mono") return { "none", "fs", "atkinson", "sierra", "bayer4", "bayer8" };
    if (I.fmt == "grey4") return { "none", "fs", "atkinson", "sierra", "bayer4", "bayer8" };
    return { "none", "fs", "sierra", "bayer4", "bayer8" };
  }
  // ---------------------------------------------------------------- conversion
  void run() {
    dirty = false;
    if (mode == "font") { runFont(); return; }
    if (sources.empty()) { sources = { dc::demoPicture(app::dataPath("fonts/Chivo-Bold.ttf")) }; srcName = "demo picture"; afterSource(); dirty = false; }
    std::vector<dc::Pic> list;
    for (auto& c : sources) {
      if (!I.tiles) { list.push_back(c); continue; }
      int tw = std::min(I.tileW, c.w), th = std::min(I.tileH, c.h);
      for (int y = 0; y + th <= c.h && list.size() < 1024; y += th) for (int x = 0; x + tw <= c.w && list.size() < 1024; x += tw) {
        dc::Pic t; t.w = tw; t.h = th; t.px.resize((size_t)tw * th);
        for (int yy = 0; yy < th; yy++) memcpy(&t.px[(size_t)yy * tw], &c.px[(size_t)(y + yy) * c.w + x], tw * 4);
        list.push_back(std::move(t));
      }
    }
    if (list.empty()) list.push_back(sources[0]);
    if (I.preset == "picture") { I.w = list[0].w; I.h = list[0].h; }
    I.w = std::clamp(I.w, 1, 2048); I.h = std::clamp(I.h, 1, 2048);
    S key = srcName + "|" + std::to_string(sources.size()) + "|" + std::to_string(I.w) + "|" + std::to_string(I.h) + "|" + I.fmt + "|" + std::to_string(I.tiles) + "|" +
            std::to_string(I.tileW) + "|" + std::to_string(I.tileH) + "|" + std::to_string(list.size());
    if (key != editKey) { edits.clear(); editKey = key; }
    auto dl = ditherList(); if (std::find(dl.begin(), dl.end(), I.dither) == dl.end()) I.dither = "none";
    frames.clear();
    for (size_t i = 0; i < list.size(); i++) {
      dc::RenderOpts ro{ I.w, I.h, I.fit, I.rotate, I.flipH, I.flipV, I.bgWhite, I.smooth };
      dc::Frame f = dc::quantize(dc::render(list[i], ro), { I.fmt, I.dither, I.thr, I.bri, I.con, I.invert });
      auto e = edits.find((int)i);
      if (e != edits.end()) for (size_t k = 0; k < e->second.size() && k < f.v.size(); k++) if (e->second[k] >= 0) f.v[k] = e->second[k];
      frames.push_back(std::move(f));
    }
    if (frameIdx >= (int)frames.size()) frameIdx = 0;
    exportImage();
    uploadPreview();
  }
  void exportImage() {
    dc::ExportOpts eo; eo.name = I.name.empty() ? "image" : I.name; eo.source = srcName; eo.fmt = I.fmt; eo.layout = O.layout; eo.order = O.order; eo.lang = O.lang == "py" ? "py" : "c";
    eo.progmem = O.progmem; eo.word16 = O.word16; eo.sizeBytes = O.sizebytes; eo.perLine = O.perline; eo.upper = O.upper;
    result = dc::image(frames, eo);
    setCode();
  }
  void setCode() {
    S t = O.lang == "bin" ? dc::hexdump(result.bytes) : result.text;
    codeLines.clear(); size_t p = 0;
    while (p < t.size()) { size_t e = t.find('\n', p); if (e == S::npos) e = t.size(); codeLines.push_back(t.substr(p, e - p)); p = e + 1; }
  }
  BLFontFace currentFace() {
    BLFontFace f;
    S path = !F.file.empty() ? F.file : S();
    if (path.empty() && F.family == "DejaVu Sans Mono") path = app::dataPath("fonts/DejaVuSansMono.ttf");
    if (path.empty() && F.family == "Chivo") path = app::dataPath(F.bold ? "fonts/Chivo-Bold.ttf" : "fonts/Chivo-Regular.ttf");
    if (path.empty()) path = fontLib.pick(F.family, F.bold, F.italic);
    if (path.empty() || f.create_from_file(path.c_str()) != BL_SUCCESS) f.create_from_file(app::dataPath("fonts/DejaVuSansMono.ttf").c_str());
    return f;
  }
  void runFont() {
    std::u32string text = F.set == "custom" ? dc::fromUtf8(F.custom) : std::u32string();
    for (auto& s : dc::sets()) if (F.set == s.key && F.set != "custom") text = s.text;
    auto list = dc::codes(text);
    fontLabel = (F.file.empty() ? F.family : app::baseName(F.file)) + " " + std::to_string(F.size) + " px" + (F.bold ? " bold" : "") + (F.italic ? " italic" : "");
    dc::FontOpts fo; fo.face = currentFace(); fo.size = F.size; fo.bold = F.bold; fo.italic = F.italic; fo.threshold = F.thr; fo.mode = F.fmode;
    auto m = dc::metrics(fo, list.empty() ? std::vector<uint32_t>{ 65 } : list);
    if (F.autoCell) { F.cw = std::max(1, m.advance); F.ch = std::max(1, m.ascent + m.descent); F.base = m.ascent; }
    fo.w = F.cw; fo.h = F.ch; fo.baseline = F.base; fo.xoff = F.xoff; fo.centre = F.centre; fo.spacing = F.spacing;
    S k = F.family + F.file + "|" + std::to_string(F.size) + std::to_string(F.bold) + std::to_string(F.italic) + std::to_string(F.thr) + F.fmode + std::to_string(F.cw) +
          std::to_string(F.ch) + std::to_string(F.base) + std::to_string(F.xoff) + std::to_string(F.centre);
    if (!fontKey.empty() && k != fontKey) gEdits.clear();
    fontKey = k;
    yAdvance = F.yadv > 0 ? F.yadv : std::max(1, m.line);
    lineDefault = std::max(1, m.line);
    gl = dc::glyphs(fo, list);
    for (auto& g : gl) { auto e = gEdits.find(g.code); if (e != gEdits.end() && e->second.w == g.w && e->second.h == g.h) g.bits = e->second.bits; }
    dc::ExportOpts eo; eo.name = F.name; eo.fontName = fontLabel; eo.mode = F.fmode; eo.layout = O.layout; eo.lang = O.lang == "py" ? "py" : "c"; eo.progmem = O.progmem;
    eo.perLine = O.perline; eo.upper = O.upper; eo.yAdvance = yAdvance;
    result = dc::font(gl, eo);
    setCode();
    uploadFont();
  }
  int lineDefault = 1;
  // ---------------------------------------------------------------- preview textures
  void colourOf(const S& fmt, uint32_t v, int y, int out[3]) {
    if (fmt == "mono" || fmt == "grey4") {
      const Look& L = LOOKS[lookIdx(look)]; const int* on = L.hasTop && y < 16 ? L.top : L.on; double t = fmt == "mono" ? v : v / 15.0;
      for (int c = 0; c < 3; c++) out[c] = (int)(L.bg[c] + (on[c] - L.bg[c]) * t);
      return;
    }
    dc::toRGB(fmt, v, out);
  }
  void uploadPreview() {
    if (frames.empty()) return;
    auto& f = frames[frameIdx];
    std::vector<uint32_t> px((size_t)f.w * f.h);
    for (int y = 0; y < f.h; y++) for (int x = 0; x < f.w; x++) { int c[3]; colourOf(f.fmt, f.v[(size_t)y * f.w + x], y, c); px[(size_t)y * f.w + x] = 0xFF000000u | (c[2] << 16) | (c[1] << 8) | c[0]; }
    tex.update(px.data(), f.w, f.h, f.w * 4, false, true);
  }
  int sW = 0, sH = 0, gAsc = 0;
  void uploadFont() {
    bool gfx = F.fmode == "gfx";
    auto look1 = [&](bool on, int y) { int c[3]; colourOf("mono", on ? 1 : 0, y, c); return 0xFF000000u | (c[2] << 16) | (c[1] << 8) | c[0]; };
    std::map<uint32_t, const dc::Glyph*> by; for (auto& g : gl) by[g.code] = &g;
    auto chars = dc::fromUtf8(sample.empty() ? S(" ") : sample);
    int asc = 0, below = 0;
    if (gfx) { asc = 1; for (auto& g : gl) asc = std::max(asc, -g.yOff); for (auto& g : gl) below = std::max(below, g.h + g.yOff); }
    gAsc = asc;
    int H = gfx ? std::max(yAdvance, asc + below) : F.ch, W = 0;
    for (char32_t c : chars) { auto it = by.find((uint32_t)c); W += it != by.end() ? (gfx ? it->second->adv : it->second->w) : F.cw; }
    W = std::max(8, W + 2); H += 2;
    std::vector<uint8_t> pxs((size_t)W * H, 0); int pen = 1;
    for (char32_t c : chars) {
      auto it = by.find((uint32_t)c);
      if (it == by.end()) { pen += gfx ? (int)std::floor(F.size / 2.0 + 0.5) : F.cw; continue; }
      const dc::Glyph& g = *it->second;
      int ox = gfx ? pen + g.xOff : pen, oy = gfx ? 1 + asc + g.yOff : 1;
      for (int y = 0; y < g.h; y++) for (int x = 0; x < g.w; x++) if (g.bits[(size_t)y * g.w + x]) { int X = ox + x, Y = oy + y; if (X >= 0 && X < W && Y >= 0 && Y < H) pxs[(size_t)Y * W + X] = 1; }
      pen += gfx ? g.adv : g.w;
    }
    std::vector<uint32_t> img((size_t)W * H);
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) img[(size_t)y * W + x] = look1(pxs[(size_t)y * W + x], y);
    texS.update(img.data(), W, H, W * 4, false, true); sW = W; sH = H;
    // all characters in a grid of cells
    int cw = F.cw; if (gfx) { cw = 1; for (auto& g : gl) cw = std::max({ cw, g.xOff + g.w, g.adv }); }
    int chh = gfx ? H - 2 : F.ch, cols = std::max(1, std::min(16, (int)gl.size())), rows = gl.empty() ? 1 : ((int)gl.size() + cols - 1) / cols, gap = 1;
    int GW = cols * (cw + gap) + gap, GH = rows * (chh + gap) + gap;
    std::vector<int> cell((size_t)GW * GH, -1); gLay = { GW, GH, cols, cw, chh, gap, std::vector<int>((size_t)GW * GH, -1) };
    for (size_t i = 0; i < gl.size(); i++) {
      auto& g = gl[i]; int cx = gap + (int)(i % cols) * (cw + gap), cy = gap + (int)(i / cols) * (chh + gap);
      for (int y = 0; y < chh; y++) for (int x = 0; x < cw; x++) cell[(size_t)(cy + y) * GW + cx + x] = 0;
      int ox = gfx ? cx + std::max(0, g.xOff) : cx, oy = gfx ? cy + asc + g.yOff : cy;
      for (int y2 = 0; y2 < g.h; y2++) for (int x2 = 0; x2 < g.w; x2++) {
        int X = ox + x2, Y = oy + y2;
        if (X < cx || X >= cx + cw || Y < cy || Y >= cy + chh) continue;
        cell[(size_t)Y * GW + X] = g.bits[(size_t)y2 * g.w + x2] ? 1 : 2;
        gLay.map[(size_t)Y * GW + X] = (int)i * 65536 + y2 * 256 + x2;
      }
    }
    const Look& L = LOOKS[lookIdx(look)];
    uint32_t sep = L.dark ? 0xFF787878 : 0xFF5A4C46;
    std::vector<uint32_t> gi((size_t)GW * GH);
    for (size_t i = 0; i < gi.size(); i++) {
      int v = cell[i];
      if (v < 0) gi[i] = sep;
      else if (v == 2 && gfx) { uint32_t b = look1(false, 99); int r = (int)((b & 255) * 0.85 + 30), g2 = (int)(((b >> 8) & 255) * 0.85 + 30), bb = (int)(((b >> 16) & 255) * 0.85 + 30); gi[i] = 0xFF000000u | (bb << 16) | (g2 << 8) | r; }
      else gi[i] = look1(v == 1, 99);
    }
    texG.update(gi.data(), GW, GH, GW * 4, false, true);
  }
  void tick() override {
    if (fontLib.done && mode == "font" && families.empty()) { families = fontLib.families(); }
    if (dirty) run();
    if (playing && frames.size() > 1) {
      if (app::now() - playT >= 1.0 / fps) { playT = app::now(); frameIdx = (frameIdx + 1) % (int)frames.size(); uploadPreview(); app::wake(); }
      app::wakeAfter(1.0 / fps);
    }
  }
  std::vector<S> families;
  // ---------------------------------------------------------------- saving
  void saveOut() {
    S ext = O.lang == "py" ? ".py" : O.lang == "bin" ? ".bin" : ".h";
    S name = (mode == "font" ? F.name : (I.name.empty() ? S("image") : I.name)) + ext;
    app::saveFile({ { O.lang == "bin" ? "Binary file" : O.lang == "py" ? "MicroPython" : "C header", ext.c_str() + 1 } }, name, [this, ext](S p) {
      if (p.empty()) return;
      if ("." + app::extLower(p) != ext) p += ext;
      bool ok = O.lang == "bin" ? app::writeFile(p, result.bytes.data(), result.bytes.size()) : app::writeText(p, result.text);
      app::toast(ok ? "Saved " + app::baseName(p) : "The file could not be saved.", !ok);
    }, "code");
  }
  void copyOut() {
    S t = O.lang == "bin" ? dc::hexdump(result.bytes) : result.text;
    SDL_SetClipboardText(t.c_str());
    app::toast("Copied the code to the clipboard.");
  }
  // ---------------------------------------------------------------- UI
  void menuFile() override {
    if (ImGui::MenuItem("Open pictures\xE2\x80\xA6", "Ctrl+O")) { mode = "image"; openPictures(); }
    if (ImGui::MenuItem("Paste picture", "Ctrl+V")) { mode = "image"; pasteImage(); }
    if (ImGui::MenuItem("Open a font file\xE2\x80\xA6")) { mode = "font"; openFont(); }
    ImGui::Separator();
    if (ImGui::MenuItem("Save code\xE2\x80\xA6", "Ctrl+S")) saveOut();
    if (ImGui::MenuItem("Copy code", "Ctrl+Shift+C")) copyOut();
    ImGui::Separator();
  }
  bool sliderInt(const char* l, int& v, int lo, int hi, int def, bool plus) {
    ImGui::PushFont(app::fontBold, 13.0f); ImGui::TextUnformatted(l); ImGui::PopFont();
    ImGui::SameLine(); ImGui::TextDisabled("%s%d", plus && v > 0 ? "+" : "", v);
    ImGui::SetNextItemWidth(-1);
    ImGui::PushID(l);
    bool r = ImGui::SliderInt("##s", &v, lo, hi, "");
    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { v = def; r = true; }
    ImGui::PopID();
    return r;
  }
  void sidebarImage(bool& ch) {
    ui::section("Picture", true);
    float bw = (ImGui::GetContentRegionAvail().x - ui::s(8)) / 2;
    if (ui::button("Open pictures\xE2\x80\xA6", true, bw)) openPictures();
    ImGui::SameLine(0, ui::s(8));
    if (ui::button("Paste", false, bw)) pasteImage();
    ui::note("Or drop them on the window. Several files or an animated GIF become frames.");
    if (!srcInfo.empty()) ui::rich("<soft>" + srcInfo + "</soft>", 0, 13.5f);
    ch |= ui::check("Split into tiles (sprite sheet, icon set)", I.tiles);
    if (I.tiles) { ui::beginFields(100); ui::nextField(); ch |= ui::integer("Tile width", I.tileW, 1, 2048, 16); ui::nextField(); ch |= ui::integer("Tile height", I.tileH, 1, 2048, 16); ui::endFields(); }
    if (ImGui::TreeNodeEx("Read a C array back", ImGuiTreeNodeFlags_SpanAvailWidth)) {
      ui::note("Paste the numbers of an array; they are read with the size, format and byte layout set here.");
      ImGui::PushFont(app::fontMono, 13.0f);
      ImGui::InputTextMultiline("##imp", &importText, ImVec2(-1, ui::s(90)));
      ImGui::PopFont();
      if (ui::button("Show it")) importArray();
      ImGui::TreePop();
    }
    ui::section("Size");
    {
      ImGui::PushFont(app::fontBold, 13.0f); ImGui::TextUnformatted("Display"); ImGui::PopFont();
      const char* cur = "Own size"; for (auto& p : PRESETS) if (I.preset == p.id) cur = p.label;
      ImGui::SetNextItemWidth(-1);
      if (ImGui::BeginCombo("##preset", cur, ImGuiComboFlags_HeightLarge)) {
        for (auto& p : PRESETS) {
          if (S(p.id) == "g") { ImGui::SeparatorText(p.label); continue; }
          if (ImGui::Selectable(p.label, I.preset == p.id)) applyPreset(p.id);
        }
        ImGui::EndCombo();
      }
    }
    ImGui::BeginDisabled(I.preset == "picture");
    ui::beginFields(100);
    ui::nextField(); if (ui::integer("Width", I.w, 1, 2048, I.w)) { I.preset = "own"; ch = true; }
    ui::nextField(); if (ui::integer("Height", I.h, 1, 2048, I.h)) { I.preset = "own"; ch = true; }
    ui::endFields();
    ImGui::EndDisabled();
    ui::subheading("Picture into the size");
    int fit = I.fit == "contain" ? 0 : I.fit == "cover" ? 1 : 2;
    if (ui::segmented("fit", fit, { "Fit", "Fill", "Stretch" }, ImGui::GetContentRegionAvail().x)) { const char* Fi[] = { "contain", "cover", "stretch" }; I.fit = Fi[fit]; ch = true; }
    ui::subheading("Rotate");
    int r = I.rotate / 90;
    if (ui::segmented("rot", r, { "0\xC2\xB0", "90\xC2\xB0", "180\xC2\xB0", "270\xC2\xB0" }, ImGui::GetContentRegionAvail().x)) { I.rotate = r * 90; ch = true; }
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    ch |= ui::check("Mirror", I.flipH); ImGui::SameLine(ui::s(150)); ch |= ui::check("Upside down", I.flipV);
    ui::beginFields(120);
    ui::nextField(); int sm = I.smooth ? 0 : 1; if (ui::combo("Scaling", sm, { "Smooth", "Pixel art (nearest)" })) { I.smooth = sm == 0; ch = true; }
    ui::nextField(); ImGui::PushFont(app::fontBold, 13.0f); ImGui::TextUnformatted("Background"); ImGui::PopFont();
    int bg = I.bgWhite; if (ui::segmented("bg", bg, { "Black", "White" }, ImGui::GetContentRegionAvail().x)) { I.bgWhite = bg; ch = true; }
    ui::endFields();
    ui::section("Colours");
    std::vector<S> fn; int fi = 0; for (size_t i = 0; i < dc::FORMATS.size(); i++) { fn.push_back(dc::FORMATS[i].second); if (dc::FORMATS[i].first == I.fmt) fi = (int)i; }
    if (ui::combo("Format", fi, fn)) { I.fmt = dc::FORMATS[fi].first; ch = true; }
    auto dl = ditherList(); std::vector<S> dn; int di = 0;
    for (size_t i = 0; i < dl.size(); i++) { S nm; for (auto& d : dc::DITHER) if (d.first == dl[i]) nm = d.second; if (dl[i] == "none" && I.fmt != "mono") nm = "None"; dn.push_back(nm); if (dl[i] == I.dither) di = (int)i; }
    if (ui::combo("Dithering", di, dn)) { I.dither = dl[di]; ch = true; }
    if (I.fmt == "mono") ch |= sliderInt("Threshold", I.thr, 1, 255, 128, false);
    ch |= sliderInt("Brightness", I.bri, -100, 100, 0, true);
    ch |= sliderInt("Contrast", I.con, -100, 100, 0, true);
    ch |= ui::check("Invert", I.invert);
  }
  void sidebarFont(bool& ch) {
    ui::section("Font", true);
    {
      ImGui::PushFont(app::fontBold, 13.0f); ImGui::TextUnformatted("Installed font"); ImGui::PopFont();
      ImGui::SetNextItemWidth(-1);
      if (ImGui::BeginCombo("##fam", F.file.empty() ? F.family.c_str() : (F.family + " (file)").c_str(), ImGuiComboFlags_HeightLarge)) {
        auto pickFam = [&](const S& f) { F.family = f; F.file.clear(); fontInfo.clear(); ch = true; };
        if (ImGui::Selectable("DejaVu Sans Mono (built in)", F.file.empty() && F.family == "DejaVu Sans Mono")) pickFam("DejaVu Sans Mono");
        if (ImGui::Selectable("Chivo (built in)", F.file.empty() && F.family == "Chivo")) pickFam("Chivo");
        ImGui::Separator();
        if (!fontLib.done) ImGui::TextDisabled("Looking for installed fonts\xE2\x80\xA6");
        for (auto& f : families) if (ImGui::Selectable(f.c_str(), F.file.empty() && F.family == f)) pickFam(f);
        ImGui::EndCombo();
      }
    }
    if (ui::button("Open a font file\xE2\x80\xA6")) openFont();
    if (!fontInfo.empty()) { ImGui::SameLine(); ImGui::TextDisabled("%s", fontInfo.c_str()); }
    ui::beginFields(110);
    ui::nextField(); ch |= ui::integer("Size (pixels)", F.size, 4, 200, 8);
    ui::nextField(); ch |= sliderInt("Threshold", F.thr, 1, 255, 128, false);
    ui::endFields();
    ch |= ui::check("Bold", F.bold); ImGui::SameLine(ui::s(150)); ch |= ui::check("Italic", F.italic);
    ui::note("Small sizes (8 pixels and less) need a pixel font: open a pixel font file and use its own size or a multiple of it. For other fonts, try the threshold.");
    ui::section("Characters");
    std::vector<S> sn; int si = 0; for (size_t i = 0; i < dc::sets().size(); i++) { sn.push_back(dc::sets()[i].name); if (F.set == dc::sets()[i].key) si = (int)i; }
    if (ui::combo("Selection", si, sn)) { F.set = dc::sets()[si].key; ch = true; }
    if (F.set == "custom") {
      ImGui::PushFont(app::fontBold, 13.0f); ImGui::TextUnformatted("Characters (in this order)"); ImGui::PopFont();
      if (ImGui::InputTextMultiline("##cust", &F.custom, ImVec2(-1, ui::s(70)))) ch = true;
    }
    ui::note(std::to_string(gl.size()) + " characters");
    ui::section("Layout");
    int fm = F.fmode == "gfx";
    if (ui::segmented("fmode", fm, { "Fixed width", "Adafruit GFX" }, ImGui::GetContentRegionAvail().x)) { F.fmode = fm ? "gfx" : "fixed"; if (fm && O.lang != "c") O.lang = "c"; ch = true; }
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    if (F.fmode == "fixed") {
      ch |= ui::check("Cell size from the font", F.autoCell);
      ui::beginFields(110);
      ImGui::BeginDisabled(F.autoCell);
      ui::nextField(); ch |= ui::integer("Cell width", F.cw, 1, 255, F.cw);
      ui::nextField(); ch |= ui::integer("Cell height", F.ch, 1, 255, F.ch);
      ui::nextField(); ch |= ui::integer("Baseline (from top)", F.base, 0, 255, F.base);
      ImGui::EndDisabled();
      ImGui::BeginDisabled(F.centre);
      ui::nextField(); ch |= ui::integer("Shift right", F.xoff, -64, 64, 0);
      ImGui::EndDisabled();
      ui::endFields();
      ch |= ui::check("Centre every character in its cell", F.centre);
    } else {
      ui::beginFields(110);
      ui::nextField(); ch |= ui::integer("Extra spacing", F.spacing, -10, 20, 0);
      ui::nextField(); { S ph = std::to_string(lineDefault); ch |= ui::integer("Line height", F.yadv, 0, 255, 0, 0, ph.c_str()); }
      ui::endFields();
      ui::note("Each character keeps its own width; the line height is set from the font and can be changed.");
    }
  }
  void sidebarOut(bool& ch) {
    ui::section("Output");
    bool font = mode == "font", gfx = font && F.fmode == "gfx";
    int lg = O.lang == "py" ? 1 : O.lang == "bin" ? 2 : 0;
    ImGui::BeginDisabled(gfx);
    if (ui::segmented("lang", lg, { "C / C++", "MicroPython", "Binary" }, ImGui::GetContentRegionAvail().x)) { const char* L[] = { "c", "py", "bin" }; O.lang = L[lg]; ch = true; }
    ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    S& nm = font ? F.name : I.name;
    S shown = nm.empty() ? S("image") : nm;
    if (ui::field("Name", shown)) nm = shown;
    if (ImGui::IsItemDeactivatedAfterEdit()) { nm = dc::ident(nm, font ? "font" : "image"); ch = true; }
    bool showLayout = font ? !gfx : I.fmt == "mono";
    if (showLayout) {
      std::vector<S> ln; int li = 0; for (size_t i = 0; i < dc::LAYOUTS.size(); i++) { ln.push_back(dc::LAYOUTS[i].second); if (dc::LAYOUTS[i].first == O.layout) li = (int)i; }
      if (ui::combo("Byte layout", li, ln)) { O.layout = dc::LAYOUTS[li].first; ch = true; }
      ui::note(S("For ") + dc::layoutUse(O.layout) + ".");
    }
    if (!font && I.fmt == "rgb565") {
      ui::subheading("Byte order");
      int ord = O.order == "le"; if (ui::segmented("ord", ord, { "High byte first", "Low byte first" }, ImGui::GetContentRegionAvail().x)) { O.order = ord ? "le" : "be"; ch = true; }
      if (O.lang == "c") ch |= ui::check("As 16-bit words (uint16_t)", O.word16);
    }
    if (O.lang == "c") ch |= ui::check("PROGMEM (AVR)", O.progmem);
    if (!font) ch |= ui::check("Start with width and height bytes", O.sizebytes);
    if (O.lang != "bin") {
      ui::beginFields(110);
      ui::nextField(); ch |= ui::integer("Values per line", O.perline, 1, 64, 16);
      ui::endFields();
      ch |= ui::check("Capital hex digits", O.upper);
    }
  }
  float fitScale(int w, int h, float aw, float ah) {
    if (zoom) return (float)zoom;
    float s = std::floor(std::min(aw / w, ah / h));
    return std::max(1.0f, std::min(16.0f, s));
  }
  void drawPixels(app::Texture& t, int w, int h, float sc, ImVec2 p, bool gridOn) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    float s = sc * ImGui::GetStyle().FontScaleDpi;
    ImVec2 q(p.x + w * s, p.y + h * s);
    dl->AddRectFilled(ImVec2(p.x - 1, p.y - 1), ImVec2(q.x + 1, q.y + 1), ui::alpha(app::theme().ink, 0.25f));
    app::addImage(dl, t, p, q);
    if (gridOn && s >= 5) {
      ImU32 gc = IM_COL32(128, 128, 128, 90);
      for (int gx = 1; gx < w; gx++) dl->AddLine(ImVec2(p.x + gx * s, p.y), ImVec2(p.x + gx * s, q.y), gc);
      for (int gy = 1; gy < h; gy++) dl->AddLine(ImVec2(p.x, p.y + gy * s), ImVec2(q.x, p.y + gy * s), gc);
    }
  }
  void previewImage(float h) {
    if (frames.empty()) return;
    auto& f = frames[frameIdx];
    float sd = ImGui::GetStyle().FontScaleDpi;
    bool hasFrames = frames.size() > 1;
    float avH = h - (hasFrames ? ImGui::GetFrameHeight() + ui::s(10) : 0) - ui::s(30);
    float sc = fitScale(f.w, f.h, (ImGui::GetContentRegionAvail().x - ui::s(40)) / sd, avH / sd);
    float s = sc * sd;
    ImGui::BeginChild("##pvimg", ImVec2(0, h - (hasFrames ? ImGui::GetFrameHeight() + ui::s(10) : 0)), 0, ImGuiWindowFlags_HorizontalScrollbar);
    ImVec2 av = ImGui::GetContentRegionAvail();
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    float W = f.w * s, H = f.h * s;
    ImVec2 p(p0.x + std::max(ui::s(20), (av.x - W) / 2), p0.y + std::max(ui::s(14), (av.y - H) / 2));
    ImGui::SetCursorScreenPos(p);
    ImGui::InvisibleButton("##px", ImVec2(W, H));
    drawPixels(tex, f.w, f.h, sc, p, grid);
    // monochrome: set and clear pixels by clicking or dragging
    if (f.fmt == "mono" && (ImGui::IsItemActive() || ImGui::IsItemHovered())) {
      ImVec2 m = ImGui::GetIO().MousePos; int x = (int)std::floor((m.x - p.x) / s), y = (int)std::floor((m.y - p.y) / s);
      if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
      if (x >= 0 && y >= 0 && x < f.w && y < f.h) {
        if (ImGui::IsItemClicked()) paintVal = f.v[(size_t)y * f.w + x] ? 0 : 1;
        if (ImGui::IsItemActive() && paintVal >= 0) {
          auto& e = edits[frameIdx]; if (e.empty()) e.assign((size_t)f.w * f.h, -1);
          size_t i = (size_t)y * f.w + x;
          if ((int)f.v[i] != paintVal) { f.v[i] = paintVal; e[i] = (int8_t)paintVal; uploadPreview(); exportImage(); }
        }
      }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) paintVal = -1;
    ImGui::EndChild();
    if (hasFrames) {
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ui::s(16));
      if (ImGui::Button("\xE2\x80\xB9")) { playing = false; frameIdx = (frameIdx - 1 + (int)frames.size()) % (int)frames.size(); uploadPreview(); }
      ImGui::SameLine(); ImGui::AlignTextToFramePadding(); ImGui::Text("Frame %d of %d", frameIdx + 1, (int)frames.size());
      ImGui::SameLine(); if (ImGui::Button("\xE2\x80\xBA")) { playing = false; frameIdx = (frameIdx + 1) % (int)frames.size(); uploadPreview(); }
      ImGui::SameLine(); if (ui::button(playing ? "Stop" : "Play", !playing)) { playing = !playing; playT = app::now(); app::wakeAfter(1.0 / fps); }
      ImGui::SameLine(); ImGui::SetNextItemWidth(ui::s(60)); ImGui::InputInt("##fps", &fps, 0); fps = std::clamp(fps, 1, 60);
      ImGui::SameLine(); ImGui::TextDisabled("frames/s");
    }
  }
  void previewFont(float h) {
    ImGui::BeginChild("##pvfont", ImVec2(0, h), ImGuiChildFlags_AlwaysUseWindowPadding);
    float sd = ImGui::GetStyle().FontScaleDpi, aw = (ImGui::GetContentRegionAvail().x - ui::s(10)) / sd;
    ImGui::SetNextItemWidth(ui::s(360));
    if (ui::field("Sample text", sample)) { app::store::set("sample", sample); uploadFont(); }
    float ss = fitScale(sW, sH, aw, 160 / 1.0f);
    ImVec2 p = ImGui::GetCursorScreenPos(); p.x += 1; p.y += ui::s(4);
    ImGui::Dummy(ImVec2(sW * ss * sd + 2, sH * ss * sd + ui::s(10)));
    drawPixels(texS, sW, sH, ss, p, false);
    ui::subheading("Characters");
    ui::note("Click or drag on a character to set or clear pixels.");
    if (gLay.GW > 0) {
      float gs = fitScale(gLay.GW, gLay.GH, aw, 2000);
      float s = gs * sd;
      ImVec2 q = ImGui::GetCursorScreenPos(); q.x += 1;
      ImGui::InvisibleButton("##glyphs", ImVec2(gLay.GW * s, gLay.GH * s));
      drawPixels(texG, gLay.GW, gLay.GH, gs, q, grid);
      if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
        ImVec2 m = ImGui::GetIO().MousePos; int x = (int)std::floor((m.x - q.x) / s), y = (int)std::floor((m.y - q.y) / s);
        if (x >= 0 && y >= 0 && x < gLay.GW && y < gLay.GH) {
          int mm = gLay.map[(size_t)y * gLay.GW + x];
          if (mm >= 0) {
            int gi = mm / 65536, gy = (mm >> 8) & 255, gx = mm & 255; auto& g = gl[gi];
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            S tip = (g.code > 32 ? "'" + dc::toUtf8(g.code) + "' " : S()) + num::hex(g.code, 2);
            if (!ImGui::IsItemActive()) ImGui::SetTooltip("%s", tip.c_str());
            if (ImGui::IsItemClicked()) paintVal = g.bits[(size_t)gy * g.w + gx] ? 0 : 1;
            if (ImGui::IsItemActive() && paintVal >= 0 && g.bits[(size_t)gy * g.w + gx] != paintVal) {
              g.bits[(size_t)gy * g.w + gx] = (uint8_t)paintVal; gEdits[g.code] = g;
              dc::ExportOpts eo; eo.name = F.name; eo.fontName = fontLabel; eo.mode = F.fmode; eo.layout = O.layout; eo.lang = O.lang == "py" ? "py" : "c"; eo.progmem = O.progmem;
              eo.perLine = O.perline; eo.upper = O.upper; eo.yAdvance = yAdvance;
              result = dc::font(gl, eo); setCode(); uploadFont();
            }
          }
        }
      }
      if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) paintVal = -1;
    }
    if (!gEdits.empty() && ui::link("Undo all pixel edits")) { gEdits.clear(); dirty = true; }
    ImGui::EndChild();
  }
  void codePanel() {
    const app::Theme& t = app::theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(t.surface));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(14), ui::s(8)));
    ImGui::BeginChild("##code", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoScrollbar);
    ImGui::GetWindowDrawList()->AddLine(ImGui::GetWindowPos(), ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), ImGui::GetWindowPos().y), t.line);
    ImGui::AlignTextToFramePadding();
    ui::heading("Code", 15);
    ImGui::SameLine(0, ui::s(14));
    S info;
    if (mode == "font") info = fontLabel + ", " + std::to_string(gl.size()) + " characters" + (F.fmode == "fixed" ? ", cell " + std::to_string(F.cw) + " \xC3\x97 " + std::to_string(F.ch) : "") + ", " + std::to_string(result.bytes.size()) + " bytes" + (F.fmode == "gfx" ? " of bitmaps" : "");
    else if (!frames.empty()) info = std::to_string(frames[0].w) + " \xC3\x97 " + std::to_string(frames[0].h) + " pixels, " + (frames.size() > 1 ? std::to_string(frames.size()) + " frames, " : "") + std::to_string(result.bytes.size()) + " bytes";
    ImGui::TextDisabled("%s", info.c_str());
    if (!result.warn.empty()) { ImGui::SameLine(); ImGui::TextColored(app::col4(t.warn), "%s", result.warn.c_str()); }
    float bw = ui::s(84);
    ImGui::SameLine(ImGui::GetWindowWidth() - 2 * bw - ui::s(24));
    if (ui::button("Copy", false, bw)) copyOut();
    ImGui::SameLine();
    if (ui::button("Save\xE2\x80\xA6", true, bw)) saveOut();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(t.code));
    ImGui::BeginChild("##codetext", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::PushFont(app::fontMono, 13.0f);
    ImGuiListClipper clip; clip.Begin((int)codeLines.size());
    while (clip.Step()) for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) ImGui::TextUnformatted(codeLines[i].c_str());
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::EndChild();
    ImGui::PopStyleVar(); ImGui::PopStyleColor();
  }
  void frame() override {
    ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput) {
      if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) { mode = "image"; openPictures(); }
      if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) { mode = "image"; pasteImage(); }
      if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) saveOut();
      if (io.KeyCtrl && io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_C, false)) copyOut();
    }
    bool ch = false;
    ui::beginSidebar(330);
    if (mode == "image") sidebarImage(ch); else sidebarFont(ch);
    sidebarOut(ch);
    ui::endSidebar();
    if (ch) changed();
    ui::beginView();
    ui::beginToolbar();
    int m = mode == "font";
    if (ui::segmented("mode", m, { "Picture", "Font" }, ui::s(180))) { mode = m ? "font" : "image"; if (m) fontLib.scan(); playing = false; changed(); }
    ImGui::SameLine(0, ui::s(18));
    ImGui::TextDisabled("Look"); ImGui::SameLine();
    std::vector<S> ln; for (auto& l : LOOKS) ln.push_back(l.name);
    int li = lookIdx(look);
    ImGui::BeginDisabled(mode == "image" && !(I.fmt == "mono" || I.fmt == "grey4"));
    if (ui::combo("##look", li, ln, ui::s(170))) { look = LOOKS[li].key; save(); if (mode == "font") uploadFont(); else uploadPreview(); }
    ImGui::EndDisabled();
    ImGui::SameLine(0, ui::s(14));
    ImGui::TextDisabled("Zoom"); ImGui::SameLine();
    const int Z[] = { 0, 1, 2, 3, 4, 6, 8, 12, 16 }; std::vector<S> zn = { "Fit", "1", "2", "3", "4", "6", "8", "12", "16" };
    int zi = 0; for (int i = 0; i < 9; i++) if (Z[i] == zoom) zi = i;
    if (ui::combo("##zoom", zi, zn, ui::s(70))) { zoom = Z[zi]; save(); }
    ImGui::SameLine(0, ui::s(14));
    if (ui::check("Pixel grid", grid)) save();
    if (mode == "image" && I.fmt == "mono") ui::toolbarHint("Click or drag on the preview to set or clear pixels");
    ui::endToolbar();
    float total = ImGui::GetContentRegionAvail().y;
    float ph = std::max(ui::s(160), total * 0.56f);
    if (mode == "image") {
      previewImage(ph);
      if (!edits.empty()) { ImGui::SameLine(); if (ui::link("Undo all pixel edits")) { edits.clear(); dirty = true; } }
    } else previewFont(ph);
    codePanel();
    ui::endView();
  }
  void status() override {
    if (mode == "font") ImGui::Text("Font  \xC2\xB7  %s  \xC2\xB7  %d characters  \xC2\xB7  %d bytes", fontLabel.c_str(), (int)gl.size(), (int)result.bytes.size());
    else ImGui::Text("Picture  \xC2\xB7  %s  \xC2\xB7  %d bytes", srcInfo.c_str(), (int)result.bytes.size());
  }
  void help() override {
    ui::rich("<b>Display Converter</b> turns pictures, icons, animations and fonts into the bytes a small display needs, as C array or MicroPython: monochrome OLEDs and LCDs "
             "(SSD1306, SH1106, PCD8544), greyscale OLEDs (SSD1327, SSD1322), colour TFTs (ST7735, ST7789, ILI9341) and e-paper. Fonts also as Adafruit GFX font.<br><br>"
             "\xE2\x80\xA2 <b>SSD1306, SH1106, SSD1309, ST7565, PCD8544:</b> monochrome with vertical bytes: each byte is 8 pixels of a column, bit 0 at the top, and the picture is sent page by page (8 rows at a time). "
             "The SH1106 has 132 columns in memory; the 128 visible ones usually start at column 2.<br>"
             "\xE2\x80\xA2 <b>Adafruit GFX and u8g2:</b> <code>drawBitmap()</code> takes horizontal bytes with bit 7 at the left, <code>drawXBMP()</code> horizontal bytes with bit 0 at the left.<br>"
             "\xE2\x80\xA2 <b>Colour TFTs</b> (ST7735, ST7789, ILI9341) take RGB565 with the high byte first. As 16-bit words, the values are written so that they lie in that order in the memory of a little-endian controller.<br>"
             "\xE2\x80\xA2 <b>Greyscale OLEDs:</b> SSD1327 and SSD1322 take 4 bits per pixel, two pixels per byte, the left one in the high nibble.<br>"
             "\xE2\x80\xA2 <b>Dithering</b> spreads the error of each pixel to its neighbours (Floyd\xE2\x80\x93Steinberg, Atkinson, Sierra) or adds a fixed pattern (Bayer). For icons and line art, use none and set the threshold.<br>"
             "\xE2\x80\xA2 <b>Frames:</b> several pictures, the tiles of a sprite sheet or the frames of an animated GIF become one array with one row per frame.<br>"
             "\xE2\x80\xA2 <b>Fixed-width fonts</b> store every character in a cell of the same size; <b>Adafruit GFX fonts</b> are proportional, for <code>setFont()</code>.<br>"
             "\xE2\x80\xA2 <b>Fonts:</b> installed fonts, or TTF and OTF files. Mind the licence of a font before you put it into firmware.<br>"
             "\xE2\x80\xA2 Keys: Ctrl+O open, Ctrl+V paste a picture, Ctrl+S save the code, Ctrl+Shift+C copy it.");
  }
};

}  // namespace

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "display-converter"; cfg.exe = "displayconverter"; cfg.title = "Display Converter"; cfg.bin = "DisplayConverter"; cfg.version = PT_VERSION;
  cfg.about = "Pictures, icons, animations and fonts as C arrays or MicroPython for OLED, LCD, TFT and e-paper displays (SSD1306, PCD8544, ST7735 \xE2\x80\xA6), with dithering and Adafruit GFX fonts.";
  static Converter tool;
  return app::run(cfg, tool, argc, argv);
}
