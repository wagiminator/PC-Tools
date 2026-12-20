// Solder Paste Stencil: geometry (port of stencil.js of the browser version)
#include "stencil.h"
#include <regex>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <functional>
#include <cstdio>
#include <utility>

namespace stencil {

// ================================================================ earcut (algorithm of Mapbox earcut, ISC License, (c) 2016 Mapbox)
namespace {
struct Node { uint32_t i; double x, y; Node *prev = nullptr, *next = nullptr; int32_t z = 0; Node *prevZ = nullptr, *nextZ = nullptr; bool steiner = false; };
struct Earcut {
  std::deque<Node> pool;
  std::vector<uint32_t> tris;
  Node* insertNode(uint32_t i, double x, double y, Node* last) {
    pool.push_back(Node()); Node* p = &pool.back(); p->i = i; p->x = x; p->y = y;
    if (!last) { p->prev = p; p->next = p; } else { p->next = last->next; p->prev = last; last->next->prev = p; last->next = p; }
    return p;
  }
  static void removeNode(Node* p) { p->next->prev = p->prev; p->prev->next = p->next; if (p->prevZ) p->prevZ->nextZ = p->nextZ; if (p->nextZ) p->nextZ->prevZ = p->prevZ; }
  static double area(const Node* p, const Node* q, const Node* r) { return (q->y - p->y) * (r->x - q->x) - (q->x - p->x) * (r->y - q->y); }
  static bool equals(const Node* a, const Node* b) { return a->x == b->x && a->y == b->y; }
  static int sign(double v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }
  static bool onSegment(const Node* p, const Node* q, const Node* r) { return q->x <= std::max(p->x, r->x) && q->x >= std::min(p->x, r->x) && q->y <= std::max(p->y, r->y) && q->y >= std::min(p->y, r->y); }
  static bool intersects(const Node* p1, const Node* q1, const Node* p2, const Node* q2) {
    int o1 = sign(area(p1, q1, p2)), o2 = sign(area(p1, q1, q2)), o3 = sign(area(p2, q2, p1)), o4 = sign(area(p2, q2, q1));
    if (o1 != o2 && o3 != o4) return true;
    if (o1 == 0 && onSegment(p1, p2, q1)) return true;
    if (o2 == 0 && onSegment(p1, q2, q1)) return true;
    if (o3 == 0 && onSegment(p2, p1, q2)) return true;
    if (o4 == 0 && onSegment(p2, q1, q2)) return true;
    return false;
  }
  static bool pointInTriangle(double ax, double ay, double bx, double by, double cx, double cy, double px, double py) {
    return (cx - px) * (ay - py) >= (ax - px) * (cy - py) && (ax - px) * (by - py) >= (bx - px) * (ay - py) && (bx - px) * (cy - py) >= (cx - px) * (by - py);
  }
  static bool locallyInside(const Node* a, const Node* b) {
    return area(a->prev, a, a->next) < 0 ? area(a, b, a->next) >= 0 && area(a, a->prev, b) >= 0 : area(a, b, a->prev) < 0 || area(a, a->next, b) < 0;
  }
  static bool middleInside(const Node* a, const Node* b) {
    const Node* p = a; bool in = false; double px = (a->x + b->x) / 2, py = (a->y + b->y) / 2;
    do { if (((p->y > py) != (p->next->y > py)) && p->next->y != p->y && (px < (p->next->x - p->x) * (py - p->y) / (p->next->y - p->y) + p->x)) in = !in; p = p->next; } while (p != a);
    return in;
  }
  static bool intersectsPolygon(const Node* a, const Node* b) {
    const Node* p = a;
    do { if (p->i != a->i && p->next->i != a->i && p->i != b->i && p->next->i != b->i && intersects(p, p->next, a, b)) return true; p = p->next; } while (p != a);
    return false;
  }
  static bool isValidDiagonal(const Node* a, const Node* b) {
    return a->next->i != b->i && a->prev->i != b->i && !intersectsPolygon(a, b) &&
           ((locallyInside(a, b) && locallyInside(b, a) && middleInside(a, b) && (area(a->prev, a, b->prev) != 0 || area(a, b->prev, b) != 0)) ||
            (equals(a, b) && area(a->prev, a, a->next) > 0 && area(b->prev, b, b->next) > 0));
  }
  Node* splitPolygon(Node* a, Node* b) {
    pool.push_back(Node()); Node* a2 = &pool.back(); a2->i = a->i; a2->x = a->x; a2->y = a->y;
    pool.push_back(Node()); Node* b2 = &pool.back(); b2->i = b->i; b2->x = b->x; b2->y = b->y;
    Node *an = a->next, *bp = b->prev;
    a->next = b; b->prev = a; a2->next = an; an->prev = a2; b2->next = a2; a2->prev = b2; bp->next = b2; b2->prev = bp;
    return b2;
  }
  static double signedArea(const std::vector<double>& d, size_t start, size_t end) {
    double sum = 0;
    for (size_t i = start, j = end - 2; i < end; i += 2) { sum += (d[j] - d[i]) * (d[i + 1] + d[j + 1]); j = i; }
    return sum;
  }
  Node* linkedList(const std::vector<double>& d, size_t start, size_t end, bool clockwise) {
    Node* last = nullptr;
    if (clockwise == (signedArea(d, start, end) > 0)) for (size_t i = start; i < end; i += 2) last = insertNode((uint32_t)i, d[i], d[i + 1], last);
    else for (long i = (long)end - 2; i >= (long)start; i -= 2) last = insertNode((uint32_t)i, d[i], d[i + 1], last);
    if (last && equals(last, last->next)) { removeNode(last); last = last->next; }
    return last;
  }
  Node* filterPoints(Node* start, Node* end = nullptr) {
    if (!start) return start;
    if (!end) end = start;
    Node* p = start; bool again;
    do {
      again = false;
      if (!p->steiner && (equals(p, p->next) || area(p->prev, p, p->next) == 0)) { removeNode(p); p = end = p->prev; if (p == p->next) break; again = true; }
      else p = p->next;
    } while (again || p != end);
    return end;
  }
  static int32_t zOrder(double xd, double yd, double minX, double minY, double invSize) {
    int32_t x = (int32_t)((xd - minX) * invSize), y = (int32_t)((yd - minY) * invSize);
    x = (x | (x << 8)) & 0x00FF00FF; x = (x | (x << 4)) & 0x0F0F0F0F; x = (x | (x << 2)) & 0x33333333; x = (x | (x << 1)) & 0x55555555;
    y = (y | (y << 8)) & 0x00FF00FF; y = (y | (y << 4)) & 0x0F0F0F0F; y = (y | (y << 2)) & 0x33333333; y = (y | (y << 1)) & 0x55555555;
    return x | (y << 1);
  }
  static Node* sortLinked(Node* list) {
    int inSize = 1, numMerges;
    do {
      Node *p = list, *tail = nullptr; list = nullptr; numMerges = 0;
      while (p) {
        numMerges++;
        Node* q = p; int pSize = 0;
        for (int i = 0; i < inSize; i++) { pSize++; q = q->nextZ; if (!q) break; }
        int qSize = inSize;
        while (pSize > 0 || (qSize > 0 && q)) {
          Node* e;
          if (pSize != 0 && (qSize == 0 || !q || p->z <= q->z)) { e = p; p = p->nextZ; pSize--; } else { e = q; q = q->nextZ; qSize--; }
          if (tail) tail->nextZ = e; else list = e;
          e->prevZ = tail; tail = e;
        }
        p = q;
      }
      tail->nextZ = nullptr; inSize *= 2;
    } while (numMerges > 1);
    return list;
  }
  static void indexCurve(Node* start, double minX, double minY, double invSize) {
    Node* p = start;
    do { if (p->z == 0) p->z = zOrder(p->x, p->y, minX, minY, invSize); p->prevZ = p->prev; p->nextZ = p->next; p = p->next; } while (p != start);
    p->prevZ->nextZ = nullptr; p->prevZ = nullptr;
    sortLinked(p);
  }
  static bool isEar(Node* ear) {
    Node *a = ear->prev, *b = ear, *c = ear->next;
    if (area(a, b, c) >= 0) return false;
    double x0 = std::min({ a->x, b->x, c->x }), y0 = std::min({ a->y, b->y, c->y }), x1 = std::max({ a->x, b->x, c->x }), y1 = std::max({ a->y, b->y, c->y });
    Node* p = c->next;
    while (p != a) {
      if (p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 && pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) && area(p->prev, p, p->next) >= 0) return false;
      p = p->next;
    }
    return true;
  }
  static bool isEarHashed(Node* ear, double minX, double minY, double invSize) {
    Node *a = ear->prev, *b = ear, *c = ear->next;
    if (area(a, b, c) >= 0) return false;
    double x0 = std::min({ a->x, b->x, c->x }), y0 = std::min({ a->y, b->y, c->y }), x1 = std::max({ a->x, b->x, c->x }), y1 = std::max({ a->y, b->y, c->y });
    int32_t minZ = zOrder(x0, y0, minX, minY, invSize), maxZ = zOrder(x1, y1, minX, minY, invSize);
    auto bad = [&](Node* p) { return p != a && p != c && p->x >= x0 && p->x <= x1 && p->y >= y0 && p->y <= y1 && pointInTriangle(a->x, a->y, b->x, b->y, c->x, c->y, p->x, p->y) && area(p->prev, p, p->next) >= 0; };
    Node *p = ear->prevZ, *n = ear->nextZ;
    while (p && p->z >= minZ && n && n->z <= maxZ) { if (bad(p)) return false; p = p->prevZ; if (bad(n)) return false; n = n->nextZ; }
    while (p && p->z >= minZ) { if (bad(p)) return false; p = p->prevZ; }
    while (n && n->z <= maxZ) { if (bad(n)) return false; n = n->nextZ; }
    return true;
  }
  Node* cureLocalIntersections(Node* start) {
    Node* p = start;
    do {
      Node *a = p->prev, *b = p->next->next;
      if (!equals(a, b) && intersects(a, p, p->next, b) && locallyInside(a, b) && locallyInside(b, a)) {
        tris.push_back(a->i / 2); tris.push_back(p->i / 2); tris.push_back(b->i / 2);
        removeNode(p); removeNode(p->next);
        p = start = b;
      }
      p = p->next;
    } while (p != start);
    return filterPoints(p);
  }
  void splitEarcut(Node* start, double minX, double minY, double invSize) {
    Node* a = start;
    do {
      Node* b = a->next->next;
      while (b != a->prev) {
        if (a->i != b->i && isValidDiagonal(a, b)) {
          Node* c = splitPolygon(a, b);
          a = filterPoints(a, a->next); c = filterPoints(c, c->next);
          earcutLinked(a, minX, minY, invSize, 0);
          earcutLinked(c, minX, minY, invSize, 0);
          return;
        }
        b = b->next;
      }
      a = a->next;
    } while (a != start);
  }
  void earcutLinked(Node* ear, double minX, double minY, double invSize, int pass) {
    if (!ear) return;
    if (!pass && invSize) indexCurve(ear, minX, minY, invSize);
    Node* stop = ear;
    while (ear->prev != ear->next) {
      Node *prev = ear->prev, *next = ear->next;
      if (invSize ? isEarHashed(ear, minX, minY, invSize) : isEar(ear)) {
        tris.push_back(prev->i / 2); tris.push_back(ear->i / 2); tris.push_back(next->i / 2);
        removeNode(ear);
        ear = next->next; stop = next->next;
        continue;
      }
      ear = next;
      if (ear == stop) {
        if (!pass) earcutLinked(filterPoints(ear), minX, minY, invSize, 1);
        else if (pass == 1) { ear = cureLocalIntersections(filterPoints(ear)); earcutLinked(ear, minX, minY, invSize, 2); }
        else if (pass == 2) splitEarcut(ear, minX, minY, invSize);
        break;
      }
    }
  }
  static Node* getLeftmost(Node* start) { Node *p = start, *l = start; do { if (p->x < l->x || (p->x == l->x && p->y < l->y)) l = p; p = p->next; } while (p != start); return l; }
  static bool sectorContainsSector(const Node* m, const Node* p) { return area(m->prev, m, p->prev) < 0 && area(p->next, m, m->next) < 0; }
  static Node* findHoleBridge(Node* hole, Node* outerNode) {
    Node *p = outerNode, *m = nullptr; double qx = -INFINITY, hx = hole->x, hy = hole->y;
    do {
      if (hy <= p->y && hy >= p->next->y && p->next->y != p->y) {
        double x = p->x + (hy - p->y) * (p->next->x - p->x) / (p->next->y - p->y);
        if (x <= hx && x > qx) { qx = x; m = p->x < p->next->x ? p : p->next; if (x == hx) return m; }
      }
      p = p->next;
    } while (p != outerNode);
    if (!m) return nullptr;
    Node* stop = m; double mx = m->x, my = m->y, tanMin = INFINITY;
    p = m;
    do {
      if (hx >= p->x && p->x >= mx && hx != p->x && pointInTriangle(hy < my ? hx : qx, hy, mx, my, hy < my ? qx : hx, hy, p->x, p->y)) {
        double tan = std::fabs(hy - p->y) / (hx - p->x);
        if (locallyInside(p, hole) && (tan < tanMin || (tan == tanMin && (p->x > m->x || (p->x == m->x && sectorContainsSector(m, p)))))) { m = p; tanMin = tan; }
      }
      p = p->next;
    } while (p != stop);
    return m;
  }
  Node* eliminateHole(Node* hole, Node* outerNode) {
    Node* bridge = findHoleBridge(hole, outerNode);
    if (!bridge) return outerNode;
    Node* br = splitPolygon(bridge, hole);
    filterPoints(br, br->next);
    return filterPoints(bridge, bridge->next);
  }
  Node* eliminateHoles(const std::vector<double>& d, const std::vector<uint32_t>& holes, Node* outerNode) {
    std::vector<Node*> queue;
    for (size_t i = 0; i < holes.size(); i++) {
      size_t start = holes[i] * 2, end = i < holes.size() - 1 ? holes[i + 1] * 2 : d.size();
      Node* list = linkedList(d, start, end, false);
      if (!list) continue;
      if (list == list->next) list->steiner = true;
      queue.push_back(getLeftmost(list));
    }
    std::stable_sort(queue.begin(), queue.end(), [](Node* a, Node* b) { return a->x < b->x; });
    for (Node* h : queue) outerNode = eliminateHole(h, outerNode);
    return outerNode;
  }
};
}  // namespace

