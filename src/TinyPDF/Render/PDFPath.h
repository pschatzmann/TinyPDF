/**
 * @file PDFPath.h
 * @brief Matrix, path and the conversion of lines to shapes
 */
#pragma once

#include <math.h>

#include <memory>
#include <vector>

#include "PDFInput.h"

/**
 * @brief Position in pixels
 */
struct PDFPoint {
  float x, y;
};

/**
 * @brief Transformation: x' = a*x + c*y + e, y' = b*x + d*y + f
 */
struct PDFMatrix {
  float a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;

  /// Matrix which does not change anything
  PDFMatrix() = default;
  /// Matrix with the 6 values of a PDF document
  PDFMatrix(float a_, float b_, float c_, float d_, float e_, float f_)
      : a(a_), b(b_), c(c_), d(d_), e(e_), f(f_) {}

  /// Converts a position
  PDFPoint apply(float x, float y) const {
    return {a * x + c * y + e, b * x + d * y + f};
  }
  /// First this matrix and then the other one
  PDFMatrix then(const PDFMatrix& m) const {
    return PDFMatrix(a * m.a + b * m.c, a * m.b + b * m.d, c * m.a + d * m.c,
                     c * m.b + d * m.d, e * m.a + f * m.c + m.e,
                     e * m.b + f * m.d + m.f);
  }
  /// Change of the area
  float determinant() const { return a * d - b * c; }
  /// Average scale
  float scale() const { return sqrtf(fabsf(determinant())); }
  /// True if the matrix can be inverted
  bool isValid() const {
    float det = determinant();
    return det == det && fabsf(det) > 1e-12f && fabsf(det) < 1e12f;
  }
  /// Matrix for the opposite direction
  PDFMatrix inverse() const {
    float det = determinant();
    return PDFMatrix(d / det, -b / det, -c / det, a / det, (c * f - d * e) / det,
                     (b * e - a * f) / det);
  }
};

/**
 * @brief Limits of an area in pixels: x1 and y1 are not included
 */
struct PDFRect {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  /// True if there are no pixels
  bool isEmpty() const { return x0 >= x1 || y0 >= y1; }
  /// Common area
  PDFRect intersect(const PDFRect& r) const {
    PDFRect result;
    result.x0 = x0 > r.x0 ? x0 : r.x0;
    result.y0 = y0 > r.y0 ? y0 : r.y0;
    result.x1 = x1 < r.x1 ? x1 : r.x1;
    result.y1 = y1 < r.y1 ? y1 : r.y1;
    return result;
  }
};

/**
 * @brief Receives the straight lines of a shape
 */
class PDFLineOutput {
 public:
  /// Allows to delete subclasses
  virtual ~PDFLineOutput() = default;
  /// Starts a new part
  virtual void moveTo(PDFPoint p) = 0;
  /// Line from the last position
  virtual void lineTo(PDFPoint p) = 0;
  /// End of a part of the path
  virtual void endPart(bool closed) = 0;
};

/**
 * @brief Path with lines and curves in pixels
 */
class PDFPath {
 public:
  /// Removes all lines but keeps the memory
  void clear() {
    _points.clear();
    _ops.clear();
  }
  /// True if there are no lines
  bool isEmpty() const { return _ops.empty(); }
  /// Number of operations
  size_t size() const { return _ops.size(); }

  /// Starts a new part
  void moveTo(PDFPoint p) {
    if (!_ops.empty() && _ops.back() == Move) {
      _points.back() = limit(p);
    } else {
      add(Move, p);
    }
    _start = p;
  }
  /// Adds a line
  void lineTo(PDFPoint p) {
    if (!begin(p)) add(Line, p);
  }
  /// Adds a Bezier curve with 2 control points
  void curveTo(PDFPoint p1, PDFPoint p2, PDFPoint p) {
    begin(p1);
    _points.push_back(limit(p1));
    _points.push_back(limit(p2));
    add(Curve, p);
  }
  /// Adds a line to the start of the part
  void close() {
    if (!_ops.empty() && _ops.back() != Close) _ops.push_back(Close);
  }

