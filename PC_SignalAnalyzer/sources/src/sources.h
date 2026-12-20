// Signal Analyzer: where samples come from (port of sources.js)
//   Pico:  Raspberry Pi Pico with sigrok-pico, or the CH32X033 board, over USB serial
//   FX2:   the "24 MHz 8 channel" logic analyzers with a Cypress FX2 (fx2lafw firmware, libusb)
//   Sound: the microphone or line input (SDL3 audio recording)
#pragma once
#include "sa.h"
#include "serial.h"
#include "usb.h"
#include <atomic>
#include <utility>

struct SDL_AudioStream;

namespace sa {

struct Trig { char kind = 0; int bit = 0; int index = 0; S type; float level = 0; };   // kind 'd', 'a' or 0 (none)
struct CapCfg { double rate; long long n; int digital; std::vector<int> analog; Trig trig; double pre; };
struct CapResult { std::shared_ptr<Capture> capture; S warn, err; bool noTrigger = false; };
typedef std::function<void(const S&)> Status;

struct Recorder {
  long long n, count = 0, seen = 0, pre = 0, at = -1; int wb; bool hasWords; size_t na;
  std::vector<uint8_t> W; std::vector<std::vector<float>> A;
  Trig trig; bool fired; int prevD = -1; float prevA = NAN;
  std::vector<uint32_t> rW; std::vector<std::vector<float>> rA;
  Recorder(long long n, int wordBytes, bool words, size_t analog, const Trig& t, double pre);
  bool done() const { return count >= n; }
  // len samples: words (may be null) and analog channels
  bool push(const uint32_t* words, const std::vector<const float*>& analog, size_t len);
  std::shared_ptr<Capture> capture(double rate, const std::vector<DigitalSpec>& digital, const std::vector<AnalogSpec>& analog, const S& source);
};

struct Source {
  virtual ~Source() {}
  virtual S name() const = 0;
  virtual bool connected() const = 0;
  virtual std::vector<double> rates(int digital, const std::vector<int>& analog) const = 0;
  virtual double maxSamples() const = 0;
  virtual void channels(std::vector<DigitalSpec>& d, std::vector<AnalogSpec>& a) const = 0;
  virtual CapResult capture(const CapCfg& cfg, Status status, std::atomic<bool>& stop) = 0;
  virtual void disconnect() = 0;
};

struct Pico : Source {
  serial::Port port; bool ch32 = false; std::vector<S> names;
  struct Info { int analog = 3, asize = 1, digital = 21; S version; } info; bool haveInfo = false;
  std::vector<uint8_t> rx;
  bool connect(const S& path, int vid, int pid, Status status, S& text, S& err);
  S name() const override { return "Raspberry Pi Pico or CH32X033 board"; }
  bool connected() const override { return port.isOpen(); }
  std::vector<double> rates(int digital, const std::vector<int>& analog) const override;
  double maxSamples() const override { return 10e6; }
  void channels(std::vector<DigitalSpec>& d, std::vector<AnalogSpec>& a) const override;
  CapResult capture(const CapCfg& cfg, Status status, std::atomic<bool>& stop) override;
  void disconnect() override { port.close(); haveInfo = false; }
 private:
  void write(const S& s) { port.write(s); }
  void flush() { rx.clear(); uint8_t b[4096]; while (port.read(b, sizeof b, 0) > 0) {} }
  S readFor(int ms, size_t count = 0);
  bool ack(const S& cmd, S& err);
};

struct FX2 : Source {
  struct Prof { int vid, pid; const char* fw; const char* name; bool wide; };
  static const std::vector<Prof> IDS;
  usb::Handle h; const Prof* prof = nullptr;
  bool connect(const S& fwDir, Status status, S& text, S& err);
  S name() const override { return "FX2 logic analyzer"; }
  bool connected() const override { return h.isOpen(); }
  std::vector<double> rates(int digital, const std::vector<int>& analog) const override;
  double maxSamples() const override { return 100e6; }
  void channels(std::vector<DigitalSpec>& d, std::vector<AnalogSpec>& a) const override;
  CapResult capture(const CapCfg& cfg, Status status, std::atomic<bool>& stop) override;
  void disconnect() override { h.close(); }
};

struct Sound : Source {
  SDL_AudioStream* stream = nullptr; unsigned dev = 0; double rate = 48000; bool stereo = true;
  bool connect(unsigned deviceId, int wantRate, S& text, S& err);
  static std::vector<std::pair<unsigned, S>> devices();
  S name() const override { return "Sound card"; }
  bool connected() const override { return stream != nullptr; }
  std::vector<double> rates(int, const std::vector<int>&) const override { return { rate }; }
  double maxSamples() const override { return 20e6; }
  void channels(std::vector<DigitalSpec>& d, std::vector<AnalogSpec>& a) const override;
  CapResult capture(const CapCfg& cfg, Status status, std::atomic<bool>& stop) override;
  void disconnect() override;
};

}  // namespace sa