std::vector<uint32_t> earcut(const std::vector<double>& data, const std::vector<uint32_t>& holeIdx) {
  Earcut E;
  bool hasHoles = !holeIdx.empty();
  size_t outerLen = hasHoles ? holeIdx[0] * 2 : data.size();
  Node* outer = E.linkedList(data, 0, outerLen, true);
  if (!outer || outer->next == outer->prev) return {};
  double minX = 0, minY = 0, invSize = 0;
  if (hasHoles) outer = E.eliminateHoles(data, holeIdx, outer);
  if (data.size() > 160) {
    minX = INFINITY; minY = INFINITY; double maxX = -INFINITY, maxY = -INFINITY;
    for (size_t i = 0; i < outerLen; i += 2) { double x = data[i], y = data[i + 1]; minX = std::min(minX, x); minY = std::min(minY, y); maxX = std::max(maxX, x); maxY = std::max(maxY, y); }
    invSize = std::max(maxX - minX, maxY - minY); invSize = invSize != 0 ? 32767 / invSize : 0;
  }
  E.earcutLinked(outer, minX, minY, invSize, 0);
  return E.tris;
}

// ================================================================ polygons
double polyArea(const Ring& l) { double a = 0; for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++) a += (l[j].x - l[i].x) * (l[j].y + l[i].y); return a / 2; }
static double perimeter(const Ring& l) { double s = 0; for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++) s += std::hypot(l[i].x - l[j].x, l[i].y - l[j].y); return s; }
static gerber::BBox bboxOf(const Ring& l) { gerber::BBox b; for (auto& p : l) b.add(p.x, p.y); return b; }
bool inside(const Ring& l, double x, double y) {
  bool c = false;
  for (size_t i = 0, j = l.size() - 1; i < l.size(); j = i++) { auto& a = l[i]; auto& b = l[j]; if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) c = !c; }
  return c;
}
static Ring simplify(const Ring& l, double tol) {
  if (l.size() < 6) return l;
  size_t far = 0; double fd = -1;
  for (size_t i = 1; i < l.size(); i++) { double d = std::hypot(l[i].x - l[0].x, l[i].y - l[0].y); if (d > fd) { fd = d; far = i; } }
  Ring ring = l; ring.push_back(l[0]);
  std::vector<char> keep(ring.size(), 0); keep[0] = keep[far] = keep[ring.size() - 1] = 1;
  std::vector<std::pair<size_t, size_t>> st = { { 0, far }, { far, ring.size() - 1 } };
  while (!st.empty()) {
    auto [a, b] = st.back(); st.pop_back();
    if (b - a < 2) continue;
    double x0 = ring[a].x, y0 = ring[a].y, x1 = ring[b].x, y1 = ring[b].y, len = std::hypot(x1 - x0, y1 - y0); if (!len) len = 1e-12;
    long mi = -1; double md = 0;
    for (size_t i = a + 1; i < b; i++) { double d = std::fabs((x1 - x0) * (y0 - ring[i].y) - (x0 - ring[i].x) * (y1 - y0)) / len; if (d > md) { md = d; mi = (long)i; } }
    if (md > tol) { keep[mi] = 1; st.push_back({ a, (size_t)mi }); st.push_back({ (size_t)mi, b }); }
  }
  Ring out; for (size_t i = 0; i < ring.size(); i++) if (keep[i]) out.push_back(ring[i]);
  out.pop_back();
  return out.size() >= 3 ? out : l;
}

