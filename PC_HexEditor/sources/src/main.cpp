// Hex Editor: view and edit firmware files (BIN, Intel HEX, S-record, UF2, ELF)
#include "app.h"
#include "ui.h"
#include "formats.h"
#include "grid.h"
#include "sums.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/imgui_stdlib.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using S_ = std::string;
using hx::hexN; using hx::hex2;

static S_ esc(const S_& s) { S_ o; for (char c : s) { if (c == '<') o += "&lt;"; else if (c == '>') o += "&gt;"; else if (c == '&') o += "&amp;"; else o += c; } return o; }
static S_ thousands(uint64_t v) { S_ s = std::to_string(v); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ","); return s; }
static S_ thousandsS(int64_t v) { return v < 0 ? "-" + thousands((uint64_t)(-v)) : thousands((uint64_t)v); }
static S_ lower(S_ s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }

// "0x0800 0000", "8000000h", "#1024" (decimal) -> number
static bool parseAddr(S_ s, uint64_t& out) {
  S_ t; for (char c : s) if (c != ' ' && c != '\t' && c != '_') t += c;
  if (t.empty()) return false;
  if (t[0] == '#') {
    if (t.size() < 2) return false;
    for (size_t i = 1; i < t.size(); i++) if (!isdigit((unsigned char)t[i])) return false;
    out = strtoull(t.c_str() + 1, nullptr, 10); return true;
  }
  if (t.size() > 2 && t[0] == '0' && (t[1] == 'x' || t[1] == 'X')) t = t.substr(2);
  if (!t.empty() && (t.back() == 'h' || t.back() == 'H')) t.pop_back();
  if (t.empty() || t.size() > 16) return false;
  for (char c : t) if (!isxdigit((unsigned char)c)) return false;
  out = strtoull(t.c_str(), nullptr, 16); return true;
}
// hex bytes, "??" = any byte (-1); false if it is not hex
static bool parseBytes(S_ s, std::vector<int>& out) {
  S_ t;
  for (size_t i = 0; i < s.size(); i++) {
    if ((s[i] == '0') && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) { i++; continue; }
    char c = s[i];
    if (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == ',' || c == ';' || c == ':' || c == '-') continue;
    t += c;
  }
  out.clear();
  if (t.empty() || t.size() % 2) return false;
  for (size_t i = 0; i < t.size(); i += 2) {
    if (t[i] == '?' && t[i + 1] == '?') out.push_back(-1);
    else if (isxdigit((unsigned char)t[i]) && isxdigit((unsigned char)t[i + 1])) out.push_back((int)strtol(t.substr(i, 2).c_str(), nullptr, 16));
    else return false;
  }
  return true;
}
// a number as the browser shows it (shortest form that reads back the same)
static S_ jsNum(double v) {
  if (std::isnan(v)) return "NaN";
  if (std::isinf(v)) return v < 0 ? "-Infinity" : "Infinity";
  if (v == 0) return "0";
  char b[40]; int p = 1;
  for (; p <= 17; p++) { snprintf(b, sizeof b, "%.*e", p - 1, v); if (strtod(b, nullptr) == v) break; }
  S_ s = b; bool neg = s[0] == '-'; if (neg) s = s.substr(1);
  size_t e = s.find('e'); int ex = atoi(s.c_str() + e + 1);
  S_ dig; for (size_t i = 0; i < e; i++) if (isdigit((unsigned char)s[i])) dig += s[i];
  while (dig.size() > 1 && dig.back() == '0') dig.pop_back();
  int k = (int)dig.size(); S_ o;
  if (ex >= 21 || ex <= -7) {
    o = dig.substr(0, 1); if (k > 1) o += "." + dig.substr(1);
    o += S_("e") + (ex >= 0 ? "+" : "-") + std::to_string(std::abs(ex));
  } else if (ex >= k - 1) o = dig + S_(ex - (k - 1), '0');
  else if (ex >= 0) o = dig.substr(0, ex + 1) + "." + dig.substr(ex + 1);
  else o = "0." + S_(-ex - 1, '0') + dig;
  return (neg ? "-" : "") + o;
}
static double precision(double v, int p) { char b[40]; snprintf(b, sizeof b, "%.*e", p - 1, v); return strtod(b, nullptr); }

struct HexEditor : app::Tool {
  struct St {
    S_ name, dir; std::shared_ptr<hx::Bytes> file; hx::Bytes origFile; bool loaded = false;
    hx::Image img; bool fileView = false; bool le = true; std::vector<bool> include; std::vector<hx::Region> fileRegions; uint64_t appended = 0;
  } st;
  struct Settings { int width = 16; S_ fmt = "hex"; int rl = 16; S_ fill = "FF"; S_ fam; S_ how = "auto"; S_ base = "0"; } S;
  hx::Grid grid;
  S_ info, statusMsg; bool infoErr = false;
  S_ gotoTxt, findTxt, fillTxt = "FF", appAt, symFilter;
  int findMode = 0; bool gotoBad = false, findBad = false, fillBad = false, appBad = false, onlySel = false;
  bool focusGoto = false, focusFind = false;
  // checksums (worker thread)
  struct SumRes { S_ what; std::vector<std::pair<S_, S_>> rows; S_ sha; bool shaDone = false; };
  SumRes sums; S_ sumKey; double sumsDue = -1; std::atomic<int> sumGen{ 0 };
  // test options
  std::vector<std::pair<S_, S_>> args; bool argsDone = false;

  // ================================================================ settings
  void init() override {
    namespace st_ = app::store;
    S.width = (int)st_::getNum("width", 16); if (S.width != 8 && S.width != 16 && S.width != 32) S.width = 16;
    S.fmt = st_::get("fmt", "hex"); S.rl = (int)st_::getNum("rl", 16); S.fill = st_::get("fill", "FF"); S.fam = st_::get("fam", "");
    S.how = st_::get("how", "auto"); S.base = st_::get("base", "0");
    grid.W = S.width;
    grid.onCursor = [this] { cursorUi(); };
    grid.onChange = [this] { fileUi(); };
  }
  void save() {
    namespace st_ = app::store;
    st_::setNum("width", S.width); st_::set("fmt", S.fmt); st_::setNum("rl", S.rl); st_::set("fill", S.fill); st_::set("fam", S.fam);
    st_::set("how", S.how); st_::set("base", S.base);
  }
  S_ addr(uint64_t a) { return "0x" + hexN(a, grid.addrDigits); }
  void setInfo(const S_& html, bool err = false) { info = html; infoErr = err; }

