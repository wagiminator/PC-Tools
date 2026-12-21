#include "term.h"
#include <chrono>
#include <cstdio>
#include <ctime>
#include <utility>

namespace term {

int64_t nowMs() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}
std::string stamp(int64_t t) {
  time_t s = (time_t)(t / 1000); tm lt{};
#ifdef _WIN32
  localtime_s(&lt, &s);
#else
  localtime_r(&s, &lt);
#endif
  char b[32]; snprintf(b, sizeof b, "%02d:%02d:%02d.%03d ", lt.tm_hour, lt.tm_min, lt.tm_sec, (int)(t % 1000));
  return b;
}
int cols(const std::string& s) { int n = 0; for (unsigned char c : s) if ((c & 0xC0) != 0x80) n++; return n; }

// ---------------------------------------------------------------- UTF-8
static const char* FFFD = "\xEF\xBF\xBD";
std::string Utf8::decode(const std::string& in) {
  std::string b = pending + in, out; pending.clear();
  size_t i = 0, n = b.size();
  while (i < n) {
    unsigned char c = b[i];
    if (c < 0x80) { out += (char)c; i++; continue; }
    int need; unsigned char lo = 0x80, hi = 0xBF;
    if (c >= 0xC2 && c <= 0xDF) need = 1;
    else if (c >= 0xE0 && c <= 0xEF) { need = 2; if (c == 0xE0) lo = 0xA0; if (c == 0xED) hi = 0x9F; }
    else if (c >= 0xF0 && c <= 0xF4) { need = 3; if (c == 0xF0) lo = 0x90; if (c == 0xF4) hi = 0x8F; }
    else { out += FFFD; i++; continue; }
    size_t k = 1; bool bad = false;
    for (; k <= (size_t)need; k++) {
      if (i + k >= n) break;
      unsigned char d = b[i + k];
      if (d < (k == 1 ? lo : 0x80) || d > (k == 1 ? hi : 0xBF)) { bad = true; break; }
    }
    if (bad) { out += FFFD; i += k; continue; }        // the bytes so far are one replacement, the next byte starts again
    if (i + need >= n) { pending = b.substr(i); break; }   // cut: wait for the rest
    out.append(b, i, need + 1); i += need + 1;
  }
  return out;
}

// ---------------------------------------------------------------- the view
static const char* CTL_NAMES[32] = { "NUL", "SOH", "STX", "ETX", "EOT", "ENQ", "ACK", "BEL", "BS", "HT", "LF", "VT", "FF", "CR", "SO", "SI",
  "DLE", "DC1", "DC2", "DC3", "DC4", "NAK", "SYN", "ETB", "CAN", "EM", "SUB", "ESC", "FS", "GS", "RS", "US" };

void View::reset() {
  lines.clear(); open = false; lineDir = RX; lastCR[0] = lastCR[1] = false; carry[0].clear(); carry[1].clear();
  dec[0] = Utf8(); dec[1] = Utf8(); row = false; serial++; dropped = 0;
}
void View::trim() { while (lines.size() > MAX_LINES) { lines.pop_front(); dropped++; } }

Line& View::newLine(int64_t t, uint8_t cls) {
  Line l; l.cls = cls;
  if (time) { l.ts = stamp(t); l.cols = cols(l.ts); }
  lines.push_back(std::move(l));
  return lines.back();
}
Line& View::lineFor(int64_t t, Dir d) {
  if (!open) { newLine(t, 0); open = true; lineDir = d; }
  return lines.back();
}
void View::appendText(int64_t t, Dir d, const std::string& s) {
  Line& l = lineFor(t, d);
  Kind k = d == TX ? SENT : NORMAL;
  std::string x; x.reserve(s.size());
  for (char c : s) {                    // tabs to the next multiple of 8
    if (c == '\t' && expandTabs) { int sp = 8 - l.cols % 8; x.append(sp, ' '); l.cols += sp; }
    else { x += c; if (((unsigned char)c & 0xC0) != 0x80) l.cols++; }
  }
  if (!l.spans.empty() && l.spans.back().kind == k) l.spans.back().text += x;
  else l.spans.push_back({ x, k });
}
void View::appendCtl(int64_t t, Dir d, unsigned char c) {
  Line& l = lineFor(t, d);
  std::string s = std::string("<") + (c == 0x7f ? "DEL" : CTL_NAMES[c]) + ">";
  l.spans.push_back({ s, d == TX ? CTL_SENT : CTL });
  l.cols += (int)s.size();
}

