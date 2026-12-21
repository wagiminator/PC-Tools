// Serial Terminal: talk to a USB-to-serial converter or a USB CDC device (text or hex, DTR/RTS, timestamps)
#include "app.h"
#include "ui.h"
#include "serial.h"
#include "term.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "misc/imgui_stdlib.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using S_ = std::string;

static const size_t MAX_HISTORY = 2 << 20;      // bytes of received/sent data kept for redrawing
static const size_t REDRAW_BYTES = 256 << 10;    // bytes redrawn when the view changes
static const size_t SEND_HISTORY = 50;           // remembered sent lines

// known USB-to-serial converters (VID:PID)
static const char* chipName(int vid, int pid) {
  static const struct { int v, p; const char* n; } C[] = {
    { 0x1a86, 0x7523, "CH340" }, { 0x1a86, 0x5523, "CH341" }, { 0x1a86, 0x7522, "CH340K" }, { 0x1a86, 0x55d3, "CH343" },
    { 0x1a86, 0x55d4, "CH9102" }, { 0x1a86, 0x55d2, "CH342" }, { 0x10c4, 0xea60, "CP210x" }, { 0x10c4, 0xea70, "CP2105" },
    { 0x0403, 0x6001, "FT232R" }, { 0x0403, 0x6010, "FT2232" }, { 0x0403, 0x6014, "FT232H" }, { 0x0403, 0x6015, "FT231X" },
    { 0x067b, 0x2303, "PL2303" }, { 0x067b, 0x23a3, "PL2303GC" }, { 0x2e8a, 0x000a, "Raspberry Pi Pico" }, { 0x1209, 0x0001, "CDC device" } };
  for (auto& c : C) if (c.v == vid && c.p == pid) return c.n;
  return nullptr;
}
static S_ thousands(uint64_t v) { S_ s = std::to_string(v); for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert(i, ","); return s; }
static S_ shortPath(const S_& p) { return p.compare(0, 5, "/dev/") == 0 ? p.substr(5) : p; }

struct Terminal : app::Tool {
  // ---- settings
  S_ portPath, baudTxt = "115200"; int dataBits = 8; int parity = 0; int stopBits = 1; bool rtscts = false;
  int eol = 1; bool hexView = false, timeOn = false, echo = true, dtr = true, rts = true, sendHex = false;
  std::vector<S_> sent; int sentPos = -1;
  // ---- port
  serial::Port port; std::thread reader; std::atomic<bool> keepReading{ false }, lostFlag{ false };
  std::mutex inMx; std::vector<std::pair<int64_t, S_>> inbox; std::vector<S_> lineErrs;
  bool isOpen = false; std::atomic<bool> busy{ false };
  enum Status { IDLE, OPEN, LOST } linkState = IDLE;
  S_ portLabel;                       // name of the open port
  std::vector<serial::PortInfo> ports; double nextScan = 0;
  // ---- terminal
  std::deque<term::Record> history; size_t historyBytes = 0;
  term::View view;
  uint64_t rx = 0, tx = 0;
  bool stick = true, showEnd = false, termFocus = false;
  int64_t selA = -1, selB = -1; bool selDrag = false;     // selected lines (absolute numbers: dropped + index)
  std::vector<int64_t> rowStart; uint64_t layoutSerial = ~0ull; int layoutCols = 0; size_t layoutLines = 0;
  S_ input, sendErr; bool focusInput = false;
  // ---- test options
  std::vector<std::pair<S_, S_>> args; bool argsDone = false; double sendAt = -1; S_ testSend; double ptyAt = -1;