  // ================================================================ opening
  void openPath(const S_& path) {
    S_ nm = app::baseName(path);
    auto file = std::make_shared<hx::Bytes>();
    if (!app::readFile(path, *file)) { setInfo("Cannot read " + esc(nm) + ".", true); return; }
    uint64_t base = 0; if (!parseAddr(S.base, base)) base = 0;
    hx::Image img;
    try { img = hx::read(file, S.how, base); }
    catch (const hx::FormatError& e) { setInfo("Cannot read " + esc(nm) + ": " + esc(e.what()) + ". Choose <i>Read as Binary</i> to see the bytes.", true); return; }
    catch (const std::exception& e) { setInfo("Cannot read " + esc(nm) + ": " + esc(e.what()) + ".", true); return; }
    st.name = nm; st.dir = path.substr(0, path.size() - nm.size());
    st.img = std::move(img); st.fileView = false; grid.showMarks = true; st.fileRegions.clear(); st.appended = 0; st.loaded = true;
    if (st.img.info.elf) {
      st.file = file; st.origFile = *file;
      for (auto& r : st.img.regions) r.orig.assign(st.origFile.begin() + r.off, st.origFile.begin() + r.off + r.len);
    } else { st.file.reset(); st.origFile.clear(); }
    st.include.assign(st.img.regions.size(), true);
    grid.marks.clear();
    for (auto& s : st.img.symbols) if (!grid.marks.count(s.lma)) grid.marks[s.lma] = s.name;
    sumKey.clear();
    grid.setRegions(&st.img.regions, false);
    if (S.fmt.empty() || (S.fmt == "elf" && !st.img.info.elf)) S.fmt = "hex";
    if (st.img.info.format == "UF2" && st.img.info.hasFamily) S.fam = std::to_string(st.img.info.family);
    fileUi(); saveUi();
    grid.wantFocus = true;
    statusMsg.clear();
    app::setTitleSuffix(nm);
    if (st.img.regions.empty()) setInfo("<b>" + esc(nm) + "</b>: no loadable bytes found.", true);
  }
  void openDialog() {
    app::openFile({ { "Firmware files", "hex;ihx;ihex;bin;srec;s19;s28;s37;mot;uf2;elf;axf;out" }, { "All files", "*" } },
                  [this](std::vector<S_> p) { if (!p.empty() && !p[0].empty()) openPath(p[0]); }, false, "open");
  }
  void drop(const S_& path) override { openPath(path); }

  void fileUi() {
    if (!st.loaded) return;
    auto& img = st.img;
    uint64_t total = 0; for (auto& r : img.regions) total += r.len;
    size_t mod = grid.modified();
    std::vector<S_> parts = { "<b>" + esc(st.name) + "</b>",
      esc(img.info.format) + (img.info.machine.empty() ? "" : ", " + esc(img.info.machine)) + (img.info.familyName.empty() ? "" : ", " + esc(img.info.familyName)),
      thousands(total) + " bytes in " + std::to_string(img.regions.size()) + " region" + (img.regions.size() == 1 ? "" : "s") };
    if (!grid.empty()) parts.push_back(addr(grid.first()) + " \xE2\x80\x93 " + addr(grid.last()));
    if (img.hasStart) parts.push_back("entry " + addr(img.start));
    if (st.fileView) parts.push_back("showing the ELF file");
    if (mod) parts.push_back("<bad><b>" + thousands(mod) + " byte" + (mod == 1 ? "" : "s") + " changed</b></bad>");
    if (st.appended) parts.push_back("<bad><b>" + thousands(st.appended) + " bytes appended</b></bad>");
    S_ s; for (size_t i = 0; i < parts.size(); i++) s += (i ? " \xC2\xB7 " : "") + parts[i];
    setInfo(s);
    sumsSoon();
  }

  // appending: the bytes of a binary file as a new region, after the end or at an address
  void appendPath(const S_& path) {
    if (!st.loaded || st.fileView) return;
    S_ nm = app::baseName(path);
    hx::Bytes data;
    if (!app::readFile(path, data)) { setInfo("Cannot read " + esc(nm) + ".", true); return; }
    auto& R = st.img.regions;
    uint64_t at = R.empty() ? 0 : grid.last() + 1;
    S_ v = appAt; v.erase(0, v.find_first_not_of(" \t"));
    if (!v.empty() && !parseAddr(v, at)) { appBad = true; setInfo("The address to append at is not a hex number.", true); return; }
    if (data.empty()) { setInfo("<b>" + esc(nm) + "</b> is empty.", true); return; }
    for (size_t i = 0; i < R.size(); i++)
      if (at < R[i].addr + R[i].len && at + data.size() > R[i].addr) {
        setInfo(esc(nm) + " (" + thousands(data.size()) + " bytes) at " + addr(at) + " would overlap " + esc(R[i].name.empty() ? "Region " + std::to_string(i + 1) : R[i].name) + ". Enter a free address.", true);
        return;
      }
    size_t i = 0; while (i < R.size() && R[i].addr < at) i++;
    hx::Region r; r.addr = at; r.len = data.size(); r.buf = std::make_shared<hx::Bytes>(std::move(data)); r.name = "Appended: " + nm;
    R.insert(R.begin() + i, r);
    st.include.insert(st.include.begin() + i, true);
    st.appended += r.len;
    grid.setRegions(&R, true);
    fileUi(); saveUi();
    grid.go(at); grid.reveal(at, true); grid.wantFocus = true;
    statusMsg = "Appended " + nm + ": " + thousands(r.len) + " bytes at " + addr(at) + ".";
  }
  void appendDialog() {
    if (!st.loaded || st.fileView) return;
    app::openFile({ { "Binary files", "bin" }, { "All files", "*" } }, [this](std::vector<S_> p) { if (!p.empty() && !p[0].empty()) appendPath(p[0]); }, false, "append");
  }

  // ELF: image or file
  void setView(bool file) {
    if (!st.loaded || !st.img.info.elf || file == st.fileView) return;
    auto u = grid.undoS, r = grid.redoS;
    st.fileView = file;
    grid.showMarks = !file;   // the symbols mark load addresses, not file offsets
    if (file) {
      if (st.fileRegions.empty()) {
        hx::Region f; f.addr = 0; f.buf = st.file; f.len = st.file->size(); f.name = "ELF file"; f.orig = st.origFile;
        st.fileRegions.push_back(f);
      }
      grid.setRegions(&st.fileRegions, false);
    } else grid.setRegions(&st.img.regions, false);
    grid.undoS = u; grid.redoS = r;
    fileUi(); saveUi(); cursorUi();
  }

  // ================================================================ status, inspector, checksums
  S_ regionName(uint64_t a) { auto* r = grid.regionAt(a); return r ? r->name : ""; }
  S_ symbolAt(uint64_t a) {
    if (st.fileView || st.img.symbols.empty()) return "";
    const hx::Symbol* best = nullptr;
    for (auto& s : st.img.symbols) if (s.lma <= a && (!best || s.lma > best->lma)) best = &s;
    if (!best || (best->size && a >= best->lma + best->size) || a - best->lma > 0x10000) return "";
    char b[32]; snprintf(b, sizeof b, "+0x%llx", (unsigned long long)(a - best->lma));
    return best->name + (a > best->lma ? b : "");
  }
  void cursorUi() { statusMsg.clear(); sumsSoon(); app::wake(); }