  /// Provides the path as straight lines
  void flatten(PDFLineOutput& out) const {
    size_t n = 0;
    PDFPoint start{0, 0}, last{0, 0};
    bool isOpen = false;
    for (uint8_t op : _ops) {
      if (op != Move && op != Close && !isOpen) {
        out.moveTo(start);  // continues after a closed part
        last = start;
        isOpen = true;
      }
      switch (op) {
        case Move:
          if (isOpen) out.endPart(false);
          start = last = _points[n++];
          out.moveTo(start);
          isOpen = true;
          break;
        case Line:
          last = _points[n++];
          out.lineTo(last);
          break;
        case Curve:
          flattenCurve(out, last, _points[n], _points[n + 1], _points[n + 2]);
          last = _points[n + 2];
          n += 3;
          break;
        case Close:
          if (isOpen) out.endPart(true);
          isOpen = false;
          break;
      }
    }
    if (isOpen) out.endPart(false);
  }

  /// Checks if this is a rectangle which is parallel to the axes
  bool isRectangle(float& x0, float& y0, float& x1, float& y1) const {
    size_t n = _points.size();
    if (n < 4 || n > 5) return false;
    for (size_t j = 0; j < _ops.size(); ++j) {
      uint8_t expected = j == 0 ? Move : j < n ? Line : Close;
      if (_ops[j] != expected) return false;
    }
    const std::vector<PDFPoint>& p = _points;
    if (n == 5 && (!same(p[4].x, p[0].x) || !same(p[4].y, p[0].y))) return false;
    bool first = same(p[0].y, p[1].y) && same(p[1].x, p[2].x) &&
                 same(p[2].y, p[3].y) && same(p[3].x, p[0].x);
    bool second = same(p[0].x, p[1].x) && same(p[1].y, p[2].y) &&
                  same(p[2].x, p[3].x) && same(p[3].y, p[0].y);
    if (!first && !second) return false;
    x0 = fminf(p[0].x, p[2].x);
    x1 = fmaxf(p[0].x, p[2].x);
    y0 = fminf(p[0].y, p[2].y);
    y1 = fmaxf(p[0].y, p[2].y);
    return true;
  }

  /// Moves horizontal and vertical lines to the pixel grid: so thin lines are not
  /// distributed to 2 rows. Other paths are not changed.
  void alignLines(float width) {
    // Some programs draw a line with many separate dots: they must fill the
    // pixels, otherwise the result is grey
    if (_ops.size() == 2 && _ops[0] == Move && _ops[1] == Line) {
      PDFPoint &a = _points[0], &b = _points[1];
      const float dx = fabsf(a.x - b.x), dy = fabsf(a.y - b.y);
      if (dy < 0.01f && dx > 0 && dx < 1) {
        a.x = floorf((a.x + b.x) / 2);
        b.x = a.x + 1;
      } else if (dx < 0.01f && dy > 0 && dy < 1) {
        a.y = floorf((a.y + b.y) / 2);
        b.y = a.y + 1;
      }
    }
    const bool isOdd = static_cast<int>(width + 0.5f) % 2 == 1;
    auto align = [isOdd](float v) {
      return isOdd ? floorf(v) + 0.5f : floorf(v + 0.5f);
    };
    // the first pass checks and the second one changes the points
    for (int pass = 0; pass < 2; ++pass) {
      size_t n = 0, start = 0, lastIndex = 0;
      PDFPoint first{0, 0}, last{0, 0};
      for (uint8_t op : _ops) {
        if (op == Curve) return;
        if (op == Move) {
          start = lastIndex = n++;
          first = last = _points[start];
          continue;
        }
        const size_t index = op == Close ? start : n++;
        const PDFPoint p = op == Close ? first : _points[index];
        const bool isHorizontal = same(p.y, last.y), isVertical = same(p.x, last.x);
        if (pass == 0 && !isHorizontal && !isVertical) return;
        if (pass == 1 && isHorizontal && !isVertical) {
          _points[lastIndex].y = _points[index].y = align(last.y);
        } else if (pass == 1 && isVertical && !isHorizontal) {
          _points[lastIndex].x = _points[index].x = align(last.x);
        }
        last = p;
        lastIndex = index;
      }
    }
  }