  // ================================================================ settings
  void init() override {
    namespace st = app::store;
    portPath = st::get("port", ""); baudTxt = st::get("baud", "115200");
    dataBits = (int)st::getNum("dataBits", 8); if (dataBits != 7) dataBits = 8;
    S_ p = st::get("parity", "none"); parity = p == "even" ? 1 : p == "odd" ? 2 : 0;
    stopBits = (int)st::getNum("stopBits", 1) == 2 ? 2 : 1;
    rtscts = st::get("flow", "none") == "hardware";
    S_ e = st::get("eol", "\\n"); eol = e == "" ? 0 : e == "\\r" ? 2 : e == "\\r\\n" ? 3 : 1;
    hexView = st::get("view", "text") == "hex"; timeOn = st::flag("time", false); echo = st::flag("echo", true);
    S_ h = st::get("sent", "");
    for (size_t a = 0; !h.empty() && a <= h.size();) { size_t b = h.find('\x1f', a); if (b == S_::npos) b = h.size(); sent.push_back(h.substr(a, b - a)); a = b + 1; }
    if (sent.size() > SEND_HISTORY) sent.erase(sent.begin(), sent.end() - SEND_HISTORY);
    view.hex = hexView; view.time = timeOn; view.echo = echo;
    view.reset();
  }
  void saveSettings() {
    namespace st = app::store;
    st::set("port", portPath); st::set("baud", baudTxt); st::setNum("dataBits", dataBits);
    st::set("parity", parity == 1 ? "even" : parity == 2 ? "odd" : "none"); st::setNum("stopBits", stopBits);
    st::set("flow", rtscts ? "hardware" : "none");
    st::set("eol", eol == 0 ? "" : eol == 2 ? "\\r" : eol == 3 ? "\\r\\n" : "\\n");
    st::set("view", hexView ? "hex" : "text"); st::setFlag("time", timeOn); st::setFlag("echo", echo);
    S_ h; for (size_t i = 0; i < sent.size(); i++) { if (i) h += '\x1f'; h += sent[i]; }
    st::set("sent", h);
  }
  int baudRate() {
    if (baudTxt.empty() || baudTxt.size() > 8 || baudTxt.find_first_not_of("0123456789") != S_::npos) return 0;
    int v = atoi(baudTxt.c_str());
    return v >= 50 && v <= 4000000 ? v : 0;
  }
  S_ formatText() {
    const char* p = parity == 1 ? "E" : parity == 2 ? "O" : "N";
    return std::to_string(baudRate()) + " " + std::to_string(dataBits) + p + std::to_string(stopBits) + (rtscts ? " RTS/CTS" : "");
  }
  serial::Config config() {
    serial::Config c; c.baud = baudRate(); c.dataBits = dataBits; c.parity = parity == 1 ? 'E' : parity == 2 ? 'O' : 'N'; c.stopBits = stopBits; c.rtscts = rtscts;
    return c;
  }
  S_ portName(const S_& path) {
    for (auto& p : ports) if (p.path == path) {
      if (p.vid < 0) break;
      const char* c = chipName(p.vid, p.pid);
      char id[16]; snprintf(id, sizeof id, "%04X:%04X", p.vid, p.pid);
      return shortPath(path) + ", " + (c ? c : p.name.empty() ? "USB serial" : p.name.c_str()) + " (" + id + ")";
    }
    return shortPath(path);
  }