// ================================================================ drawing and tracing
static std::vector<Ring> marchingSquares(const std::vector<uint8_t>& v, int W, int H, double iso) {
  std::unordered_map<int64_t, int64_t> next; std::vector<int64_t> order;
  std::unordered_map<int64_t, gerber::Pt> pts;
  next.reserve(1 << 16); pts.reserve(1 << 16);
  auto pt = [&](int64_t id, double x, double y) { if (!pts.count(id)) pts[id] = { x, y }; };
  auto hEdge = [&](int x, int y) { int64_t id = 2 * ((int64_t)y * W + x); double a = v[(size_t)y * W + x], b = v[(size_t)y * W + x + 1]; pt(id, x + (iso - a) / (b - a), y); return id; };
  auto vEdge = [&](int x, int y) { int64_t id = 2 * ((int64_t)y * W + x) + 1; double a = v[(size_t)y * W + x], b = v[(size_t)(y + 1) * W + x]; pt(id, x, y + (iso - a) / (b - a)); return id; };
  auto seg = [&](int64_t p, int64_t q) { if (!next.count(p)) order.push_back(p); next[p] = q; };
  for (int y = 0; y < H - 1; y++) for (int x = 0; x < W - 1; x++) {
    double va = v[(size_t)y * W + x], vb = v[(size_t)y * W + x + 1], vc = v[(size_t)(y + 1) * W + x + 1], vd = v[(size_t)(y + 1) * W + x];
    bool a = va > iso, b = vb > iso, c = vc > iso, d = vd > iso;
    int k = (a ? 1 : 0) | (b ? 2 : 0) | (c ? 4 : 0) | (d ? 8 : 0);
    if (k == 0 || k == 15) continue;
    auto T = [&]() { return hEdge(x, y); }; auto R = [&]() { return vEdge(x + 1, y); };
    auto B = [&]() { return hEdge(x, y + 1); }; auto L = [&]() { return vEdge(x, y); };
    // evaluate in the order of the JS (left to right in each call)
    auto S2 = [&](std::function<int64_t()> p, std::function<int64_t()> q) { int64_t P = p(); int64_t Q = q(); seg(P, Q); };
    switch (k) {
      case 1: S2(L, T); break; case 2: S2(T, R); break; case 3: S2(L, R); break; case 4: S2(R, B); break;
      case 6: S2(T, B); break; case 7: S2(L, B); break; case 8: S2(B, L); break; case 9: S2(B, T); break;
      case 11: S2(B, R); break; case 12: S2(R, L); break; case 13: S2(R, T); break; case 14: S2(T, L); break;
      case 5: case 10: {
        bool mid = (va + vb + vc + vd) / 4 > iso;
        if (k == 5) { if (mid) { S2(L, B); S2(R, T); } else { S2(L, T); S2(R, B); } }
        else { if (mid) { S2(T, L); S2(B, R); } else { S2(T, R); S2(B, L); } }
        break;
      }
    }
  }
  std::vector<Ring> rings; std::unordered_set<int64_t> done; done.reserve(next.size() * 2);
  for (int64_t start : order) {
    if (done.count(start)) continue;
    Ring r; int64_t e = start; long guard = 0;
    while (!done.count(e) && guard++ < 5000000) {
      done.insert(e); r.push_back(pts[e]);
      auto it = next.find(e); if (it == next.end()) break; e = it->second;
    }
    if (r.size() >= 3) rings.push_back(std::move(r));
  }
  return rings;
}
static std::vector<Ring> trace(const gerber::BBox& region, double s, const std::function<void(BLContext&)>& draw) {
  int W = (int)std::ceil((region.x1 - region.x0) * s) + 2, H = (int)std::ceil((region.y1 - region.y0) * s) + 2;
  BLImage img(W, H, BL_FORMAT_A8);
  {
    BLContext g(img);
    g.clear_all();
    g.set_transform(BLMatrix2D(s, 0, 0, -s, -region.x0 * s + 1, region.y1 * s + 1));
    g.set_stroke_caps(BL_STROKE_CAP_ROUND); g.set_stroke_join(BL_STROKE_JOIN_ROUND);
    draw(g);
    g.end();
  }
  BLImageData d; img.get_data(&d);
  std::vector<uint8_t> v((size_t)W * H);
  for (int y = 0; y < H; y++) memcpy(&v[(size_t)y * W], (const uint8_t*)d.pixel_data + y * d.stride, W);
  for (int x = 0; x < W; x++) { v[x] = 0; v[(size_t)(H - 1) * W + x] = 0; }
  for (int y = 0; y < H; y++) { v[(size_t)y * W] = 0; v[(size_t)y * W + W - 1] = 0; }
  auto rings = marchingSquares(v, W, H, 127.5);
  std::vector<Ring> out;
  for (auto& r : rings) {
    Ring m; for (auto& p : r) m.push_back({ region.x0 + (p.x + 0.5 - 1) / s, region.y1 - (p.y + 0.5 - 1) / s });
    out.push_back(simplify(m, 0.35 / s));
  }
  return out;
}
static void drawPaste(BLContext& ctx, const std::vector<gerber::Layer>& layers, double offset, double s) {
  double px = 1 / s;
  ctx.set_fill_style(BLRgba32(0xFF000000)); ctx.set_stroke_style(BLRgba32(0xFF000000));
  for (auto& g : layers) for (auto& o : g.ops) {
    ctx.set_comp_op(o.pol ? BL_COMP_OP_SRC_OVER : BL_COMP_OP_DST_OUT);
    if (o.fill) {
      ctx.set_fill_rule(BL_FILL_RULE_NON_ZERO); ctx.fill_path(o.path);
      if (offset > 0 && o.pol) { ctx.set_stroke_width(2 * offset); ctx.stroke_path(o.path); }
    } else {
      double w = o.width + 2 * (o.pol ? offset : 0);
      if (w <= 0 && o.width > 0) continue;
      ctx.set_stroke_width(std::max(w, px)); ctx.stroke_path(o.path);
    }
  }
  if (offset < 0) {
    ctx.set_comp_op(BL_COMP_OP_DST_OUT);
    for (auto& g : layers) for (auto& o : g.ops) if (o.fill && o.pol) { ctx.set_stroke_width(-2 * offset); ctx.stroke_path(o.path); }
  }
  ctx.set_comp_op(BL_COMP_OP_SRC_OVER);
}

