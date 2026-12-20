// Gerber RS-274X and Excellon: layer identification, parsers, board model and renderer (Blend2D).
// Used by the Gerber Viewer, the Gerber Panelizer, the Solder Paste Stencil and the Interactive BOM.
#pragma once
#include <blend2d/blend2d.h>
#include <string>
#include <vector>
#include <map>
#include <cmath>
#include <cstdint>
#include <utility>

namespace gerber {

struct BBox {
  double x0 = INFINITY, y0 = INFINITY, x1 = -INFINITY, y1 = -INFINITY;
  void add(double x, double y, double r = 0) {
    if (x - r < x0) x0 = x - r;
    if (x + r > x1) x1 = x + r;
    if (y - r < y0) y0 = y - r;
    if (y + r > y1) y1 = y + r;
  }
  void merge(const BBox& b) { if (b.valid()) { add(b.x0, b.y0); add(b.x1, b.y1); } }
  bool valid() const { return x1 >= x0 && y1 >= y0; }
  double w() const { return x1 - x0; }
  double h() const { return y1 - y0; }
};
struct Pt { double x, y; };
typedef std::vector<Pt> Pts;

// one drawing operation in mm: filled path (nonzero) or stroked path with round caps
struct Op { BLPath path; int pol = 1; bool fill = true; double width = 0; };
struct Layer { std::vector<Op> ops; BBox bbox; std::vector<Pts> segments; std::vector<std::string> warnings; };
struct Hole { double x, y, x1, y1, d; bool slot; };
struct Drill { std::vector<Hole> holes; BBox bbox; std::map<std::string, double> tools; };

struct File { std::string name, text, type; };
struct Board {
  std::map<std::string, std::vector<Layer>> layers;
  std::vector<Drill> drills;
  std::vector<std::string> warnings;
  BBox bbox, outlineBBox;
  bool hasOutline = false, noOutline = false;
  std::vector<Pts> loops;
  int holes = 0;
  bool has(const std::string& t) const { auto it = layers.find(t); return it != layers.end() && !it->second.empty(); }
};

// layer types and their names, in the order of the browser version
extern const std::vector<std::pair<std::string, std::string>> LAYERS;
const char* layerName(const std::string& type);
std::string identify(const std::string& name, const std::string& text);
bool isGerber(const std::string& text);
Layer parseGerber(const std::string& text);
Drill parseExcellon(const std::string& text);
std::vector<Pts> outlineLoops(const std::vector<Pts>& segments);
Board buildBoard(const std::vector<File>& files);

// files from disk: ZIP archives are unpacked, pictures and documents left out; returns an error text or ""
struct Raw { std::string name; std::vector<uint8_t> data; };
std::string readInputs(const std::vector<std::string>& paths, std::vector<Raw>& out);
// raw files -> typed text files, sorted like the browser version (shown layers first)
std::vector<File> classify(const std::vector<Raw>& raws);
bool shownType(const std::string& t);

// colours offered by JLCPCB
struct MaskColor { const char* key; const char* name; uint8_t bare[3], copper[3]; int silk; };   // silk 0 white, 1 black
extern const MaskColor MASK_COLORS[7];
extern const uint8_t SILK_COLORS[2][3];
struct Finish { const char* key; const char* name; uint8_t color[3]; };
extern const Finish FINISHES[3];   // tin, gold, copper (order of the radio buttons)
extern const uint8_t SUBSTRATE[3];

struct RenderOpts { bool top = true; double scale = 10; int mask = 0, silk = 0, finish = 0; };
struct Image { int w = 0, h = 0; std::vector<uint32_t> px; };   // RGBA8 (R in the low byte), straight alpha
Image render(const Board& b, const RenderOpts& o);
// alpha mask of drawing operations (for the other tools)
void drawLayer(BLContext& ctx, const Layer& g, double pxPerMm);

}  // namespace gerber
