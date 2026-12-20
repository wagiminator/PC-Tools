#include "sa.h"
#include "num.h"
#include <algorithm>
#include <cstring>
#include <utility>

namespace sa {

static const size_t B0 = 16, F = 4;
const unsigned COLOURS[10] = { 0x9aa4b2, 0xb5763c, 0xe5484d, 0xf08c2e, 0xf2d03b, 0x3fb950, 0x4c9aff, 0xb48cf2, 0xc5c8d0, 0xf5f7fa };
const unsigned ANALOG_COLOURS[8] = { 0xff7eb6, 0x56d4dd, 0xffb86b, 0xa5e075, 0x9db4ff, 0xff9b8f, 0xe6c07b, 0xc3a6ff };

// ================================================================ digital words
WordStore::WordStore(std::vector<uint8_t> d, int b) : raw(std::move(d)), bytes(b) { n = raw.size() / bytes; build(); }
void WordStore::build() {
  levels.clear(); cache.clear();
  size_t bs = B0, cnt = (n + bs - 1) / bs, i = 0;
  if (!cnt) return;
  Level L{ bs, std::vector<uint32_t>(cnt), std::vector<uint32_t>(cnt) };
  for (size_t b = 0; b < cnt; b++) {
    size_t e = std::min(n, i + bs); uint32_t a = at(i), o = a;
    for (i++; i < e; i++) { uint32_t v = at(i); a &= v; o |= v; }
    L.andv[b] = a; L.orv[b] = o;
  }
  levels.push_back(std::move(L));
  while (cnt > 4) {
    const Level& P = levels.back(); size_t c2 = (cnt + F - 1) / F;
    Level U{ P.bs * F, std::vector<uint32_t>(c2), std::vector<uint32_t>(c2) };
    for (size_t b = 0; b < c2; b++) {
      size_t j = b * F, je = std::min(cnt, j + F); uint32_t a = P.andv[j], o = P.orv[j];
      for (j++; j < je; j++) { a &= P.andv[j]; o |= P.orv[j]; }
      U.andv[b] = a; U.orv[b] = o;
    }
    cnt = c2; levels.push_back(std::move(U));
  }
}
void WordStore::range(long long s0, long long s1, uint32_t& a, uint32_t& o) const {
  a = 0xFFFFFFFF; o = 0;
  if (s0 < 0) s0 = 0;
  if (s1 > (long long)n) s1 = n;
  int top = (int)levels.size() - 1;
  while (top >= 0 && (long long)levels[top].bs > s1 - s0) top--;
  while (s0 < s1) {
    int k = top;
    for (; k >= 0; k--) { long long bs = levels[k].bs; if (s0 % bs == 0 && s0 + bs <= s1) break; }
    if (k < 0) { uint32_t v = at((size_t)s0++); a &= v; o |= v; }
    else { const Level& lv = levels[k]; size_t idx = (size_t)(s0 / lv.bs); a &= lv.andv[idx]; o |= lv.orv[idx]; s0 += lv.bs; }
  }
}
const std::vector<int32_t>& WordStore::edges(int bit) {
  auto it = cache.find(bit);
  if (it != cache.end()) return it->second;
  std::vector<int32_t>& out = cache[bit];
  if (!n) return out;
  int prev = (at(0) >> bit) & 1; size_t s = 1;
  while (s < n) {
    if ((s & 15) == 0) {
      bool skipped = false;
      for (int k = (int)levels.size() - 1; k >= 0; k--) {
        const Level& lv = levels[k]; size_t bs = lv.bs;
        if (s % bs || s + bs > n) continue;
        size_t idx = s / bs; int A = (lv.andv[idx] >> bit) & 1, O = (lv.orv[idx] >> bit) & 1;
        if (A == O && A == prev) { s += bs; skipped = true; break; }
      }
      if (skipped) continue;
    }
    int v = (at(s) >> bit) & 1;
    if (v != prev) { out.push_back((int32_t)s); prev = v; }
    s++;
  }
  return out;
}

// ================================================================ analog values
AnalogStore::AnalogStore(std::vector<float> d) : data(std::move(d)) {
  n = data.size();
  size_t bs = B0, cnt = (n + bs - 1) / bs, i = 0;
  min = INFINITY; max = -INFINITY;
  if (!cnt) { min = max = 0; return; }
  Level L{ bs, std::vector<float>(cnt), std::vector<float>(cnt) };
  for (size_t b = 0; b < cnt; b++) {
    size_t e = std::min(n, i + bs); float lo = data[i], hi = lo;
    for (i++; i < e; i++) { float v = data[i]; if (v < lo) lo = v; else if (v > hi) hi = v; }
    L.mn[b] = lo; L.mx[b] = hi; min = std::min(min, lo); max = std::max(max, hi);
  }
  levels.push_back(std::move(L));
  while (cnt > 4) {
    const Level& P = levels.back(); size_t c2 = (cnt + F - 1) / F;
    Level U{ P.bs * F, std::vector<float>(c2), std::vector<float>(c2) };
    for (size_t b = 0; b < c2; b++) {
      size_t j = b * F, je = std::min(cnt, j + F); float lo = P.mn[j], hi = P.mx[j];
      for (j++; j < je; j++) { lo = std::min(lo, P.mn[j]); hi = std::max(hi, P.mx[j]); }
      U.mn[b] = lo; U.mx[b] = hi;
    }
    cnt = c2; levels.push_back(std::move(U));
  }
}
void AnalogStore::range(long long s0, long long s1, float& lo, float& hi) const {
  lo = INFINITY; hi = -INFINITY;
  if (s0 < 0) s0 = 0;
  if (s1 > (long long)n) s1 = n;
  int top = (int)levels.size() - 1;
  while (top >= 0 && (long long)levels[top].bs > s1 - s0) top--;
  while (s0 < s1) {
    int k = top;
    for (; k >= 0; k--) { long long bs = levels[k].bs; if (s0 % bs == 0 && s0 + bs <= s1) break; }
    if (k < 0) { float v = data[(size_t)s0++]; lo = std::min(lo, v); hi = std::max(hi, v); }
    else { const Level& lv = levels[k]; size_t idx = (size_t)(s0 / lv.bs); lo = std::min(lo, lv.mn[idx]); hi = std::max(hi, lv.mx[idx]); s0 += lv.bs; }
  }
}

// ================================================================ the capture
Capture::Capture(double r, size_t nn, std::vector<uint8_t> words, int bpw, const std::vector<DigitalSpec>& digital, std::vector<AnalogSpec> analog, long long trig, const S& src)
  : rate(r), n(nn), trigger(trig), source(src) {
  if (!words.empty() && !digital.empty()) {
    auto ws = std::make_shared<WordStore>(std::move(words), bpw);
    for (size_t i = 0; i < digital.size(); i++) {
      Channel c; c.id = digital[i].id; c.name = digital[i].name.empty() ? c.id : digital[i].name; c.kind = 'd'; c.ws = ws; c.bit = digital[i].bit;
      c.color = COLOURS[c.bit % 10];
      channels.push_back(c);
    }
  }
  for (size_t i = 0; i < analog.size(); i++) {
    Channel c; c.id = analog[i].id; c.name = analog[i].name.empty() ? c.id : analog[i].name; c.kind = 'a';
    c.as = std::make_shared<AnalogStore>(std::move(analog[i].data)); c.unit = analog[i].unit; c.color = ANALOG_COLOURS[i % 8];
    c.hasFixed = analog[i].hasFixed; c.fixedMin = analog[i].fixedMin; c.fixedMax = analog[i].fixedMax;
    channels.push_back(c);
  }
}
Channel* Capture::channel(const S& id) { for (auto& c : channels) if (c.id == id) return &c; return nullptr; }
Channel* Capture::addThreshold(const S& aid, float level, float hyst) {
  Channel* a = channel(aid);
  if (!a || a->kind != 'a') return nullptr;
  const auto& d = a->as->data; size_t nn = d.size();
  std::vector<uint8_t> out(nn);
  float hi = level + hyst / 2, lo = level - hyst / 2; int v = nn && d[0] > level ? 1 : 0;
  for (size_t i = 0; i < nn; i++) { float x = d[i]; if (v) { if (x < lo) v = 0; } else if (x > hi) v = 1; out[i] = (uint8_t)v; }
  Channel ch; ch.id = aid + "~"; ch.name = a->name + " (digital)"; ch.kind = 'd'; ch.ws = std::make_shared<WordStore>(std::move(out), 1); ch.bit = 0;
  ch.color = a->color; ch.from = aid; ch.level = level; ch.hyst = hyst;
  Channel* old = channel(ch.id);
  if (old) { ch.name = old->name; ch.color = old->color; *old = ch; return old; }
  size_t pos = 0; for (size_t i = 0; i < channels.size(); i++) if (channels[i].id == aid) pos = i + 1;
  channels.insert(channels.begin() + pos, ch);
  return &channels[pos];
}
void Capture::removeChannel(const S& id) { for (size_t i = 0; i < channels.size(); i++) if (channels[i].id == id) { channels.erase(channels.begin() + i); return; } }

// ================================================================ helpers
size_t lowerBound(const std::vector<int32_t>& a, long long v, size_t lo, size_t hi) {
  if (hi > a.size()) hi = a.size();
  while (lo < hi) { size_t m = (lo + hi) / 2; if (a[m] < v) lo = m + 1; else hi = m; }
  return lo;
}
static S trimNum(double v, int d) { return num::str(std::stod(num::fixed(v, d))); }
S fmtTime(double t, int digits) {
  if (t == 0) return "0 s";
  static const std::pair<double, const char*> U[] = { { 1, "s" }, { 1e-3, "ms" }, { 1e-6, "\xC2\xB5s" }, { 1e-9, "ns" }, { 1e-12, "ps" } };
  double a = std::fabs(t); auto u = U[4];
  for (auto& x : U) if (a >= x.first * 0.9995) { u = x; break; }
  double v = t / u.first; int d = digits < 0 ? (std::fabs(v) >= 100 ? 1 : std::fabs(v) >= 10 ? 2 : 3) : digits;
  return trimNum(v, d) + " " + u.second;
}
S fmtFreq(double f) {
  if (!std::isfinite(f) || f <= 0) return "\xE2\x80\x93";
  double k = f >= 1e6 ? 1e6 : f >= 1e3 ? 1e3 : 1; const char* u = f >= 1e6 ? "MHz" : f >= 1e3 ? "kHz" : "Hz"; double v = f / k;
  return trimNum(v, v >= 100 ? 1 : v >= 10 ? 2 : 3) + " " + u;
}
S fmtRate(double r) { S s = fmtFreq(r); size_t p = s.find("Hz"); if (p != S::npos) s.replace(p, 2, "S/s"); return s; }
S grouped(long long n) { S s = std::to_string(n), o; int k = 0; for (int i = (int)s.size() - 1; i >= 0; i--) { o.insert(o.begin(), s[i]); if (++k % 3 == 0 && i > 0 && s[i - 1] != '-') o.insert(o.begin(), ','); } return o; }

}  // namespace sa