// ================================================================ board from files
static bool looksExcellon(const std::string& text) {
  std::string h = text.substr(0, 2000); size_t p = 0;
  while (p < h.size()) { size_t e = h.find('\n', p); if (e == std::string::npos) e = h.size(); std::string l = h.substr(p, e - p);
    size_t a = l.find_first_not_of(" \t\r"); if (a != std::string::npos && l.compare(a, 3, "M48") == 0) return true; p = e + 1; }
  return false;
}
static bool isNonPlated(const std::string& name, const std::string& text) {
  static std::regex rn(R"(npth|non[_ -]?plated|nonplated|unplated)", std::regex::icase), h1(R"(TF\.FileFunction,NonPlated)", std::regex::icase), h2(R"(;\s*TYPE\s*=\s*NON_PLATED)", std::regex::icase);
  if (std::regex_search(name, rn)) return true;
  std::string h = text.substr(0, 3000);
  return std::regex_search(h, h1) || std::regex_search(h, h2);
}
BoardData readBoard(const std::vector<gerber::File>& files) {
  BoardData b; std::string outline;
  for (auto& f : files) {
    bool isDrill = looksExcellon(f.text);
    std::string type = isDrill ? "drill" : gerber::identify(f.name, f.text);
    if (!isDrill && type != "ignore" && !gerber::isGerber(f.text)) type = "ignore";
    b.files.push_back({ f.name, type });
    if (type == "drill") { bool np = isNonPlated(f.name, f.text); for (auto& h : gerber::parseExcellon(f.text).holes) if (!h.slot && h.d > 0) b.holes.push_back({ h.x, h.y, h.d, np }); }
    else if (type == "top-paste" || type == "bottom-paste") {
      gerber::Layer g = gerber::parseGerber(f.text);
      for (auto& w : g.warnings) b.warnings.push_back(f.name + ": " + w);
      (type == "top-paste" ? b.pasteTop : b.pasteBottom).push_back(std::move(g));
    } else if (type == "outline") outline += f.text + "\n";
  }
  std::vector<Ring> loops;
  if (!outline.empty()) { auto bb = gerber::buildBoard({ { "outline", outline, "outline" } }); if (!bb.noOutline) loops = bb.loops; }
  if (loops.empty()) {
    std::vector<gerber::File> f2;
    for (auto& f : files) {
      std::string t = gerber::identify(f.name, f.text);
      if (t.find("copper") == std::string::npos && t.find("paste") == std::string::npos && t.find("mask") == std::string::npos) continue;
      size_t p = t.find("paste"); if (p != std::string::npos) t.replace(p, 5, "copper");
      f2.push_back({ f.name, f.text, t });
    }
    auto bb = gerber::buildBoard(f2);
    if (bb.bbox.valid()) { auto& x = bb.bbox; loops = { { { x.x0, x.y0 }, { x.x1, x.y0 }, { x.x1, x.y1 }, { x.x0, x.y1 }, { x.x0, x.y0 } } }; }
    b.noOutline = true;
    b.warnings.push_back("No closed board outline found: the extents of the layers are used as a rectangle.");
  }
  b.loops = loops;
  double best = 0;
  for (auto& l : loops) { double a = std::fabs(polyArea(l)); if (a > best) { best = a; b.outer = l; } }
  if (!b.outer.empty()) { b.bbox = bboxOf(b.outer); b.hasBBox = true; }
  return b;
}