  /// Limits of all points: curves are inside of their control points
  bool bounds(float& x0, float& y0, float& x1, float& y1) const {
    if (_points.empty()) return false;
    x0 = x1 = _points[0].x;
    y0 = y1 = _points[0].y;
    for (const PDFPoint& p : _points) {
      x0 = fminf(x0, p.x);
      x1 = fmaxf(x1, p.x);
      y0 = fminf(y0, p.y);
      y1 = fmaxf(y1, p.y);
    }
    return true;
  }

 protected:
  enum Op : uint8_t { Move, Line, Curve, Close };
  std::vector<PDFPoint> _points;
  std::vector<uint8_t> _ops;
  PDFPoint _start{0, 0};

  /// Avoids problems with extreme values
  static PDFPoint limit(PDFPoint p) { return {limit(p.x), limit(p.y)}; }
  /// Limits a coordinate and replaces invalid numbers
  static float limit(float v) {
    return !(v == v) ? 0 : v > 30000 ? 30000 : v < -30000 ? -30000 : v;
  }
  /// True if there is no visible difference
  static bool same(float a, float b) { return fabsf(a - b) < 0.01f; }

  /// Starts the path if the move is missing
  bool begin(PDFPoint p) {
    if (!_ops.empty()) return false;
    moveTo(p);
    return true;
  }

  /// Adds an operation with its last point
  void add(Op op, PDFPoint p) {
    _points.push_back(limit(p));
    _ops.push_back(op);
  }

  /// Converts the curve to lines
  static void flattenCurve(PDFLineOutput& out, PDFPoint p0, PDFPoint p1, PDFPoint p2,
                           PDFPoint p3) {
    float dx1 = p0.x - 2 * p1.x + p2.x, dy1 = p0.y - 2 * p1.y + p2.y;
    float dx2 = p1.x - 2 * p2.x + p3.x, dy2 = p1.y - 2 * p2.y + p3.y;
    float d = fmaxf(dx1 * dx1 + dy1 * dy1, dx2 * dx2 + dy2 * dy2);
    // max distance of 0.15 pixels
    int steps = static_cast<int>(ceilf(sqrtf(sqrtf(d) * 0.75f / 0.15f)));
    steps = steps < 1 ? 1 : steps > 100 ? 100 : steps;
    for (int j = 1; j < steps; ++j) {
      float t = static_cast<float>(j) / steps, u = 1 - t;
      float b0 = u * u * u, b1 = 3 * u * u * t, b2 = 3 * u * t * t, b3 = t * t * t;
      out.lineTo({b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x,
                  b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y});
    }
    out.lineTo(p3);
  }
};

/**
 * @brief Settings for lines: sizes in pixels
 */
struct PDFStroke {
  float width = 1;
  float miterLimit = 10;
  uint8_t cap = 0;   // 0 butt, 1 round, 2 square
  uint8_t join = 0;  // 0 miter, 1 round, 2 bevel
  std::vector<float> dash;
  float dashStart = 0;

  /// Max distance of the painted pixels from the path
  float extent() const {
    float result = width / 2 + 1;
    if (join == 0) result *= fmaxf(1, fminf(miterLimit, 20));
    if (cap == 2) result *= 1.5f;
    return result;
  }
};

/**
 * @brief Receives polygons
 */
class PDFPolygonOutput {
 public:
  /// Allows to delete subclasses
  virtual ~PDFPolygonOutput() = default;
  /// Receives a closed polygon
  virtual void polygon(const PDFPoint* points, int count) = 0;
};

/**
 * @brief Converts lines to polygons with the same direction: they can overlap
 */
class PDFStroker : public PDFLineOutput {
 public:
  /// Sends the polygons to the output
  PDFStroker(const PDFStroke& stroke, PDFPolygonOutput& out)
      : _stroke(stroke), _out(out), _half(stroke.width / 2) {}

