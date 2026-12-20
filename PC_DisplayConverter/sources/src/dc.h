// Display Converter: pictures and fonts to display bytes (port of convert.js, font.js, export.js)
#pragma once
#include <blend2d/blend2d.h>
#include <string>
#include <vector>
#include <cstdint>
#include <utility>

namespace dc {

// a picture in memory: RGBA8, straight alpha
struct Pic { int w = 0, h = 0; std::vector<uint32_t> px; };
// a converted frame: one value per pixel (mono 0/1, grey4 0..15, rgb332/565/888 packed)
struct Frame { int w = 0, h = 0; std::string fmt; std::vector<uint32_t> v; };

extern const std::vector<std::pair<std::string, std::string>> FORMATS;   // key, name
extern const std::vector<std::pair<std::string, std::string>> LAYOUTS;   // key, name
const char* layoutUse(const std::string& k);
extern const std::vector<std::pair<std::string, std::string>> DITHER;

struct RenderOpts { int w, h; std::string fit = "contain"; int rotate = 0; bool flipH = false, flipV = false; bool bgWhite = false; bool smooth = true; };
Pic render(const Pic& src, const RenderOpts& o);
struct QuantOpts { std::string fmt = "mono", dither = "fs"; int threshold = 128, brightness = 0, contrast = 0; bool invert = false; };
Frame quantize(const Pic& img, const QuantOpts& o);
void toRGB(const std::string& fmt, uint32_t x, int rgb[3]);
struct PackOpts { std::string layout = "vlsb", order = "be"; };
std::vector<uint8_t> pack(const Frame& f, const PackOpts& o);
Frame unpack(const std::vector<uint8_t>& bytes, int w, int h, const std::string& fmt, const PackOpts& o);
size_t frameBytes(int w, int h, const std::string& fmt, const std::string& layout);
std::vector<long> parseNumbers(const std::string& text);

// ---------------------------------------------------------------- pictures from files
bool loadPictures(const std::string& path, std::vector<Pic>& out, std::string& err);   // GIF frames, SVG, PNG, JPG, BMP, TGA
Pic demoPicture(const std::string& boldFont);

// ---------------------------------------------------------------- fonts
struct FontSet { const char* key; const char* name; std::u32string text; };
const std::vector<FontSet>& sets();
std::vector<uint32_t> codes(const std::u32string& text);
std::u32string fromUtf8(const std::string& s);
std::string toUtf8(uint32_t c);
struct FontOpts { BLFontFace face; double size = 16; bool bold = false, italic = false; int threshold = 128; std::string mode = "fixed"; int w = 6, h = 8, baseline = 7, xoff = 0; bool centre = false; int spacing = 0; };
struct Metrics { int ascent, descent, advance, line; };
Metrics metrics(const FontOpts& o, const std::vector<uint32_t>& list);
struct Glyph { uint32_t code; int w, h; std::vector<uint8_t> bits; int xOff, yOff, adv; };
std::vector<Glyph> glyphs(const FontOpts& o, const std::vector<uint32_t>& list);

// ---------------------------------------------------------------- code
struct ExportOpts {
  std::string name, source, fmt, layout = "vlsb", order = "be", lang = "c"; bool progmem = false, word16 = false, sizeBytes = false; int perLine = 16; bool upper = false;
  std::string fontName, mode; int yAdvance = 0;
};
struct Output { std::string text; std::vector<uint8_t> bytes; size_t perFrame = 0; std::string warn; };
Output image(const std::vector<Frame>& frames, const ExportOpts& o);
Output font(const std::vector<Glyph>& gl, const ExportOpts& o);
std::string ident(const std::string& s, const std::string& fallback);
std::string hexdump(const std::vector<uint8_t>& b);

}  // namespace dc
