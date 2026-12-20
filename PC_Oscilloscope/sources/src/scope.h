// USB Oscilloscope: the Hantek 6022BE/BL family over libusb, a simulator with the same interface,
// acquisition (captures with a software trigger, rolling stream), measurements and spectrum.
// Port of hantek.js and scope.js.
#pragma once
#include <string>
#include <vector>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <atomic>
#include <functional>
#include <cmath>
#include "usb.h"
#include <utility>

namespace osc {
typedef std::string S;

struct Profile { const char* id; const char* name; std::vector<std::pair<int, int>> cold; std::pair<int, int> hot; const char* fw; bool eeprom, dds; };
extern const std::vector<Profile> PROFILES;
extern const double VDIV[8];
extern const int GAIN[2][8];
extern const double SCALE[2][8];
struct RateCode { double rate; int code; };
extern const std::vector<RateCode> RATES;
double maxRate(int channels);
extern const std::vector<int> CAL_FREQS;
int calCode(int f);
extern std::vector<double> TDIV;
const double ROLL_FROM = 0.1;

struct ChSet { bool on = true; int range = 6; int probe = 1; double pos = 1; bool ac = false; };
struct Settings {
  ChSet ch[2];
  double tdiv = 2e-4; int hpos = 50; double rate = 0; int calFreq = 1000;   // rate 0: automatic
  S trigMode = "auto"; int trigSrc = 0; bool trigRise = true; double trigLevel = 1;
  bool xy = false, curOn = false; double curA = -4e-4, curB = 4e-4;
  bool fft = false; int fftCh = 0; double fftSpan = 1; bool light = false;
};
struct Plan {
  int channels; double rate; int n; bool roll; int range[2]; bool ac[2]; int calFreq;
  bool operator==(const Plan& o) const { return channels == o.channels && rate == o.rate && n == o.n && roll == o.roll && range[0] == o.range[0] && range[1] == o.range[1] && ac[0] == o.ac[0] && ac[1] == o.ac[1] && calFreq == o.calFreq; }
};
double rateFor(double tdiv, int channels, double fixed);
Plan plan(const Settings& s);

struct Cal { double ls[2][8], hs[2][8], gain[2][8]; bool hasLs[2][8], hasHs[2][8]; };

// a device: the real scope or the simulator
struct Device {
  virtual ~Device() {}
  virtual S id() const = 0;
  virtual int kind() const { return 0; }    // 0 standard, 1 DDS120
  virtual const Cal* cal() const { return nullptr; }
  virtual bool configure(const Plan& p, S& err) = 0;
  virtual bool capture(int nBytes, std::vector<uint8_t>& out, S& err) = 0;
  virtual bool stream(int chunkBytes, std::function<bool(const uint8_t*, int)> onData, S& err) = 0;
  virtual void close() {}
};
struct Hantek : Device {
  const Profile* prof = nullptr; usb::Handle h; std::unique_ptr<Cal> calib; int knd = 0;
  // finds a scope, loads the firmware if needed; status reports progress
  bool connect(const S& fwDir, std::function<void(const S&)> status, S& info, S& err);
  S id() const override { return prof ? prof->id : ""; }
  int kind() const override { return knd; }
  const Cal* cal() const override { return calib.get(); }
  bool configure(const Plan& p, S& err) override;
  bool capture(int nBytes, std::vector<uint8_t>& out, S& err) override;
  bool stream(int chunkBytes, std::function<bool(const uint8_t*, int)> onData, S& err) override;
  void close() override { uint8_t z = 0; if (h.isOpen()) h.vendorOut(0xE3, 0, 0, &z, 1); h.close(); }
 private:
  bool vendor(int req, int val, S& err);
  void readCalibration();
};
struct Sim : Device {
  Settings s; Plan p{}; double t = 0;
  S id() const override { return "sim"; }
  bool configure(const Plan& pl, S&) override { p = pl; return true; }
  bool capture(int nBytes, std::vector<uint8_t>& out, S& err) override;
  bool stream(int chunkBytes, std::function<bool(const uint8_t*, int)> onData, S& err) override;
  std::atomic<bool>* stopFlag = nullptr;
 private:
  void gen(int n, std::vector<uint8_t>& out);
};

struct Frame {
  double rate = 1; int n = 0, pre = 0; double frac = 0; bool triggered = false, roll = false; int channels = 1, fill = 0;
  std::vector<float> ch[2]; bool has[2] = { false, false }, clip[2] = { false, false };
};
struct Meas { double min, max, pp, mean, rms, acrms, period = NAN, freq = NAN, duty = NAN; };
bool measure(const std::vector<float>& d, double rate, double minPP, Meas& m);
struct Spectrum { std::vector<float> db; double df = 0; double peakF = 0, peakDb = -INFINITY; int n = 0; int ch = 0; };
bool spectrum(const std::vector<float>& d, double rate, Spectrum& sp);

// the acquisition thread
struct Engine {
  std::shared_ptr<Device> dev;
  std::function<Settings()> settings;          // a copy of the current settings (thread safe)
  std::function<void(std::shared_ptr<Frame>)> onFrame;
  std::function<void(const S&)> onState;       // "waiting", "stopped", "single"
  std::function<void(const S&)> onError;
  std::map<S, double> zero;                    // "<dev>:<ch>:<range>" → offset
  std::atomic<bool> running{ false }, dirty{ true };
  std::thread th; bool single = false;
  void start();
  void stop() { running = false; }
  void halt() { running = false; if (th.joinable()) th.join(); }
  ~Engine() { halt(); }
  std::vector<float> volts(const std::vector<uint8_t>& raw, const Plan& p, int c, const Settings& s, bool& clip, size_t from = 0, size_t len = (size_t)-1);
  // blocking helpers for auto set and zero calibration (only while halted)
  bool grab(const Plan& p, int nBytes, std::vector<uint8_t>& raw, S& err);
  bool calibrateZero(std::function<void(int)> progress, std::map<S, double>& out, S& err);
 private:
  void loop();
  bool frame(const Plan& p, const Settings& s, S& err);
  bool roll(const Plan& p, const Settings& s, S& err);
  double findTrigger(const std::vector<float>& d, int a, int b, const Plan& p, const Settings& s);
  bool havePlan = false; Plan cfg{};
};

S fmtV(double v); S fmtT(double t); S fmtF(double f);
}
