// Display Converter: conversion, fonts and code (port of convert.js, font.js and export.js)
#include "dc.h"
#include "app.h"
#include "stb_image.h"
#define NANOSVG_IMPLEMENTATION
#include "nanosvg/nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvg/nanosvgrast.h"
#include <regex>
#include <map>
#include <set>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <functional>
#include <array>
#include <cstdio>
#include <utility>
#include <cstdlib>

namespace dc {
typedef std::string S;

const std::vector<std::pair<S, S>> FORMATS = {
  { "mono", "Monochrome, 1 bit per pixel" }, { "grey4", "Greyscale, 4 bits per pixel" }, { "rgb332", "Colour RGB332, 8 bits per pixel" },
  { "rgb565", "Colour RGB565, 16 bits per pixel" }, { "rgb888", "Colour RGB888, 24 bits per pixel" } };
const std::vector<std::pair<S, S>> LAYOUTS = {
  { "vlsb", "Vertical bytes, bit 0 at the top" }, { "hmsb", "Horizontal bytes, bit 7 at the left" }, { "hlsb", "Horizontal bytes, bit 0 at the left" } };
const char* layoutUse(const S& k) {
  if (k == "vlsb") return "SSD1306, SH1106, SSD1309, ST7565, PCD8544 pages; MicroPython MONO_VLSB";
  if (k == "hmsb") return "Adafruit GFX drawBitmap, u8g2 drawBitmap, e-paper; MicroPython MONO_HLSB";
  return "XBM, u8g2 drawXBM; MicroPython MONO_HMSB";
}
const std::vector<std::pair<S, S>> DITHER = {
  { "none", "None (threshold)" }, { "fs", "Floyd\xE2\x80\x93Steinberg" }, { "atkinson", "Atkinson" }, { "sierra", "Sierra Lite" },
  { "bayer4", "Ordered, Bayer 4 \xC3\x97 4" }, { "bayer8", "Ordered, Bayer 8 \xC3\x97 8" } };

static double jr(double v) { return std::floor(v + 0.5); }

// ---------------------------------------------------------------- pictures <-> Blend2D
static BLImage toBL(const Pic& p) {
  BLImage img(p.w, p.h, BL_FORMAT_PRGB32);
  BLImageData d; img.make_mutable(&d);
  for (int y = 0; y < p.h; y++) {
    uint32_t* row = (uint32_t*)((uint8_t*)d.pixel_data + y * d.stride);
    for (int x = 0; x < p.w; x++) {
      uint32_t c = p.px[(size_t)y * p.w + x];
      uint32_t r = c & 255, g = (c >> 8) & 255, b = (c >> 16) & 255, a = c >> 24;
      r = (r * a + 127) / 255; g = (g * a + 127) / 255; b = (b * a + 127) / 255;
      row[x] = (a << 24) | (r << 16) | (g << 8) | b;
    }
  }
  return img;
}
static Pic fromBL(const BLImage& img) {
  Pic p; BLImageData d; img.get_data(&d); p.w = d.size.w; p.h = d.size.h; p.px.resize((size_t)p.w * p.h);
  for (int y = 0; y < p.h; y++) {
    const uint32_t* row = (const uint32_t*)((const uint8_t*)d.pixel_data + y * d.stride);
    for (int x = 0; x < p.w; x++) {
      uint32_t c = row[x], a = c >> 24, r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
      if (a && a < 255) { r = std::min(255u, (r * 255 + a / 2) / a); g = std::min(255u, (g * 255 + a / 2) / a); b = std::min(255u, (b * 255 + a / 2) / a); }
      p.px[(size_t)y * p.w + x] = (a << 24) | (b << 16) | (g << 8) | r;
    }
  }
  return p;
}
// halve a picture (box filter) - used before smooth downscaling, like the high quality scaling of the browser
static Pic halve(const Pic& s) {
  Pic d; d.w = std::max(1, s.w / 2); d.h = std::max(1, s.h / 2); d.px.resize((size_t)d.w * d.h);
  for (int y = 0; y < d.h; y++) for (int x = 0; x < d.w; x++) {
    uint32_t acc[4] = { 0, 0, 0, 0 }, n = 0;
    for (int dy = 0; dy < 2; dy++) for (int dx = 0; dx < 2; dx++) {
      int sx = std::min(s.w - 1, 2 * x + dx), sy = std::min(s.h - 1, 2 * y + dy); uint32_t c = s.px[(size_t)sy * s.w + sx], a = c >> 24;
      acc[0] += (c & 255) * a; acc[1] += ((c >> 8) & 255) * a; acc[2] += ((c >> 16) & 255) * a; acc[3] += a; n++;
    }
    uint32_t a = acc[3] / n, r = acc[3] ? acc[0] / acc[3] : 0, g = acc[3] ? acc[1] / acc[3] : 0, b = acc[3] ? acc[2] / acc[3] : 0;
    d.px[(size_t)y * d.w + x] = (a << 24) | (b << 16) | (g << 8) | r;
  }
  return d;
}
Pic render(const Pic& src0, const RenderOpts& o) {
  int sw = src0.w, sh = src0.h, rot = ((o.rotate % 360) + 360) % 360; bool side = rot == 90 || rot == 270;
  double rw = side ? sh : sw, rh = side ? sw : sh, sx = o.w / rw, sy = o.h / rh;
  if (o.fit == "contain") sx = sy = std::min(sx, sy); else if (o.fit == "cover") sx = sy = std::max(sx, sy);
  double ax = side ? sy : sx, ay = side ? sx : sy;
  const Pic* src = &src0; Pic tmp;
  if (o.smooth) while (src->w * ax < src->w * 0.5 / 1 && src->w > 2 && ax * sw / src->w < 0.5 && ay * sh / src->h < 0.5) { tmp = halve(*src); src = &tmp; }
  BLImage s = toBL(*src);
  BLImage img(o.w, o.h, BL_FORMAT_PRGB32);
  BLContext g(img);
  g.fill_all(BLRgba32(o.bgWhite ? 0xFFFFFFFF : 0xFF000000));
  g.translate(o.w / 2.0, o.h / 2.0);
  g.scale(o.flipH ? -1 : 1, o.flipV ? -1 : 1);
  g.rotate(rot * M_PI / 180);
  g.set_pattern_quality(o.smooth ? BL_PATTERN_QUALITY_BILINEAR : BL_PATTERN_QUALITY_NEAREST);
  g.blit_image(BLRect(-sw * ax / 2, -sh * ay / 2, sw * ax, sh * ay), s);
  g.end();
  return fromBL(img);
}

// ---------------------------------------------------------------- quantisation
static std::vector<int> bayer(int n) {
  std::vector<std::vector<int>> m = { { 0 } };
  const int B[2][2] = { { 0, 2 }, { 3, 1 } };
  while ((int)m.size() < n) {
    int k = (int)m.size(); std::vector<std::vector<int>> r(2 * k, std::vector<int>(2 * k));
    for (int y = 0; y < 2 * k; y++) for (int x = 0; x < 2 * k; x++) r[y][x] = 4 * m[y % k][x % k] + B[y >= k][x >= k];
    m = r;
  }
  std::vector<int> o; for (auto& row : m) o.insert(o.end(), row.begin(), row.end()); return o;
}
struct Kernel { std::vector<std::array<int, 3>> k; int d; };
static const Kernel* kernel(const S& m) {
  static Kernel fs{ { { 1, 0, 7 }, { -1, 1, 3 }, { 0, 1, 5 }, { 1, 1, 1 } }, 16 }, at{ { { 1, 0, 1 }, { 2, 0, 1 }, { -1, 1, 1 }, { 0, 1, 1 }, { 1, 1, 1 }, { 0, 2, 1 } }, 8 }, si{ { { 1, 0, 2 }, { -1, 1, 1 }, { 0, 1, 1 } }, 4 };
  return m == "fs" ? &fs : m == "atkinson" ? &at : m == "sierra" ? &si : nullptr;
}
typedef std::function<uint32_t(const double* p, double* out)> Quant;
static std::vector<uint32_t> dither(std::vector<float> buf, int w, int h, int nc, const S& method, const Quant& quant, const double* step) {
  static std::vector<int> B4 = bayer(4), B8 = bayer(8);
  std::vector<uint32_t> v((size_t)w * h);
  const Kernel* K = kernel(method);
  double px[3], out[3];
  for (int y = 0; y < h; y++) {
    bool rev = K && (y & 1); int x0 = rev ? w - 1 : 0, dx = rev ? -1 : 1;
    for (int s = 0, x = x0; s < w; s++, x += dx) {
      size_t i = (size_t)y * w + x;
      for (int c = 0; c < nc; c++) px[c] = buf[i * nc + c];
      if (method == "bayer4" || method == "bayer8") {
        double t = method == "bayer4" ? (B4[(y & 3) * 4 + (x & 3)] + 0.5) / 16 - 0.5 : (B8[(y & 7) * 8 + (x & 7)] + 0.5) / 64 - 0.5;
        for (int c = 0; c < nc; c++) px[c] += t * step[c];
      }
      v[i] = quant(px, out);
      if (K) for (int c = 0; c < nc; c++) {
        double err = px[c] - out[c];
        if (!err) continue;
        for (auto& kk : K->k) {
          int ex = x + (rev ? -kk[0] : kk[0]), ey = y + kk[1];
          if (ex < 0 || ex >= w || ey >= h) continue;
          float& b = buf[((size_t)ey * w + ex) * nc + c];
          b = (float)(b + err * kk[2] / K->d);
        }
      }
    }
  }
  return v;
}
Frame quantize(const Pic& img, const QuantOpts& o) {
  int w = img.w, h = img.h; size_t n = (size_t)w * h;
  std::vector<float> rgb(n * 3);
  double b = o.brightness * 2.55, k = o.contrast, f = k >= 0 ? 1 + k / 100 * 3 : 1 + k / 100;
  for (size_t i = 0; i < n; i++) for (int c = 0; c < 3; c++) {
    double v = (double)((img.px[i] >> (8 * c)) & 255);
    v = (v - 128) * f + 128 + b;
    if (o.invert) v = 255 - v;
    rgb[i * 3 + c] = (float)(v < 0 ? 0 : v > 255 ? 255 : v);
  }
  Frame fr; fr.w = w; fr.h = h; fr.fmt = o.fmt;
  if (o.fmt == "mono" || o.fmt == "grey4") {
    std::vector<float> L(n);
    for (size_t i = 0; i < n; i++) L[i] = (float)(0.299 * rgb[i * 3] + 0.587 * rgb[i * 3 + 1] + 0.114 * rgb[i * 3 + 2]);
    if (o.fmt == "mono") {
      double thr = o.threshold, st[1] = { 255 };
      fr.v = dither(L, w, h, 1, o.dither, [thr](const double* p, double* out) { bool on = p[0] >= thr; out[0] = on ? 255 : 0; return (uint32_t)(on ? 1 : 0); }, st);
    } else {
      double st[1] = { 17 };
      fr.v = dither(L, w, h, 1, o.dither, [](const double* p, double* out) { double q = std::max(0.0, std::min(15.0, jr(p[0] / 17))); out[0] = q * 17; return (uint32_t)q; }, st);
    }
  } else {
    int bits[3] = { 8, 8, 8 };
    if (o.fmt == "rgb332") { bits[0] = 3; bits[1] = 3; bits[2] = 2; } else if (o.fmt == "rgb565") { bits[0] = 5; bits[1] = 6; bits[2] = 5; }
    double mx[3], step[3];
    for (int c = 0; c < 3; c++) { mx[c] = (1 << bits[c]) - 1; step[c] = 255 / mx[c]; }
    fr.v = dither(rgb, w, h, 3, o.dither, [&](const double* p, double* out) {
      uint32_t q[3];
      for (int c = 0; c < 3; c++) { double qq = std::max(0.0, std::min(mx[c], jr(p[c] / step[c]))); q[c] = (uint32_t)qq; out[c] = qq * step[c]; }
      return (q[0] << (bits[1] + bits[2])) | (q[1] << bits[2]) | q[2];
    }, step);
  }
  return fr;
}
void toRGB(const S& fmt, uint32_t x, int rgb[3]) {
  if (fmt == "mono") { int v = x ? 255 : 0; rgb[0] = rgb[1] = rgb[2] = v; return; }
  if (fmt == "grey4") { rgb[0] = rgb[1] = rgb[2] = (int)x * 17; return; }
  if (fmt == "rgb332") { rgb[0] = (int)jr((x >> 5) * 255 / 7.0); rgb[1] = (int)jr(((x >> 2) & 7) * 255 / 7.0); rgb[2] = (int)jr((x & 3) * 255 / 3.0); return; }
  if (fmt == "rgb565") { rgb[0] = (int)jr((x >> 11) * 255 / 31.0); rgb[1] = (int)jr(((x >> 5) & 63) * 255 / 63.0); rgb[2] = (int)jr((x & 31) * 255 / 31.0); return; }
  rgb[0] = (x >> 16) & 255; rgb[1] = (x >> 8) & 255; rgb[2] = x & 255;
}

// ---------------------------------------------------------------- bytes
std::vector<uint8_t> pack(const Frame& f, const PackOpts& o) {
  int w = f.w, h = f.h; const auto& v = f.v; std::vector<uint8_t> out; size_t i = 0;
  if (f.fmt == "mono") {
    if (o.layout == "vlsb") {
      int pages = (h + 7) / 8; out.assign((size_t)pages * w, 0);
      for (int p = 0; p < pages; p++) for (int x = 0; x < w; x++) { uint8_t b = 0; for (int k = 0; k < 8; k++) { int y = p * 8 + k; if (y < h && v[(size_t)y * w + x]) b |= 1 << k; } out[i++] = b; }
    } else {
      int bpr = (w + 7) / 8; out.assign((size_t)bpr * h, 0);
      for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if (v[(size_t)y * w + x]) out[(size_t)y * bpr + (x >> 3)] |= o.layout == "hmsb" ? 0x80 >> (x & 7) : 1 << (x & 7);
    }
  } else if (f.fmt == "grey4") {
    int b4 = (w + 1) / 2; out.assign((size_t)b4 * h, 0);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) out[(size_t)y * b4 + (x >> 1)] |= (x & 1) ? v[(size_t)y * w + x] : v[(size_t)y * w + x] << 4;
  } else if (f.fmt == "rgb332") { out.resize(v.size()); for (size_t j = 0; j < v.size(); j++) out[j] = (uint8_t)v[j]; }
  else if (f.fmt == "rgb565") {
    out.resize((size_t)w * h * 2);
    for (size_t j = 0; j < (size_t)w * h; j++) { uint8_t hi = v[j] >> 8, lo = v[j] & 255; if (o.order == "le") { out[2 * j] = lo; out[2 * j + 1] = hi; } else { out[2 * j] = hi; out[2 * j + 1] = lo; } }
  } else {
    out.resize((size_t)w * h * 3);
    for (size_t q = 0; q < (size_t)w * h; q++) { out[3 * q] = v[q] >> 16; out[3 * q + 1] = (v[q] >> 8) & 255; out[3 * q + 2] = v[q] & 255; }
  }
  return out;
}
Frame unpack(const std::vector<uint8_t>& bytes, int w, int h, const S& fmt, const PackOpts& o) {
  Frame f; f.w = w; f.h = h; f.fmt = fmt; f.v.assign((size_t)w * h, 0);
  auto at = [&](size_t i) -> uint32_t { return i < bytes.size() ? bytes[i] : 0; };
  if (fmt == "mono") {
    int bpr = (w + 7) / 8;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++)
      f.v[(size_t)y * w + x] = o.layout == "vlsb" ? (at((size_t)(y >> 3) * w + x) >> (y & 7)) & 1 : o.layout == "hmsb" ? (at((size_t)y * bpr + (x >> 3)) >> (7 - (x & 7))) & 1 : (at((size_t)y * bpr + (x >> 3)) >> (x & 7)) & 1;
  } else if (fmt == "grey4") {
    int b4 = (w + 1) / 2;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) { uint32_t by = at((size_t)y * b4 + (x >> 1)); f.v[(size_t)y * w + x] = (x & 1) ? by & 15 : by >> 4; }
  } else if (fmt == "rgb332") { for (size_t i = 0; i < (size_t)w * h; i++) f.v[i] = at(i); }
  else if (fmt == "rgb565") { for (size_t j = 0; j < (size_t)w * h; j++) f.v[j] = o.order == "le" ? at(2 * j) | at(2 * j + 1) << 8 : at(2 * j) << 8 | at(2 * j + 1); }
  else { for (size_t k = 0; k < (size_t)w * h; k++) f.v[k] = at(3 * k) << 16 | at(3 * k + 1) << 8 | at(3 * k + 2); }
  return f;
}
size_t frameBytes(int w, int h, const S& fmt, const S& layout) {
  if (fmt == "mono") return layout == "vlsb" ? (size_t)((h + 7) / 8) * w : (size_t)((w + 7) / 8) * h;
  if (fmt == "grey4") return (size_t)((w + 1) / 2) * h;
  return (size_t)w * h * (fmt == "rgb332" ? 1 : fmt == "rgb565" ? 2 : 3);
}
std::vector<long> parseNumbers(const S& text) {
  S t = std::regex_replace(text, std::regex(R"(/\*[\s\S]*?\*/)"), " ");
  t = std::regex_replace(t, std::regex(R"(//[^\n]*)"), " ");
  t = std::regex_replace(t, std::regex(R"(#[^\n]*)"), " ");
  size_t a = t.find('{'), b = t.rfind('}');
  if (a != S::npos && b != S::npos && b > a) t = t.substr(a + 1, b - a - 1);
  else { size_t p = t.find('('), q = t.rfind(')'); if (p != S::npos && q != S::npos && q > p) t = t.substr(p + 1, q - p - 1); }
  std::vector<long> out;
  std::regex re(R"(\b(0[xX][0-9a-fA-F]+|0[bB][01]+|B[01]{1,8}|\d+)\b)");
  for (auto it = std::sregex_iterator(t.begin(), t.end(), re); it != std::sregex_iterator(); ++it) {
    S s = (*it)[1];
    long n = (s.size() > 2 && (s[1] == 'x' || s[1] == 'X')) ? strtol(s.c_str() + 2, nullptr, 16) : (s.size() > 2 && (s[1] == 'b' || s[1] == 'B') && s[0] == '0') ? strtol(s.c_str() + 2, nullptr, 2) : s[0] == 'B' ? strtol(s.c_str() + 1, nullptr, 2) : strtol(s.c_str(), nullptr, 10);
    out.push_back(n);
  }
  return out;
}

