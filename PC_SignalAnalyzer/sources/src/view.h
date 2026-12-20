// Signal Analyzer: the waveform view (port of view.js), drawn with ImDrawList
#pragma once
#include "sa.h"
#include <algorithm>
#include "imgui.h"
#include <utility>

namespace sa {

struct Row { char kind; Channel* ch = nullptr; int dec = -1, ri = 0; const std::vector<Ann>* list = nullptr; S name; unsigned color = 0; int hue = 0; float h = 30; };

struct View {
  Capture* cap = nullptr;
  std::vector<Row> rows;
  double start = 0, spp = 1;
  double cur[2] = { -1, -1 };
  double hover = -1; int hoverRow = -1;
  bool light = false;
  float lw = 128, W = 600;   // label width and total width (logical px)
  float k = 1;               // scale for drawing
  void setCapture(Capture* c, bool keepView);
  float plotW() const { return std::max(10.0f, W - lw); }
  double maxSpp() const { return std::max(cap->n / (double)plotW(), 1.0 / 64); }
  void fit();
  void clampView();
  void zoomAt(double f, float x = -1);
  void pan(float px);
  void showRange(double a, double b, double margin = 0.1);
  void center(double s);
  double sampleAt(float x) const { return start + (x - lw) * spp; }
  float xOf(double s) const { return (float)(lw + (s - start) / spp); }
  double timeOf(double s) const { double t0 = cap && cap->trigger >= 0 ? (double)cap->trigger : 0; return (s - t0) / (cap ? cap->rate : 1); }
  float rowsH() const { float h = 0; for (auto& r : rows) h += r.h; return std::max(h, 120.0f); }
  // drawing at the screen position o (x of the view's left edge); y0/y1 the visible part of the rows (for clipping)
  void drawRows(ImDrawList* dl, ImVec2 o, float y0, float y1, const char* emptyText);
  void drawRuler(ImDrawList* dl, ImVec2 o, float h);
  void drawOver(ImDrawList* dl, ImVec2 o, float h);
  // queries
  struct Pulse { int level; long long width = -1, period = -1, high = -1; };
  bool measure(Channel* ch, double s, Pulse& p) const;
  int rowAt(float y, float* rowY = nullptr) const;
  const Ann* annAt(const Row& r, double s) const;
  double snap(const Row* r, double s) const;
  std::pair<float, float> analogRange(const Channel* ch) const;
 private:
  struct Over { Capture* cap = nullptr; int w = 0; std::vector<float> act; } overCache;
};

unsigned hsl(double h, double s, double l);
ImU32 col32(unsigned rgb, float a = 1);

}  // namespace sa
