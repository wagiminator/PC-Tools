#include "grid.h"
#include "app.h"
#include "ui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace hx {

static const double MAXPX = 8e6;

// ---------------------------------------------------------------- model
void Grid::setRegions(std::vector<Region>* r, bool keepPos) {
  regions = r;
  uint64_t top = 0;
  for (Region& x : *r) { if (x.orig.size() != x.len) x.orig.assign(x.data(), x.data() + x.len); top = std::max(top, x.addr + x.len); }
  addrDigits = top > 0xFFFFFFFFull ? 16 : 8;
  layout();
  if (!keepPos) {
    undoS.clear(); redoS.clear();
    hasCur = !r->empty(); cur = anchor = hasCur ? (*r)[0].addr : 0; nib = 0;
    scrollPending = true; scrollRow = 0;
  }
  cursorChanged();
}
void Grid::setWidth(int w) {
  W = w; layout();
  if (hasCur) reveal(cur, true);
}
void Grid::layout() {
  blocks.clear(); int64_t row = 0;
  if (regions)
    for (int i = 0; i < (int)regions->size(); i++) {
      const Region& r = (*regions)[i];
      uint64_t first = r.addr / W * W, last = (r.addr + std::max<uint64_t>(1, r.len) - 1) / W * W;
      Block b{ i, row, first, (int64_t)((last - first) / W + 1) };
      row += 1 + b.n;
      blocks.push_back(b);
    }
  rows = row;
  scale = std::max(1.0, rows * (double)rh / MAXPX);
}
int Grid::regionIndex(uint64_t a) {
  if (!regions) return -1;
  int lo = 0, hi = (int)regions->size() - 1;
  while (lo <= hi) {
    int m = (lo + hi) >> 1; const Region& r = (*regions)[m];
    if (a < r.addr) hi = m - 1; else if (a >= r.addr + r.len) lo = m + 1; else return m;
  }
  return -1;
}
Region* Grid::regionAt(uint64_t a) { int i = regionIndex(a); return i < 0 ? nullptr : &(*regions)[i]; }
bool Grid::get(uint64_t a, uint8_t& v) { Region* r = regionAt(a); if (!r) return false; v = r->data()[a - r->addr]; return true; }
uint64_t Grid::snap(uint64_t a, int dir) {
  if (regionAt(a)) return a;
  auto& R = *regions;
  if (dir >= 0) { for (auto& r : R) if (r.addr > a) return r.addr; return last(); }
  for (int j = (int)R.size() - 1; j >= 0; j--) if (R[j].addr + R[j].len - 1 < a) return R[j].addr + R[j].len - 1;
  return first();
}
int64_t Grid::rowOf(uint64_t a) {
  int i = regionIndex(a); if (i < 0) return 0;
  const Block& b = blocks[i];
  return b.row + 1 + (int64_t)((a / W * W - b.first) / W);
}
uint64_t Grid::count(uint64_t a, uint64_t b) {
  uint64_t n = 0;
  for (auto& r : *regions) { uint64_t x = std::max(a, r.addr), y = std::min(b, r.addr + r.len - 1); if (r.len && y >= x) n += y - x + 1; }
  return n;
}
std::vector<Piece> Grid::pieces(uint64_t a, uint64_t b) {
  std::vector<Piece> out;
  for (auto& r : *regions) { uint64_t x = std::max(a, r.addr), y = std::min(b, r.addr + r.len - 1); if (r.len && y >= x) out.push_back({ x, r.data() + (x - r.addr), (size_t)(y - x + 1) }); }
  return out;
}

