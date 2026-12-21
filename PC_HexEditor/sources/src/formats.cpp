#include "formats.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <utility>

namespace hx {

std::string hex2(unsigned v) { char b[4]; snprintf(b, sizeof b, "%02X", v & 255); return b; }
std::string hexN(uint64_t v, int n) { char b[24]; snprintf(b, sizeof b, "%0*llX", n, (unsigned long long)v); return b; }

static Region owned(uint64_t addr, Bytes d, const std::string& name = "") {
  Region r; r.addr = addr; r.len = d.size(); r.buf = std::make_shared<Bytes>(std::move(d)); r.name = name;
  return r;
}

std::vector<Region> merge(std::vector<std::pair<uint64_t, Bytes>> pieces) {
  std::vector<Region> out;
  if (pieces.empty()) return out;
  std::stable_sort(pieces.begin(), pieces.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  bool have = false; uint64_t cur = 0; Bytes buf;
  for (auto& p : pieces) {
    uint64_t end = p.first + p.second.size();
    if (have && p.first <= cur + buf.size()) {
      size_t need = (size_t)(end - cur);
      if (need > buf.size()) buf.resize(need);
      std::copy(p.second.begin(), p.second.end(), buf.begin() + (size_t)(p.first - cur));
    } else {
      if (have) out.push_back(owned(cur, std::move(buf)));
      cur = p.first; buf = p.second; have = true;
    }
  }
  out.push_back(owned(cur, std::move(buf)));
  return out;
}

static std::vector<std::string> lines(const std::string& text) {
  std::vector<std::string> out; size_t a = 0;
  for (;;) {
    size_t e = text.find('\n', a);
    std::string l = text.substr(a, e == std::string::npos ? std::string::npos : e - a);
    if (!l.empty() && l.back() == '\r') l.pop_back();
    out.push_back(l);
    if (e == std::string::npos) break;
    a = e + 1;
  }
  return out;
}
static std::string trim(const std::string& s) {
  auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f'; };
  size_t a = 0, b = s.size();
  while (a < b && ws(s[a])) a++;
  while (b > a && ws(s[b - 1])) b--;
  return s.substr(a, b - a);
}
static bool allHex(const std::string& s, size_t from) {
  if (s.size() <= from) return false;
  for (size_t i = from; i < s.size(); i++) if (!isxdigit((unsigned char)s[i])) return false;
  return true;
}
static int hv(char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }

// ================================================================ Intel HEX
Image readHex(const std::string& text) {
  std::vector<std::pair<uint64_t, Bytes>> pieces;
  uint64_t base = 0; int line = 0; bool seen = false, hasStart = false; uint64_t start = 0;
  for (const std::string& raw : lines(text)) {
    line++;
    std::string s = trim(raw);
    if (s.empty()) continue;
    if (s[0] != ':' || !allHex(s, 1) || s.size() % 2 == 0) throw FormatError("Line " + std::to_string(line) + " is not an Intel HEX record");
    std::vector<int> b;
    for (size_t i = 1; i < s.size(); i += 2) b.push_back(hv(s[i]) * 16 + hv(s[i + 1]));
    if ((int)b.size() != b[0] + 5) throw FormatError("Line " + std::to_string(line) + " has the wrong length");
    int sum = 0; for (int v : b) sum = (sum + v) & 255;
    if (sum != 0) throw FormatError("Checksum error in line " + std::to_string(line));
    int off = (b[1] << 8) | b[2], t = b[3];
    std::vector<int> d(b.begin() + 4, b.begin() + 4 + b[0]);
    auto at = [&](size_t i) { return i < d.size() ? d[i] : 0; };
    seen = true;
    if (t == 0) { Bytes x(d.begin(), d.end()); pieces.push_back({ base + off, std::move(x) }); }
    else if (t == 1) break;
    else if (t == 2) base = (uint64_t)((at(0) << 8) | at(1)) * 16;
    else if (t == 4) base = (uint64_t)((at(0) << 8) | at(1)) * 65536;
    else if (t == 3) { start = (uint32_t)(((at(0) << 8 | at(1)) * 16 + (at(2) << 8 | at(3)))); hasStart = true; }
    else if (t == 5) { start = ((uint32_t)at(0) << 24) | ((uint32_t)at(1) << 16) | ((uint32_t)at(2) << 8) | (uint32_t)at(3); hasStart = true; }
  }
  if (!seen) throw FormatError("No HEX records found");
  Image img; img.regions = merge(std::move(pieces)); img.hasStart = hasStart; img.start = start; img.info.format = "Intel HEX";
  return img;
}

std::string writeHex(const std::vector<Piece>& regions, const WriteOpt& o) {
  int rl = o.recordLength > 0 ? o.recordLength : 16;
  std::string out; int64_t hi = -1;
  auto rec = [&](int type, unsigned addr, const uint8_t* bytes, size_t n) {
    std::vector<unsigned> b = { (unsigned)n, (addr >> 8) & 255, addr & 255, (unsigned)type };
    for (size_t i = 0; i < n; i++) b.push_back(bytes[i]);
    unsigned sum = 0; std::string l = ":";
    for (unsigned v : b) { sum = (sum + v) & 255; l += hex2(v); }
    l += hex2((256 - sum) & 255);
    out += l; out += "\r\n";
  };
  for (const Piece& r : regions) {
    for (size_t o2 = 0; o2 < r.n;) {
      uint64_t a = r.addr + o2; int64_t up = (int64_t)(a / 65536);
      if (up != hi) { uint8_t x[2] = { (uint8_t)((up >> 8) & 255), (uint8_t)(up & 255) }; rec(4, 0, x, 2); hi = up; }
      size_t n = std::min<uint64_t>({ (uint64_t)rl, r.n - o2, 65536 - (a & 0xFFFF) });
      rec(0, (unsigned)(a & 0xFFFF), r.p + o2, n);
      o2 += n;
    }
  }
  if (o.hasStart) { uint32_t s = (uint32_t)o.start; uint8_t x[4] = { (uint8_t)(s >> 24), (uint8_t)(s >> 16), (uint8_t)(s >> 8), (uint8_t)s }; rec(5, 0, x, 4); }
  rec(1, 0, nullptr, 0);
  return out;
}

// ================================================================ Motorola S-record
Image readSrec(const std::string& text) {
  std::vector<std::pair<uint64_t, Bytes>> pieces;
  int line = 0; bool seen = false, hasStart = false; uint64_t start = 0; std::string header;
  for (const std::string& raw : lines(text)) {
    line++;
    std::string s = trim(raw);
    if (s.empty()) continue;
    if (s.size() < 3 || s[0] != 'S' || !isdigit((unsigned char)s[1]) || !allHex(s, 2) || s.size() % 2) throw FormatError("Line " + std::to_string(line) + " is not an S-record");
    int t = s[1] - '0';
    std::vector<int> b;
    for (size_t i = 2; i < s.size(); i += 2) b.push_back(hv(s[i]) * 16 + hv(s[i + 1]));
    if ((int)b.size() != b[0] + 1) throw FormatError("Line " + std::to_string(line) + " has the wrong length");
    int sum = 0; for (size_t k = 0; k + 1 < b.size(); k++) sum = (sum + b[k]) & 255;
    if (((~sum) & 255) != b.back()) throw FormatError("Checksum error in line " + std::to_string(line));
    static const int AL[10] = { 2, 2, 3, 4, 0, 2, 3, 4, 3, 2 };
    int al = AL[t];
    if (!al) continue;
    uint64_t addr = 0; for (int j = 0; j < al && 1 + j < (int)b.size(); j++) addr = addr * 256 + b[1 + j];
    std::vector<int> d;
    for (int k = 1 + al; k < (int)b.size() - 1; k++) d.push_back(b[k]);
    seen = true;
    if (t >= 1 && t <= 3) { Bytes x(d.begin(), d.end()); pieces.push_back({ addr, std::move(x) }); }
    else if (t >= 7) { start = addr; hasStart = true; }
    else if (t == 0) { header.clear(); for (int c : d) if (c >= 0x20 && c <= 0x7e) header += (char)c; }
  }
  if (!seen) throw FormatError("No S-records found");
  Image img; img.regions = merge(std::move(pieces)); img.hasStart = hasStart; img.start = start;
  img.info.format = "Motorola S-record"; img.info.header = header;
  return img;
}

std::string writeSrec(const std::vector<Piece>& regions, const WriteOpt& o) {
  int rl = o.recordLength > 0 ? o.recordLength : 16;
  std::string out; uint64_t top = 0; uint64_t count = 0;
  for (const Piece& r : regions) top = std::max(top, r.addr + r.n - 1);
  int t = top > 0xFFFFFF ? 3 : top > 0xFFFF ? 2 : 1, al = t + 1;
  auto rec = [&](int type, uint64_t addr, const uint8_t* bytes, size_t n, int alen) {
    std::vector<unsigned> b = { (unsigned)(n + alen + 1) };
    for (int i = alen - 1; i >= 0; i--) b.push_back((unsigned)((addr >> (8 * i)) & 255));
    for (size_t i = 0; i < n; i++) b.push_back(bytes[i]);
    unsigned sum = 0; std::string l = "S" + std::to_string(type);
    for (unsigned v : b) { sum = (sum + v) & 255; l += hex2(v); }
    l += hex2(~sum & 255);
    out += l; out += "\r\n";
  };
  std::string hd = o.header.empty() ? "HEX EDITOR" : o.header;
  rec(0, 0, (const uint8_t*)hd.data(), hd.size(), 2);
  for (const Piece& r : regions)
    for (size_t o2 = 0; o2 < r.n; o2 += rl) { rec(t, r.addr + o2, r.p + o2, std::min<size_t>(rl, r.n - o2), al); count++; }
  if (count <= 0xFFFF) rec(5, count, nullptr, 0, 2); else rec(6, count, nullptr, 0, 3);
  rec(10 - t, o.hasStart ? o.start : 0, nullptr, 0, al);
  return out;
}

// ================================================================ UF2
const std::vector<Family>& uf2Families() {
  static const std::vector<Family> F = {
    { 0xe48bff56, "RP2040" }, { 0xe48bff59, "RP2350 (Arm)" }, { 0xe48bff5a, "RP2350 (RISC-V)" }, { 0x68ed2b88, "SAMD21" },
    { 0x55114460, "SAMD51" }, { 0x1c5f21b0, "ESP32" }, { 0xbfdd4eee, "ESP32-S2" }, { 0xc47e5767, "ESP32-S3" },
    { 0xd42ba06c, "ESP32-C3" }, { 0x57755a57, "STM32F4" }, { 0x5ee21072, "STM32F1" }, { 0x1851780a, "nRF52" } };
  // the browser version lists them in the order of the numbers as object keys
  static std::vector<Family> sorted = [] { auto v = F; std::sort(v.begin(), v.end(), [](const Family& a, const Family& b) { return a.id < b.id; }); return v; }();
  return sorted;
}
std::string familyName(uint32_t id) {
  for (const Family& f : uf2Families()) if (f.id == id) return f.name;
  return "family 0x" + hexN(id, 8);
}
static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void put32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

bool isUf2(const Bytes& u8) { return u8.size() >= 512 && u8[0] == 0x55 && u8[1] == 0x46 && u8[2] == 0x32 && u8[3] == 0x0A; }
Image readUf2(const Bytes& u8) {
  std::vector<std::pair<uint64_t, Bytes>> pieces; bool hasFam = false; uint32_t fam = 0; int n = 0;
  for (size_t o = 0; o + 512 <= u8.size(); o += 512) {
    const uint8_t* b = u8.data() + o;
    if (le32(b) != 0x0A324655 || le32(b + 4) != 0x9E5D5157 || le32(b + 508) != 0x0AB16F30) continue;
    uint32_t flags = le32(b + 8), addr = le32(b + 12), size = le32(b + 16);
    if (flags & 1) continue;                      // not for the main flash
    if (flags & 0x2000) { fam = le32(b + 28); hasFam = true; }
    size_t k = std::min<uint32_t>(size, 476);
    pieces.push_back({ addr, Bytes(b + 32, b + 32 + k) });
    n++;
  }
  if (!n) throw FormatError("No UF2 blocks found");
  Image img; img.regions = merge(std::move(pieces)); img.info.format = "UF2";
  img.info.hasFamily = hasFam; img.info.family = fam; img.info.familyName = hasFam ? familyName(fam) : "";
  return img;
}
// 256-byte blocks at 256-byte boundaries (as the bootloaders want them); missing bytes of a block are 0xFF
Bytes writeUf2(const std::vector<Piece>& regions, const WriteOpt& o) {
  std::map<uint64_t, std::array<uint8_t, 256>> pages;
  for (const Piece& r : regions)
    for (size_t i = 0; i < r.n; i++) {
      uint64_t a = r.addr + i, pg = a / 256;
      auto it = pages.find(pg);
      if (it == pages.end()) { std::array<uint8_t, 256> z; z.fill(0xFF); it = pages.emplace(pg, z).first; }
      it->second[a - pg * 256] = r.p[i];
    }
  Bytes out(pages.size() * 512, 0);
  size_t i = 0;
  for (auto& [pg, d] : pages) {
    uint8_t* b = out.data() + i * 512;
    put32(b, 0x0A324655); put32(b + 4, 0x9E5D5157);
    put32(b + 8, o.hasFamily ? 0x2000 : 0); put32(b + 12, (uint32_t)(pg * 256));
    put32(b + 16, 256); put32(b + 20, (uint32_t)i); put32(b + 24, (uint32_t)pages.size());
    put32(b + 28, o.hasFamily ? o.family : 0);
    memcpy(b + 32, d.data(), 256);
    put32(b + 508, 0x0AB16F30);
    i++;
  }
  return out;
}

// ================================================================ ELF
static const char* machineName(int m) {
  switch (m) {
    case 2: return "SPARC"; case 3: return "x86"; case 8: return "MIPS"; case 20: return "PowerPC"; case 40: return "Arm"; case 62: return "x86-64";
    case 83: return "AVR"; case 94: return "Xtensa"; case 105: return "MSP430"; case 183: return "Arm64"; case 243: return "RISC-V"; case 0x9026: return "Alpha";
  }
  return nullptr;
}
bool isElf(const Bytes& u8) { return u8.size() > 52 && u8[0] == 0x7F && u8[1] == 0x45 && u8[2] == 0x4C && u8[3] == 0x46; }

Image readElf(std::shared_ptr<Bytes> file) {
  const Bytes& u8 = *file;
  if (u8[4] != 1 && u8[4] != 2) throw FormatError("Unknown ELF class");
  bool c64 = u8[4] == 2, le = u8[5] != 2;
  size_t N = u8.size();
  auto rd = [&](uint64_t o, int n) -> uint64_t {
    if (o + n > N) throw FormatError("The ELF file is cut short");
    uint64_t v = 0;
    for (int i = 0; i < n; i++) v |= (uint64_t)u8[o + i] << (8 * (le ? i : n - 1 - i));
    return v;
  };
  auto u16 = [&](uint64_t o) { return (uint32_t)rd(o, 2); };
  auto u32 = [&](uint64_t o) { return (uint32_t)rd(o, 4); };
  auto addr = [&](uint64_t o) { return c64 ? rd(o, 8) : rd(o, 4); };
  int A = c64 ? 8 : 4;
  int type = u16(16), machine = u16(18);
  uint64_t entry = addr(24), phoff = addr(24 + A), shoff = addr(24 + 2 * A);
  int o2 = 24 + 3 * A + 4;
  uint32_t phentsize = u16(o2 + 2), phnum = u16(o2 + 4), shentsize = u16(o2 + 6), shnum = u16(o2 + 8), shstrndx = u16(o2 + 10);
  std::vector<Segment> segs;
  for (uint32_t i = 0; i < phnum; i++) {
    uint64_t p = phoff + (uint64_t)i * phentsize;
    if (p + phentsize > N) break;
    Segment s;
    if (c64) { s.type = u32(p); s.flags = u32(p + 4); s.offset = addr(p + 8); s.vaddr = addr(p + 16); s.paddr = addr(p + 24); s.filesz = addr(p + 32); s.memsz = addr(p + 40); }
    else { s.type = u32(p); s.offset = u32(p + 4); s.vaddr = u32(p + 8); s.paddr = u32(p + 12); s.filesz = u32(p + 16); s.memsz = u32(p + 20); s.flags = u32(p + 24); }
    segs.push_back(s);
  }
  std::vector<Section> secs;
  for (uint32_t k = 0; k < shnum; k++) {
    uint64_t q = shoff + (uint64_t)k * shentsize;
    if (!shoff || q + shentsize > N) break;
    Section s;
    if (c64) { s.nameOff = u32(q); s.type = u32(q + 4); s.flags = addr(q + 8); s.addr = addr(q + 16); s.offset = addr(q + 24); s.size = addr(q + 32); s.link = u32(q + 40); s.entsize = addr(q + 56); }
    else { s.nameOff = u32(q); s.type = u32(q + 4); s.flags = u32(q + 8); s.addr = u32(q + 12); s.offset = u32(q + 16); s.size = u32(q + 20); s.link = u32(q + 24); s.entsize = u32(q + 36); }
    secs.push_back(s);
  }
  auto str = [&](const Section* sec, uint64_t off) -> std::string {
    if (!sec) return "";
    uint64_t a = sec->offset + off, e = a;
    while (e < N && e < sec->offset + sec->size && u8[e]) e++;
    if (a >= e) return "";
    return std::string((const char*)u8.data() + a, (size_t)(e - a));
  };
  const Section* shstr = shstrndx < secs.size() ? &secs[shstrndx] : nullptr;
  Section shcopy; if (shstr) { shcopy = *shstr; shstr = &shcopy; }
  for (size_t i = 0; i < secs.size(); i++) { secs[i].index = (int)i; secs[i].name = str(shstr, secs[i].nameOff); }
  // load address (LMA) of a section: through the segment that holds its file bytes
  for (Section& s : secs) {
    s.lma = s.addr;
    for (const Segment& g : segs)
      if (g.type == 1 && s.type != 8 && s.size && s.offset >= g.offset && s.offset + s.size <= g.offset + g.filesz && (s.flags & 2)) s.lma = g.paddr + (s.offset - g.offset);
  }
  // symbols
  std::vector<Symbol> syms;
  for (const Section& s : secs) {
    if (s.type != 2 && s.type != 11) continue;
    const Section* ss = s.link < secs.size() ? &secs[s.link] : nullptr;
    uint64_t es = s.entsize ? s.entsize : (c64 ? 24 : 16);
    for (uint64_t o = s.offset + es; o + es <= s.offset + s.size; o += es) {
      if (o + es > N) break;
      uint32_t nm; int info, shndx; uint64_t value, size;
      if (c64) { nm = u32(o); info = u8[o + 4]; shndx = u16(o + 6); value = addr(o + 8); size = addr(o + 16); }
      else { nm = u32(o); value = u32(o + 4); size = u32(o + 8); info = u8[o + 12]; shndx = u16(o + 14); }
      int t = info & 15;
      if (t != 1 && t != 2 && t != 0) continue;
      std::string name = str(ss, nm);
      if (name.empty() || name[0] == '$' || name.compare(0, 2, ".L") == 0 || shndx == 0 || shndx >= 0xFF00) continue;
      Symbol y; y.name = name; y.value = value; y.size = size; y.type = t == 2 ? "func" : t == 1 ? "object" : "label";
      y.section = shndx < (int)secs.size() ? secs[shndx].name : "";
      syms.push_back(y);
    }
  }
  std::set<std::pair<std::string, uint64_t>> seen;
  std::vector<Symbol> uniq;
  for (auto& y : syms) if (seen.insert({ y.name, y.value }).second) uniq.push_back(y);
  std::stable_sort(uniq.begin(), uniq.end(), [](const Symbol& a, const Symbol& b) { return a.value < b.value; });
  // the image: the file bytes of the loadable segments at their load addresses (as objcopy does)
  std::vector<Region> regions;
  for (size_t i = 0; i < segs.size(); i++) {
    const Segment& g = segs[i];
    if (g.type != 1 || !g.filesz) continue;
    std::string names;
    for (const Section& s : secs)
      if (s.type != 8 && s.size && (s.flags & 2) && s.offset >= g.offset && s.offset + s.size <= g.offset + g.filesz) names += (names.empty() ? "" : " ") + s.name;
    Region r; r.addr = g.paddr; r.buf = file; r.off = (size_t)std::min<uint64_t>(g.offset, N); r.len = (size_t)std::min<uint64_t>(g.filesz, N - r.off);
    r.name = "Segment " + std::to_string(i) + (names.empty() ? "" : " (" + names + ")");
    r.fileOff = (int64_t)g.offset; r.vaddr = g.vaddr;
    regions.push_back(r);
  }
  std::stable_sort(regions.begin(), regions.end(), [](const Region& a, const Region& b) { return a.addr < b.addr; });
  // vaddr -> paddr for the symbols
  for (Symbol& y : uniq) {
    y.lma = y.value;
    for (const Segment& g : segs) if (g.type == 1 && g.filesz && y.value >= g.vaddr && y.value < g.vaddr + g.filesz) y.lma = g.paddr + (y.value - g.vaddr);
  }
  Image img;
  img.regions = std::move(regions); img.hasStart = true; img.start = entry;
  const char* mn = machineName(machine);
  img.info.format = std::string("ELF ") + (c64 ? "64" : "32") + "-bit " + (le ? "little" : "big") + " endian";
  img.info.machine = mn ? mn : "machine " + std::to_string(machine);
  img.info.elf = true; img.info.type = type; img.info.le = le; img.info.c64 = c64;
  for (Section& s : secs) if (!s.name.empty() && s.type != 0) img.sections.push_back(s);
  img.segments = segs; img.symbols = std::move(uniq);
  return img;
}

// ================================================================ detection
// the browser version: no control characters but TAB, LF, VT, FF, CR and SUB in the first 4096 bytes, then the pattern
static bool looksText(const Bytes& u8, bool (*pat)(const std::string&)) {
  size_t n = std::min<size_t>(u8.size(), 4096); std::string s;
  for (size_t i = 0; i < n; i++) {
    int c = u8[i];
    if (c == 0 || c < 9 || (c > 13 && c < 32 && c != 26) || c > 126) return false;
    s += (char)c;
  }
  size_t a = 0; while (a < s.size() && (s[a] == ' ' || (s[a] >= 9 && s[a] <= 13))) a++;
  return pat(s.substr(a));
}
static bool hexPat(const std::string& s) { if (s.size() < 11 || s[0] != ':') return false; for (int i = 1; i <= 10; i++) if (!isxdigit((unsigned char)s[i])) return false; return true; }
static bool srecPat(const std::string& s) { if (s.size() < 8 || s[0] != 'S' || !isdigit((unsigned char)s[1])) return false; for (int i = 2; i < 8; i++) if (!isxdigit((unsigned char)s[i])) return false; return true; }

Image read(std::shared_ptr<Bytes> file, const std::string& how, uint64_t base) {
  const Bytes& u8 = *file;
  if (how != "bin") {
    if (isElf(u8)) return readElf(file);
    if (isUf2(u8)) return readUf2(u8);
    if (looksText(u8, hexPat)) return readHex(std::string(u8.begin(), u8.end()));
    if (looksText(u8, srecPat)) return readSrec(std::string(u8.begin(), u8.end()));
  }
  Image img;
  Region r; r.addr = base; r.buf = file; r.len = u8.size(); r.name = "Binary";
  img.regions.push_back(r);
  img.info.format = "Binary"; img.info.bin = true;
  return img;
}

}  // namespace hx