  /// Starts a new line
  void moveTo(PDFPoint p) override {
    _first = _last = p;
    _count = 0;
  }

  /// Converts a part of the line and its connection
  void lineTo(PDFPoint p) override {
    float dx = p.x - _last.x, dy = p.y - _last.y;
    float len = sqrtf(dx * dx + dy * dy);
    if (len < 1e-4f) return;
    PDFPoint dir{dx / len, dy / len};
    if (_count > 0) {
      join(_last, _dir, dir);
    } else {
      _firstDir = dir;
    }
    segment(_last, p, dir);
    _last = p;
    _dir = dir;
    ++_count;
  }

  /// Adds the ends of the line or connects them
  void endPart(bool closed) override {
    if (closed) {
      lineTo(_first);
      if (_count > 0) {
        join(_first, _dir, _firstDir);
        _count = 0;
        return;
      }
    }
    if (_count == 0) {
      // a dot
      if (_stroke.cap == 1) circle(_first);
      if (_stroke.cap == 2) {
        segment({_first.x - _half, _first.y}, {_first.x + _half, _first.y}, {1, 0});
      }
      return;
    }
    cap(_first, {-_firstDir.x, -_firstDir.y});
    cap(_last, _dir);
    _count = 0;
  }

 protected:
  const PDFStroke& _stroke;
  PDFPolygonOutput& _out;
  float _half;
  PDFPoint _first{0, 0}, _last{0, 0}, _dir{1, 0}, _firstDir{1, 0};
  uint32_t _count = 0;

  /// Rectangle for a straight part of the line
  void segment(PDFPoint a, PDFPoint b, PDFPoint dir) {
    float nx = -dir.y * _half, ny = dir.x * _half;
    PDFPoint p[4] = {{a.x + nx, a.y + ny},
                     {b.x + nx, b.y + ny},
                     {b.x - nx, b.y - ny},
                     {a.x - nx, a.y - ny}};
    _out.polygon(p, 4);
  }

  /// End of a line: the direction points outwards
  void cap(PDFPoint p, PDFPoint dir) {
    if (_stroke.cap == 1) circle(p);
    if (_stroke.cap == 2) {
      segment(p, {p.x + dir.x * _half, p.y + dir.y * _half}, dir);
    }
  }

  /// Fills the gap between two parts of a line
  void join(PDFPoint p, PDFPoint d1, PDFPoint d2) {
    float cross = d1.x * d2.y - d1.y * d2.x;
    float dot = d1.x * d2.x + d1.y * d2.y;
    // not visible: thin lines or nearly the same direction
    if (_half < 0.6f || (fabsf(cross) < 0.02f && dot > 0)) return;
    if (_stroke.join == 1) return circle(p);
    float side = cross > 0 ? -_half : _half;
    PDFPoint q[4] = {p,
                     {p.x - d1.y * side, p.y + d1.x * side},
                     {0, 0},
                     {p.x - d2.y * side, p.y + d2.x * side}};
    // miter length / width = 1 / sin(angle / 2) = 1 / cos(turn / 2)
    float cos2 = (1 + dot) / 2;
    if (_stroke.join == 0 && cos2 * _stroke.miterLimit * _stroke.miterLimit >= 1 &&
        cos2 > 1e-4f) {
      q[2] = {p.x + (q[1].x + q[3].x - 2 * p.x) / (2 * cos2),
              p.y + (q[1].y + q[3].y - 2 * p.y) / (2 * cos2)};
      _out.polygon(q, 4);
    } else {
      q[2] = q[3];
      _out.polygon(q, 3);
    }
  }

  /// Circle with the width of the line
  void circle(PDFPoint p) {
    PDFPoint points[24];
    int n = _half < 1.5f ? 8 : _half < 6 ? 14 : 24;
    for (int j = 0; j < n; ++j) {
      float angle = 6.2831853f * j / n;
      points[j] = {p.x + cosf(angle) * _half, p.y + sinf(angle) * _half};
    }
    _out.polygon(points, n);
  }
};

