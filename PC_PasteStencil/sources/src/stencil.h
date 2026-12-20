// Solder Paste Stencil: geometry (port of stencil.js)
#pragma once
#include "gerber.h"
#include <string>
#include <vector>
#include <utility>

namespace stencil {

typedef gerber::Pts Ring;
struct Hole { double x, y, d; bool npth; };
struct BoardData {
  std::vector<gerber::Layer> pasteTop, pasteBottom;
  std::vector<Hole> holes;
  std::vector<std::string> warnings;
  std::vector<std::pair<std::string, std::string>> files;
  std::vector<Ring> loops;
  Ring outer;
  bool hasBBox = false, noOutline = false;
  gerber::BBox bbox;
  const std::vector<gerber::Layer>& paste(bool top) const { return top ? pasteTop : pasteBottom; }
};
BoardData readBoard(const std::vector<gerber::File>& files);

struct Options {
  bool top = true; double thick = 0.15, offset = 0, border = 10; std::string frame = "pocket"; double frameH = 1.6, clear = 0.15;
  std::vector<Hole> pins; double pinClear = 0.2, pinLen = 1.2; bool mark = true;
};
struct Pin { double x, y, d; };
struct Result {
  std::vector<Ring> apertures; Ring plate, pocket; bool hasPocket = false;
  std::vector<Pin> pins; gerber::BBox ub;
  std::vector<float> mesh;   // 9 floats per triangle
  std::vector<std::string> warnings;
  double W = 0, H = 0, Z = 0, area = 0; int openings = 0, triangles = 0;
};
bool build(const BoardData& b, const Options& o, Result& r);
std::vector<uint8_t> stl(const std::vector<float>& mesh, const std::string& name);
std::string svg(const Result& r, const std::string& name);
double polyArea(const Ring& l);
bool inside(const Ring& l, double x, double y);
std::vector<uint32_t> earcut(const std::vector<double>& data, const std::vector<uint32_t>& holeIdx);

}  // namespace stencil