  std::vector<std::pair<S_, S_>> inspector() {
    std::vector<std::pair<S_, S_>> rows;
    if (!grid.hasCur || grid.empty()) return rows;
    uint64_t a = grid.cur; uint8_t buf[8] = { 0 }; int n = 0;
    for (; n < 8; n++) { uint8_t v; if (!grid.get(a + n, v)) break; buf[n] = v; }
    if (!n) return rows;
    bool le = st.le;
    auto u = [&](int k) { uint64_t v = 0; for (int i = 0; i < k; i++) v |= (uint64_t)buf[i] << (8 * (le ? i : k - 1 - i)); return v; };
    S_ bin; for (int i = 7; i >= 0; i--) bin += (buf[0] >> i & 1) ? '1' : '0';
    rows.push_back({ "Byte", "0x" + hex2(buf[0]) + " \xC2\xB7 " + std::to_string(buf[0]) + " \xC2\xB7 " + bin });
    rows.push_back({ "int8", std::to_string((int8_t)buf[0]) });
    if (n >= 2) { uint16_t v = (uint16_t)u(2); rows.push_back({ "uint16", std::to_string(v) + " \xC2\xB7 0x" + hexN(v, 4) }); rows.push_back({ "int16", std::to_string((int16_t)v) }); }
    if (n >= 4) {
      uint32_t v = (uint32_t)u(4); float f; memcpy(&f, &v, 4);
      rows.push_back({ "uint32", std::to_string(v) + " \xC2\xB7 0x" + hexN(v, 8) }); rows.push_back({ "int32", std::to_string((int32_t)v) });
      rows.push_back({ "float", jsNum(precision(f, 8)) });
    }
    if (n >= 8) { uint64_t v = u(8); double d; memcpy(&d, &v, 8); rows.push_back({ "uint64", std::to_string(v) }); rows.push_back({ "double", jsNum(precision(d, 15)) }); }
    S_ txt;
    for (int k = 0; k < 24; k++) { uint8_t c; if (!grid.get(a + k, c) || c == 0) break; if (c >= 32 && c < 127) txt += (char)c; else txt += "\xC2\xB7"; }
    rows.push_back({ "Text", txt.empty() ? "\xE2\x80\x93" : "\xE2\x80\x9C" + txt + "\xE2\x80\x9D" });
    if (n >= 4 && !st.img.symbols.empty() && !st.fileView) {
      uint64_t p = (uint32_t)u(4) & ~1u;
      for (auto& s : st.img.symbols) if (s.lma == p || s.value == p) { rows.push_back({ "Points to", s.name }); break; }
    }
    return rows;
  }

  std::vector<hx::Region*> exportRegions() {
    std::vector<hx::Region*> out;
    if (!st.loaded) return out;
    if (st.fileView) { for (auto& r : st.fileRegions) out.push_back(&r); return out; }
    for (size_t i = 0; i < st.img.regions.size(); i++) if (st.include[i]) out.push_back(&st.img.regions[i]);
    return out;
  }
  void sumsSoon() { sumsDue = app::now() + 0.12; app::wakeAfter(0.13); }
  void computeSums() {
    sumsDue = -1;
    if (grid.empty()) { sums = SumRes(); return; }
    std::vector<hx::Piece> P; S_ what;
    uint64_t lo = grid.selLo(), hi = grid.selHi();
    // nothing to do when the same bytes were summed last time
    S_ key = std::to_string(grid.version) + (st.fileView ? "f" : "i");
    if (grid.hasCur && grid.count(lo, hi) > 1) key += ":" + std::to_string(lo) + "-" + std::to_string(hi);
    else { key += ":all"; for (bool b : st.include) key += b ? '1' : '0'; key += std::to_string(st.img.regions.size()); }
    if (key == sumKey) return;
    sumKey = key;
    if (grid.hasCur && grid.count(lo, hi) > 1) { P = grid.pieces(lo, hi); what = "Selection, " + thousands(grid.count(lo, hi)) + " bytes"; }
    else {
      uint64_t n = 0;
      for (auto* r : exportRegions()) { P.push_back({ r->addr, r->data(), r->len }); n += r->len; }
      what = (st.fileView ? "The whole file" : "All ticked regions") + S_(", ") + thousands(n) + " bytes";
    }
    // the bytes are copied, so the worker does not see later edits
    auto data = std::make_shared<hx::Bytes>();
    size_t tot = 0; for (auto& p : P) tot += p.n;
    data->reserve(tot);
    for (auto& p : P) data->insert(data->end(), p.p, p.p + p.n);
    int my = ++sumGen;
    sums.what = what; sums.shaDone = false;
    std::thread([this, data, what, my] {
      hx::Sums s;
      for (size_t o = 0; o < data->size(); o += 1 << 20) { if (sumGen != my) return; s.update(data->data() + o, std::min<size_t>(1 << 20, data->size() - o)); }
      SumRes r; r.what = what;
      r.rows = { { "CRC-32", hexN(s.crc(), 8) }, { "CRC-16/CCITT-FALSE", hexN(s.ccitt, 4) }, { "CRC-16/MODBUS", hexN(s.modbus, 4) }, { "CRC-8", hex2(s.c8) },
                 { "Sum (8 bit)", hex2(s.add & 255) }, { "Two's complement", hex2((256 - (s.add & 255)) & 255) }, { "Sum (32 bit)", hexN(s.add, 8) }, { "XOR", hex2(s.x) } };
      if (sumGen != my) return;
      app::runOnMain([this, r, my] { if (sumGen == my) { sums = r; sums.shaDone = false; app::wake(); } });
      hx::Sha256 sh;
      for (size_t o = 0; o < data->size(); o += 1 << 20) { if (sumGen != my) return; sh.update(data->data() + o, std::min<size_t>(1 << 20, data->size() - o)); }
      r.sha = sh.hex(); r.shaDone = true;
      app::runOnMain([this, r, my] { if (sumGen == my) { sums = r; app::wake(); } });
    }).detach();
  }

