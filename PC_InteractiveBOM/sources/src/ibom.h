// Interactive BOM: BOM and pick-and-place files, part sizes, pads, A4 soldering sheet (port of parts.js, board.js, export.js)
#pragma once
#include "gerber.h"
#include <string>
#include <vector>
#include <map>
#include <functional>

namespace ibom {
typedef std::string S;

struct Table { std::vector<S> head; std::vector<std::vector<S>> rows; std::vector<S> comments; bool ok = false; };
S decode(const std::vector<uint8_t>& d);
Table table(const S& text);
S kind(const Table& t);   // "bom", "cpl", "cpl-eagle" or ""
std::vector<S> designators(const S& s);
bool natLess(const S& a, const S& b);
int natCmp(const S& a, const S& b);

struct Line { S value, footprint; std::vector<S> refs; int qty = 0; S mpn, maker, lcsc; double r = 1.5; };
std::vector<Line> readBom(const Table& t);
struct Part { double x, y, rot; S side, value, footprint; };
std::map<S, Part> readCpl(const Table& t, const S& kind, int& count);
struct PlacedPart { S ref; double x, y; S side; double rot; };
S writeCpl(std::vector<PlacedPart> list);
void size(const S& footprint, double& len, double& wid);

struct Pad { double x0, y0, x1, y1, cx, cy, a; };
std::vector<Pad> findPads(const gerber::Board& board, const std::vector<const gerber::Layer*>& layers);
struct Snap { double x, y; std::vector<Pad> pads; bool ok = false; };
Snap snap(const std::vector<Pad>& pads, double x, double y);

// A4 soldering sheet as PDF
struct SheetData {
  S title, info, source, date;
  const gerber::Board* board;
  std::vector<const Line*> lines;
  std::function<bool(const S&, double&, double&, S&)> pos;   // ref -> x, y, side
};
std::vector<uint8_t> sheet(const SheetData& d);
}
