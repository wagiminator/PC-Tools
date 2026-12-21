// Serial ports (USB CDC, CH340, CP210x, …) on Linux, Windows and macOS, without extra libraries
#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <cstddef>

namespace serial {

struct PortInfo {
  std::string path;        // /dev/ttyACM0, COM5, /dev/cu.usbmodem1101
  std::string name;        // product name or description for the list
  int vid = -1, pid = -1;  // USB ids (-1: not a USB port)
  std::string serial;      // USB serial number
  std::string label() const;   // "COM5 – USB-SERIAL CH340"
};
std::vector<PortInfo> list();   // USB serial ports present now

// line settings; parity 'N', 'E' or 'O'
struct Config {
  int baud = 115200;
  int dataBits = 8;        // 5 … 8
  char parity = 'N';
  int stopBits = 1;        // 1 or 2
  bool rtscts = false;     // hardware flow control
};
// receive errors reported by the driver (not every driver reports them; macOS: none)
struct LineErrors {
  unsigned frame = 0, parity = 0, overrun = 0, brk = 0;
  bool any() const { return frame || parity || overrun || brk; }
};

struct Port {
  Port() {}
  ~Port() { close(); }
  Port(const Port&) = delete;
  Port& operator=(const Port&) = delete;
  bool open(const std::string& path, int baud, std::string& err) { Config c; c.baud = baud; return open(path, c, err); }
  bool open(const std::string& path, const Config& cfg, std::string& err);
  bool configure(const Config& cfg, std::string& err);   // new settings, the port stays open
  void close();
  bool isOpen() const;
  // up to n bytes; waits at most timeoutMs for the first one. 0 = nothing yet, -1 = port gone
  int read(uint8_t* buf, int n, int timeoutMs);
  bool write(const void* data, size_t n);
  bool write(const std::string& s) { return write(s.data(), s.size()); }
  void setDtrRts(bool dtr, bool rts);
  void purge();            // drop what is waiting in the input buffer
  LineErrors lineErrors(); // errors since the last call
#ifdef _WIN32
  void* h = nullptr; int lastTimeout = -2;
  LineErrors errs_;
#else
  int fd = -1;
  unsigned icount_[4] = { 0, 0, 0, 0 }; bool icountOk_ = false;
#endif
};

}  // namespace serial
