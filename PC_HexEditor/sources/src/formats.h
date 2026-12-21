// Hex Editor: reading and writing firmware files.
// An image is a list of regions (bytes at an address), the entry point and some facts about the file.
// Formats: raw binary, Intel HEX, Motorola S-record, UF2 and ELF (32/64 bit, little and big endian).
#pragma once
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace hx {

using Bytes = std::vector<uint8_t>;

// a region views bytes of a buffer; the regions of an ELF image share the buffer of the file,
// so a change in the image is a change in the file
struct Region {
  uint64_t addr = 0;
  std::shared_ptr<Bytes> buf;
  size_t off = 0, len = 0;
  std::string name;
  int64_t fileOff = -1;          // ELF: offset of the segment in the file
  uint64_t vaddr = 0;
  Bytes orig;                    // the bytes as they were read (changed bytes are marked)
  uint8_t* data() { return buf->data() + off; }
  const uint8_t* data() const { return buf->data() + off; }
  uint64_t end() const { return addr + len; }   // one past the last byte
};
// bytes at an address (for writing)
struct Piece { uint64_t addr; const uint8_t* p; size_t n; };

struct Section {
  int index = 0; uint32_t nameOff = 0, type = 0, link = 0; uint64_t flags = 0, addr = 0, offset = 0, size = 0, entsize = 0, lma = 0;
  std::string name;
};
struct Segment { uint32_t type = 0, flags = 0; uint64_t offset = 0, vaddr = 0, paddr = 0, filesz = 0, memsz = 0; };
struct Symbol { std::string name; uint64_t value = 0, size = 0, lma = 0; std::string type, section; };

struct Info {
  std::string format, header, machine, familyName;
  bool hasFamily = false; uint32_t family = 0;
  bool elf = false, bin = false, le = true, c64 = false; int type = 0;
};
struct Image {
  std::vector<Region> regions;
  bool hasStart = false; uint64_t start = 0;
  Info info;
  std::vector<Section> sections; std::vector<Segment> segments; std::vector<Symbol> symbols;
};

struct FormatError : std::runtime_error { using std::runtime_error::runtime_error; };

// pieces at addresses -> sorted regions without overlaps (later pieces win), touching pieces joined
std::vector<Region> merge(std::vector<std::pair<uint64_t, Bytes>> pieces);

Image readHex(const std::string& text);
Image readSrec(const std::string& text);
Image readUf2(const Bytes& u8);
Image readElf(std::shared_ptr<Bytes> file);
bool isUf2(const Bytes& u8);
bool isElf(const Bytes& u8);
// file bytes -> image; how: "auto" | "bin"; base: address of a binary
Image read(std::shared_ptr<Bytes> file, const std::string& how, uint64_t base);

struct WriteOpt { int recordLength = 16; bool hasStart = false; uint64_t start = 0; std::string header; bool hasFamily = false; uint32_t family = 0; };
std::string writeHex(const std::vector<Piece>& regions, const WriteOpt& o);
std::string writeSrec(const std::vector<Piece>& regions, const WriteOpt& o);
Bytes writeUf2(const std::vector<Piece>& regions, const WriteOpt& o);

struct Family { uint32_t id; const char* name; };
const std::vector<Family>& uf2Families();
std::string familyName(uint32_t id);

std::string hex2(unsigned v);
std::string hexN(uint64_t v, int n);

}  // namespace hx