// ================================================================ meshes
static void cap(std::vector<float>& tris, const Ring& outer, const std::vector<Ring>& holes, double z, bool up) {
  std::vector<double> data; std::vector<uint32_t> holeIdx;
  for (auto& p : outer) { data.push_back(p.x); data.push_back(p.y); }
  for (auto& h : holes) { holeIdx.push_back((uint32_t)(data.size() / 2)); for (auto& p : h) { data.push_back(p.x); data.push_back(p.y); } }
  auto idx = earcut(data, holeIdx);
  for (size_t i = 0; i + 2 < idx.size(); i += 3) {
    uint32_t a = idx[i], b = idx[i + 1], c = idx[i + 2];
    double ax = data[2 * a], ay = data[2 * a + 1], bx = data[2 * b], by = data[2 * b + 1], cx = data[2 * c], cy = data[2 * c + 1];
    bool ccwT = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax) > 0;
    float fz = (float)z;
    if (ccwT == up) tris.insert(tris.end(), { (float)ax, (float)ay, fz, (float)bx, (float)by, fz, (float)cx, (float)cy, fz });
    else tris.insert(tris.end(), { (float)ax, (float)ay, fz, (float)cx, (float)cy, fz, (float)bx, (float)by, fz });
  }
}
static void wall(std::vector<float>& tris, const Ring& r, double z0, double z1) {
  float a = (float)z0, b = (float)z1;
  for (size_t i = 0; i < r.size(); i++) {
    float px = (float)r[i].x, py = (float)r[i].y, qx = (float)r[(i + 1) % r.size()].x, qy = (float)r[(i + 1) % r.size()].y;
    tris.insert(tris.end(), { px, py, a, qx, qy, a, qx, qy, b, px, py, a, qx, qy, b, px, py, b });
  }
}
static void extrude(std::vector<float>& tris, const Ring& outer, const std::vector<Ring>& holes, double z0, double z1) {
  cap(tris, outer, holes, z0, false); cap(tris, outer, holes, z1, true);
  wall(tris, outer, z0, z1); for (auto& h : holes) wall(tris, h, z0, z1);
}
static void cylinder(std::vector<float>& tris, double x, double y, double r, double z0, double z1, double ch) {
  int n = (int)std::max(16.0, std::min(64.0, std::floor(r * 40 + 0.5)));
  std::vector<gerber::Pt> c, t;
  for (int i = 0; i < n; i++) { double a = 2 * M_PI * i / n; c.push_back({ x + r * std::cos(a), y + r * std::sin(a) }); t.push_back({ x + (r - ch) * std::cos(a), y + (r - ch) * std::sin(a) }); }
  float zc = (float)(z1 - ch), Z0 = (float)z0, Z1 = (float)z1, X = (float)x, Y = (float)y;
  for (int i = 0; i < n; i++) {
    int j = (i + 1) % n;
    float cix = (float)c[i].x, ciy = (float)c[i].y, cjx = (float)c[j].x, cjy = (float)c[j].y, tix = (float)t[i].x, tiy = (float)t[i].y, tjx = (float)t[j].x, tjy = (float)t[j].y;
    tris.insert(tris.end(), { cix, ciy, Z0, cjx, cjy, Z0, cjx, cjy, zc, cix, ciy, Z0, cjx, cjy, zc, cix, ciy, zc });
    tris.insert(tris.end(), { cix, ciy, zc, cjx, cjy, zc, tjx, tjy, Z1, cix, ciy, zc, tjx, tjy, Z1, tix, tiy, Z1 });
    tris.insert(tris.end(), { X, Y, Z1, tix, tiy, Z1, tjx, tjy, Z1 });
    tris.insert(tris.end(), { X, Y, Z0, cjx, cjy, Z0, cix, ciy, Z0 });
  }
}

