// Hex Editor: the hex view. Only the visible rows are drawn, so files of many megabytes scroll smoothly.
// Each region (segment) starts with a heading row; bytes can be selected with mouse and keyboard and
// overwritten in the hex or the text column, with undo.
#pragma once
#include "formats.h"
#include "imgui.h"
#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace hx {

struct Change { std::shared_ptr<Bytes> buf; size_t idx; uint8_t old, now; uint64_t addr; };
struct Step { std::vector<Change> ch; std::string label; };

struct Grid {
  std::vector<Region>* regions = nullptr;
  int W = 16;
  struct Block { int i; int64_t row; uint64_t first; int64_t n; };
  std::vector<Block> blocks;
  int64_t rows = 0;
  bool hasCur = false; uint64_t cur = 0, anchor = 0;
  bool textPane = false; int nib = 0;
  std::vector<Step> undoS, redoS;
  std::map<uint64_t, std::string> marks;      // address -> symbol name
  int addrDigits = 8;
  bool readOnly = false, showMarks = true;
  std::function<void()> onCursor, onChange;

  // view state
  bool focused = false, wantFocus = false;
  float rh = 21, viewH = 400; double scale = 1; float scrollY = 0;
  bool scrollPending = false; int64_t scrollRow = 0; bool dragging = false;

  bool empty() const { return !regions || regions->empty(); }
  void setRegions(std::vector<Region>* r, bool keepPos);
  void setWidth(int w);
  void layout();
  Region* regionAt(uint64_t a);
  int regionIndex(uint64_t a);
  bool get(uint64_t a, uint8_t& v);
  uint64_t first() const { return regions->front().addr; }
  uint64_t last() const { return regions->back().addr + regions->back().len - 1; }
  uint64_t snap(uint64_t a, int dir);
  int64_t rowOf(uint64_t a);
  uint64_t selLo() const { return std::min(cur, anchor); }
  uint64_t selHi() const { return std::max(cur, anchor); }
  uint64_t count(uint64_t a, uint64_t b);
  std::vector<Piece> pieces(uint64_t a, uint64_t b);

  size_t write(uint64_t a, const std::vector<uint8_t>& bytes, const std::string& label);
  void undo();
  void redo();
  size_t modified();
  uint64_t version = 0;            // counts the edits (for the checksums)
  void changed() { version++; if (onChange) onChange(); cursorChanged(); }
  void cursorChanged() { if (onCursor) onCursor(); }

  void go(uint64_t a, bool keepAnchor = false, int dir = 0);    // goto in the browser version
  void select(uint64_t a, uint64_t b);
  int visRows() const;
  int64_t topRow() const;
  void reveal(uint64_t a, bool center = false);

  void draw(const char* id, ImVec2 size);
 private:
  void keys();
};

}  // namespace hx