/**
 * @brief Splits the lines into dashes: only in the visible area, because a line can
 * be much longer than the display
 */
class PDFDasher : public PDFLineOutput {
 public:
  /// Only dashes between areaMin and areaMax are painted
  PDFDasher(const PDFStroke& stroke, PDFLineOutput& out, PDFPoint areaMin,
            PDFPoint areaMax)
      : _dash(stroke.dash),
        _start(stroke.dashStart),
        _out(out),
        _areaMin(areaMin),
        _areaMax(areaMax) {
    for (float len : _dash) _total += len;
  }

  /// false for a normal line
  static bool isDashed(const PDFStroke& stroke) {
    float total = 0;
    for (float len : stroke.dash) total += len;
    return total > 0.5f;  // smaller dashes are not visible
  }

  /// Starts a new line and its dashes
  void moveTo(PDFPoint p) override {
    _first = _last = p;
    locate(_start);
    if (isOn()) _out.moveTo(p);
  }

  /// Splits a straight line
  void lineTo(PDFPoint p) override {
    const float dx = p.x - _last.x, dy = p.y - _last.y;
    const float len = sqrtf(dx * dx + dy * dy);
    if (len <= 0) return;
    float from = 0, to = 1;
    if (!visible(_last.x, dx, _areaMin.x, _areaMax.x, from, to) ||
        !visible(_last.y, dy, _areaMin.y, _areaMax.y, from, to)) {
      from = to = 1;
    }
    float pos = 0;
    if (from > 0) {
      pos = from * len;
      skip(pos, {_last.x + dx * from, _last.y + dy * from});
    }
    const float end = to * len;
    while (end - pos > _left) {
      pos += _left;
      PDFPoint q{_last.x + dx * pos / len, _last.y + dy * pos / len};
      if (isOn()) {
        _out.lineTo(q);
        _out.endPart(false);
      }
      // a dash can have the length 0
      _index = (_index + 1) % (2 * _dash.size());
      _left = _dash[_index % _dash.size()];
      if (isOn()) _out.moveTo(q);
    }
    if (to < 1) {
      if (isOn()) _out.lineTo({_last.x + dx * to, _last.y + dy * to});
      skip(len - pos, p);
    } else {
      _left -= end - pos;
      if (isOn()) _out.lineTo(p);
    }
    _last = p;
  }

  /// Ends the current dash
  void endPart(bool closed) override {
    if (closed) lineTo(_first);
    if (isOn()) _out.endPart(false);
  }

 protected:
  const std::vector<float>& _dash;
  float _start;
  PDFLineOutput& _out;
  PDFPoint _areaMin, _areaMax;
  float _total = 0;
  float _left = 0;
  size_t _index = 0;
  PDFPoint _first{0, 0}, _last{0, 0};

  /// True for a dash and false for a gap
  bool isOn() const { return _index % 2 == 0; }

  /// Finds the dash at the indicated position
  void locate(float pos) {
    _index = 0;
    pos = fmodf(pos, _total * 2);
    if (pos < 0) pos += _total * 2;
    while (_index < 2 * _dash.size() - 1 && pos >= _dash[_index % _dash.size()]) {
      pos -= _dash[_index % _dash.size()];
      ++_index;
    }
    _left = fmaxf(_dash[_index % _dash.size()] - pos, 0);
  }

  /// Moves to the point p without painting
  void skip(float distance, PDFPoint p) {
    if (isOn()) _out.endPart(false);
    float pos = distance - _left;
    for (size_t j = 0; j <= _index; ++j) pos += _dash[j % _dash.size()];
    locate(pos);
    if (isOn()) _out.moveTo(p);
  }

  /// Reduces the range (0 to 1) to the part between the limits
  static bool visible(float start, float delta, float min, float max, float& from,
                      float& to) {
    if (delta == 0) return start >= min && start <= max;
    float a = (min - start) / delta, b = (max - start) / delta;
    from = fmaxf(from, fminf(a, b));
    to = fminf(to, fmaxf(a, b));
    return from < to;
  }
};