// ================================================================ the stencil
bool build(const BoardData& board, const Options& o, Result& R) {
  R = Result();
  if (!board.hasBBox) return false;
  const auto& layers = board.paste(o.top);
  const gerber::BBox& bb = board.bbox;
  gerber::BBox region; region.x0 = bb.x0 - 1; region.y0 = bb.y0 - 1; region.x1 = bb.x1 + 1; region.y1 = bb.y1 + 1;
  double area = region.w() * region.h(), s = std::max(8.0, std::min(40.0, std::sqrt(14e6 / area)));
  std::vector<Ring> rings;
  if (!layers.empty()) rings = trace(region, s, [&](BLContext& g) { drawPaste(g, layers, o.offset, s); });
  std::vector<Ring> apertures; int islands = 0;
  for (auto& r : rings) { double a = polyArea(r); if (a > 0) { if (a > 0.0004) apertures.push_back(r); } else if (a < 0) islands++; }
  if (islands) R.warnings.push_back(std::to_string(islands) + " pieces of stencil inside openings would fall out; they are left open.");
  { std::vector<Ring> keep; for (auto& r : apertures) { auto b = bboxOf(r); if (b.x1 > bb.x0 && b.x0 < bb.x1 && b.y1 > bb.y0 && b.y0 < bb.y1) keep.push_back(r); } apertures = keep; }
  auto widthOf = [](const Ring& r) { double A = std::fabs(polyArea(r)), P = perimeter(r), d = P * P / 4 - 4 * A; return d > 0 ? (P / 2 - std::sqrt(d)) / 2 : 2 * std::sqrt(A / M_PI); };
  int thin = 0; for (auto& r : apertures) if (widthOf(r) < 0.25) thin++;
  if (thin) R.warnings.push_back(std::to_string(thin) + (thin == 1 ? " opening is" : " openings are") + " narrower than 0.25 mm and may close up when printed.");
  if (layers.empty()) R.warnings.push_back("This side has no paste layer.");
  else if (apertures.empty()) R.warnings.push_back("The paste layer of this side has no openings.");

  double m = o.top ? 1 : -1, B = o.border;
  auto X = [&](double x) { return m * x; };
  gerber::BBox ub; ub.x0 = std::min(X(bb.x0), X(bb.x1)) - B; ub.x1 = std::max(X(bb.x0), X(bb.x1)) + B; ub.y0 = bb.y0 - B; ub.y1 = bb.y1 + B;
  double ch = o.mark ? std::min(B, 6.0) : 0;
  Ring plate = { { ub.x0, ub.y0 }, { ub.x1, ub.y0 }, { ub.x1, ub.y1 }, ch ? gerber::Pt{ ub.x0 + ch, ub.y1 } : gerber::Pt{ ub.x0, ub.y1 } };
  if (ch) plate.push_back({ ub.x0, ub.y1 - ch });
  auto toUse = [&](const Ring& r) { Ring o2; for (auto& p : r) o2.push_back({ X(p.x), p.y }); return o2; };
  std::vector<Ring> ap; for (auto& r : apertures) ap.push_back(toUse(r));
  Ring pocket; bool hasPocket = false;
  if (o.frame == "pocket") {
    if (o.clear * 2 + 1 >= B) R.warnings.push_back("The border is too narrow for the frame.");
    gerber::BBox reg; reg.x0 = bb.x0 - o.clear - 1; reg.y0 = bb.y0 - o.clear - 1; reg.x1 = bb.x1 + o.clear + 1; reg.y1 = bb.y1 + o.clear + 1;
    double s2 = std::max(8.0, std::min(40.0, std::sqrt(6e6 / (reg.w() * reg.h()))));
    auto r = trace(reg, s2, [&](BLContext& g) {
      BLPath p; for (size_t i = 0; i < board.outer.size(); i++) { if (i) p.line_to(board.outer[i].x, board.outer[i].y); else p.move_to(board.outer[i].x, board.outer[i].y); }
      p.close();
      g.set_fill_style(BLRgba32(0xFF000000)); g.set_stroke_style(BLRgba32(0xFF000000)); g.fill_path(p);
      if (o.clear > 0) { g.set_stroke_width(2 * o.clear); g.stroke_path(p); }
    });
    const Ring* best = nullptr; for (auto& q : r) if (!best || std::fabs(polyArea(q)) > std::fabs(polyArea(*best))) best = &q;
    if (best) { pocket = toUse(*best); hasPocket = true; }
  } else if (o.frame == "rect") {
    double c = o.clear;
    pocket = toUse({ { bb.x0 - c, bb.y0 - c }, { bb.x1 + c, bb.y0 - c }, { bb.x1 + c, bb.y1 + c }, { bb.x0 - c, bb.y1 + c } }); hasPocket = true;
  }
  for (auto& h : o.pins) R.pins.push_back({ X(h.x), h.y, std::max(0.3, h.d - o.pinClear) });
  for (auto& p : R.pins) { for (auto& r : ap) if (inside(r, p.x, p.y)) { R.warnings.push_back("A pin sits in a paste opening."); break; } }

  auto P = [&](const gerber::Pt& pt) { return gerber::Pt{ pt.x - ub.x0, ub.y1 - pt.y }; };
  auto ccw = [](Ring r) { if (polyArea(r) < 0) std::reverse(r.begin(), r.end()); return r; };
  auto ring = [&](const Ring& r) { Ring q; for (auto& p : r) q.push_back(P(p)); return ccw(q); };
  auto rev = [](Ring r) { std::reverse(r.begin(), r.end()); return r; };
  std::vector<Ring> holes; for (auto& r : ap) holes.push_back(rev(ring(r)));
  auto& tris = R.mesh;
  if (hasPocket && o.frameH > 0) {
    Ring pk = ring(pocket); double z1 = o.thick + o.frameH;
    cap(tris, pk, holes, 0, false); cap(tris, pk, holes, o.thick, true);
    for (auto& h : holes) wall(tris, h, 0, o.thick);
    Ring pl = ring(plate);
    cap(tris, pl, { rev(pk) }, 0, false); cap(tris, pl, { rev(pk) }, z1, true);
    wall(tris, pl, 0, z1); wall(tris, rev(pk), o.thick, z1);
  } else extrude(tris, ring(plate), holes, 0, o.thick);
  for (auto& p : R.pins) { auto q = P({ p.x, p.y }); cylinder(tris, q.x, q.y, p.d / 2, o.thick / 2, o.thick + o.pinLen, std::min(0.25, p.d / 6)); }
  R.apertures = ap; R.plate = plate; R.pocket = pocket; R.hasPocket = hasPocket; R.ub = ub;
  R.W = ub.x1 - ub.x0; R.H = ub.y1 - ub.y0; R.Z = o.thick + std::max(hasPocket ? o.frameH : 0.0, !R.pins.empty() ? o.pinLen : 0.0);
  R.openings = (int)ap.size(); R.triangles = (int)(tris.size() / 9);
  for (auto& r : ap) R.area += std::fabs(polyArea(r));
  return true;
}