// ---------------------------------------------------------------- pictures from files
bool loadPictures(const S& path, std::vector<Pic>& out, S& err) {
  std::vector<uint8_t> d;
  if (!app::readFile(path, d)) { err = app::baseName(path) + " could not be read."; return false; }
  S ext = app::extLower(path);
  if (ext == "svg") {
    S txt(d.begin(), d.end());
    NSVGimage* im = nsvgParse(&txt[0], "px", 96);
    if (!im) { err = app::baseName(path) + " is not a picture that can be read."; return false; }
    int w = im->width > 0 ? (int)std::ceil(im->width) : 256, h = im->height > 0 ? (int)std::ceil(im->height) : 256;
    Pic p; p.w = w; p.h = h; p.px.resize((size_t)w * h);
    NSVGrasterizer* r = nsvgCreateRasterizer();
    nsvgRasterize(r, im, 0, 0, 1, (unsigned char*)p.px.data(), w, h, w * 4);
    nsvgDeleteRasterizer(r); nsvgDelete(im);
    out.push_back(std::move(p));
    return true;
  }
  if (ext == "gif" || (d.size() > 3 && d[0] == 'G' && d[1] == 'I' && d[2] == 'F')) {
    int* delays = nullptr; int w, h, n, comp;
    unsigned char* px = stbi_load_gif_from_memory(d.data(), (int)d.size(), &delays, &w, &h, &n, &comp, 4);
    if (px) {
      for (int i = 0; i < std::min(n, 500); i++) { Pic p; p.w = w; p.h = h; p.px.assign((uint32_t*)(px + (size_t)i * w * h * 4), (uint32_t*)(px + (size_t)(i + 1) * w * h * 4)); out.push_back(std::move(p)); }
      stbi_image_free(px); if (delays) stbi_image_free(delays);
      return true;
    }
  }
  int w, h, n;
  unsigned char* px = stbi_load_from_memory(d.data(), (int)d.size(), &w, &h, &n, 4);
  if (!px) { err = app::baseName(path) + " is not a picture that can be read."; return false; }
  Pic p; p.w = w; p.h = h; p.px.assign((uint32_t*)px, (uint32_t*)px + (size_t)w * h);
  stbi_image_free(px);
  out.push_back(std::move(p));
  return true;
}
Pic demoPicture(const S& boldFont) {
  BLImage img(256, 128, BL_FORMAT_PRGB32);
  BLContext g(img);
  BLGradient gr(BLLinearGradientValues(0, 0, 256, 128)); gr.add_stop(0, BLRgba32(0xFF0B1D3A)); gr.add_stop(1, BLRgba32(0xFF1F6FB2));
  g.fill_all(gr);
  BLGradient sun(BLRadialGradientValues(196, 54, 196, 54, 46, 4));
  sun.add_stop(0, BLRgba32(0xFFFFF6C8)); sun.add_stop(0.5, BLRgba32(0xFFFFC531)); sun.add_stop(1, BLRgba32(0x00FF8C00));
  g.fill_rect(BLRect(140, 0, 116, 110), sun);
  BLPath p; p.move_to(0, 128); p.line_to(0, 92); p.line_to(44, 58); p.line_to(72, 80); p.line_to(112, 40); p.line_to(170, 96); p.line_to(256, 84); p.line_to(256, 128); p.close();
  g.fill_path(p, BLRgba32(0xFFE9EEF7));
  BLPath q; q.move_to(0, 128); q.line_to(0, 110); q.quad_to(80, 92, 150, 112); q.quad_to(210, 126, 256, 106); q.line_to(256, 128); q.close();
  g.fill_path(q, BLRgba32(0xFF2E7D32));
  BLFontFace face;
  if (face.create_from_file(boldFont.c_str()) == BL_SUCCESS) {
    BLFont f; f.create_from_face(face, 22);
    g.fill_utf8_text(BLPoint(12, 12 + f.metrics().ascent), f, "Hello!", SIZE_MAX, BLRgba32(0xFFFFFFFF));
  }
  g.end();
  return fromBL(img);
}