// ESC [ params intermediates final, or ESC and one of @ … Z \ ] ^ _
static size_t ansiLen(const std::string& s, size_t i) {
  if (i + 1 >= s.size()) return 0;
  unsigned char c = s[i + 1];
  if (c == '[') {
    size_t k = i + 2;
    while (k < s.size() && (unsigned char)s[k] >= 0x30 && (unsigned char)s[k] <= 0x3F) k++;
    while (k < s.size() && (unsigned char)s[k] >= 0x20 && (unsigned char)s[k] <= 0x2F) k++;
    if (k < s.size() && (unsigned char)s[k] >= 0x40 && (unsigned char)s[k] <= 0x7E) return k + 1 - i;
    return 0;
  }
  if ((c >= 0x40 && c <= 0x5A) || (c >= 0x5C && c <= 0x5F)) return 2;
  return 0;
}
// length of an escape sequence cut at the end of the text (it is kept for the next chunk)
static size_t ansiTail(const std::string& s) {
  size_t e = s.rfind('\x1b');
  if (e == std::string::npos) return 0;
  if (e + 1 == s.size()) return 1;
  if (s[e + 1] != '[') return 0;
  size_t k = e + 2;
  while (k < s.size() && (unsigned char)s[k] >= 0x30 && (unsigned char)s[k] <= 0x3F) k++;
  while (k < s.size() && (unsigned char)s[k] >= 0x20 && (unsigned char)s[k] <= 0x2F) k++;
  return k == s.size() ? s.size() - e : 0;
}

void View::text(const Record& r) {
  int di = r.dir == TX ? 1 : 0; Dir d = r.dir;
  std::string s = carry[di] + dec[di].decode(r.data);
  carry[di].clear();
  size_t tl = ansiTail(s);
  if (tl && tl < 32) { carry[di] = s.substr(s.size() - tl); s.resize(s.size() - tl); }
  std::string c; c.reserve(s.size());
  for (size_t i = 0; i < s.size();) {
    if (s[i] == '\x1b') { size_t n = ansiLen(s, i); if (n) { i += n; continue; } }
    c += s[i++];
  }
  s.swap(c);
  if (lastCR[di] && !s.empty() && s[0] == '\n') s.erase(0, 1);
  if (s.empty()) return;
  lastCR[di] = s.back() == '\r';
  if (open && lineDir != d && d == RX && lineDir == TX) endLine();
  size_t pos = 0;
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char ch = s[i];
    bool nl = ch == '\r' || ch == '\n', ctl = !nl && ch != '\t' && (ch < 0x20 || ch == 0x7f);
    if (!nl && !ctl) continue;
    if (i > pos) appendText(r.t, d, s.substr(pos, i - pos));
    if (nl) {
      if (ch == '\r' && i + 1 < s.size() && s[i + 1] == '\n') i++;
      if (d == TX) appendText(r.t, d, " \xE2\x86\xB5");   // sent line ending
      lineFor(r.t, d);
      endLine();
    } else appendCtl(r.t, d, ch);
    pos = i + 1;
  }
  if (pos < s.size()) appendText(r.t, d, s.substr(pos));
}

void View::flushRow() {
  Line& l = lines.back();
  std::string h = rowHex; while (h.size() < 48) h += ' '; h += ' ';
  l.spans[0].text = h; l.spans[1].text = rowAsc;
  l.cols = cols(l.ts) + (int)h.size() + (int)rowAsc.size();
}
void View::hexRec(const Record& r) {
  static const char* X = "0123456789ABCDEF";
  bool dirty = false;
  for (unsigned char b : r.data) {
    if (!row || rowN == 16 || rowDir != r.dir) {
      if (row && dirty) flushRow();
      Line& l = newLine(r.t, r.dir == TX ? 1 : 0);
      l.spans.push_back({ "", r.dir == TX ? SENT : NORMAL });
      l.spans.push_back({ "", DIM });
      row = true; rowDir = r.dir; rowN = 0; rowHex.clear(); rowAsc.clear();
    }
    rowHex += X[b >> 4]; rowHex += X[b & 15]; rowHex += ' ';
    rowAsc += b >= 0x20 && b < 0x7f ? (char)b : '.';
    rowN++; dirty = true;
  }
  if (row && dirty) flushRow();
}
void View::message(const Record& r) {
  endLine();
  Line& l = newLine(r.t, r.dir == ERR ? 3 : 2);
  l.spans.push_back({ r.data, NORMAL });
  l.cols += cols(r.data);
  endLine();
}
void View::add(const Record& r) {
  serial++;
  if (r.dir == SYS || r.dir == ERR) { message(r); return; }
  if (r.dir == TX && !echo) return;
  if (hex) hexRec(r); else text(r);
}

}  // namespace term