std::vector<uint8_t> stl(const std::vector<float>& mesh, const std::string& name) {
  size_t n = mesh.size() / 9;
  std::vector<uint8_t> buf(84 + 50 * n, 0);
  std::string head = ("Solder paste stencil " + name).substr(0, 79);
  for (size_t i = 0; i < head.size(); i++) buf[i] = (uint8_t)(head[i] & 127);
  uint32_t nn = (uint32_t)n; memcpy(&buf[80], &nn, 4);
  for (size_t t = 0, o = 84; t < n; t++, o += 50) {
    const float* k = &mesh[t * 9];
    double ax = k[0], ay = k[1], az = k[2], bx = k[3], by = k[4], bz = k[5], cx = k[6], cy = k[7], cz = k[8];
    double nx = (by - ay) * (cz - az) - (bz - az) * (cy - ay), ny = (bz - az) * (cx - ax) - (bx - ax) * (cz - az), nz = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    double l = std::sqrt(nx * nx + ny * ny + nz * nz); if (!l) l = 1;
    float nv[3] = { (float)(nx / l), (float)(ny / l), (float)(nz / l) };
    memcpy(&buf[o], nv, 12); memcpy(&buf[o + 12], k, 36);
  }
  return buf;
}
std::string svg(const Result& r, const std::string& name) {
  auto f = [](double v) { double x = std::floor(v * 1000 + 0.5) / 1000; char b[32]; snprintf(b, sizeof b, "%.3f", x); std::string s = b;
    while (s.back() == '0') s.pop_back(); if (s.back() == '.') s.pop_back(); return s == "-0" ? std::string("0") : s; };
  const auto& ub = r.ub;
  auto path = [&](const Ring& q) { std::string s = "M"; for (size_t i = 0; i < q.size(); i++) { if (i) s += "L"; s += f(q[i].x - ub.x0) + " " + f(ub.y1 - q[i].y); } return s + "Z"; };
  double W = ub.x1 - ub.x0, H = ub.y1 - ub.y0;
  std::string nm; for (char c : name.empty() ? std::string("stencil") : name) if (c != '<' && c != '&') nm += c;
  std::string aps; for (auto& a : r.apertures) aps += path(a);
  return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + f(W) + "mm\" height=\"" + f(H) + "mm\" viewBox=\"0 0 " + f(W) + " " + f(H) + "\">\n" +
         "<title>" + nm + " solder paste stencil</title>\n" +
         "<path d=\"" + path(r.plate) + "\" fill=\"none\" stroke=\"#000\" stroke-width=\"0.05\"/>\n" +
         "<path d=\"" + aps + "\" fill=\"#000\" stroke=\"none\"/>\n</svg>\n";
}

}  // namespace stencil
