// Power Analyzer: line chart with one or two value axes, crosshair, comparison runs (port of chart.js).
// Draws with ImDrawList, on screen and into pictures.
#pragma once
#include "pa.h"
#include "imgui.h"

namespace pa {
struct ChartSet { const std::vector<Row>* rows; S name; bool main; };
struct ChartStyle { ImU32 bg, grid, frame, axis, ink, soft, cross; float scale = 1; bool dark = false; };
struct ChartHover { int row = -1; double xf = 1; S xu; };
extern const unsigned PALETTE[8];
ImU32 rgb(unsigned c, float a = 1);
unsigned seriesColor(unsigned c, bool dark);
// hoverX < 0: no crosshair. Returns the hovered row of the main set.
ChartHover drawChart(ImDrawList* dl, ImVec2 o, ImVec2 size, const ChartStyle& st, const Test& t, const std::vector<ChartSet>& sets, float hoverX);
}
