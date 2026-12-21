// Serial Terminal: the terminal content. Received and sent data are kept as records; the view turns them into
// lines as text (UTF-8, line breaks, control characters by name, ANSI colour codes removed) or as a hex dump.
#pragma once
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace term {

enum Dir : uint8_t { RX, TX, SYS, ERR };
struct Record { int64_t t; Dir dir; std::string data; };   // t: ms since 1970, data: bytes (or message text)

enum Kind : uint8_t { NORMAL, SENT, CTL, CTL_SENT, DIM };
struct Span { std::string text; Kind kind; };
struct Line {
  std::string ts;            // "12:34:56.789 " or empty
  uint8_t cls = 0;           // 0 normal, 1 sent (hex rows), 2 system message, 3 error message
  std::vector<Span> spans;
  int cols = 0;              // characters (for wrapping)
};

// streaming UTF-8 decoder like TextDecoder: invalid bytes become U+FFFD, a cut sequence waits for the next chunk
struct Utf8 {
  std::string pending;
  std::string decode(const std::string& bytes);
};

struct View {
  static const size_t MAX_LINES = 10000;
  std::deque<Line> lines;
  bool hex = false, time = false, echo = true, expandTabs = true;
  uint64_t serial = 0;        // counts changes (the drawing caches wrapped rows)
  uint64_t dropped = 0;       // lines removed at the top (keeps line numbers of a selection stable)
  void reset();
  void add(const Record& r);
  void trim();
 private:
  bool open = false;          // the last line is still open (text mode)
  Dir lineDir = RX;
  bool lastCR[2] = { false, false };
  std::string carry[2];
  Utf8 dec[2];
  bool row = false; Dir rowDir = RX; int rowN = 0; std::string rowHex, rowAsc;   // open hex row
  Line& newLine(int64_t t, uint8_t cls);
  void endLine() { open = false; row = false; }
  Line& lineFor(int64_t t, Dir d);
  void appendText(int64_t t, Dir d, const std::string& s);
  void appendCtl(int64_t t, Dir d, unsigned char c);
  void text(const Record& r);
  void hexRec(const Record& r);
  void flushRow();
  void message(const Record& r);
};

std::string stamp(int64_t t);
int64_t nowMs();
int cols(const std::string& utf8);

}  // namespace term