// ---------------------------------------------------------------- fonts
std::u32string fromUtf8(const S& s) {
  std::u32string r; size_t i = 0;
  while (i < s.size()) {
    unsigned char c = s[i]; uint32_t cp; int n;
    if (c < 0x80) { cp = c; n = 1; } else if ((c >> 5) == 6) { cp = c & 31; n = 2; } else if ((c >> 4) == 14) { cp = c & 15; n = 3; } else { cp = c & 7; n = 4; }
    for (int k = 1; k < n && i + k < s.size(); k++) cp = (cp << 6) | (s[i + k] & 63);
    r += (char32_t)cp; i += n;
  }
  return r;
}
S toUtf8(uint32_t c) {
  S s;
  if (c < 0x80) s += (char)c;
  else if (c < 0x800) { s += (char)(0xC0 | (c >> 6)); s += (char)(0x80 | (c & 63)); }
  else if (c < 0x10000) { s += (char)(0xE0 | (c >> 12)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
  else { s += (char)(0xF0 | (c >> 18)); s += (char)(0x80 | ((c >> 12) & 63)); s += (char)(0x80 | ((c >> 6) & 63)); s += (char)(0x80 | (c & 63)); }
  return s;
}
static std::u32string range(uint32_t a, uint32_t b) { std::u32string s; for (uint32_t i = a; i <= b; i++) s += (char32_t)i; return s; }
const std::vector<FontSet>& sets() {
  static std::vector<FontSet> S_ = {
    { "ascii", "ASCII 32 \xE2\x80\xA6 126", range(32, 126) }, { "ascii127", "ASCII 32 \xE2\x80\xA6 127", range(32, 127) },
    { "latin1", "Latin-1 32 \xE2\x80\xA6 255", range(32, 126) + range(160, 255) },
    { "digits", "Digits and signs: 0 \xE2\x80\xA6 9 + \xE2\x88\x92 . , : % \xC2\xB0", fromUtf8("0123456789+-.,:%\xC2\xB0") },
    { "upper", "Capitals, digits, space and signs", fromUtf8(" !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_") },
    { "custom", "Own selection", U"" } };
  return S_;
}
std::vector<uint32_t> codes(const std::u32string& text) {
  std::vector<uint32_t> out; std::set<uint32_t> seen;
  for (char32_t c : text) if (seen.insert((uint32_t)c).second) out.push_back((uint32_t)c);
  return out;
}
// advance and ink bounds of one character (bounds from the glyph outlines, y down)
static void shapeOne(const BLFont& f, uint32_t code, BLTextMetrics& tm) {
  BLGlyphBuffer gb; S u = toUtf8(code);
  gb.set_utf8_text(u.data(), u.size());
  f.shape(gb);
  f.get_text_metrics(gb, tm);
  BLPath p; f.get_glyph_run_outlines(gb.glyph_run(), BLMatrix2D::make_identity(), p);
  BLBox b;
  if (!p.is_empty() && p.get_bounding_box(&b) == BL_SUCCESS) tm.bounding_box = b; else tm.bounding_box = BLBox(0, 0, 0, 0);
}
static bool synthBold(const FontOpts& o) { return o.bold && o.face.weight() < 600; }
static bool synthItalic(const FontOpts& o) { return o.italic && o.face.style() == BL_FONT_STYLE_NORMAL; }
Metrics metrics(const FontOpts& o, const std::vector<uint32_t>& list) {
  BLFont f; f.create_from_face(o.face, (float)o.size);
  int asc = 0, desc = 0, adv = 0;
  for (uint32_t c : list) {
    BLTextMetrics tm; shapeOne(f, c, tm);
    if (tm.bounding_box.x1 > tm.bounding_box.x0 || tm.bounding_box.y1 > tm.bounding_box.y0) {
      asc = std::max(asc, (int)std::ceil(-tm.bounding_box.y0)); desc = std::max(desc, (int)std::ceil(tm.bounding_box.y1));
    }
    adv = std::max(adv, (int)jr(tm.advance.x));
  }
  const BLFontMetrics& fm = f.metrics();
  return { asc, desc, adv, (int)std::ceil(fm.ascent + fm.descent) };
}
std::vector<Glyph> glyphs(const FontOpts& o, const std::vector<uint32_t>& list) {
  int pad = (int)std::ceil(o.size * 1.5) + 4, W = (int)std::ceil(o.size * 3) + 2 * pad, H = (int)std::ceil(o.size * 2.5) + 2 * pad;
  BLFont f; f.create_from_face(o.face, (float)o.size);
  BLImage img(W, H, BL_FORMAT_A8);
  std::vector<Glyph> out;
  bool sb = synthBold(o), si = synthItalic(o);
  for (uint32_t code : list) {
    BLTextMetrics tm; shapeOne(f, code, tm);
    int adv = (int)jr(tm.advance.x + (sb ? o.size / 24.0 : 0)), x0, y0;
    if (o.mode == "fixed") { x0 = pad + (o.centre ? (int)jr((o.w - adv) / 2.0) : o.xoff); y0 = pad + o.baseline; }
    else { x0 = pad; y0 = pad + (int)std::ceil(o.size * 1.2); }
    {
      BLContext g(img);
      g.clear_all();
      S u = toUtf8(code);
      g.translate(x0, y0);
      if (si) g.apply_transform(BLMatrix2D(1, 0, -0.2, 1, 0, 0));
      g.fill_utf8_text(BLPoint(0, 0), f, u.data(), u.size(), BLRgba32(0xFF000000));
      if (sb) {   // a bolder face is not installed: thicken the outlines
        BLGlyphBuffer gb; gb.set_utf8_text(u.data(), u.size()); f.shape(gb);
        BLPath p; f.get_glyph_run_outlines(gb.glyph_run(), BLMatrix2D::make_identity(), p);
        g.set_stroke_width(o.size / 24.0); g.set_stroke_join(BL_STROKE_JOIN_ROUND); g.stroke_path(p, BLRgba32(0xFF000000));
      }
      g.end();
    }
    BLImageData d; img.get_data(&d);
    auto on = [&](int x, int y) -> uint8_t { return ((const uint8_t*)d.pixel_data)[(size_t)y * d.stride + x] >= o.threshold ? 1 : 0; };
    Glyph gl; gl.code = code;
    if (o.mode == "fixed") {
      gl.w = o.w; gl.h = o.h; gl.bits.assign((size_t)o.w * o.h, 0);
      for (int y = 0; y < o.h; y++) for (int x = 0; x < o.w; x++) { int X = pad + x, Y = pad + y; gl.bits[(size_t)y * o.w + x] = (X >= 0 && X < W && Y >= 0 && Y < H) ? on(X, Y) : 0; }
      gl.xOff = 0; gl.yOff = -o.baseline; gl.adv = o.w;
    } else {
      int minx = W, miny = H, maxx = -1, maxy = -1;
      for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) if (on(x, y)) { minx = std::min(minx, x); maxx = std::max(maxx, x); miny = std::min(miny, y); maxy = std::max(maxy, y); }
      gl.w = maxx < 0 ? 0 : maxx - minx + 1; gl.h = maxy < 0 ? 0 : maxy - miny + 1; gl.bits.assign((size_t)gl.w * gl.h, 0);
      for (int y = 0; y < gl.h; y++) for (int x = 0; x < gl.w; x++) gl.bits[(size_t)y * gl.w + x] = on(minx + x, miny + y);
      gl.xOff = gl.w ? minx - x0 : 0; gl.yOff = gl.h ? miny - y0 : 0; gl.adv = std::max(0, adv + o.spacing);
    }
    out.push_back(std::move(gl));
  }
  return out;
}

// ---------------------------------------------------------------- code
static S hexs(long n, int digits, bool upper) { char b[32]; snprintf(b, sizeof b, upper ? "%0*lX" : "%0*lx", digits, n); return S("0x") + b; }
template <class T> static std::vector<S> lines(const std::vector<T>& vals, int perLine, bool upper, int digits, const S& indent) {
  std::vector<S> out; int per = perLine > 0 ? perLine : 16;
  for (size_t i = 0; i < vals.size(); i += per) {
    S l = indent;
    for (size_t j = i; j < std::min(vals.size(), i + per); j++) { if (j > i) l += ", "; l += hexs((long)vals[j], digits, upper); }
    if (i + per < vals.size()) l += ",";
    out.push_back(l);
  }
  return out;
}
S ident(const S& s0, const S& fallback) {
  S s = s0; size_t d = s.rfind('.'); if (d != S::npos && d > 0) s = s.substr(0, d);
  S n; bool lb = false;
  for (char c : s) { bool ok = isalnum((unsigned char)c) || c == '_'; if (ok && c != '_') { n += c; lb = false; } else if (c == '_' || !ok) { if (!lb) n += '_'; lb = true; } }
  // collapse runs of non-identifier characters: done above; trim underscores
  while (!n.empty() && n.front() == '_') n.erase(0, 1);
  while (!n.empty() && n.back() == '_') n.pop_back();
  if (n.empty()) n = fallback;
  if (isdigit((unsigned char)n[0])) n = "_" + n;
  return n;
}
static std::vector<uint16_t> words(const std::vector<uint8_t>& b) { std::vector<uint16_t> w(b.size() >> 1); for (size_t i = 0; i < w.size(); i++) w[i] = b[2 * i] | b[2 * i + 1] << 8; return w; }
static S charNote(uint32_t code) {
  bool printable = code >= 32 && code != 127 && !(code >= 128 && code < 160);
  return hexs(code, code > 255 ? 4 : 2, true) + (printable ? " '" + toUtf8(code) + "'" : "");
}
static S layoutName(const S& k) { for (auto& l : LAYOUTS) if (l.first == k) return l.second; return ""; }
static S lowerS(S s) { for (auto& c : s) c = (char)tolower((unsigned char)c); return s; }
static S describe(const S& fmt, const ExportOpts& o) {
  if (fmt == "mono") return "monochrome, " + lowerS(layoutName(o.layout));
  if (fmt == "grey4") return "4-bit greyscale, two pixels per byte (left pixel in the high nibble)";
  if (fmt == "rgb565") return S("RGB565, ") + (o.order == "le" ? "low byte first" : "high byte first (as the display receives it)");
  if (fmt == "rgb332") return "RGB332, one byte per pixel";
  return "RGB888, three bytes per pixel (red, green, blue)";
}
static S upperS(S s) { for (auto& c : s) c = (char)toupper((unsigned char)c); return s; }
static S joinL(const std::vector<S>& L) { S r; for (auto& l : L) { r += l; r += "\n"; } return r; }
static S thou(size_t n) { S s = std::to_string(n), r; int k = 0; for (int i = (int)s.size() - 1; i >= 0; i--) { r.insert(r.begin(), s[i]); if (++k % 3 == 0 && i) r.insert(r.begin(), ','); } return r; }

Output image(const std::vector<Frame>& frames, const ExportOpts& o) {
  Output R; const Frame& f0 = frames[0]; S name = ident(o.name, "image"), N = upperS(name);
  PackOpts po{ o.layout, o.order };
  std::vector<std::vector<uint8_t>> packed;
  for (auto& f : frames) {
    auto b = pack(f, po);
    if (o.sizeBytes) { if (f.w > 255 || f.h > 255) R.warn = "Width and height do not fit into one byte each."; std::vector<uint8_t> t; t.push_back(f.w & 255); t.push_back(f.h & 255); t.insert(t.end(), b.begin(), b.end()); b = t; }
    packed.push_back(std::move(b));
  }
  size_t per = packed[0].size();
  for (auto& b : packed) R.bytes.insert(R.bytes.end(), b.begin(), b.end());
  R.perFrame = per;
  bool useWords = o.lang == "c" && o.word16 && o.fmt == "rgb565" && !o.sizeBytes;
  S head = (o.source.empty() ? "" : o.source + ": ") + std::to_string(f0.w) + " \xC3\x97 " + std::to_string(f0.h) + " pixels, " + describe(o.fmt, o);
  S size = (frames.size() > 1 ? std::to_string(frames.size()) + " frames of " + std::to_string(per) + " bytes, " : "") + std::to_string(R.bytes.size()) + " bytes" + (o.sizeBytes ? ", each frame starts with its width and height" : "");
  std::vector<S> L;
  if (o.lang == "py") {
    L = { "# " + head, "# " + size, "import framebuf", "", N + "_WIDTH = " + std::to_string(f0.w), N + "_HEIGHT = " + std::to_string(f0.h) };
    if (frames.size() > 1) L.push_back(N + "_FRAMES = " + std::to_string(frames.size()));
    auto arr = [&](const std::vector<uint8_t>& b, const S& ind) { std::vector<S> a = { ind + "bytearray((" }; auto ls = lines(b, o.perLine, o.upper, 2, ind + "    "); a.insert(a.end(), ls.begin(), ls.end()); a.push_back(ind + "))"); return a; };
    if (frames.size() == 1) { auto a = arr(packed[0], ""); a[0] = N + " = " + a[0]; L.insert(L.end(), a.begin(), a.end()); }
    else {
      L.push_back(N + " = [");
      for (size_t i = 0; i < packed.size(); i++) { auto a = arr(packed[i], "    "); a.back() += ","; a[0] += "  # frame " + std::to_string(i + 1); L.insert(L.end(), a.begin(), a.end()); }
      L.push_back("]");
    }
    S fb = o.fmt == "mono" ? (o.layout == "vlsb" ? "MONO_VLSB" : o.layout == "hmsb" ? "MONO_HLSB" : "MONO_HMSB") : o.fmt == "grey4" ? "GS4_HMSB" : (o.fmt == "rgb565" && o.order == "le") ? "RGB565" : "";
    L.push_back("");
    if (o.sizeBytes) L.push_back("# The first two bytes of every frame are its width and height; start the frame buffer after them.");
    else if (!fb.empty()) L.push_back("fb = framebuf.FrameBuffer(" + N + (frames.size() > 1 ? "[0]" : "") + ", " + N + "_WIDTH, " + N + "_HEIGHT, framebuf." + fb + ")");
    else if (o.fmt == "rgb565") L.push_back("# framebuf.RGB565 needs the low byte first: choose that byte order to use it with framebuf.");
    else L.push_back("# framebuf has no format for this; send the bytes to the display as they are.");
    R.text = joinL(L); return R;
  }
  L = { "// " + head, "// " + size, "#include <stdint.h>" };
  if (o.progmem) L.push_back("#include <avr/pgmspace.h>   // PROGMEM: AVR keeps the data in flash; other cores ignore it");
  L.push_back(""); L.push_back("#define " + N + "_WIDTH  " + std::to_string(f0.w)); L.push_back("#define " + N + "_HEIGHT " + std::to_string(f0.h));
  if (frames.size() > 1) L.push_back("#define " + N + "_FRAMES " + std::to_string(frames.size()));
  S type = useWords ? "uint16_t" : "uint8_t", pm = o.progmem ? " PROGMEM" : ""; int digits = useWords ? 4 : 2;
  if (useWords) L.push_back("// 16-bit words as they lie in the memory of a little-endian controller");
  L.push_back("");
  auto add = [&](const std::vector<uint8_t>& b, const S& ind) { auto ls = useWords ? lines(words(b), o.perLine, o.upper, digits, ind) : lines(b, o.perLine, o.upper, digits, ind); L.insert(L.end(), ls.begin(), ls.end()); };
  if (frames.size() == 1) { L.push_back("const " + type + " " + name + "[]" + pm + " = {"); add(packed[0], "  "); L.push_back("};"); }
  else {
    L.push_back("const " + type + " " + name + "[" + N + "_FRAMES][" + std::to_string(useWords ? per / 2 : per) + "]" + pm + " = {");
    for (size_t i = 0; i < packed.size(); i++) { L.push_back("  { // frame " + std::to_string(i + 1)); add(packed[i], "    "); L.push_back(S("  }") + (i < packed.size() - 1 ? "," : "")); }
    L.push_back("};");
  }
  R.text = joinL(L); return R;
}
static std::vector<uint8_t> packGfx(const Glyph& g) { size_t n = (size_t)g.w * g.h; std::vector<uint8_t> o((n + 7) / 8, 0); for (size_t i = 0; i < n; i++) if (g.bits[i]) o[i >> 3] |= 0x80 >> (i & 7); return o; }
static S padStart(const S& s, size_t n) { return s.size() >= n ? s : S(n - s.size(), ' ') + s; }
static S jsonStr(const std::vector<uint32_t>& codes) {
  S r = "\"";
  for (uint32_t c : codes) { if (c == '"') r += "\\\""; else if (c == '\\') r += "\\\\"; else if (c < 32) { char b[8]; snprintf(b, sizeof b, "\\u%04x", c); r += b; } else r += toUtf8(c); }
  return r + "\"";
}
Output font(const std::vector<Glyph>& gl, const ExportOpts& o) {
  Output R; S name = ident(o.name, "font"), N = upperS(name), pm = o.progmem ? " PROGMEM" : "";
  if (gl.empty()) { R.warn = "No characters."; return R; }
  std::vector<uint32_t> cs; for (auto& g : gl) cs.push_back(g.code);
  bool contiguous = true; for (size_t i = 1; i < cs.size(); i++) if (cs[i] != cs[i - 1] + 1) contiguous = false;
  std::vector<S> L;
  if (o.mode == "gfx") {
    uint32_t first = *std::min_element(cs.begin(), cs.end()), last = *std::max_element(cs.begin(), cs.end());
    std::map<uint32_t, const Glyph*> by; for (auto& g : gl) by[g.code] = &g;
    std::vector<uint8_t> bm; struct T { Glyph g; size_t off; bool missing; }; std::vector<T> tab;
    for (uint32_t c = first; c <= last; c++) {
      Glyph g = by.count(c) ? *by[c] : Glyph{ c, 0, 0, {}, 0, 0, 0 };
      auto b = packGfx(g);
      tab.push_back({ g, bm.size(), !by.count(c) });
      bm.insert(bm.end(), b.begin(), b.end());
      if (g.w > 255 || g.h > 255 || g.adv > 255 || g.xOff < -128 || g.xOff > 127 || g.yOff < -128 || g.yOff > 127) R.warn = "Some glyphs are too large for the GFX glyph table (8-bit values).";
    }
    if (bm.size() > 65535) R.warn = "The bitmap is larger than 64 KB, more than a GFX font can address.";
    L = { "// " + o.fontName + ", Adafruit GFX font, characters " + charNote(first) + " \xE2\x80\xA6 " + charNote(last) + (contiguous ? "" : " (missing ones are empty)"),
          "// " + std::to_string(bm.size()) + " bytes of bitmaps and a glyph table of " + std::to_string(tab.size()) + " characters (7 bytes each on AVR, 8 on 32-bit controllers)",
          "// Use: #include \"" + name + ".h\" and display.setFont(&" + name + ");", "#include <Adafruit_GFX.h>", "" };
    L.push_back("const uint8_t " + name + "Bitmaps[]" + pm + " = {");
    auto ls = lines(bm, o.perLine, o.upper, 2, "  "); L.insert(L.end(), ls.begin(), ls.end());
    L.push_back("};"); L.push_back(""); L.push_back("const GFXglyph " + name + "Glyphs[]" + pm + " = {"); L.push_back("  // offset, width, height, xAdvance, xOffset, yOffset");
    for (size_t i = 0; i < tab.size(); i++) {
      auto& t = tab[i]; long vals[6] = { (long)t.off, t.g.w, t.g.h, t.g.adv, t.g.xOff, t.g.yOff };
      S cells; for (int j = 0; j < 6; j++) { if (j) cells += ","; cells += padStart(std::to_string(vals[j]), j ? 4 : 6); }
      L.push_back("  {" + cells + " }" + (i < tab.size() - 1 ? "," : " ") + "  // " + charNote(t.g.code) + (t.missing ? " (not in the selection)" : ""));
    }
    L.push_back("};"); L.push_back(""); L.push_back("const GFXfont " + name + pm + " = {");
    L.push_back("  (uint8_t *)" + name + "Bitmaps, (GFXglyph *)" + name + "Glyphs, " + hexs(first, 2, true) + ", " + hexs(last, 2, true) + ", " + std::to_string(o.yAdvance));
    L.push_back("};");
    R.text = joinL(L); R.bytes = bm; return R;
  }
  int w = gl[0].w, h = gl[0].h;
  std::vector<std::vector<uint8_t>> packed;
  for (auto& g : gl) { Frame f; f.w = g.w; f.h = g.h; f.fmt = "mono"; f.v.assign(g.bits.begin(), g.bits.end()); packed.push_back(pack(f, { o.layout, "be" })); }
  size_t per = packed[0].size();
  for (auto& b : packed) R.bytes.insert(R.bytes.end(), b.begin(), b.end());
  S how = o.layout == "vlsb" ? "vertical bytes (bit 0 at the top), " + S(h > 8 ? "page by page: the top 8 rows of all columns first, " : "") + std::to_string(per) + " bytes per character"
                             : "horizontal bytes (bit 7 at the left), row by row, " + std::to_string(per) + " bytes per character";
  S c0 = o.lang == "py" ? "# " : "// ";
  L.push_back(c0 + o.fontName + ", " + std::to_string(gl.size()) + " characters" + (contiguous ? " " + charNote(cs[0]) + " \xE2\x80\xA6 " + charNote(cs.back()) : "") + ", cell " + std::to_string(w) + " \xC3\x97 " + std::to_string(h) + " pixels");
  L.push_back(c0 + how + ", " + std::to_string(R.bytes.size()) + " bytes");
  int linePer = per <= 24 ? (int)per : o.perLine;
  if (o.lang == "py") {
    L.push_back(N + "_WIDTH = " + std::to_string(w)); L.push_back(N + "_HEIGHT = " + std::to_string(h));
    if (contiguous) { L.push_back(N + "_FIRST = " + std::to_string(cs[0])); L.push_back(N + "_LAST = " + std::to_string(cs.back())); }
    else L.push_back(N + "_CHARS = " + jsonStr(cs));
    L.push_back(N + " = bytearray((");
    for (size_t i = 0; i < packed.size(); i++) { auto ls = lines(packed[i], linePer, o.upper, 2, "    "); ls.back() += S(i < packed.size() - 1 ? "," : "") + "  # " + charNote(gl[i].code); L.insert(L.end(), ls.begin(), ls.end()); }
    L.push_back("))"); L.push_back("# character c starts at " + (contiguous ? "(ord(c) - " + N + "_FIRST) * " + std::to_string(per) : N + "_CHARS.index(c) * " + std::to_string(per)));
    R.text = joinL(L); return R;
  }
  L.push_back("#include <stdint.h>");
  if (o.progmem) L.push_back("#include <avr/pgmspace.h>");
  L.push_back(""); L.push_back("#define " + N + "_WIDTH  " + std::to_string(w)); L.push_back("#define " + N + "_HEIGHT " + std::to_string(h));
  if (contiguous) { L.push_back("#define " + N + "_FIRST  " + std::to_string(cs[0]) + "    // character c starts at (c - " + N + "_FIRST) * " + std::to_string(per)); L.push_back("#define " + N + "_LAST   " + std::to_string(cs.back())); }
  else {
    bool big = false; for (auto c : cs) if (c > 255) big = true;
    L.push_back("#define " + N + "_COUNT  " + std::to_string(cs.size())); L.push_back("// the characters in the order of the font");
    L.push_back(S("const ") + (big ? "uint16_t" : "uint8_t") + " " + name + "_codes[]" + pm + " = {");
    auto ls = lines(cs, 16, o.upper, big ? 4 : 2, "  "); L.insert(L.end(), ls.begin(), ls.end()); L.push_back("};");
  }
  L.push_back(""); L.push_back("const uint8_t " + name + "[]" + pm + " = {");
  for (size_t i = 0; i < packed.size(); i++) { auto ls = lines(packed[i], linePer, o.upper, 2, "  "); ls.back() += S(i < packed.size() - 1 ? "," : " ") + "  // " + charNote(gl[i].code); L.insert(L.end(), ls.begin(), ls.end()); }
  L.push_back("};");
  R.text = joinL(L); return R;
}
S hexdump(const std::vector<uint8_t>& b) {
  std::vector<S> L = { "// Binary file, " + std::to_string(b.size()) + " bytes. The saved file holds the bytes themselves; this is a look at them.", "" };
  size_t mx = std::min(b.size(), (size_t)16 * 400);
  for (size_t i = 0; i < mx; i += 16) {
    char off[16]; snprintf(off, sizeof off, "%06zx", i);
    S hx, as;
    for (size_t j = i; j < std::min(b.size(), i + 16); j++) { char t[4]; snprintf(t, sizeof t, "%02x", b[j]); if (j > i) hx += " "; hx += t; as += (b[j] >= 32 && b[j] < 127) ? (char)b[j] : '.'; }
    while (hx.size() < 48) hx += ' ';
    L.push_back(S(off) + "  " + hx + "  " + as);
  }
  if (b.size() > mx) L.push_back("\xE2\x80\xA6");
  (void)thou;
  return joinL(L);
}

}  // namespace dc
