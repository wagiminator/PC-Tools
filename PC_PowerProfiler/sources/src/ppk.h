// Power Profiler: the Nordic Power Profiler Kit II over USB serial, a simulator that sends the same bytes,
// and the recording with its pyramid of block summaries (port of ppk2.js and store.js)
#pragma once
#include <string>
#include <vector>
#include <map>
#include <mutex>
#include <thread>
#include <atomic>
#include <functional>
#include <cstdint>
#include <cmath>
#include "serial.h"
#include <memory>

namespace pp {
typedef std::string S;
const int RATE = 100000;
const double ADC_MULT = 1.8 / 163840;
const int VID = 0x1915, PID = 0xC00A;

struct Mod { double r[5], gs[5], gi[5], o[5], s[5], i[5], ug[5]; };
std::map<S, S> parseMeta(const S& text);
Mod modifiersOf(const std::map<S, S>& meta);

struct Parser {
  Mod mod; double vdd = 3.3;
  std::vector<uint8_t> rest;
  int expect = -1; long lost = 0;
  double avg = NAN, avg4 = NAN; int prevRange = -1, after = 0, inRange = 0;
  bool haveAvg = false;
  void reset();
  double current(int range, double adc);
  // bytes → current (A, NaN for lost samples) and logic bits
  void feed(const uint8_t* p, size_t n, std::vector<float>& cur, std::vector<uint8_t>& bits);
};

// the byte stream: the serial port or the simulator
struct Wire {
  virtual ~Wire() {}
  virtual bool write(const std::vector<uint8_t>& b) = 0;
  virtual int read(uint8_t* buf, int n, int timeoutMs) = 0;   // -1: gone
  virtual void close() = 0;
  virtual bool simulated() const { return false; }
};
struct SerialWire : Wire {
  serial::Port port;
  bool open(const S& path, S& err) { return port.open(path, 115200, err); }
  bool write(const std::vector<uint8_t>& b) override { return port.write(b.data(), b.size()); }
  int read(uint8_t* buf, int n, int t) override { return port.read(buf, n, t); }
  void close() override { port.close(); }
};
struct SimWire : Wire {
  SimWire();
  ~SimWire() { close(); }
  bool write(const std::vector<uint8_t>& b) override;
  int read(uint8_t* buf, int n, int timeoutMs) override;
  void close() override { closed = true; }
  bool simulated() const override { return true; }
 private:
  void model(double t, double& i, int& bits) const;
  void generate();
  std::mutex mu; std::vector<uint8_t> out;
  int mode = 2, mv = 3300; bool dut = false, on = false, closed = false;
  long long t = 0; int cnt = 0; double last = 0;
  std::map<S, double> meta;
  double metaAt = -1;
};

// the device: a reader thread decodes the samples; the UI takes them with take()
struct PPK2 {
  std::unique_ptr<Wire> wire;
  std::map<S, S> meta; Mod mod; Parser parser;
  S mode = "source"; int mv = 3300; bool dut = false;
  std::atomic<bool> running{ false }, closed{ false }, gone{ false };
  std::thread th; std::mutex mu;
  std::vector<float> cur; std::vector<uint8_t> bits; long lostNew = 0;
  bool open(std::unique_ptr<Wire> w, S& err);   // blocking (reads the calibration)
  void send(std::vector<uint8_t> b) { if (wire && !closed) wire->write(b); }
  void setMode(const S& m);
  void setVoltage(int mv);
  void setDut(bool on);
  void start();
  void stop();
  void close();
  void take(std::vector<float>& c, std::vector<uint8_t>& b, long& lost);
  ~PPK2() { close(); }
};

// the recording
struct Store {
  static constexpr int CH = 1 << 16, B0 = 32, F = 8;
  struct Level {
    long long bs;
    std::vector<float> mn, mx; std::vector<double> sum; std::vector<uint32_t> cnt; std::vector<uint8_t> orv, andv;
    int k = 0; double lo = INFINITY, hi = -INFINITY, s = 0; uint32_t c = 0; uint8_t o = 0, a = 255; bool any = false;
    void reset() { k = 0; lo = INFINITY; hi = -INFINITY; s = 0; c = 0; o = 0; a = 255; any = false; }
  };
  double rate; long long max; long long n = 0, lost = 0;
  std::vector<std::vector<float>> cur; std::vector<std::vector<uint8_t>> bits;
  std::vector<Level> levels;
  double vdd = 3.3; S mode = "source"; S date;
  Store(double rate, long long max);
  bool push(float v, uint8_t b);
  float at(long long i) const { return cur[i >> 16][i & (CH - 1)]; }
  uint8_t bitsAt(long long i) const { return bits[i >> 16][i & (CH - 1)]; }
  double duration() const { return n / rate; }
  struct Range { double min, max, sum; long long cnt; uint8_t orv, andv; bool any; };
  Range range(long long s0, long long s1) const;
 private:
  void cascade(size_t k);
};
}
