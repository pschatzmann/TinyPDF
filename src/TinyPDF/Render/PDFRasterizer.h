/**
 * @file PDFRasterizer.h
 * @brief Converts shapes to pixels with anti-aliasing
 */
#pragma once

#include <algorithm>

#include "PDFPath.h"

/**
 * @brief Shape which can be filled: a path or a line
 */
struct PDFShape {
  const PDFPath* path = nullptr;
  const PDFStroke* stroke = nullptr;  ///< draws the lines of the path if defined
  bool evenOdd = false;
};

/**
 * @brief Calculates for each pixel of a row how much of it is covered by a shape.
 *
 * We do not need any memory for the pixels of the page. The edges of the shape
 * are calculated for some rows: if there are too many of them, we reduce the
 * number of rows. So the memory is limited, even for very complex shapes.
 */
class PDFRasterizer : protected PDFLineOutput, protected PDFPolygonOutput {
 public:
  /// Defines the shape and the relevant area
  void begin(const PDFShape& shape, const PDFRect& area) {
    _shape = shape;
    _area = area;
    _bandStart = _bandEnd = area.y0;
    _bandSize = area.y1 - area.y0;
    _lastRow = kNone;
  }

  /// Coverage (0-255) for the pixels area.x0 - area.x1. Returns nullptr if the
  /// row is empty.
  uint8_t* row(int y) {
    if (y < _area.y0 || y >= _area.y1 || _area.isEmpty()) return nullptr;
    if (y == _lastRow) return _lastResult;  // clipping: used by many shapes
    if (y < _bandStart || y >= _bandEnd) loadBand(y);
    _lastRow = y;
    _lastResult = _edges.empty() ? nullptr : scan(y);
    return _lastResult;
  }

 protected:
  /**
   * @brief Line of a shape: the direction matters
   */
  struct Edge {
    float x, slope;  // x at y0
    float y0, y1;
    /// First position of the edge
    float top() const { return y0 < y1 ? y0 : y1; }
    /// Last position of the edge
    float bottom() const { return y0 < y1 ? y1 : y0; }
  };
  /**
   * @brief Position where an edge crosses the current sub row
   */
  struct Crossing {
    float x;
    int8_t direction;
  };
  static constexpr int kLines = 4;    // sub rows
  static constexpr int kUnits = 64;   // per pixel and sub row

  static constexpr int kNone = -1000000;

  PDFShape _shape;
  PDFRect _area;
  int _lastRow = kNone;
  uint8_t* _lastResult = nullptr;
  int _bandStart = 0, _bandEnd = 0, _bandSize = 0;
  bool _overflow = false;
  std::vector<Edge> _edges;
  std::vector<uint32_t> _active;
  size_t _nextEdge = 0;
  int _nextRow = 0;
  std::vector<Crossing> _crossings;
  std::vector<int16_t> _delta;
  std::vector<uint8_t> _coverage;
  PDFPoint _first{0, 0}, _last{0, 0};

  /// Calculates the edges for the next rows
  void loadBand(int y) {
    if (_bandSize < 1) _bandSize = 1;
    while (true) {
      _bandStart = y;
      _bandEnd = std::min(y + _bandSize, _area.y1);
      _edges.clear();
      _overflow = false;
      addEdges();
      if (!_overflow || _bandSize <= 1) break;
      _bandSize = (_bandEnd - _bandStart) / 2;
      if (_bandSize < 1) _bandSize = 1;
    }
    std::sort(_edges.begin(), _edges.end(),
              [](const Edge& a, const Edge& b) { return a.top() < b.top(); });
    _active.clear();
    _nextEdge = 0;
    _nextRow = y;
  }

  /// Converts the shape to edges
  void addEdges() {
    if (_shape.stroke == nullptr) {
      _shape.path->flatten(*this);
      return;
    }
    PDFStroker stroker(*_shape.stroke, *this);
    if (PDFDasher::isDashed(*_shape.stroke)) {
      const float margin = _shape.stroke->extent();
      PDFDasher dasher(*_shape.stroke, stroker, {_area.x0 - margin, _bandStart - margin},
                       {_area.x1 + margin, _bandEnd + margin});
      _shape.path->flatten(dasher);
    } else {
      _shape.path->flatten(stroker);
    }
  }

  /// Starts a part of the path
  void moveTo(PDFPoint p) override { _first = _last = p; }
  /// Adds an edge
  void lineTo(PDFPoint p) override {
    edge(_last, p);
    _last = p;
  }
  /// Closes the part, because we fill it
  void endPart(bool) override { edge(_last, _first); }

  /// Adds a polygon: always with the same direction
  void polygon(const PDFPoint* p, int count) override {
    float area = 0;
    for (int j = 0; j < count; ++j) {
      const PDFPoint& q = p[(j + 1) % count];
      area += p[j].x * q.y - q.x * p[j].y;
    }
    for (int j = 0; j < count; ++j) {
      const PDFPoint& q = p[(j + 1) % count];
      if (area >= 0) {
        edge(p[j], q);
      } else {
        edge(q, p[j]);
      }
    }
  }

  /// Adds an edge if it is relevant for the current rows
  void edge(PDFPoint a, PDFPoint b) {
    if (a.y == b.y || _overflow) return;
    if ((a.y < _bandStart && b.y < _bandStart) || (a.y > _bandEnd && b.y > _bandEnd)) {
      return;
    }
    // the right side does not matter
    if (a.x > _area.x1 && b.x > _area.x1) return;
    if (_edges.size() >= TINYPDF_MAX_EDGES && _bandSize > 1) {
      _overflow = true;
      return;
    }
    Edge edge;
    edge.slope = (b.x - a.x) / (b.y - a.y);
    edge.x = a.x;
    edge.y0 = a.y;
    edge.y1 = b.y;
    _edges.push_back(edge);
  }