  // ================================================================ terminal records
  void record(term::Dir dir, const S_& data) {
    term::Record r{ term::nowMs(), dir, data };
    history.push_back(r);
    historyBytes += data.size();
    while (historyBytes > MAX_HISTORY && history.size() > 1) { historyBytes -= history.front().data.size(); history.pop_front(); }
    view.add(r);
    view.trim();
    if (!stick) showEnd = true;
    app::wake();
  }
  void message(const S_& text, bool error = false) { record(error ? term::ERR : term::SYS, text); }
  // the newest part of the history again (view or timestamp setting changed)
  void redraw() {
    view.hex = hexView; view.time = timeOn; view.echo = echo;
    view.reset();
    size_t i = history.size(), bytes = 0;
    while (i > 0 && bytes < REDRAW_BYTES) bytes += history[--i].data.size();
    for (; i < history.size(); i++) view.add(history[i]);
    view.trim();
    stick = true; showEnd = false; selA = selB = -1;
  }
  void clearTerminal() { history.clear(); historyBytes = 0; rx = tx = 0; redraw(); }
  S_ lineText(const term::Line& l) {
    S_ s = l.ts; for (auto& sp : l.spans) s += sp.text;
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) s.pop_back();
    return s;
  }
  S_ allText(int64_t a = -1, int64_t b = -1) {
    S_ out;
    for (size_t i = 0; i < view.lines.size(); i++) {
      int64_t n = (int64_t)(view.dropped + i);
      if (a >= 0 && (n < a || n > b)) continue;
      out += lineText(view.lines[i]); out += "\n";
    }
    return out;
  }
  void saveTerminal() {
    time_t t = time(nullptr); tm lt{};
#ifdef _WIN32
    localtime_s(&lt, &t);
#else
    localtime_r(&t, &lt);
#endif
    char nm[64]; snprintf(nm, sizeof nm, "serial-%04d%02d%02d-%02d%02d%02d.txt", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday, lt.tm_hour, lt.tm_min, lt.tm_sec);
    S_ text = allText();
    app::saveFile({ { "Text files", "txt" }, { "All files", "*" } }, nm, [text](const S_& p) {
      if (p.empty()) return;
      if (app::writeText(p, text)) app::toast("Saved " + app::baseName(p) + "."); else app::toast("Cannot write " + app::baseName(p) + ".", true);
    }, "save");
  }
  void copySelection() {
    S_ t = selA >= 0 ? allText(std::min(selA, selB), std::max(selA, selB)) : allText();
    ImGui::SetClipboardText(t.c_str());
    int n = 0; for (char c : t) if (c == '\n') n++;
    app::toast("Copied " + std::to_string(n) + " line" + (n == 1 ? "" : "s") + ".");
  }

  // ================================================================ serial port
  void startReader() {
    keepReading = true; lostFlag = false;
    reader = std::thread([this] {
      uint8_t buf[4096]; auto lastCheck = std::chrono::steady_clock::now();
      while (keepReading) {
        int n = port.read(buf, sizeof buf, 50);
        if (n < 0) { lostFlag = true; app::wake(); break; }
        if (n > 0) { std::lock_guard<std::mutex> l(inMx); inbox.push_back({ term::nowMs(), S_((const char*)buf, n) }); app::wake(); }
        auto now = std::chrono::steady_clock::now();
        if (now - lastCheck > std::chrono::milliseconds(200)) {
          lastCheck = now;
          serial::LineErrors e = port.lineErrors();
          if (e.any()) {
            // framing, parity, break and overrun errors are not fatal: the port reads on
            std::lock_guard<std::mutex> l(inMx);
            if (e.frame) lineErrs.push_back("FramingError: a framing error was detected.");
            if (e.parity) lineErrs.push_back("ParityError: a parity error was detected.");
            if (e.brk) lineErrs.push_back("BreakError: a break condition was detected.");
            if (e.overrun) lineErrs.push_back("BufferOverrunError: received data was lost (buffer overrun).");
            app::wake();
          }
        }
      }
    });
  }
  void closePort() {
    keepReading = false;
    if (reader.joinable()) reader.join();
    drain();
    port.close();
    isOpen = false;
  }
  void drain() {
    std::vector<std::pair<int64_t, S_>> in; std::vector<S_> errs;
    { std::lock_guard<std::mutex> l(inMx); in.swap(inbox); errs.swap(lineErrs); }
    for (auto& e : errs) message(e, true);
    for (auto& d : in) { rx += d.second.size(); record(term::RX, d.second); }
  }
  bool openPort(S_& err) {
    int baud = baudRate();
    if (!baud) { err = "Enter a baud rate between 50 and 4000000."; return false; }
    if (!port.open(portPath, config(), err)) return false;
    port.setDtrRts(dtr, rts);
    isOpen = true;
    startReader();
    return true;
  }
  void connect() {
    if (busy) return;
    if (isOpen) { closePort(); message("Disconnected."); linkState = IDLE; return; }
    if (portPath.empty()) { message("Choose a serial port first.", true); return; }
    S_ err;
    if (openPort(err)) {
      portLabel = portName(portPath);
      message("Connected: " + portLabel + ", " + formatText() + ".");
      linkState = OPEN; focusInput = true; saveSettings();
    } else { message("Could not open the port: " + err, true); linkState = IDLE; }
  }
  // settings changed while connected: new settings on the open port
  void reopen() {
    saveSettings();
    if (!isOpen || busy) return;
    if (!baudRate()) return;
    S_ err;
    if (port.configure(config(), err)) message("Settings changed: " + formatText() + ".");
    else message("Could not change the settings: " + err, true);
  }
  void setSignals() { if (isOpen) port.setDtrRts(dtr, rts); }
  void resetPulse() {
    if (!isOpen || busy) return;
    busy = true;
    std::thread([this] {
      // ESP32-style auto reset (RTS = EN) and Arduino-style (DTR via capacitor)
      port.setDtrRts(false, true);
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      port.setDtrRts(false, false);
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      app::runOnMain([this] { setSignals(); message("Reset pulse sent (DTR/RTS)."); busy = false; });
    }).detach();
  }

  // ================================================================ sending
  static bool parseHex(const S_& s, S_& out) {
    S_ t;
    for (size_t i = 0; i < s.size(); i++) {
      if (s[i] == '0' && i + 1 < s.size() && (s[i + 1] == 'x' || s[i + 1] == 'X')) { i++; continue; }
      char c = s[i];
      t += (c == ' ' || c == '\t' || c == ',' || c == ';' || c == ':' || c == '-') ? ' ' : c;
    }
    out.clear();
    size_t a = 0;
    while (a < t.size()) {
      while (a < t.size() && t[a] == ' ') a++;
      if (a >= t.size()) break;
      size_t b = t.find(' ', a); if (b == S_::npos) b = t.size();
      S_ p = t.substr(a, b - a); a = b;
      if (p.find_first_not_of("0123456789abcdefABCDEF") != S_::npos) return false;
      if (p.size() <= 2) out += (char)strtol(p.c_str(), nullptr, 16);
      else if (p.size() % 2 == 0) for (size_t i = 0; i < p.size(); i += 2) out += (char)strtol(p.substr(i, 2).c_str(), nullptr, 16);
      else return false;
    }
    return true;
  }
  void send() {
    if (!isOpen || busy) return;
    S_ s = input, data;
    if (sendHex) { if (!parseHex(s, data)) { sendErr = "Hex bytes like 01 A0 FF or 01A0FF."; return; } }
    else { static const char* E[] = { "", "\n", "\r", "\r\n" }; data = s + E[eol]; }
    sendErr.clear();
    if (!data.empty()) {
      record(term::TX, data);                         // shown before the answer of the device
      if (!port.write(data.data(), data.size())) { message("Send: the data could not be written.", true); return; }
      tx += data.size();
    }
    if (!s.empty() && (sent.empty() || sent.back() != s)) {
      sent.push_back(s);
      if (sent.size() > SEND_HISTORY) sent.erase(sent.begin());
      saveSettings();
    }
    sentPos = -1;
    input.clear();
    stick = true;
  }
  static int historyCb(ImGuiInputTextCallbackData* d) {
    Terminal* t = (Terminal*)d->UserData;
    if (d->EventFlag != ImGuiInputTextFlags_CallbackHistory || t->sent.empty()) return 0;
    int n = (int)t->sent.size();
    if (d->EventKey == ImGuiKey_UpArrow) t->sentPos = t->sentPos < 0 ? n - 1 : std::max(0, t->sentPos - 1);
    else t->sentPos = t->sentPos < 0 ? -1 : t->sentPos + 1;
    if (t->sentPos >= n) t->sentPos = -1;
    d->DeleteChars(0, d->BufTextLen);
    if (t->sentPos >= 0) d->InsertChars(0, t->sent[t->sentPos].c_str());
    return 0;
  }

  // ================================================================ UI
  void tick() override {
    if (lostFlag) {
      lostFlag = false;
      closePort();
      message("Connection lost (device unplugged?).", true);
      linkState = LOST;
    }
    drain();
    if (!isOpen && app::now() >= nextScan) {
      ports = serial::list();
      nextScan = app::now() + 2;
      if (portPath.empty() && !ports.empty()) {
        // a known converter first
        for (auto& p : ports) if (chipName(p.vid, p.pid)) { portPath = p.path; break; }
        if (portPath.empty()) portPath = ports[0].path;
      }
      app::wakeAfter(2.05);
    }
  }

  void sidebar() {
    const auto& th = app::theme();
    ui::beginSidebar(320);
    ui::section("Connection", true);
    {
      ImVec2 p = ImGui::GetCursorScreenPos(); float h = ImGui::GetTextLineHeight();
      ImU32 dot = busy ? IM_COL32(224, 168, 0, 255) : isOpen ? th.ok : IM_COL32(185, 188, 203, 255);
      ImGui::GetWindowDrawList()->AddCircleFilled(ImVec2(p.x + h * 0.4f, p.y + h * 0.55f), h * 0.36f, dot);
      ImGui::SetCursorScreenPos(ImVec2(p.x + h * 1.15f, p.y));
      S_ t = busy ? (isOpen ? "Working \xE2\x80\xA6" : "Connecting \xE2\x80\xA6") : isOpen ? "Connected, " + formatText() : "Not connected";
      ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted(t.c_str()); ImGui::PopFont();
      if (isOpen) ui::note(portLabel);
      else if (linkState == LOST) ui::rich("<warn><b>The connection was lost. Plug the converter in again and connect.</b></warn>");
      else ui::note("Choose the port and the settings, then connect.");
    }
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    std::vector<std::pair<S_, S_>> plist;
    for (auto& p : ports) {
      const char* c = chipName(p.vid, p.pid);
      S_ l = p.label();
      if (c && l.find(c) == S_::npos) l += S_(" (") + c + ")";
      plist.push_back({ p.path, l });
    }
    ImGui::BeginDisabled(isOpen);
    if (ui::editCombo("Port", portPath, plist)) saveSettings();
    ImGui::EndDisabled();
    if (ports.empty() && !isOpen) ui::note("No USB serial port found. Plug in the converter, or type the name of the port.");
    std::vector<std::pair<S_, S_>> bl;
    for (const char* b : { "1200", "2400", "4800", "9600", "19200", "38400", "57600", "115200", "230400", "250000", "460800", "500000", "921600", "1000000", "2000000" }) bl.push_back({ b, b });
    S_ before = baudTxt;
    bool bch = ui::editCombo("Baud rate", baudTxt, bl);
    if (!baudRate()) { ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax(); ImGui::GetWindowDrawList()->AddRect(a, b, th.bad, 4.0f, 0, 1.5f); }
    if (bch && baudTxt != before && !ImGui::IsItemActive()) reopen();
    else if (ImGui::IsItemDeactivatedAfterEdit()) reopen();
    ui::beginFields(ui::s(80));
    ui::nextField();
    int db = dataBits == 7 ? 1 : 0;
    if (ui::combo("Data bits", db, { "8", "7" })) { dataBits = db ? 7 : 8; reopen(); }
    ui::nextField();
    if (ui::combo("Parity", parity, { "none", "even", "odd" })) reopen();
    ui::nextField();
    int sb = stopBits == 2 ? 1 : 0;
    if (ui::combo("Stop bits", sb, { "1", "2" })) { stopBits = sb ? 2 : 1; reopen(); }
    ui::endFields();
    int fl = rtscts ? 1 : 0;
    if (ui::combo("Flow control", fl, { "none", "hardware (RTS/CTS)" })) { rtscts = fl == 1; reopen(); }
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ImGui::BeginDisabled(busy || (!isOpen && portPath.empty()));
    if (ui::button(isOpen ? "Disconnect" : "Connect", true, -1)) connect();
    ImGui::EndDisabled();
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ImGui::BeginDisabled(!isOpen || busy);
    if (ui::check("DTR", dtr)) setSignals();
    ui::tooltip("Data Terminal Ready, often wired to the reset of a board");
    ImGui::SameLine(0, ui::s(18));
    if (ui::check("RTS", rts)) setSignals();
    ui::tooltip("Request To Send");
    ImGui::SameLine();
    float bw = ui::s(110);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - bw));
    if (ui::button("Reset pulse", false, bw)) resetPulse();
    ui::tooltip("Pulses DTR and RTS to reset an Arduino-style or ESP32 board");
    ImGui::EndDisabled();

    ui::section("Display");
    int v = hexView ? 1 : 0;
    if (ui::segmented("##view", v, { "Text (UTF-8)", "Hex dump" }, ImGui::GetContentRegionAvail().x)) { hexView = v == 1; saveSettings(); redraw(); }
    ImGui::Dummy(ImVec2(0, ui::s(2)));
    if (ui::check("Timestamps", timeOn)) { saveSettings(); redraw(); }
    if (ui::check("Show sent data", echo)) { saveSettings(); redraw(); }
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ui::note("Received line breaks start a new line, other control characters are shown by name (e.g. &lt;BEL&gt;) and ANSI colour codes are removed.");
    ui::endSidebar();
  }

  void toolbar() {
    ui::beginToolbar();
    ImGui::PushFont(app::fontBold, 0); ImGui::TextUnformatted("Terminal"); ImGui::PopFont();
    ImGui::SameLine(0, ui::s(14));
    S_ c = "RX " + thousands(rx) + " \xC2\xB7 TX " + thousands(tx);
    ImGui::TextDisabled("%s", c.c_str());
    float w1 = ui::s(70), w2 = ui::s(70), w3 = ui::s(70), gap = ui::s(6);
    ImGui::SameLine();
    float room = ImGui::GetContentRegionAvail().x;
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, room - (w1 + w2 + w3 + 2 * gap)));
    if (ui::button("Copy", false, w1)) copySelection();
    ui::tooltip("Copy the selected lines, or everything (Ctrl+C)");
    ImGui::SameLine(0, gap);
    if (ui::button("Save", false, w2)) saveTerminal();
    ui::tooltip("Save the terminal content as a text file");
    ImGui::SameLine(0, gap);
    if (ui::button("Clear", false, w3)) clearTerminal();
    ui::tooltip("Clear the terminal (Ctrl+L)");
    ui::endToolbar();
  }

  void drawTerminal(ImVec2 size) {
    ImGuiIO& io = ImGui::GetIO();
    const ImU32 bg = IM_COL32(16, 20, 27, 255), ink = IM_COL32(214, 221, 231, 255), dim = IM_COL32(125, 136, 153, 255),
                txc = IM_COL32(121, 192, 255, 255), errc = IM_COL32(255, 139, 128, 255), selc = IM_COL32(38, 79, 120, 255);
    ImGui::PushFont(app::fontMono, app::fontSize * 0.9f);
    float cw = ImGui::CalcTextSize("M").x, lh = std::floor(ImGui::GetTextLineHeight() * 1.45f), pad = ui::s(10);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, bg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, ui::s(6));
    ImGui::BeginChild("##term", size, 0, ImGuiWindowFlags_NoNavInputs);
    ImGui::PopStyleVar(2);
    termFocus = ImGui::IsWindowFocused();
    float vw = ImGui::GetWindowWidth() - ImGui::GetStyle().ScrollbarSize, vh = ImGui::GetWindowHeight();
    int ncols = std::max(8, (int)std::floor((vw - 2 * pad) / cw));
    // wrapped rows of every line
    if (layoutSerial != view.serial || layoutCols != ncols || layoutLines != view.lines.size()) {
      rowStart.assign(view.lines.size() + 1, 0);
      for (size_t i = 0; i < view.lines.size(); i++) rowStart[i + 1] = rowStart[i] + std::max(1, (view.lines[i].cols + ncols - 1) / ncols);
      layoutSerial = view.serial; layoutCols = ncols; layoutLines = view.lines.size();
    }
    int64_t totalRows = rowStart.back();
    ImGui::Dummy(ImVec2(0, totalRows * lh + 2 * pad));
    float maxY = ImGui::GetScrollMaxY();
    if (stick) ImGui::SetScrollY(std::max(0.0f, totalRows * lh + 2 * pad - vh));
    float sy = stick ? std::max(0.0f, totalRows * lh + 2 * pad - vh) : ImGui::GetScrollY();
    ImVec2 win = ImGui::GetWindowPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (view.lines.empty()) dl->AddText(ImVec2(win.x + pad, win.y + pad), dim, "Received data appears here.");
    // first visible line
    int64_t firstRow = (int64_t)std::max(0.0f, (sy - pad) / lh);
    size_t li = std::upper_bound(rowStart.begin(), rowStart.end(), firstRow) - rowStart.begin();
    li = li > 0 ? li - 1 : 0;
    int64_t sLo = std::min(selA, selB), sHi = std::max(selA, selB);
    for (; li < view.lines.size(); li++) {
      float y = win.y + pad + rowStart[li] * lh - sy;
      if (y > win.y + vh) break;
      const term::Line& l = view.lines[li];
      int64_t num = (int64_t)(view.dropped + li);
      if (selA >= 0 && num >= sLo && num <= sHi) {
        int rows = (int)(rowStart[li + 1] - rowStart[li]);
        dl->AddRectFilled(ImVec2(win.x + pad * 0.5f, y), ImVec2(win.x + vw - pad * 0.5f, y + rows * lh), selc);
      }
      float ty = (lh - ImGui::GetTextLineHeight()) * 0.5f;
      int col = 0, row = 0;
      auto put = [&](const S_& s, ImU32 c) {
        const char* p = s.c_str(); const char* e = p + s.size();
        while (p < e) {
          // as many characters as fit in the rest of the row
          const char* q = p; int n = 0;
          while (q < e && col + n < ncols) { q++; while (q < e && ((unsigned char)*q & 0xC0) == 0x80) q++; n++; }
          dl->AddText(ImVec2(win.x + pad + col * cw, y + row * lh + ty), c, p, q);
          col += n; p = q;
          if (col >= ncols && p < e) { col = 0; row++; }
        }
      };
      if (!l.ts.empty()) put(l.ts, dim);
      ImU32 base = l.cls == 3 ? errc : l.cls == 2 ? dim : l.cls == 1 ? txc : ink;
      for (auto& sp : l.spans) put(sp.text, sp.kind == term::SENT ? txc : (sp.kind == term::CTL || sp.kind == term::CTL_SENT || sp.kind == term::DIM) ? dim : base);
    }
    // line selection with the mouse
    auto lineAt = [&](float my) -> int64_t {
      int64_t r = (int64_t)std::floor((my - win.y - pad + sy) / lh);
      r = std::clamp<int64_t>(r, 0, std::max<int64_t>(0, totalRows - 1));
      size_t k = std::upper_bound(rowStart.begin(), rowStart.end(), r) - rowStart.begin();
      return (int64_t)(view.dropped + (k > 0 ? k - 1 : 0));
    };
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(0) && !view.lines.empty()) {
      int64_t n = lineAt(io.MousePos.y);
      if (io.KeyShift && selA >= 0) selB = n; else { selA = selB = n; }
      selDrag = true;
    }
    if (selDrag) {
      if (!ImGui::IsMouseDown(0)) {
        selDrag = false;
        if (selA == selB && !io.KeyShift && ImGui::GetMouseDragDelta(0).y == 0) {}   // a click selects one line
      } else {
        selB = lineAt(io.MousePos.y);
        if (io.MousePos.y < win.y) ImGui::SetScrollY(ImGui::GetScrollY() - lh), stick = false;
        if (io.MousePos.y > win.y + vh) ImGui::SetScrollY(ImGui::GetScrollY() + lh);
        app::animate();
      }
    }
    if (termFocus && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) selA = selB = -1;
    // stay at the newest line unless the user scrolled up
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    if (ImGui::IsWindowHovered() && io.MouseWheel > 0 && maxY > 0) stick = false;
    if (ImGui::GetActiveID() == ImGui::GetWindowScrollbarID(w, ImGuiAxis_Y)) stick = false;
    if (!stick && maxY > 0 && ImGui::GetScrollY() >= maxY - 2 && !selDrag) { stick = true; showEnd = false; }
    // "newest" button
    if (showEnd && !stick) {
      ImGui::PopFont();
      ImVec2 bs = ImVec2(ui::s(100), ImGui::GetFrameHeight());
      ImGui::SetCursorScreenPos(ImVec2(win.x + vw - bs.x - ui::s(14), win.y + vh - bs.y - ui::s(12)));
      if (ui::button("\xE2\x86\x93 Newest", true, bs.x)) { stick = true; showEnd = false; }
      ImGui::PushFont(app::fontMono, app::fontSize * 0.9f);
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::PopFont();
  }

  void sendRow() {
    const auto& th = app::theme();
    ImGui::BeginDisabled(!isOpen || busy);
    float bw = ui::s(80), ew = ui::s(130), hw = ui::s(64), gap = ui::s(8);
    float iw = ImGui::GetContentRegionAvail().x - bw - ew - hw - 3 * gap;
    bool hideNav = false;
    if (focusInput && isOpen) { ImGui::SetKeyboardFocusHere(); focusInput = false; hideNav = true; }
    ImGui::SetNextItemWidth(iw);
    ImGui::PushFont(app::fontMono, app::fontSize * 0.95f);
    if (!sendErr.empty()) ImGui::PushStyleColor(ImGuiCol_Border, app::col4(th.bad));
    bool enter = ImGui::InputTextWithHint("##send", sendHex ? "Hex bytes to send, e.g. 01 A0 FF" : "Text to send, Enter sends, \xE2\x86\x91/\xE2\x86\x93 for history", &input,
                                          ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CallbackHistory, historyCb, this);
    if (!sendErr.empty()) ImGui::PopStyleColor();
    ImGui::PopFont();
    if (hideNav || ImGui::IsItemActivated()) ImGui::SetNavCursorVisible(false);
    if (ImGui::IsItemEdited()) sendErr.clear();
    if (enter) { send(); ImGui::SetKeyboardFocusHere(-1); ImGui::SetNavCursorVisible(false); }
    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(sendHex);
    ImGui::SetNextItemWidth(ew);
    const char* E[] = { "No line ending", "LF (\\n)", "CR (\\r)", "CR+LF" };
    if (ImGui::BeginCombo("##eol", E[eol])) { for (int i = 0; i < 4; i++) if (ImGui::Selectable(E[i], eol == i)) { eol = i; saveSettings(); } ImGui::EndCombo(); }
    ImGui::EndDisabled();
    ui::tooltip("Line ending appended to the text");
    ImGui::SameLine(0, gap);
    ImGui::BeginGroup(); ImGui::SetNextItemWidth(hw);
    if (ImGui::Checkbox("Hex", &sendHex)) sendErr.clear();
    ImGui::EndGroup();
    ui::tooltip("Send hex bytes, e.g. 01 A0 FF");
    ImGui::SameLine(0, gap);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, ImGui::GetContentRegionAvail().x - bw));
    if (ui::button("Send", true, bw)) send();
    ImGui::EndDisabled();
    if (!sendErr.empty()) { ImGui::PushStyleColor(ImGuiCol_Text, app::col4(th.bad)); ImGui::TextUnformatted(sendErr.c_str()); ImGui::PopStyleColor(); }
  }

  void frame() override {
    if (!argsDone) applyArgs();
    if (sendAt > 0 && app::now() >= sendAt && isOpen) { sendAt = -1; input = testSend; send(); }
    ImGuiIO& io = ImGui::GetIO();
    bool ctrl = io.KeyCtrl || io.KeySuper;
    if (ctrl && !io.KeyAlt && !io.KeyShift && ImGui::IsKeyPressed(ImGuiKey_L, false)) clearTerminal();
    if (termFocus && ctrl && ImGui::IsKeyPressed(ImGuiKey_C, false)) copySelection();
    if (ctrl && ImGui::IsKeyPressed(ImGuiKey_S, false)) saveTerminal();
    sidebar();
    ImGui::SameLine(0, 0);
    ui::beginView();
    toolbar();
    ImGui::Dummy(ImVec2(0, ui::s(6)));
    ImGui::Indent(ui::s(14));
    ImVec2 av = ImGui::GetContentRegionAvail();
    float sendH = ImGui::GetFrameHeight() + ui::s(14) + (sendErr.empty() ? 0 : ImGui::GetTextLineHeightWithSpacing());
    drawTerminal(ImVec2(av.x - ui::s(14), av.y - sendH - ui::s(4)));
    ImGui::Dummy(ImVec2(0, ui::s(4)));
    ImGui::PushItemWidth(av.x - ui::s(14));
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ui::s(8), ui::s(4)));
    float w = av.x - ui::s(14);
    ImGui::BeginChild("##sendrow", ImVec2(w, sendH - ui::s(4)), 0, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoBackground);
    sendRow();
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    ImGui::PopItemWidth();
    ImGui::Unindent(ui::s(14));
    ui::endView();
  }

  void status() override {
    if (isOpen) ImGui::Text("%s \xC2\xB7 %s \xC2\xB7 DTR %s, RTS %s", shortPath(portPath).c_str(), formatText().c_str(), dtr ? "on" : "off", rts ? "on" : "off");
    else if (linkState == LOST) ImGui::TextUnformatted("The connection was lost.");
    else ImGui::TextDisabled("%s", ports.empty() ? "No USB serial port found." : (std::to_string(ports.size()) + " serial port" + (ports.size() == 1 ? "" : "s") + " found.").c_str());
  }
  void menuFile() override {
    if (ImGui::MenuItem(isOpen ? "Disconnect" : "Connect", nullptr, false, !busy && (isOpen || !portPath.empty()))) connect();
    if (ImGui::MenuItem("Save terminal\xE2\x80\xA6", "Ctrl+S")) saveTerminal();
    ImGui::Separator();
  }
  void menus() override {
    if (ImGui::BeginMenu("Terminal")) {
      if (ImGui::MenuItem("Copy", "Ctrl+C")) copySelection();
      if (ImGui::MenuItem("Select all")) { if (!view.lines.empty()) { selA = (int64_t)view.dropped; selB = (int64_t)(view.dropped + view.lines.size() - 1); } }
      if (ImGui::MenuItem("Clear", "Ctrl+L")) clearTerminal();
      ImGui::Separator();
      if (ImGui::MenuItem("Text (UTF-8)", nullptr, !hexView)) { hexView = false; saveSettings(); redraw(); }
      if (ImGui::MenuItem("Hex dump", nullptr, hexView)) { hexView = true; saveSettings(); redraw(); }
      if (ImGui::MenuItem("Timestamps", nullptr, timeOn)) { timeOn = !timeOn; saveSettings(); redraw(); }
      if (ImGui::MenuItem("Show sent data", nullptr, echo)) { echo = !echo; saveSettings(); redraw(); }
      ImGui::Separator();
      if (ImGui::MenuItem("Reset pulse", nullptr, false, isOpen && !busy)) resetPulse();
      ImGui::EndMenu();
    }
  }
  void help() override {
    ui::rich("Talk to a microcontroller through a USB-to-serial converter (CH340, CP210x, FTDI, PL2303) or a USB CDC device. Choose the port and the settings, then <b>Connect</b>.");
    ImGui::Spacing();
    ui::rich("<b>Display:</b> received line breaks (CR, LF or CR+LF) start a new line, other control characters are shown by name (e.g. &lt;BEL&gt;) and ANSI colour codes are removed. "
             "<b>Hex dump</b> shows 16 bytes per line. Sent data is blue. Changing a setting while connected applies it to the open port.");
    ImGui::Spacing();
    ui::rich("<b>Sending:</b> Enter sends the line with the chosen line ending; \xE2\x86\x91 and \xE2\x86\x93 bring back earlier lines. With <b>Hex</b> the line holds bytes like <code>01 A0 FF</code> or <code>01A0FF</code>.");
    ImGui::Spacing();
    ui::rich("<b>Control lines:</b> DTR and RTS follow the boxes; <b>Reset pulse</b> pulls them to reset an Arduino-style or ESP32 board.");
    ImGui::Spacing();
    ui::rich("<b>Copying:</b> click or drag over lines to select them (Shift extends), then Ctrl+C or <b>Copy</b>; without a selection Copy takes everything. Ctrl+L clears, Ctrl+S saves the content as a text file.");
    ImGui::Spacing();
    ui::rich("<b>Drivers:</b> CH340, CP210x, FTDI and CDC devices usually work without installing anything on current Windows, macOS and Linux versions; otherwise install the manufacturer's driver. "
             "On Linux the user must be in the <code>dialout</code> group. A port can only be used by one program at a time: close other terminals and serial monitors first.");
  }
  bool canClose() override { return true; }
  void shutdown() override { if (isOpen) closePort(); }

  // ================================================================ test options
  bool arg(const S_& a0, const S_& v) override {
    S_ a = a0.compare(0, 2, "--") == 0 ? a0.substr(2) : a0;
    static const char* known[] = { "port", "baud", "view", "time", "noecho", "send", "send-hex", "connect", "feed", "select" };
    for (auto* k : known) if (a == k) { args.push_back({ a, v }); return true; }
    return false;
  }
  void applyArgs() {
    argsDone = true;
    for (auto& [a, v] : args) {
      if (a == "port") portPath = v;
      else if (a == "baud") baudTxt = v;
      else if (a == "view") { hexView = v == "hex"; redraw(); }
      else if (a == "time") { timeOn = true; redraw(); }
      else if (a == "noecho") { echo = false; redraw(); }
      else if (a == "connect") connect();
      else if (a == "send") { testSend = v; sendAt = app::now() + 0.3; }
      else if (a == "send-hex") { sendHex = true; testSend = v; sendAt = app::now() + 0.3; }
      else if (a == "feed") { S_ t; if (app::readText(v, t)) { rx += t.size(); record(term::RX, t); } }
      else if (a == "select") { size_t c = v.find(','); selA = atoll(v.substr(0, c).c_str()); selB = atoll(v.substr(c + 1).c_str()); }
    }
  }
};

int main(int argc, char** argv) {
  static app::Config cfg;
  cfg.id = "serial-terminal"; cfg.exe = "serialterminal"; cfg.title = "Serial Terminal"; cfg.bin = "SerialTerminal"; cfg.version = PT_VERSION;
  cfg.about = "Talks to a USB-to-serial converter or USB CDC device: text or hex, DTR/RTS, timestamps.";
  cfg.w = 1280; cfg.h = 820;
  static Terminal tool;
  return app::run(cfg, tool, argc, argv);
}
