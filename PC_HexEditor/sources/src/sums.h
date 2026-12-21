// Hex Editor: checksums of byte pieces (CRC-32, CRC-16, CRC-8, sums, XOR, SHA-256)
#pragma once
#include <cstdint>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace hx {

struct Sums {
  uint32_t crc32 = 0xFFFFFFFF, add = 0; uint16_t ccitt = 0xFFFF, modbus = 0xFFFF; uint8_t c8 = 0, x = 0; uint64_t len = 0;
  void update(const uint8_t* d, size_t n) {
    static uint32_t T[256]; static bool init = false;
    if (!init) { for (uint32_t i = 0; i < 256; i++) { uint32_t c = i; for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320 ^ (c >> 1) : c >> 1; T[i] = c; } init = true; }
    for (size_t i = 0; i < n; i++) {
      uint8_t v = d[i];
      crc32 = T[(crc32 ^ v) & 255] ^ (crc32 >> 8);
      ccitt ^= v << 8; for (int k = 0; k < 8; k++) ccitt = ccitt & 0x8000 ? (uint16_t)((ccitt << 1) ^ 0x1021) : (uint16_t)(ccitt << 1);
      modbus ^= v; for (int k = 0; k < 8; k++) modbus = modbus & 1 ? (uint16_t)((modbus >> 1) ^ 0xA001) : (uint16_t)(modbus >> 1);
      c8 ^= v; for (int k = 0; k < 8; k++) c8 = c8 & 0x80 ? (uint8_t)((c8 << 1) ^ 0x07) : (uint8_t)(c8 << 1);
      add += v; x ^= v;
    }
    len += n;
  }
  uint32_t crc() const { return crc32 ^ 0xFFFFFFFF; }
};

struct Sha256 {
  uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
  uint64_t n = 0; uint8_t b[64]; size_t bl = 0;
  static uint32_t r(uint32_t x, int k) { return x >> k | x << (32 - k); }
  void block(const uint8_t* p) {
    static const uint32_t K[64] = { 0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
      0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d,
      0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
      0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
      0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2 };
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = (uint32_t)p[4 * i] << 24 | p[4 * i + 1] << 16 | p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (r(w[i - 15], 7) ^ r(w[i - 15], 18) ^ (w[i - 15] >> 3)) + w[i - 7] + (r(w[i - 2], 17) ^ r(w[i - 2], 19) ^ (w[i - 2] >> 10));
    uint32_t a = h[0], b2 = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], hh = h[7];
    for (int i = 0; i < 64; i++) {
      uint32_t t1 = hh + (r(e, 6) ^ r(e, 11) ^ r(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i], t2 = (r(a, 2) ^ r(a, 13) ^ r(a, 22)) + ((a & b2) ^ (a & c) ^ (b2 & c));
      hh = g; g = f; f = e; e = d + t1; d = c; c = b2; b2 = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b2; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  void update(const uint8_t* p, size_t l) {
    n += l;
    if (bl) { size_t k = std::min(l, 64 - bl); memcpy(b + bl, p, k); bl += k; p += k; l -= k; if (bl == 64) { block(b); bl = 0; } }
    while (l >= 64) { block(p); p += 64; l -= 64; }
    if (l) { memcpy(b, p, l); bl = l; }
  }
  std::string hex() {
    uint64_t bits = n * 8; uint8_t pad = 0x80, z = 0; update(&pad, 1); while (bl != 56) update(&z, 1);
    uint8_t L[8]; for (int i = 0; i < 8; i++) L[i] = (uint8_t)(bits >> (56 - 8 * i)); update(L, 8);
    char s[65]; for (int i = 0; i < 8; i++) snprintf(s + 8 * i, 9, "%08x", h[i]); return std::string(s, 64);
  }
};

}  // namespace hx