  // ================================================================ go to, find, fill
  void doGoto() {
    S_ v = gotoTxt; v.erase(0, v.find_first_not_of(" \t")); while (!v.empty() && (v.back() == ' ' || v.back() == '\t')) v.pop_back();
    const hx::Symbol* s = nullptr;
    for (auto& x : st.img.symbols) if (x.name == v) { s = &x; break; }
    if (!s) for (auto& x : st.img.symbols) if (lower(x.name) == lower(v)) { s = &x; break; }
    uint64_t a = 0; bool ok;
    if (s && !st.fileView) { a = s->lma; ok = true; } else ok = parseAddr(v, a);
    if (!ok || grid.empty()) { gotoBad = true; return; }
    gotoBad = false;
    S_ note = grid.regionAt(a) ? "" : addr(a) + " holds no byte; went to the nearest one.";
    if (s && s->size > 1 && !st.fileView) grid.select(a + s->size - 1, a); else grid.go(a);
    grid.reveal(grid.cur, true); grid.wantFocus = true;
    if (!note.empty()) statusMsg = note;
  }
  bool pattern(std::vector<int>& p) {
    if (findMode == 1) { p.clear(); for (unsigned char c : findTxt) p.push_back(c); return !p.empty(); }
    return parseBytes(findTxt, p);
  }
  void find(int dir) {
    std::vector<int> p;
    bool ok = pattern(p); findBad = !ok;
    if (!ok || grid.empty()) return;
    auto& R = *grid.regions;
    uint64_t from = !grid.hasCur ? grid.first() : dir > 0 ? grid.cur + 1 : grid.cur - 1;
    auto match = [&](const uint8_t* d, size_t len, int64_t i) {
      for (size_t k = 0; k < p.size(); k++) { if ((size_t)i + k >= len) return false; if (p[k] >= 0 && d[i + k] != p[k]) return false; }
      return true;
    };
    bool found = false; uint64_t at = 0;
    std::vector<int> order; for (int i = 0; i < (int)R.size(); i++) order.push_back(i);
    if (dir < 0) std::reverse(order.begin(), order.end());
    // two passes: from the cursor to the end, then around
    for (int pass = 0; pass < 2 && !found; pass++)
      for (size_t oi = 0; oi < order.size() && !found; oi++) {
        auto& r = R[order[oi]]; const uint8_t* d = r.data(); int64_t last = (int64_t)r.len - (int64_t)p.size();
        int64_t rel = (int64_t)(from - r.addr);   // may be negative (wraps as signed)
        if (dir > 0) {
          int64_t s = pass == 0 ? std::max<int64_t>(0, rel) : 0, e = pass == 0 ? last : std::min<int64_t>(last, rel - 1);
          for (int64_t i = s; i <= e; i++) if (match(d, r.len, i)) { found = true; at = r.addr + i; break; }
        } else {
          int64_t s2 = pass == 0 ? std::min<int64_t>(last, rel) : last, e2 = pass == 0 ? 0 : std::max<int64_t>(0, rel + 1);
          for (int64_t j = s2; j >= e2; j--) if (match(d, r.len, j)) { found = true; at = r.addr + j; break; }
        }
      }
    if (!found) { statusMsg = "Not found."; return; }
    grid.select(at + p.size() - 1, at); grid.wantFocus = true;
  }
  void fill() {
    std::vector<int> b; bool ok = parseBytes(fillTxt, b) && std::find(b.begin(), b.end(), -1) == b.end();
    fillBad = !ok;
    if (!ok || !grid.hasCur || grid.empty()) return;
    uint64_t lo = grid.selLo(), hi = grid.selHi(), a = grid.cur, an = grid.anchor;
    for (auto& p : grid.pieces(lo, hi)) {
      std::vector<uint8_t> out(p.n);
      for (size_t i = 0; i < p.n; i++) out[i] = (uint8_t)b[(p.addr + i - lo) % b.size()];
      grid.write(p.addr, out, "fill");
    }
    grid.cur = a; grid.anchor = an; cursorUi(); grid.wantFocus = true;
  }
  void copy() {
    if (!grid.hasCur || grid.empty()) return;
    std::vector<uint8_t> out;
    for (auto& p : grid.pieces(grid.selLo(), grid.selHi())) out.insert(out.end(), p.p, p.p + p.n);
    S_ t;
    if (grid.textPane) for (uint8_t v : out) t += v >= 32 && v < 127 ? (char)v : '.';
    else for (size_t i = 0; i < out.size(); i++) { if (i) t += ' '; t += hex2(out[i]); }
    ImGui::SetClipboardText(t.c_str());
    statusMsg = "Copied " + thousands(out.size()) + " bytes" + (grid.textPane ? " as text." : " as hex.");
  }
  void paste() {
    if (!grid.hasCur || grid.empty() || grid.readOnly) return;
    const char* c = ImGui::GetClipboardText(); S_ t = c ? c : "";
    std::vector<uint8_t> b; std::vector<int> pb;
    if (grid.textPane) b.assign(t.begin(), t.end());
    else if (parseBytes(t, pb) && std::find(pb.begin(), pb.end(), -1) == pb.end()) for (int v : pb) b.push_back((uint8_t)v);
    if (b.empty()) { statusMsg = "The clipboard holds no hex bytes."; return; }
    uint64_t a = grid.selLo(); size_t n = grid.write(a, b, "paste");
    grid.select(a, a + b.size() - 1);
    statusMsg = "Pasted " + thousands(b.size()) + " bytes (" + std::to_string(n) + " changed).";
  }

  // ================================================================ saving
  bool elfAllowed() const { return st.loaded && st.img.info.elf && !st.appended; }   // appended regions are not part of the ELF file
  void saveUi() { if (S.fmt == "elf" && !elfAllowed()) S.fmt = "hex"; }
  bool canSave() { return st.loaded && !st.img.regions.empty() && (S.fmt == "elf" || !exportRegions().empty()); }
  void doSave(const S_& forcePath = "") {
    if (!canSave()) return;
    S_ stem = st.name; size_t dot = stem.rfind('.'); if (dot != S_::npos && dot > 0) stem = stem.substr(0, dot);
    if (S.fmt == "elf") {
      auto file = st.file; size_t mod = grid.modified(); S_ nm = st.name;
      auto go = [this, file, mod, nm](const S_& p) {
        if (p.empty()) return;
        if (!app::writeFile(p, file->data(), file->size())) { setInfo("Cannot write " + esc(app::baseName(p)) + ".", true); return; }
        setInfo("Saved " + esc(app::baseName(p)) + " with " + std::to_string(mod) + " changed bytes.");
      };
      if (!forcePath.empty()) go(forcePath); else app::saveFile({ { "ELF files", "elf;axf;out" }, { "All files", "*" } }, nm, go, "save");
      return;
    }
    std::vector<hx::Piece> P;
    if (onlySel && grid.hasCur) P = grid.pieces(grid.selLo(), grid.selHi());
    else for (auto* r : exportRegions()) P.push_back({ r->addr, r->data(), r->len });
    if (P.empty()) return;
    bool hasStart = !st.fileView && st.img.hasStart; uint64_t start = st.img.start;
    auto out = std::make_shared<hx::Bytes>(); S_ name, msg; std::vector<app::Filter> flt;
    if (S.fmt == "bin") {
      char* e = nullptr; long fill = strtol(S.fill.c_str(), &e, 16); S_ f = S.fill; f.erase(0, f.find_first_not_of(" \t"));
      if (f.empty() || !isxdigit((unsigned char)f[0]) || fill < 0 || fill > 255) fill = 0xFF;
      uint64_t lo = P[0].addr, hi = 0;
      for (auto& r : P) { lo = std::min(lo, r.addr); hi = std::max(hi, r.addr + r.n); }
      if (hi - lo > 256000000ull) { char b[32]; snprintf(b, sizeof b, "%.0f", (hi - lo) / 1e6); setInfo(S_("The binary would be ") + b + " MB because of the gaps between the regions; untick the regions far away.", true); return; }
      out->assign((size_t)(hi - lo), (uint8_t)fill);
      for (auto& r : P) memcpy(out->data() + (r.addr - lo), r.p, r.n);
      name = stem + ".bin"; flt = { { "Binary files", "bin" } };
      msg = ": " + thousands(out->size()) + " bytes from " + addr(lo) + ".";
    } else if (S.fmt == "hex") {
      hx::WriteOpt o; o.recordLength = S.rl; o.hasStart = hasStart; o.start = start;
      S_ t = hx::writeHex(P, o); out->assign(t.begin(), t.end()); name = stem + ".hex"; flt = { { "Intel HEX files", "hex;ihx" } }; msg = ".";
    } else if (S.fmt == "srec") {
      hx::WriteOpt o; o.recordLength = S.rl; o.hasStart = hasStart; o.start = start; o.header = stem;
      S_ t = hx::writeSrec(P, o); out->assign(t.begin(), t.end()); name = stem + ".srec"; flt = { { "S-record files", "srec;s19;s28;s37;mot" } }; msg = ".";
    } else {
      hx::WriteOpt o; if (!S.fam.empty()) { o.hasFamily = true; o.family = (uint32_t)strtoul(S.fam.c_str(), nullptr, 10); }
      *out = hx::writeUf2(P, o); name = stem + ".uf2"; flt = { { "UF2 files", "uf2" } };
      msg = ": " + std::to_string(out->size() / 512) + " blocks.";
    }
    flt.push_back({ "All files", "*" });
    auto go = [this, out, msg](const S_& p) {
      if (p.empty()) return;
      if (!app::writeFile(p, out->data(), out->size())) { setInfo("Cannot write " + esc(app::baseName(p)) + ".", true); return; }
      setInfo("Saved " + esc(app::baseName(p)) + msg);
    };
    if (!forcePath.empty()) go(forcePath); else app::saveFile(flt, name, go, "save");
  }