// ---------------------------------------------------------------- editing
size_t Grid::write(uint64_t a, const std::vector<uint8_t>& bytes, const std::string& label) {
  std::vector<Change> ch;
  for (size_t i = 0; i < bytes.size(); i++) {
    Region* r = regionAt(a + i); if (!r) continue;
    size_t k = r->off + (size_t)(a + i - r->addr);
    uint8_t old = (*r->buf)[k];
    if (old != bytes[i]) { (*r->buf)[k] = bytes[i]; ch.push_back({ r->buf, k, old, bytes[i], a + i }); }
  }
  if (!ch.empty()) { undoS.push_back({ ch, label }); redoS.clear(); changed(); }
  return ch.size();
}
void Grid::undo() {
  if (undoS.empty()) return;
  Step u = undoS.back(); undoS.pop_back();
  for (int i = (int)u.ch.size() - 1; i >= 0; i--) (*u.ch[i].buf)[u.ch[i].idx] = u.ch[i].old;
  uint64_t a = u.ch[0].addr;
  redoS.push_back(u); go(a); changed();
}
void Grid::redo() {
  if (redoS.empty()) return;
  Step u = redoS.back(); redoS.pop_back();
  for (auto& c : u.ch) (*c.buf)[c.idx] = c.now;
  uint64_t a = u.ch[0].addr;
  undoS.push_back(u); go(a); changed();
}
size_t Grid::modified() {
  size_t n = 0;
  if (regions) for (auto& r : *regions) { const uint8_t* d = r.data(); for (size_t i = 0; i < r.len && i < r.orig.size(); i++) if (d[i] != r.orig[i]) n++; }
  return n;
}

// ---------------------------------------------------------------- moving
void Grid::go(uint64_t a, bool keepAnchor, int dir) {
  if (empty()) return;
  a = snap(std::max(first(), std::min(last(), a)), dir);
  cur = a; hasCur = true; if (!keepAnchor) anchor = a;
  nib = 0;
  reveal(a);
  cursorChanged();
}
void Grid::select(uint64_t a, uint64_t b) { anchor = snap(a, 1); cur = snap(b, -1); hasCur = true; nib = 0; reveal(anchor, true); cursorChanged(); }
int Grid::visRows() const { return std::max(1, (int)std::floor(viewH / rh) - 1); }
int64_t Grid::topRow() const { return scrollPending ? scrollRow : (int64_t)std::floor(scrollY * scale / rh); }
void Grid::reveal(uint64_t a, bool center) {
  int64_t r = rowOf(a), top = topRow(), vis = visRows();
  if (center) top = std::max<int64_t>(0, r - vis / 3);
  else if (r < top + 1) top = std::max<int64_t>(0, r - 1);
  else if (r >= top + vis) top = r - vis + 1;
  else return;
  scrollPending = true; scrollRow = top;
  app::wake();
}

// ---------------------------------------------------------------- input
void Grid::keys() {
  ImGuiIO& io = ImGui::GetIO();
  bool ctrl = io.KeyCtrl || io.KeySuper, ext = io.KeyShift;
  auto pressed = [](ImGuiKey k) { return ImGui::IsKeyPressed(k, true); };
  if (!hasCur) return;
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Z, true)) { if (ext) redo(); else undo(); return; }
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_Y, true)) { redo(); return; }
  if (ctrl && ImGui::IsKeyPressed(ImGuiKey_A, false)) { select(first(), last()); return; }
  if (ctrl) { io.InputQueueCharacters.resize(0); return; }
  uint64_t a = cur; int64_t mv = 0; bool has = false; int dir = 1;
  auto to = [&](int64_t d, int dr) { mv = d; has = true; dir = dr; };
  if (pressed(ImGuiKey_LeftArrow)) to(-1, -1);
  else if (pressed(ImGuiKey_RightArrow)) to(1, 1);
  else if (pressed(ImGuiKey_UpArrow)) to(-W, -1);
  else if (pressed(ImGuiKey_DownArrow)) to(W, 1);
  else if (pressed(ImGuiKey_PageUp)) to(-(int64_t)W * visRows(), -1);
  else if (pressed(ImGuiKey_PageDown)) to((int64_t)W * visRows(), 1);
  else if (pressed(ImGuiKey_Home)) to(-(int64_t)(a % W), 1);
  else if (pressed(ImGuiKey_End)) to((int64_t)(W - 1 - a % W), -1);
  else if (pressed(ImGuiKey_Tab)) { textPane = !textPane; nib = 0; io.InputQueueCharacters.resize(0); return; }
  if (has) {
    uint64_t t = mv < 0 && (uint64_t)(-mv) > a ? 0 : a + mv;
    if (mv > 0 && t < a) t = ~0ull;
    go(t, ext, dir); io.InputQueueCharacters.resize(0); return;
  }
  if (readOnly) { io.InputQueueCharacters.resize(0); return; }
  for (ImWchar w : io.InputQueueCharacters) {
    a = cur;
    if (!textPane && w < 128 && isxdigit((int)w)) {
      int d = w <= '9' ? w - '0' : (w | 32) - 'a' + 10;
      uint8_t v = 0; get(a, v);
      uint8_t nv = nib ? (uint8_t)((v & 0xF0) | d) : (uint8_t)((d << 4) | (v & 0x0F));
      int wasNib = nib; size_t n0 = undoS.size();
      write(a, { nv }, "type");
      // both digits of a byte are one step for undo
      auto& U = undoS;
      if (wasNib && U.size() == n0 + 1 && n0 > 0 && U[n0 - 1].label == "nib" && U[n0 - 1].ch[0].buf == U[n0].ch[0].buf && U[n0 - 1].ch[0].idx == U[n0].ch[0].idx) {
        U[n0 - 1].ch[0].now = U[n0].ch[0].now; U[n0 - 1].label = "type"; U.pop_back();
      } else if (!wasNib && U.size() == n0 + 1) U[n0].label = "nib";
      if (wasNib) { nib = 0; go(a + 1, false, 1); } else { nib = 1; anchor = a; cur = a; cursorChanged(); }
    } else if (textPane && w >= 32 && w < 127) {
      write(a, { (uint8_t)w }, "type"); go(a + 1, false, 1);
    }
  }
  io.InputQueueCharacters.resize(0);
}

