// Signal Analyzer: captures, channels and fast queries over millions of samples (port of capture.js),
// protocol decoders (decoders.js), files (files.js) and demo signals (demo.js).
#pragma once
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <functional>
#include <cstdint>
#include <cmath>
#include <utility>

namespace sa {
typedef std::string S;

// digital words: bit i of every word is one channel; a pyramid of AND/OR block summaries
struct WordStore {
  std::vector<uint8_t> raw; int bytes = 1; size_t n = 0;
  struct Level { size_t bs; std::vector<uint32_t> andv, orv; };
  std::vector<Level> levels;
  std::map<int, std::vector<int32_t>> cache;
  WordStore(std::vector<uint8_t> data, int bytesPerWord);
  uint32_t at(size_t i) const {
    switch (bytes) { case 1: return raw[i]; case 2: return raw[2 * i] | raw[2 * i + 1] << 8; default: return raw[4 * i] | raw[4 * i + 1] << 8 | raw[4 * i + 2] << 16 | (uint32_t)raw[4 * i + 3] << 24; }
  }
  void range(long long s0, long long s1, uint32_t& a, uint32_t& o) const;
  const std::vector<int32_t>& edges(int bit);
 private:
  void build();
};
struct AnalogStore {
  std::vector<float> data; size_t n = 0; float min = 0, max = 0;
  struct Level { size_t bs; std::vector<float> mn, mx; };
  std::vector<Level> levels;
  explicit AnalogStore(std::vector<float> d);
  void range(long long s0, long long s1, float& lo, float& hi) const;
};

struct Channel {
  S id, name; char kind = 'd';             // 'd' digital, 'a' analog
  std::shared_ptr<WordStore> ws; int bit = 0;
  std::shared_ptr<AnalogStore> as; S unit;
  unsigned color = 0xffffff; bool visible = true;
  bool hasFixed = false; float fixedMin = 0, fixedMax = 0;
  S from; float level = 0, hyst = 0;       // digital from analog with a threshold
};
extern const unsigned COLOURS[10], ANALOG_COLOURS[8];

struct DigitalSpec { S id, name; int bit; };
struct AnalogSpec { S id, name; std::vector<float> data; S unit; bool hasFixed = false; float fixedMin = 0, fixedMax = 0; };
struct Capture {
  double rate = 1; size_t n = 0; long long trigger = -1; S source, date;
  std::vector<Channel> channels;
  // words: n words of bytesPerWord bytes (little endian)
  Capture(double rate, size_t n, std::vector<uint8_t> words, int bytesPerWord, const std::vector<DigitalSpec>& digital,
          std::vector<AnalogSpec> analog, long long trigger, const S& source);
  Channel* channel(const S& id);
  double duration() const { return n / rate; }
  int bitAt(const Channel& c, long long s) const { if (s < 0) s = 0; else if (s >= (long long)n) s = n - 1; return (c.ws->at((size_t)s) >> c.bit) & 1; }
  Channel* addThreshold(const S& aid, float level, float hyst);
  void removeChannel(const S& id);
};

// what decoders see
struct Signal {
  Capture* cap;
  double rate() const { return cap->rate; }
  long long n() const { return (long long)cap->n; }
  bool has(const S& id) const { Channel* c = cap->channel(id); return c && c->kind == 'd'; }
  const std::vector<int32_t>& edges(const S& id) const { Channel* c = cap->channel(id); return c->ws->edges(c->bit); }
  int at(const S& id, long long s) const { return cap->bitAt(*cap->channel(id), s); }
};
struct Ann { long long s, e; S t, sh; int k = 0; int col = -1; };   // col: 0xRRGGBB swatch or -1
struct Result { std::vector<std::vector<Ann>> rows; std::vector<Ann> list; std::vector<S> log; };
struct DecCh { const char* id; const char* name; bool opt; };
struct DecOpt { const char* id; const char* name; char type; std::vector<std::pair<S, S>> list; S def; };   // type 's' select, 'c' combo, 'k' check
struct Decoder {
  const char* id; const char* name; const char* shortName; const char* info;
  std::vector<DecCh> ch; std::vector<DecOpt> opts; std::vector<const char*> rows;
  std::function<Result(const Signal&, const std::map<S, S>&, const std::map<S, S>&)> run;
};
const std::vector<Decoder>& decoders();
const Decoder* decoderById(const S& id);
std::map<S, S> decoderDefaults(const Decoder& d);

// files
std::shared_ptr<Capture> readFile(const S& path, S& err);
bool writeSr(const Capture& c, std::vector<uint8_t>& out, S& err);
bool writeVcd(Capture& c, S& out, S& err);
bool writeCsv(Capture& c, S& out, S& err);

// demos: a capture and the decoders that read it
struct DemoDec { S type; std::map<S, S> ch, opts; };
struct Demo { const char* id; const char* name; };
extern const std::vector<Demo> DEMOS;
std::shared_ptr<Capture> makeDemo(const S& id, std::vector<DemoDec>& decs);

size_t lowerBound(const std::vector<int32_t>& a, long long v, size_t lo = 0, size_t hi = (size_t)-1);
S fmtTime(double t, int digits = -1);
S fmtFreq(double f);
S fmtRate(double r);
S grouped(long long n);
}