  // ================================================================ UI
  void sidebar() {
    ui::beginSidebar(320);
    ui::section("File", true);
    if (ui::button("Open file\xE2\x80\xA6", true, -1)) openDialog();
    ui::beginFields();
    ui::nextField();
    int how = S.how == "bin" ? 1 : 0;
    if (ui::combo("Read as", how, { "Detect format", "Binary" })) { S.how = how ? "bin" : "auto"; save(); }
    ui::nextField();
    uint64_t tmp;
    if (ui::field("Binary at address", S.base, nullptr, 0, !parseAddr(S.base, tmp))) save();
    ui::endFields();
    ui::note("Or drop a file on the window. The address applies to binary files.");
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ui::beginFields();
    ui::nextField();
    ImGui::BeginDisabled(!st.loaded || st.fileView);
    ui::label("Append binary");
    if (ui::button("Append BIN\xE2\x80\xA6", false, -1)) appendDialog();
    ImGui::EndDisabled();
    ui::nextField();
    if (ui::field("Append at address", appAt, nullptr, 0, appBad || (!appAt.empty() && appAt.find_first_not_of(" \t") != S_::npos && !parseAddr(appAt, tmp)), "after the end")) appBad = false;
    ui::endFields();

    ui::section("Save");
    std::vector<S_> fmts = { "Intel HEX", "Binary", "S-record", "UF2" }, keys = { "hex", "bin", "srec", "uf2" };
    if (elfAllowed()) { fmts.push_back("ELF (changed)"); keys.push_back("elf"); }
    int fi = (int)(std::find(keys.begin(), keys.end(), S.fmt) - keys.begin()); if (fi >= (int)keys.size()) fi = 0;
    ui::beginFields();
    ui::nextField();
    if (ui::combo("Save as", fi, fmts)) { S.fmt = keys[fi]; save(); }
    ui::nextField();
    if (S.fmt == "bin") {
      bool bad = S.fill.empty() || S.fill.size() > 2 || S.fill.find_first_not_of("0123456789abcdefABCDEF") != S_::npos;
      if (ui::field("Fill gaps with", S.fill, nullptr, 0, bad)) save();
    } else if (S.fmt == "hex" || S.fmt == "srec") {
      int ri = S.rl == 32 ? 1 : 0;
      if (ui::combo("Bytes per line", ri, { "16", "32" })) { S.rl = ri ? 32 : 16; save(); }
    } else if (S.fmt == "uf2") {
      std::vector<S_> names = { "No family" }; std::vector<S_> ids = { "" };
      for (auto& f : hx::uf2Families()) { names.push_back(S_(f.name) + " (0x" + hexN(f.id, 8) + ")"); ids.push_back(std::to_string(f.id)); }
      int k = (int)(std::find(ids.begin(), ids.end(), S.fam) - ids.begin()); if (k >= (int)ids.size()) k = 0;
      ui::endFields();
      if (ui::combo("UF2 family", k, names)) { S.fam = ids[k]; save(); }
      ui::beginFields();
    }
    ui::endFields();
    if (S.fmt != "elf") ui::check("Only the selection", onlySel);
    ImGui::BeginDisabled(!canSave());
    if (ui::button("Save\xE2\x80\xA6", true, -1)) doSave();
    ImGui::EndDisabled();

    ui::section("Regions");
    if (!st.loaded) ui::note("No file yet.");
    else {
      ui::note("Ticked regions are saved; click a name to go there.");
      auto& regs = st.fileView ? st.fileRegions : st.img.regions;
      ImGui::PushFont(nullptr, app::fontSize * 0.93f);
      for (size_t i = 0; i < regs.size(); i++) {
        ImGui::PushID((int)i);
        bool on = st.fileView || st.include[i];
        ImGui::BeginDisabled(st.fileView);
        if (ImGui::Checkbox("##inc", &on) && !st.fileView) { st.include[i] = on; sumsSoon(); }
        ImGui::EndDisabled();
        ImGui::SameLine();
        S_ right = hexN(regs[i].addr, grid.addrDigits) + " \xC2\xB7 " + thousands(regs[i].len);
        ImGui::PushFont(app::fontMono, app::fontSize * 0.8f);
        float rw = ImGui::CalcTextSize(right.c_str()).x;
        ImGui::PopFont();
        float avail = ImGui::GetContentRegionAvail().x;
        S_ nm = regs[i].name.empty() ? "Region " + std::to_string(i + 1) : regs[i].name;
        ImVec2 p = ImGui::GetCursorScreenPos();
        float nameW = std::max(ui::s(40), avail - rw - ui::s(10));
        ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().accent));
        ImGui::PushClipRect(p, ImVec2(p.x + nameW, p.y + ImGui::GetFrameHeight()), true);
        ImGui::AlignTextToFramePadding();
        if (ImGui::Selectable(nm.c_str(), false, 0, ImVec2(nameW, 0))) { grid.go(regs[i].addr); grid.reveal(regs[i].addr, true); grid.wantFocus = true; }
        ImGui::PopClipRect();
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered() && ImGui::CalcTextSize(nm.c_str()).x > nameW) ImGui::SetTooltip("%s", nm.c_str());
        {
          ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
          float fs = app::fontSize * 0.8f * ui::s(1);
          ImGui::GetWindowDrawList()->AddText(app::fontMono, fs, ImVec2(p.x + avail - rw, a.y + (b.y - a.y - fs) * 0.5f + ui::s(1)), app::theme().inkSoft, right.c_str());
        }
        ImGui::PopID();
      }
      ImGui::PopFont();
    }

    if (st.loaded && !st.img.sections.empty()) {
      ui::section("Sections");
      ImGui::PushFont(nullptr, app::fontSize * 0.87f);
      if (ImGui::BeginTable("##secs", 5, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_SizingFixedFit)) {
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Address"); ImGui::TableSetupColumn("Load"); ImGui::TableSetupColumn("Size"); ImGui::TableSetupColumn("");
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < st.img.sections.size(); i++) {
          auto& s = st.img.sections[i];
          S_ fl = S_(s.flags & 2 ? "A" : "") + (s.flags & 1 ? "W" : "") + (s.flags & 4 ? "X" : "") + (s.type == 8 ? " bss" : "");
          bool canGo; uint64_t to;
          if (st.fileView) { canGo = s.type != 8 && s.size; to = s.offset; } else { canGo = (s.flags & 2) && s.type != 8 && s.size; to = s.lma; }
          ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
          ImGui::PushID((int)i);
          if (canGo) {
            if (ImGui::Selectable(s.name.c_str(), false, ImGuiSelectableFlags_SpanAllColumns)) { grid.go(to); grid.reveal(to, true); grid.wantFocus = true; }
          } else ImGui::TextUnformatted(s.name.c_str());
          ImGui::PopID();
          ImGui::PushFont(app::fontMono, app::fontSize * 0.8f);
          ImGui::TableNextColumn(); ImGui::TextUnformatted(hexN(s.addr, 8).c_str());
          ImGui::TableNextColumn(); ImGui::TextUnformatted(s.lma != s.addr ? hexN(s.lma, 8).c_str() : "");
          ImGui::PopFont();
          ImGui::TableNextColumn(); ImGui::TextUnformatted(thousands(s.size).c_str());
          ImGui::TableNextColumn(); ImGui::TextDisabled("%s", fl.c_str());
        }
        ImGui::EndTable();
      }
      ImGui::PopFont();
    }
    ui::endSidebar();
  }

  void toolbar() {
    ui::beginToolbar();
    float h = ImGui::GetFrameHeight();
    // go to (address or symbol), with suggestions
    if (focusGoto) { ImGui::SetKeyboardFocusHere(); focusGoto = false; }
    ImGui::SetNextItemWidth(ui::s(170));
    if (gotoBad) ImGui::PushStyleColor(ImGuiCol_Border, app::col4(app::theme().bad));
    bool enter = ImGui::InputTextWithHint("##goto", "Address or symbol", &gotoTxt, ImGuiInputTextFlags_EnterReturnsTrue);
    if (gotoBad) ImGui::PopStyleColor();
    if (ImGui::IsItemEdited()) gotoBad = false;
    bool gotoActive = ImGui::IsItemActive(); ImVec2 gA = ImGui::GetItemRectMin(), gB = ImGui::GetItemRectMax();
    ImGui::SameLine(0, ui::s(4));
    if (ui::button("Go", false, 0) || enter) doGoto();
    // suggestion list of symbols
    static bool sugHover = false;
    if ((gotoActive || sugHover) && !gotoTxt.empty() && !st.img.symbols.empty() && !st.fileView) {
      S_ q = lower(gotoTxt); std::vector<const hx::Symbol*> m;
      for (auto& s : st.img.symbols) { if (lower(s.name).find(q) != S_::npos) { m.push_back(&s); if (m.size() >= 12) break; } }
      if (!m.empty() && !(m.size() == 1 && m[0]->name == gotoTxt)) {
        ImGui::SetNextWindowPos(ImVec2(gA.x, gB.y + ui::s(2)));
        ImGui::SetNextWindowSizeConstraints(ImVec2(gB.x - gA.x, 0), ImVec2(ui::s(420), ui::s(400)));
        ImGui::Begin("##gotosug", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize |
                                           ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
        ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
        for (auto* s : m) if (ImGui::Selectable(s->name.c_str())) { gotoTxt = s->name; doGoto(); }
        sugHover = ImGui::IsWindowHovered();
        ImGui::End();
      } else sugHover = false;
    } else sugHover = false;

    ImGui::SameLine(0, ui::s(18));
    if (focusFind) { ImGui::SetKeyboardFocusHere(); focusFind = false; }
    ImGui::SetNextItemWidth(ui::s(200));
    if (findBad) ImGui::PushStyleColor(ImGuiCol_Border, app::col4(app::theme().bad));
    bool fEnter = ImGui::InputTextWithHint("##find", findMode ? "Find text" : "Find: DE AD ?? EF", &findTxt, ImGuiInputTextFlags_EnterReturnsTrue);
    if (findBad) ImGui::PopStyleColor();
    if (ImGui::IsItemEdited()) findBad = false;
    ImGui::SameLine(0, ui::s(4));
    int fm = findMode;
    if (ui::segmented("##fmode", fm, { "Hex", "Text" })) { findMode = fm; findBad = false; }
    ImGui::SameLine(0, ui::s(4));
    if (ImGui::Button("\xE2\x97\x80##prev", ImVec2(h, h))) find(-1);
    ui::tooltip("Find previous (Shift+F3)");
    ImGui::SameLine(0, ui::s(2));
    if (ImGui::Button("\xE2\x96\xB6##next", ImVec2(h, h)) || fEnter) find(1);
    ui::tooltip("Find next (Enter, F3)");

    ImGui::SameLine(0, ui::s(18));
    ImGui::BeginDisabled(grid.undoS.empty());
    if (ui::button("Undo", false, 0)) { grid.undo(); grid.wantFocus = true; }
    ImGui::EndDisabled(); ui::tooltip("Undo (Ctrl+Z)");
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(grid.redoS.empty());
    if (ui::button("Redo", false, 0)) { grid.redo(); grid.wantFocus = true; }
    ImGui::EndDisabled(); ui::tooltip("Redo (Ctrl+Y)");

    ImGui::SameLine(0, ui::s(18));
    ImGui::SetNextItemWidth(ui::s(64));
    if (fillBad) ImGui::PushStyleColor(ImGuiCol_Border, app::col4(app::theme().bad));
    bool flEnter = ImGui::InputText("##fill", &fillTxt, ImGuiInputTextFlags_EnterReturnsTrue);
    if (fillBad) ImGui::PopStyleColor();
    if (ImGui::IsItemEdited()) fillBad = false;
    ui::tooltip("Hex bytes, repeated over the selection");
    ImGui::SameLine(0, ui::s(4));
    ImGui::BeginDisabled(!grid.hasCur || grid.empty());
    if (ui::button("Fill selection", false, 0) || (flEnter && grid.hasCur)) fill();
    ImGui::EndDisabled();

    // right end: ELF view and bytes per row
    float wsel = ui::s(120), wseg = st.loaded && st.img.info.elf ? ui::s(130) : 0;
    ImGui::SameLine();
    float room = ImGui::GetContentRegionAvail().x;
    if (room > wsel + wseg + ui::s(16)) {
      ImGui::SetCursorPosX(ImGui::GetCursorPosX() + room - wsel - wseg - (wseg ? ui::s(8) : 0));
      if (wseg) {
        int v = st.fileView ? 1 : 0;
        if (ui::segmented("##view", v, { "Image", "File" }, wseg)) setView(v == 1);
        ui::tooltip("Image: the bytes at their load addresses, as programmed. File: the ELF file as it is.");
        ImGui::SameLine(0, ui::s(8));
      }
      ImGui::SetNextItemWidth(wsel);
      const char* wl[] = { "8 per row", "16 per row", "32 per row" }; int wi = S.width == 8 ? 0 : S.width == 32 ? 2 : 1;
      if (ImGui::BeginCombo("##width", wl[wi])) {
        for (int i = 0; i < 3; i++) if (ImGui::Selectable(wl[i], i == wi)) { S.width = i == 0 ? 8 : i == 2 ? 32 : 16; save(); grid.setWidth(S.width); }
        ImGui::EndCombo();
      }
    } else ImGui::NewLine();
    ui::endToolbar();
  }

  void sidePanel() {
    const auto& th = app::theme();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, app::col4(th.surface));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(ui::s(14), ui::s(10)));
    ImGui::BeginChild("##side", ImVec2(0, 0), ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_Borders);
    ImGui::PopStyleVar();
    auto kv = [&](const char* id, const std::vector<std::pair<S_, S_>>& rows, bool mono) {
      if (rows.empty()) return;
      if (ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("k", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("v", ImGuiTableColumnFlags_WidthStretch);
        for (auto& r : rows) {
          ImGui::TableNextRow(); ImGui::TableSetColumnIndex(0);
          ImGui::TextColored(app::col4(th.inkSoft), "%s", r.first.c_str());
          ImGui::TableNextColumn();
          if (mono) ImGui::PushFont(app::fontMono, app::fontSize * 0.87f);
          ImGui::PushTextWrapPos(0);
          ImGui::TextUnformatted(r.second.c_str());
          ImGui::PopTextWrapPos();
          if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(0)) { ImGui::SetClipboardText(r.second.c_str()); statusMsg = "Copied " + r.first + "."; }
          if (mono) ImGui::PopFont();
        }
        ImGui::EndTable();
      }
    };
    // data inspector
    {
      ImVec2 p = ImGui::GetCursorPos();
      ui::section("Data inspector", true);
      ImVec2 q = ImGui::GetCursorPos();
      float sw = ui::s(84);
      ImGui::SetCursorPos(ImVec2(p.x + ImGui::GetContentRegionAvail().x - sw, p.y - ui::s(3)));
      int le = st.le ? 0 : 1;
      ImGui::PushFont(nullptr, app::fontSize * 0.85f);
      if (ui::segmented("##le", le, { "LE", "BE" }, sw)) st.le = le == 0;
      ImGui::PopFont();
      ui::tooltip("Byte order");
      ImGui::SetCursorPos(q);
    }
    kv("##ins", inspector(), true);
    if (!grid.hasCur) ui::note("Click a byte to see its value.");
    ui::section("Checksums");
    if (!grid.empty()) {
      ui::note(esc(sums.what));
      auto rows = sums.rows; rows.push_back({ "SHA-256", sums.shaDone ? sums.sha : "\xE2\x80\xA6" });
      kv("##sums", rows, true);
    } else ui::note("They cover the selection, or all ticked regions when only one byte is selected.");
    if (st.loaded && !st.img.symbols.empty()) {
      ui::section("Symbols");
      ImGui::SetNextItemWidth(-1);
      ImGui::InputTextWithHint("##symf", "Filter", &symFilter);
      S_ f = lower(symFilter);
      std::vector<const hx::Symbol*> list;
      for (auto& s : st.img.symbols) if (f.empty() || lower(s.name).find(f) != S_::npos) list.push_back(&s);
      ImGui::BeginChild("##syms", ImVec2(0, 0));
      ImGuiListClipper clip; clip.Begin((int)list.size());
      ImGui::PushFont(nullptr, app::fontSize * 0.9f);
      while (clip.Step())
        for (int i = clip.DisplayStart; i < clip.DisplayEnd; i++) {
          auto* s = list[i]; ImGui::PushID(i);
          bool inImg = !st.fileView && grid.regionAt(s->lma);
          float avail = ImGui::GetContentRegionAvail().x;
          S_ right = s->type + "  " + hexN(s->value, 8);
          ImGui::PushFont(app::fontMono, app::fontSize * 0.78f);
          float rw = ImGui::CalcTextSize(right.c_str()).x;
          ImGui::PopFont();
          ImVec2 p = ImGui::GetCursorScreenPos();
          float nw = std::max(ui::s(40), avail - rw - ui::s(8));
          ImGui::PushClipRect(p, ImVec2(p.x + nw, p.y + ImGui::GetTextLineHeightWithSpacing()), true);
          if (inImg) {
            ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.accent));
            if (ImGui::Selectable(s->name.c_str(), false, 0, ImVec2(nw, 0))) {
              if (s->size > 1) grid.select(s->lma + s->size - 1, s->lma); else grid.go(s->lma);
              grid.reveal(s->lma, true); grid.wantFocus = true;
            }
            ImGui::PopStyleColor();
          } else ImGui::TextUnformatted(s->name.c_str());
          ImGui::PopClipRect();
          if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s\n%s, %llu bytes, %s", s->name.c_str(), s->type.c_str(), (unsigned long long)s->size, s->section.c_str());
          ImGui::SameLine(0, 0);
          ImGui::SetCursorScreenPos(ImVec2(p.x + avail - rw, p.y + ui::s(2)));
          ImGui::PushFont(app::fontMono, app::fontSize * 0.78f);
          ImGui::TextColored(app::col4(th.inkSoft), "%s", right.c_str());
          ImGui::PopFont();
          ImGui::PopID();
        }
      ImGui::PopFont();
      ImGui::EndChild();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
  }

  void keysGlobal() {
    ImGuiIO& io = ImGui::GetIO();
    bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_O, false)) openDialog();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) doSave();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_G, false)) focusGoto = true;
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_F, false)) focusFind = true;
    if (ImGui::IsKeyPressed(ImGuiKey_F3, false)) find(io.KeyShift ? -1 : 1);
    if (grid.focused && ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) copy();
    if (grid.focused && ctrl && ImGui::IsKeyPressed(ImGuiKey_V, false)) paste();
  }

  void frame() override {
    if (!argsDone) applyArgs();
    if (saveAt >= 0 && app::frameNo() >= saveAt) { saveAt = -1; doSave(savePath); }
    if (sumsDue > 0 && app::now() >= sumsDue) computeSums();
    keysGlobal();
    sidebar();
    ImGui::SameLine(0, 0);
    ui::beginView();
    toolbar();
    // info line
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ui::s(14));
    if (!info.empty()) {
      if (infoErr) ImGui::PushStyleColor(ImGuiCol_Text, app::col4(app::theme().bad));
      ui::rich(info, ImGui::GetContentRegionAvail().x - ui::s(28));
      if (infoErr) ImGui::PopStyleColor();
    } else ui::rich("<soft>No file yet.</soft>");
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    float sideW = ui::s(340);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ui::s(10));
    ImVec2 av = ImGui::GetContentRegionAvail();
    float gw = av.x - sideW - ui::s(20);
    ImGui::BeginGroup();
    if (!st.loaded) {
      ImGui::BeginChild("##emptywrap", ImVec2(gw, av.y - ui::s(10)), ImGuiChildFlags_Borders);
      bool click = false;
      ImGui::Dummy(ImVec2(0, (av.y - ui::s(200)) * 0.35f));
      ui::emptyState("No file yet", "Open a BIN, HEX, S-record, UF2 or ELF file, or drop it here.", "Open file\xE2\x80\xA6", &click);
      if (click) openDialog();
      ImGui::EndChild();
    } else grid.draw("##grid", ImVec2(gw, av.y - ui::s(10)));
    ImGui::EndGroup();
    ImGui::SameLine(0, ui::s(10));
    ImGui::BeginGroup();
    ImGui::BeginChild("##sidewrap", ImVec2(sideW, av.y - ui::s(10)));
    sidePanel();
    ImGui::EndChild();
    ImGui::EndGroup();
    ui::endView();
  }

  void status() override {
    if (!statusMsg.empty()) { ImGui::TextUnformatted(statusMsg.c_str()); return; }
    if (!grid.hasCur || grid.empty()) { ImGui::TextDisabled("Open a firmware file to look into it."); return; }
    uint64_t lo = grid.selLo(), hi = grid.selHi(), n = grid.count(lo, hi);
    S_ sy = symbolAt(grid.cur);
    S_ s = addr(grid.cur) + (st.fileView ? "" : "  " + regionName(grid.cur)) + (sy.empty() ? "" : "  <" + sy + ">") +
           (n > 1 ? "   selected " + addr(lo) + " \xE2\x80\x93 " + addr(hi) + ", " + thousands(n) + " bytes" : "") + (grid.nib ? "   (second digit)" : "");
    ImGui::PushFont(app::fontMono, app::fontSize * 0.9f);
    ImGui::TextUnformatted(s.c_str());
    ImGui::PopFont();
  }

  void menuFile() override {
    if (ImGui::MenuItem("Open\xE2\x80\xA6", "Ctrl+O")) openDialog();
    if (ImGui::MenuItem("Append binary file\xE2\x80\xA6", nullptr, false, st.loaded && !st.fileView)) appendDialog();
    if (ImGui::MenuItem("Save\xE2\x80\xA6", "Ctrl+S", false, canSave())) doSave();
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Edit")) {
      if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !grid.undoS.empty())) grid.undo();
      if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !grid.redoS.empty())) grid.redo();
      ImGui::Separator();
      bool has = st.loaded && !grid.empty();
      if (ImGui::MenuItem(grid.textPane ? "Copy as text" : "Copy as hex", "Ctrl+C", false, has)) copy();
      if (ImGui::MenuItem("Paste", "Ctrl+V", false, has)) paste();
      if (ImGui::MenuItem("Select all", "Ctrl+A", false, has)) grid.select(grid.first(), grid.last());
      if (ImGui::MenuItem("Fill selection", nullptr, false, has)) fill();
      ImGui::Separator();
      if (ImGui::MenuItem("Go to\xE2\x80\xA6", "Ctrl+G", false, has)) focusGoto = true;
      if (ImGui::MenuItem("Find\xE2\x80\xA6", "Ctrl+F", false, has)) focusFind = true;
      if (ImGui::MenuItem("Find next", "F3", false, has)) find(1);
      if (ImGui::MenuItem("Find previous", "Shift+F3", false, has)) find(-1);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Bytes")) {
      for (int w : { 8, 16, 32 }) if (ImGui::MenuItem((std::to_string(w) + " per row").c_str(), nullptr, S.width == w)) { S.width = w; save(); grid.setWidth(w); }
      ImGui::Separator();
      bool elf = st.loaded && st.img.info.elf;
      if (ImGui::MenuItem("ELF image (load addresses)", nullptr, elf && !st.fileView, elf)) setView(false);
      if (ImGui::MenuItem("ELF file as it is", nullptr, elf && st.fileView, elf)) setView(true);
      ImGui::Separator();
      if (ImGui::MenuItem("Little endian", nullptr, st.le)) st.le = true;
      if (ImGui::MenuItem("Big endian", nullptr, !st.le)) st.le = false;
      ImGui::EndMenu();
    }
  }

  bool canClose() override {
    if (!st.loaded || (!grid.modified() && !st.appended)) return true;
    app::confirm("Unsaved changes", "The changes to " + st.name + " are not saved. Close anyway?", "Close without saving", [] { app::quit(); });
    return false;
  }

  void help() override {
    ui::rich("<b>Formats:</b> Intel HEX and S-records with all address records, UF2 (also with family), ELF (32 and 64 bit, Arm, RISC-V, AVR, \xE2\x80\xA6) and anything else as binary. "
             "The format is detected from the content; <b>Read as Binary</b> shows a HEX file as text bytes.");
    ImGui::Spacing();
    ui::rich("<b>ELF:</b> the image shows the loadable segments at their load addresses, as <code>objcopy</code> writes them for the programmer; <b>File</b> shows the ELF file itself. "
             "Both edit the same bytes, and <b>ELF (changed)</b> saves the file with the changes. Click a symbol to go to it.");
    ImGui::Spacing();
    ui::rich("<b>Saving:</b> only the ticked regions are saved. Binary fills the gaps between regions; a binary starts at the lowest address saved.");
    ImGui::Spacing();
    ui::rich("<b>Appending:</b> <b>Append BIN\xE2\x80\xA6</b> adds the bytes of a binary file as a new region, right after the last byte or at the address you enter, "
             "for example a bootloader, data or a second program. Save the result as HEX, BIN, S-record or UF2.");
    ImGui::Spacing();
    ui::rich("<b>Editing:</b> click a byte, then type hex digits (or text in the right column; Tab switches). Shift with arrows or mouse selects; Ctrl+Z and Ctrl+Y undo and redo; "
             "Ctrl+A selects everything; Ctrl+C copies the selection as hex (as text in the text column), Ctrl+V pastes. Changed bytes are marked.");
    ImGui::Spacing();
    ui::rich("<b>Search:</b> hex bytes with <code>?\?</code> for any byte, or text; Enter or F3 finds the next one, Shift+F3 the previous one. Go to (Ctrl+G) takes an address in hex "
             "(<code>0x0800 0000</code>, <code>8000000</code>, <code>#1024</code> for decimal) or a symbol name.");
    ImGui::Spacing();
    ui::rich("<b>Checksums</b> cover the selection, or all ticked regions when only one byte is selected; gaps are left out. Double-click a value to copy it.");
  }

  // ================================================================ test options
  bool arg(const S_& a0, const S_& v) override {
    S_ a = a0.compare(0, 2, "--") == 0 ? a0.substr(2) : a0;
    static const char* known[] = { "open", "how", "base", "width", "view", "goto", "select", "find", "findtext", "pane", "fmt", "save", "type", "append", "app-at", "be", "only-sel", "symfilter", "fill" };
    for (auto* k : known) if (a == k) { args.push_back({ a, v }); return true; }
    return false;
  }
  void applyArgs() {
    argsDone = true;
    for (auto& [a, v] : args) {
      if (a == "how") S.how = v;
      else if (a == "base") S.base = v;
      else if (a == "width") { S.width = atoi(v.c_str()); grid.setWidth(S.width); }
      else if (a == "fmt") S.fmt = v;
      else if (a == "open") openPath(v);
      else if (a == "view") setView(v == "file");
      else if (a == "append") appendPath(v);
      else if (a == "app-at") appAt = v;
      else if (a == "goto") { gotoTxt = v; doGoto(); }
      else if (a == "select") { uint64_t x = 0, y = 0; size_t c = v.find(','); parseAddr(v.substr(0, c), x); parseAddr(v.substr(c + 1), y); grid.select(x, y); }
      else if (a == "find") { findMode = 0; findTxt = v; find(1); }
      else if (a == "findtext") { findMode = 1; findTxt = v; find(1); }
      else if (a == "pane") grid.textPane = v == "text";
      else if (a == "be") st.le = false;
      else if (a == "only-sel") onlySel = true;
      else if (a == "symfilter") symFilter = v;
      else if (a == "fill") { fillTxt = v; fill(); }
      else if (a == "type") { grid.wantFocus = true; for (char c : v) ImGui::GetIO().AddInputCharacter(c); }
      else if (a == "save") { savePath = v; saveAt = app::frameNo() + 6; }
    }
    computeSums();
  }
  S_ savePath; int saveAt = -1;
};

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "hex-editor"; cfg.exe = "hexeditor"; cfg.title = "Hex Editor"; cfg.bin = "HexEditor"; cfg.version = PT_VERSION;
  cfg.about = "View and edit firmware files: BIN, Intel HEX, S-record, UF2 and ELF with sections and symbols; search, data inspector, checksums, and conversion between the formats.";
  cfg.w = 1520; cfg.h = 920; cfg.minW = 1100; cfg.minH = 600;
  static HexEditor tool;
  return app::run(cfg, tool, argc, argv);
}