// ---------------------------------------------------------------- drawing
static std::string esc(const std::string& s) { std::string o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }
static std::string thousands(uint64_t v) { std::string s = std::to_string(v); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ","); return s; }

void Grid::draw(const char* id, ImVec2 size) {
  const auto& th = app::theme();
  ImGuiIO& io = ImGui::GetIO();
  ImGui::PushFont(app::fontMono, 0);
  float cw = ImGui::CalcTextSize("0").x, fs = ImGui::GetFontSize();
  float newRh = std::floor(ImGui::GetTextLineHeight() * 1.5f);
  if (newRh != rh) { rh = newRh; layout(); }
  // columns
  float padL = cw * 0.9f, adW = addrDigits * cw + cw * 1.6f, cellW = 2 * cw + fs * 0.6f, grp = fs * 0.6f;
  float hx0 = padL + adW, hexW = W * cellW + (W / 8 - (W % 8 == 0 ? 1 : 0)) * grp;
  float tx0 = hx0 + hexW + fs * 0.9f, txLine = tx0 - fs * 0.45f, tcw = cw + fs * 0.06f;
  float totalW = tx0 + W * tcw + padL;
  auto hexX = [&](int k) { return hx0 + k * cellW + (k / 8) * grp; };

  ImU32 gridBg = th.dark ? IM_COL32(26, 28, 33, 255) : IM_COL32(251, 251, 253, 255);
  ImGui::PushStyleColor(ImGuiCol_ChildBg, gridBg);
  ImGui::PushStyleColor(ImGuiCol_Border, focused ? th.accent : th.line);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
  ImGui::PushStyleVar(ImGuiStyleVar_ChildBorderSize, focused ? 2.0f : 1.0f);
  ImGui::BeginChild(id, size, ImGuiChildFlags_Borders, ImGuiWindowFlags_HorizontalScrollbar | ImGuiWindowFlags_NoNavInputs);
  ImGui::PopStyleVar(2);
  if (wantFocus) { ImGui::SetWindowFocus(); wantFocus = false; }
  focused = ImGui::IsWindowFocused();
  int64_t forcedTop = -1;
  if (scrollPending) { ImGui::SetScrollY((float)(scrollRow * rh / scale)); scrollPending = false; forcedTop = scrollRow; }
  ImVec2 win = ImGui::GetWindowPos();
  float sx = ImGui::GetScrollX();
  scrollY = ImGui::GetScrollY();
  viewH = ImGui::GetWindowHeight() - (ImGui::GetScrollMaxX() > 0 ? ImGui::GetStyle().ScrollbarSize : 0);
  ImGui::Dummy(ImVec2(totalW, (float)std::min<double>(rows * (double)rh, MAXPX) + rh * 2));
  ImDrawList* dl = ImGui::GetWindowDrawList();

  if (!empty()) {
    int64_t top = forcedTop >= 0 ? forcedTop : (int64_t)std::floor(scrollY * scale / rh);
    int n = (int)std::ceil(viewH / rh) + 2;
    float y0 = win.y, x0 = win.x - sx;
    uint64_t sLo = selLo(), sHi = selHi();
    ImU32 cZero = th.dark ? IM_COL32(110, 116, 128, 255) : IM_COL32(178, 184, 196, 255);
    ImU32 cFF = th.dark ? IM_COL32(128, 138, 158, 255) : IM_COL32(154, 164, 184, 255);
    ImU32 cMod = th.bad, cAddr = th.dark ? IM_COL32(120, 128, 142, 255) : IM_COL32(138, 146, 162, 255);
    ImU32 cSel = th.dark ? IM_COL32(40, 70, 104, 255) : IM_COL32(215, 232, 248, 255);
    ImU32 cCurOff = th.dark ? IM_COL32(64, 104, 148, 255) : IM_COL32(156, 195, 232, 255);
    ImU32 cMark = IM_COL32(224, 168, 0, 255);
    ImU32 hdBg = th.dark ? IM_COL32(34, 42, 54, 255) : IM_COL32(238, 243, 249, 255);
    ImU32 hdLine = th.dark ? IM_COL32(52, 62, 78, 255) : IM_COL32(216, 226, 238, 255);
    dl->AddLine(ImVec2(x0 + txLine, y0), ImVec2(x0 + txLine, y0 + viewH), th.dark ? IM_COL32(52, 56, 64, 255) : IM_COL32(227, 229, 236, 255));
    for (int64_t row = top; row < std::min<int64_t>(rows, top + n); row++) {
      float y = y0 + (row - top) * rh, ty = y + (rh - ImGui::GetTextLineHeight()) * 0.5f;
      // block of this row
      int lo = 0, hi = (int)blocks.size() - 1;
      while (lo < hi) { int m = (lo + hi + 1) >> 1; if (blocks[m].row <= row) lo = m; else hi = m - 1; }
      const Block& b = blocks[lo]; Region& r = (*regions)[b.i];
      if (row == b.row) {
        float w = std::max(totalW, ImGui::GetWindowWidth());
        dl->AddRectFilled(ImVec2(win.x, y), ImVec2(win.x + w, y + rh), hdBg);
        dl->AddLine(ImVec2(win.x, y), ImVec2(win.x + w, y), hdLine);
        uint64_t gap = b.i > 0 ? r.addr - ((*regions)[b.i - 1].addr + (*regions)[b.i - 1].len) : 0;
        std::string t = "<b>" + esc(r.name.empty() ? "Region " + std::to_string(b.i + 1) : r.name) + "</b>  " + hexN(r.addr, addrDigits) + " \xE2\x80\x93 " +
                        hexN(r.addr + r.len - 1, addrDigits) + " \xC2\xB7 " + thousands(r.len) + " bytes" + (gap > 0 && b.i > 0 ? " \xC2\xB7 gap of " + thousands(gap) + " bytes before" : "");
        ImGui::PopFont();
        ImGui::PushStyleColor(ImGuiCol_Text, th.accentDark);
        ImVec2 keep = ImGui::GetCursorScreenPos();
        ImGui::SetCursorScreenPos(ImVec2(x0 + padL, y + (rh - ImGui::GetTextLineHeight() * 0.9f) * 0.5f));
        dl->PushClipRect(ImVec2(win.x, y), ImVec2(win.x + ImGui::GetWindowWidth(), y + rh), true);
        ui::rich(t, 100000, app::fontSize * 0.9f);
        dl->PopClipRect();
        ImGui::SetCursorScreenPos(keep);
        ImGui::PopStyleColor();
        ImGui::PushFont(app::fontMono, 0);
        continue;
      }
      uint64_t base = b.first + (uint64_t)(row - b.row - 1) * W;
      char ab[24]; snprintf(ab, sizeof ab, "%0*llX", addrDigits, (unsigned long long)base);
      dl->AddText(ImVec2(x0 + padL, ty), cAddr, ab);
      for (int k = 0; k < W; k++) {
        uint64_t a = base + k;
        if (a < r.addr || a >= r.addr + r.len) continue;
        size_t off = (size_t)(a - r.addr);
        uint8_t v = r.data()[off];
        bool mod = off < r.orig.size() && v != r.orig[off], sel = hasCur && a >= sLo && a <= sHi, isCur = hasCur && a == cur;
        ImU32 col = mod ? cMod : v == 0 ? cZero : v == 255 ? cFF : th.ink;
        float hx = x0 + hexX(k), tx = x0 + tx0 + k * tcw;
        ImVec2 ha(hx, y + 1), hb(hx + 2 * cw + fs * 0.44f, y + rh - 1), ta(tx, y + 1), tb(tx + tcw, y + rh - 1);
        if (isCur) {
          dl->AddRectFilled(ha, hb, !textPane ? th.accent : cCurOff, 2.0f);
          dl->AddRectFilled(ta, tb, textPane ? th.accent : cCurOff, 1.0f);
        } else if (sel) { dl->AddRectFilled(ha, hb, cSel, 2.0f); dl->AddRectFilled(ta, tb, cSel); }
        if (isCur) col = th.dark ? IM_COL32(255, 255, 255, 255) : th.ink;
        char hb2[3] = { "0123456789ABCDEF"[v >> 4], "0123456789ABCDEF"[v & 15], 0 };
        ImU32 hcol = isCur && !textPane ? IM_COL32(255, 255, 255, 255) : col, tcol = isCur && textPane ? IM_COL32(255, 255, 255, 255) : col;
        float hxt = hx + fs * 0.22f;
        dl->AddText(ImVec2(hxt, ty), hcol, hb2);
        if (mod) dl->AddText(ImVec2(hxt + 0.6f, ty), hcol, hb2);     // bold
        char c[2] = { v >= 32 && v < 127 ? (char)v : '.', 0 };
        dl->AddText(ImVec2(tx + fs * 0.03f, ty), tcol, c);
        if (mod) dl->AddText(ImVec2(tx + fs * 0.03f + 0.6f, ty), tcol, c);
        if (showMarks && !marks.empty() && marks.count(a)) dl->AddRectFilled(ImVec2(ha.x, hb.y - 2), ImVec2(hb.x, hb.y), cMark);
      }
    }
    // mouse
    bool hover = ImGui::IsWindowHovered();
    auto hit = [&](ImVec2 p, uint64_t& a, bool& text) -> bool {
      int64_t row = top + (int64_t)std::floor((p.y - y0) / rh);
      if (row < 0 || row >= rows) return false;
      int lo = 0, hi = (int)blocks.size() - 1;
      while (lo < hi) { int m = (lo + hi + 1) >> 1; if (blocks[m].row <= row) lo = m; else hi = m - 1; }
      const Block& b = blocks[lo];
      if (row == b.row) return false;
      uint64_t base = b.first + (uint64_t)(row - b.row - 1) * W;
      float x = p.x - x0; int k = -1;
      if (x >= tx0 - fs * 0.3f) { k = (int)std::floor((x - tx0) / tcw); text = true; }
      else if (x >= hx0) { for (int j = W - 1; j >= 0; j--) if (x >= hexX(j) - grp * 0.5f * (j % 8 == 0 && j ? 1 : 0)) { k = j; break; } text = false; }
      if (k < 0 || k >= W) return false;
      a = base + k;
      const Region& r = (*regions)[b.i];
      return a >= r.addr && a < r.addr + r.len;
    };
    uint64_t ha; bool ht;
    if (hover && ImGui::IsMouseClicked(0) && hit(io.MousePos, ha, ht)) {
      textPane = ht; dragging = true; go(ha, io.KeyShift);
    }
    if (dragging) {
      if (!ImGui::IsMouseDown(0)) dragging = false;
      else if (hit(io.MousePos, ha, ht) && ha != cur) go(ha, true);
    }
  }
  if (focused) {
    ImGui::GetCurrentContext()->PlatformImeData.WantTextInput = true;
    keys();
  }
  ImGui::EndChild();
  ImGui::PopStyleColor(2);
  ImGui::PopFont();
}

}  // namespace hx