  /// Calculates the coverage of a row
  uint8_t* scan(int y) {
    const int width = _area.x1 - _area.x0;
    if (y < _nextRow) {
      _active.clear();
      _nextEdge = 0;
    }
    _nextRow = y + 1;
    // add and remove edges
    while (_nextEdge < _edges.size() && _edges[_nextEdge].top() < y + 1) {
      _active.push_back(_nextEdge++);
    }
    size_t used = 0;
    for (uint32_t index : _active) {
      if (_edges[index].bottom() > y) _active[used++] = index;
    }
    _active.resize(used);
    if (used == 0) return nullptr;

    _delta.assign(width + 2, 0);
    bool isEmpty = true;
    for (int line = 0; line < kLines; ++line) {
      const float at = y + (line + 0.5f) / kLines;
      _crossings.clear();
      for (uint32_t index : _active) {
        const Edge& e = _edges[index];
        if (at < e.top() || at >= e.bottom()) continue;
        _crossings.push_back(
            {e.x + (at - e.y0) * e.slope, static_cast<int8_t>(e.y0 < e.y1 ? 1 : -1)});
      }
      std::sort(_crossings.begin(), _crossings.end(),
                [](const Crossing& a, const Crossing& b) { return a.x < b.x; });
      int winding = 0;
      for (size_t j = 0; j < _crossings.size(); ++j) {
        const bool wasInside = _shape.evenOdd ? (winding & 1) : winding != 0;
        if (wasInside) isEmpty &= !addSpan(_crossings[j - 1].x, _crossings[j].x, width);
        winding += _crossings[j].direction;
      }
      // edges on the right side have been ignored
      if (_shape.evenOdd ? (winding & 1) : winding != 0) {
        isEmpty &= !addSpan(_crossings.back().x, _area.x1, width);
      }
    }
    if (isEmpty) return nullptr;
    _coverage.resize(width);
    int sum = 0;
    for (int x = 0; x < width; ++x) {
      sum += _delta[x];
      _coverage[x] = sum >= kLines * kUnits ? 255 : sum <= 0 ? 0 : sum;
    }
    return _coverage.data();
  }

  /// Adds a horizontal range of a sub row: false if it is empty
  bool addSpan(float x0, float x1, int width) {
    x0 = (x0 - _area.x0) * kUnits;
    x1 = (x1 - _area.x0) * kUnits;
    const float limit = static_cast<float>(width) * kUnits;
    int a = x0 <= 0 ? 0 : x0 >= limit ? static_cast<int>(limit) : static_cast<int>(x0 + 0.5f);
    int b = x1 <= 0 ? 0 : x1 >= limit ? static_cast<int>(limit) : static_cast<int>(x1 + 0.5f);
    if (a >= b) return false;
    int pa = a / kUnits, pb = b / kUnits, fa = a % kUnits, fb = b % kUnits;
    if (pa == pb) {
      _delta[pa] += b - a;
      _delta[pa + 1] -= b - a;
    } else {
      _delta[pa] += kUnits - fa;
      _delta[pa + 1] += fa;
      _delta[pb] += fb - kUnits;
      _delta[pb + 1] -= fb;
    }
    return true;
  }
};

/**
 * @brief Clipping: a rectangle and any number of other shapes
 */
struct PDFClipPath {
  PDFPath path;
  bool evenOdd = false;
  std::shared_ptr<PDFClipPath> previous;
  PDFRasterizer rasterizer;
  PDFRect area;
};

/**
 * @brief Visible area: a rectangle which can be combined with other shapes
 */
class PDFClip {
 public:
  PDFRect rect;

  /// Reduces the visible area
  void add(const PDFPath& path, bool evenOdd) {
    float x0, y0, x1, y1;
    if (!path.bounds(x0, y0, x1, y1)) {
      rect.x1 = rect.x0;  // nothing is visible
      return;
    }
    const bool isRectangle = path.isRectangle(x0, y0, x1, y1);
    PDFRect limits;
    limits.x0 = static_cast<int>(floorf(x0 + 0.01f));
    limits.y0 = static_cast<int>(floorf(y0 + 0.01f));
    limits.x1 = static_cast<int>(ceilf(x1 - 0.01f));
    limits.y1 = static_cast<int>(ceilf(y1 - 0.01f));
    rect = rect.intersect(limits);
    if (isRectangle || rect.isEmpty()) return;
    std::shared_ptr<PDFClipPath> clip = std::make_shared<PDFClipPath>();
    clip->path = path;
    clip->evenOdd = evenOdd;
    clip->previous = _paths;
    clip->area = rect;
    PDFShape shape;
    shape.path = &clip->path;
    shape.evenOdd = evenOdd;
    clip->rasterizer.begin(shape, rect);
    _paths = clip;
  }

  /// True if there are no additional shapes
  bool isRectangle() const { return !_paths; }

  /// Multiplies the coverage of the pixels with the clipping shapes: returns
  /// false if nothing is left
  bool apply(int y, int x0, int x1, uint8_t* coverage) const {
    for (PDFClipPath* clip = _paths.get(); clip != nullptr;
         clip = clip->previous.get()) {
      const uint8_t* row = clip->rasterizer.row(y);
      if (row == nullptr) return false;
      for (int x = x0; x < x1; ++x) {
        int index = x - clip->area.x0;
        uint8_t value =
            index >= 0 && x < clip->area.x1 ? row[index] : static_cast<uint8_t>(0);
        uint8_t& c = coverage[x - x0];
        c = value == 255 ? c : (c * value + 127) / 255;
      }
    }
    return true;
  }

 protected:
  std::shared_ptr<PDFClipPath> _paths;
};
