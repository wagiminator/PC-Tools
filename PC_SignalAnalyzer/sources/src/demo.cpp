// Signal Analyzer: demo signals, each with the decoder that reads it (port of demo.js)
#include "sa.h"
#include <cmath>
#include <algorithm>
#include <array>
#include <utility>

namespace sa {

const std::vector<Demo> DEMOS = {
  { "uart", "UART: a Bluetooth module answers" }, { "i2c", "I\xC2\xB2" "C: OLED display and INA219" }, { "spi", "SPI: nRF24L01+ radio" },
  { "onewire", "1-Wire: DS18B20 temperature sensor" }, { "ws2812", "WS2812: eight NeoPixels" }, { "ir", "IR remote control (NEC)" },
  { "iec", "C64 serial bus: LOAD\"$\",8" }, { "analog", "Analog: tone and square wave" } };

namespace {
struct Gen {
  double rate; std::vector<S> names; std::vector<std::vector<std::pair<double, int>>> ev; std::vector<int> lv, init; double t = 0;
  Gen(double r, std::vector<S> n, std::vector<int> idle = {}) : rate(r), names(n), ev(n.size()), lv(n.size(), 1) {
    for (size_t i = 0; i < idle.size() && i < lv.size(); i++) lv[i] = idle[i];
    init = lv;
  }
  void set(int ch, int v) { if (lv[ch] == v) return; lv[ch] = v; ev[ch].push_back({ t, v }); }
  void wait(double sec) { t += sec; }
  std::shared_ptr<Capture> capture(const S& source) {
    size_t n = (size_t)std::ceil(t * rate); int wb = names.size() <= 8 ? 1 : 2;
    std::vector<uint8_t> words(n * wb, 0);
    for (size_t ci = 0; ci < ev.size(); ci++) {
      int v = init[ci]; size_t s = 0; uint32_t m = 1u << ci;
      for (size_t j = 0; j <= ev[ci].size(); j++) {
        size_t at = j < ev[ci].size() ? std::min(n, (size_t)std::llround(ev[ci][j].first * rate)) : n;
        if (v) for (; s < at; s++) { words[s * wb] |= (uint8_t)m; if (wb == 2) words[s * wb + 1] |= (uint8_t)(m >> 8); } else s = std::max(s, at);
        if (j < ev[ci].size()) v = ev[ci][j].second;
      }
    }
    std::vector<DigitalSpec> d; for (size_t i = 0; i < names.size(); i++) d.push_back({ "D" + std::to_string(i), names[i], (int)i });
    return std::make_shared<Capture>(rate, n, std::move(words), wb, d, std::vector<AnalogSpec>(), -1, source);
  }
};
const double us = 1e-6;
std::vector<int> bytes(const S& s) { std::vector<int> o; for (unsigned char c : s) o.push_back(c); return o; }
int crc8(const std::vector<int>& list) {
  int c = 0;
  for (int b : list) for (int i = 0; i < 8; i++) { int mix = (c ^ b) & 1; c >>= 1; if (mix) c ^= 0x8C; b >>= 1; }
  return c;
}
}

std::shared_ptr<Capture> makeDemo(const S& id, std::vector<DemoDec>& decs) {
  decs.clear();
  if (id == "uart") {
    Gen g(2e6, { "TX", "RX" }); double T = 1 / 115200.0;
    auto send = [&](int ch, const std::vector<int>& list) { for (int b : list) { g.set(ch, 0); g.wait(T); for (int i = 0; i < 8; i++) { g.set(ch, (b >> i) & 1); g.wait(T); } g.set(ch, 1); g.wait(T * 1.3); } };
    g.wait(200 * us); send(0, bytes("AT+NAME?\r\n")); g.wait(600 * us); send(1, bytes("+NAME:Signal Analyzer\r\nOK\r\n")); g.wait(300 * us);
    decs.push_back({ "uart", { { "rx", "D1" }, { "tx", "D0" } }, { { "fmt", "ascii" } } });
    return g.capture("Demo: UART");
  }
  if (id == "i2c") {
    Gen g(4e6, { "SCL", "SDA" }); double q = 2.5 * us;
    auto start = [&]() { g.set(1, 1); g.set(0, 1); g.wait(q); g.set(1, 0); g.wait(q); g.set(0, 0); g.wait(q); };
    auto byte = [&](int b, bool ack) { for (int i = 7; i >= -1; i--) { g.set(1, i >= 0 ? (b >> i) & 1 : (ack ? 0 : 1)); g.wait(q); g.set(0, 1); g.wait(2 * q); g.set(0, 0); g.wait(q); } g.set(1, 1); };
    auto stop = [&]() { g.set(1, 0); g.wait(q); g.set(0, 1); g.wait(q); g.set(1, 1); g.wait(4 * q); };
    g.wait(20 * us);
    start(); byte(0x3C << 1, true);
    for (int b : { 0x00, 0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40, 0x8D, 0x14, 0x20, 0x00, 0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xCF, 0xAF }) byte(b, true);
    stop(); g.wait(60 * us);
    start(); byte(0x40 << 1, true); byte(0x02, true);
    g.set(1, 1); g.wait(q); g.set(0, 1); g.wait(q);
    start(); byte((0x40 << 1) | 1, true); byte(0x2E, true); byte(0x7A, false); stop();
    g.wait(40 * us);
    start(); byte(0x50 << 1, false); stop();
    g.wait(30 * us);
    decs.push_back({ "i2c", { { "scl", "D0" }, { "sda", "D1" } }, {} });
    return g.capture("Demo: I\xC2\xB2" "C");
  }
  if (id == "spi") {
    Gen g(8e6, { "CSN", "SCK", "MOSI", "MISO" }, { 1, 0, 0, 0 }); double h = 0.5 * us;
    auto xfer = [&](const std::vector<int>& out, const std::vector<int>& inp) {
      g.set(0, 0); g.wait(2 * us);
      for (size_t k = 0; k < out.size(); k++) {
        int b = out[k], r = k < inp.size() ? inp[k] : 0;
        for (int i = 7; i >= 0; i--) { g.set(2, (b >> i) & 1); g.set(3, (r >> i) & 1); g.wait(h); g.set(1, 1); g.wait(h); g.set(1, 0); }
        g.wait(h);
      }
      g.wait(2 * us); g.set(0, 1); g.set(2, 0); g.set(3, 0); g.wait(10 * us);
    };
    g.wait(5 * us);
    xfer({ 0x00, 0xFF }, { 0x0E, 0x08 }); xfer({ 0x20, 0x0E }, { 0x0E, 0x00 }); xfer({ 0x25, 0x4C }, { 0x0E, 0x00 });
    std::vector<int> pl = { 0xA0 }; for (int c : bytes("Hello")) pl.push_back(c);
    xfer(pl, { 0x0E, 0, 0, 0, 0, 0 }); xfer({ 0xFF }, { 0x2E });
    decs.push_back({ "spi", { { "clk", "D1" }, { "mosi", "D2" }, { "miso", "D3" }, { "cs", "D0" } }, {} });
    return g.capture("Demo: SPI");
  }
  if (id == "onewire") {
    Gen g(1e6, { "DQ" });
    auto reset = [&]() { g.set(0, 0); g.wait(480 * us); g.set(0, 1); g.wait(35 * us); g.set(0, 0); g.wait(120 * us); g.set(0, 1); g.wait(325 * us); };
    auto wbyte = [&](int b) { for (int i = 0; i < 8; i++) { if ((b >> i) & 1) { g.set(0, 0); g.wait(6 * us); g.set(0, 1); g.wait(64 * us); } else { g.set(0, 0); g.wait(60 * us); g.set(0, 1); g.wait(10 * us); } } };
    auto rbyte = [&](int b) { for (int i = 0; i < 8; i++) { g.set(0, 0); g.wait(6 * us); if ((b >> i) & 1) { g.set(0, 1); g.wait(64 * us); } else { g.wait(24 * us); g.set(0, 1); g.wait(40 * us); } } };
    std::vector<int> rom = { 0x28, 0xFF, 0x64, 0x1E, 0x15, 0x21, 0x03 }; rom.push_back(crc8(rom));
    std::vector<int> pad = { 0x91, 0x01, 0x4B, 0x46, 0x7F, 0xFF, 0x0F, 0x10 }; pad.push_back(crc8(pad));
    g.wait(100 * us);
    reset(); wbyte(0xCC); wbyte(0x44);
    g.wait(800 * us);
    reset(); wbyte(0x33); for (int b : rom) rbyte(b);
    g.wait(200 * us);
    reset(); wbyte(0x55); for (int b : rom) wbyte(b); wbyte(0xBE); for (int b : pad) rbyte(b);
    g.wait(300 * us);
    decs.push_back({ "onewire", { { "owr", "D0" } }, {} });
    return g.capture("Demo: 1-Wire");
  }
  if (id == "ws2812") {
    Gen g(8e6, { "DIN" }, { 0 });
    auto frame = [&](const std::vector<std::array<int, 3>>& cols) {
      for (auto& c : cols) {
        int v = (c[1] << 16) | (c[0] << 8) | c[2];
        for (int i = 23; i >= 0; i--) { int one = (v >> i) & 1; g.set(0, 1); g.wait(one ? 0.8 * us : 0.4 * us); g.set(0, 0); g.wait(one ? 0.45 * us : 0.85 * us); }
      }
      g.wait(80 * us);
    };
    auto hsv = [](double h) -> std::array<int, 3> {
      auto f = [&](double n) { double k = std::fmod(n + h / 60, 6); return (int)std::lround(255 * (1 - std::max(0.0, std::min({ k, 4 - k, 1.0 })))); };
      return { f(5), f(3), f(1) };
    };
    g.wait(20 * us);
    std::vector<std::array<int, 3>> a, b;
    for (int i = 0; i < 8; i++) { a.push_back(hsv(i * 45)); b.push_back(hsv(i * 45 + 22)); }
    frame(a); frame(b);
    decs.push_back({ "ws2812", { { "din", "D0" } }, {} });
    return g.capture("Demo: WS2812");
  }
  if (id == "ir") {
    Gen g(1e5, { "IR" });
    auto mark = [&](double t) { g.set(0, 0); g.wait(t * us); g.set(0, 1); };
    auto nec = [&](uint32_t addr, uint32_t cmd) {
      mark(9000); g.wait(4500 * us);
      uint32_t v = addr | ((~addr & 0xFF) << 8) | (cmd << 16) | ((~cmd & 0xFF) << 24);
      for (int i = 0; i < 32; i++) { mark(562); g.wait(((v >> i) & 1 ? 1687 : 562) * us); }
      mark(562);
    };
    g.wait(5e-3); nec(0x00, 0x45); g.wait(40e-3);
    mark(9000); g.wait(2250 * us); mark(562);
    g.wait(30e-3); nec(0x00, 0x46); g.wait(10e-3);
    decs.push_back({ "ir", { { "ir", "D0" } }, {} });
    return g.capture("Demo: IR remote");
  }
  if (id == "iec") {
    Gen g(5e5, { "ATN", "CLK", "DATA" });
    struct Pull { int clk = 0, data = 0, atn = 0; } c64, drv;
    auto upd = [&]() { g.set(0, c64.atn ? 0 : 1); g.set(1, c64.clk || drv.clk ? 0 : 1); g.set(2, c64.data || drv.data ? 0 : 1); };
    auto p = [&](Pull& who, char line, int v) { if (line == 'c') who.clk = v; else if (line == 'd') who.data = v; else who.atn = v; upd(); };
    auto sendByte = [&](Pull& talker, Pull& listener, int b, bool eoi) {
      p(talker, 'c', 0); g.wait(40 * us);
      p(listener, 'd', 0); g.wait(eoi ? 250 * us : 40 * us);
      if (eoi) { p(listener, 'd', 1); g.wait(60 * us); p(listener, 'd', 0); g.wait(40 * us); }
      p(talker, 'c', 1); g.wait(20 * us);
      for (int i = 0; i < 8; i++) { p(talker, 'd', (b >> i) & 1 ? 0 : 1); g.wait(20 * us); p(talker, 'c', 0); g.wait(40 * us); p(talker, 'c', 1); g.wait(20 * us); }
      p(talker, 'd', 0); g.wait(30 * us);
      p(listener, 'd', 1); g.wait(100 * us);
    };
    auto atnCmds = [&](const std::vector<int>& list) {
      p(c64, 'a', 1); p(c64, 'c', 1); p(c64, 'd', 0); g.wait(100 * us);
      p(drv, 'd', 1); g.wait(200 * us);
      for (int b : list) sendByte(c64, drv, b, false);
    };
    auto atnOff = [&]() { g.wait(30 * us); p(c64, 'a', 0); g.wait(100 * us); };
    g.wait(200 * us);
    atnCmds({ 0x28, 0xF0 }); atnOff();
    sendByte(c64, drv, 0x24, true);
    atnCmds({ 0x3F }); atnOff();
    p(c64, 'c', 0); p(drv, 'd', 0); g.wait(300 * us);
    atnCmds({ 0x48, 0x60 }); atnOff();
    p(c64, 'd', 1); p(c64, 'c', 0); g.wait(80 * us);
    p(drv, 'c', 1); p(drv, 'd', 0); g.wait(80 * us);
    std::vector<int> dir = { 0x01, 0x04, 0x01, 0x01, 0x00, 0x00, 0x12, 0x22, 0x44, 0x45, 0x4D, 0x4F, 0x22 };
    for (size_t k = 0; k < dir.size(); k++) sendByte(drv, c64, dir[k], k == dir.size() - 1);
    p(drv, 'c', 0); p(c64, 'd', 0); g.wait(200 * us);
    atnCmds({ 0x5F }); atnOff();
    p(c64, 'c', 0); p(drv, 'd', 0); g.wait(300 * us);
    atnCmds({ 0x28, 0xE0, 0x3F }); atnOff();
    p(c64, 'c', 0); p(drv, 'd', 0); g.wait(400 * us);
    decs.push_back({ "iec", { { "atn", "D0" }, { "clk", "D1" }, { "data", "D2" } }, {} });
    return g.capture("Demo: C64 serial bus");
  }
  if (id == "analog") {
    double rate = 48000; size_t n = 4800; std::vector<float> a(n), b(n); long long seed = 1;
    auto rnd = [&]() { seed = (seed * 16807) % 2147483647; return seed / 2147483647.0 - 0.5; };
    for (size_t i = 0; i < n; i++) { double t = i / rate; a[i] = (float)(0.7 * std::sin(2 * M_PI * 440 * t) + 0.15 * std::sin(2 * M_PI * 1320 * t)); }
    double y = 0;
    for (size_t i = 0; i < n; i++) { double target = ((long)std::floor(i / rate * 1000) % 2) ? -0.6 : 0.6; y += (target - y) * 0.25; b[i] = (float)(y + 0.04 * rnd()); }
    std::vector<AnalogSpec> an(2);
    an[0].id = "L"; an[0].name = "Left"; an[0].data = a; an[0].hasFixed = true; an[0].fixedMin = -1; an[0].fixedMax = 1;
    an[1].id = "R"; an[1].name = "Right"; an[1].data = b; an[1].hasFixed = true; an[1].fixedMin = -1; an[1].fixedMax = 1;
    return std::make_shared<Capture>(rate, n, std::vector<uint8_t>(), 1, std::vector<DigitalSpec>(), an, -1, "Demo: analog");
  }
  return nullptr;
}

}  // namespace sa
