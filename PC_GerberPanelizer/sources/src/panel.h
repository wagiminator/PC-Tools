// Gerber Panelizer: the panel (port of panel.js)
#pragma once
#include "gerber.h"
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <functional>
#include <utility>

namespace panel {

struct GOp { char t; std::string d; bool c = false; double x = 0, y = 0, i = 0, j = 0; bool cw = false; };  // D P ( ) M L A F
struct Ap { char type; std::string name; std::vector<double> p; double k; };
struct RG { std::vector<GOp> ops; std::map<std::string, Ap> aps; std::map<std::string, std::vector<std::string>> macros; std::vector<std::string> warnings; };
struct LayerFile { std::string name; RG g; };
struct Hole { double x, y, x1, y1, d; bool slot; };

struct Design {
  std::string name;
  std::map<std::string, std::vector<LayerFile>> layers;
  std::map<int, std::vector<LayerFile>> inner;
  std::vector<Hole> pth, npth;
  std::vector<gerber::Pts> loops;
  std::vector<std::string> warnings;
  std::vector<std::pair<std::string, std::string>> files;   // name, type
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0, w = 0, h = 0;
  int outer = 0, layerCount = 2;
  bool rect = false, noOutline = false;
};
typedef std::shared_ptr<Design> DesignP;

RG readGerber(const std::string& text);
DesignP makeDesign(const std::string& name, const std::vector<gerber::File>& files);   // File.type not needed
std::string fmtN(double v, int dec = 6);

struct Options {
  int perRow = 0; double gap = 2; std::string mode = "tabs"; double tabW = 3; int perEdge = 0;
  bool bites = true; double biteD = 0.5, bitePitch = 0.8, biteOff = 0.25; bool vsOnOutline = false;
  std::string frame = "tb"; double rail = 5; bool fiducials = true; double fidD = 1, fidMask = 2; bool tooling = true; double toolD = 2;
  std::string name = "panel"; double maxReach = 8;
};
struct Item { DesignP design; int rot; };

struct Box { double x0, y0, x1, y1; };
struct Seg { double x0, y0, x1, y1; int li; };
struct Placement {
  DesignP design; int rot; double dx, dy, x0, y0, x1, y1;
  std::vector<gerber::Pts> loops; std::vector<Seg> segs;
  void tf(double x, double y, double& u, double& v) const;
};
struct Piece {
  int kind;   // 0 board, 1 frame, 2 tab
  Box box; std::vector<Seg> segs;
  int shape;  // 0 rect, 1 ring, 2 board
  Box inner;  // ring
  const Placement* P = nullptr;
  bool rail = false;
  bool inside(double x, double y) const;
};
struct Layout { std::vector<Placement> places; double W, H, rail, left, bottom; std::vector<Piece> frame; bool equalSize; };
struct OutFile { std::string name, type, text; };
struct Result {
  std::vector<OutFile> files;
  Layout L;
  std::vector<Piece> tabs;
  std::vector<Hole> bites;
  std::vector<Seg> vlines;
  std::vector<std::string> warnings;
  int layerCount = 2, boards = 0, holes = 0;
};
std::unique_ptr<Result> build(const std::vector<Item>& items, const Options& o);

}  // namespace panel
