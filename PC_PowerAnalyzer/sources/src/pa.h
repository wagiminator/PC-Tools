// Power Analyzer: the test programs, the line link to the analyzer and the simulated analyzer
#pragma once
#include <string>
#include <vector>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>
#include <functional>
#include <cmath>
#include "serial.h"
#include <utility>

namespace pa {
typedef std::string S;
typedef std::vector<double> Row;

struct Param { const char* id; const char* name; const char* unit; int min, max, def; };
struct Axis { int c; const char* label; const char* unit; double scale; bool time = false; };
struct Series { int c; const char* label; const char* unit; double scale; unsigned color; bool right = false, zero = false; double max = NAN; };
struct Wiring { const char* test; const char* out; const char* in; bool cal; };
struct Test {
  const char* id; char cmd; const char* name; const char* shortName; bool stop;
  const char* info; std::vector<Param> params; std::vector<const char*> cols;
  Axis x; std::vector<Series> y; Wiring wiring; const char* duration;
  std::function<std::vector<std::pair<S, S>>(const std::vector<Row>&)> summary;
  int keyResult;
};
const std::vector<Test>& tests();
const Test* test(const S& idOrCmd);
S fmtV(double mv); S fmtA(double ma); S fmtW(double mw); S fmtDur(double s);

// lines from the analyzer (serial port or simulator), read by one worker thread
struct Link {
  virtual ~Link() {}
  virtual bool send(const S& s) = 0;
  virtual void close() = 0;
  bool line(S& out, int timeoutMs);    // false after the timeout or when the link is gone
  void flush();
  bool dead() const { return gone; }
 protected:
  void push(const S& l);
  void feed(const char* p, size_t n);   // bytes in, lines out
  std::mutex mu; std::condition_variable cv; std::deque<S> lines; S part; std::atomic<bool> gone{ false };
};
struct SerialLink : Link {
  serial::Port port; std::thread th; std::atomic<bool> run{ false }; std::mutex wmu;
  bool open(const S& path, S& err);
  bool send(const S& s) override;
  void close() override;
  ~SerialLink() { close(); }
};
struct SimLink : Link {
  SimLink();
  ~SimLink() { close(); }
  bool send(const S& s) override;
  void close() override;
 private:
  void loop();
  void exec(const S& line);
  void out(const S& s) { push(s); }
  std::thread th; std::mutex qmu; std::condition_variable qcv; std::deque<S> cmds; std::atomic<bool> run{ true }, stop{ false }, busy{ false };
  double load = 0;
};
}
