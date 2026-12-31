/**
 * @file PDFImagePainter.h
 * @brief Scales images while they are decoded
 */
#pragma once

#include "PDFRasterizer.h"
#include "PDFRenderTarget.h"

/**
 * @brief Paints an image row by row or in blocks: so we do not need any memory
 * for the image. Upright images are averaged if they are reduced. Others use the
 * nearest pixel.
 */
class PDFImagePainter {
 public:
  /// matrix: maps the unit square to the image position.
  PDFImagePainter(PDFRenderTarget& target, const PDFClip& clip, const PDFMatrix& matrix,
                  float width, float height, uint8_t alpha)
      : _target(target), _clip(clip), _width(width), _height(height), _alpha(alpha) {
    // pixel of the image -> page
    _toPage = PDFMatrix(1 / width, 0, 0, -1 / height, 0, 1).then(matrix);
    _isValid = _toPage.isValid();
    if (!_isValid) return;
    _toImage = _toPage.inverse();
    _isUpright = fabsf(matrix.b) < 0.01f && fabsf(matrix.c) < 0.01f;
    if (_isUpright) {
      limits(matrix.e, matrix.e + matrix.a, _area.x0, _area.x1);
      limits(matrix.f, matrix.f + matrix.d, _area.y0, _area.y1);
      _flipX = matrix.a < 0;
      _flipY = matrix.d > 0;
    } else {
      PDFPoint p[4] = {matrix.apply(0, 0), matrix.apply(1, 0), matrix.apply(0, 1),
                       matrix.apply(1, 1)};
      float x0 = p[0].x, x1 = x0, y0 = p[0].y, y1 = y0;
      for (const PDFPoint& q : p) {
        x0 = fminf(x0, q.x);
        x1 = fmaxf(x1, q.x);
        y0 = fminf(y0, q.y);
        y1 = fmaxf(y1, q.y);
      }
      limits(x0, x1, _area.x0, _area.x1);
      limits(y0, y1, _area.y0, _area.y1);
    }
    _visible = _area.intersect(clip.rect);
    const int count = _visible.isEmpty() ? 0 : _visible.x1 - _visible.x0;
    _colors.resize(count, PDFColor(0));
    _alphas.resize(count);
    if (_isUpright && _area.y1 - _area.y0 < height) _sums.resize(count);
  }

  /// False if the image is outside of the visible area
  bool isVisible() const { return _isValid && !_visible.isEmpty(); }
  /// Size on the page in pixels
  float pageWidth() const { return sqrtf(_toPage.a * _toPage.a + _toPage.b * _toPage.b) * _width; }
  /// Height of the image on the page in pixels
  float pageHeight() const {
    return sqrtf(_toPage.c * _toPage.c + _toPage.d * _toPage.d) * _height;
  }

  /// Paints the next row. alpha can be nullptr. Returns false if the other rows
  /// are not visible.
  bool row(int y, const PDFColor* colors, const uint8_t* alpha) {
    if (!_isUpright) {
      block(0, y, static_cast<int>(_width), 1, colors, alpha);
      return true;
    }
    const int64_t rows = static_cast<int64_t>(_height);
    const int64_t size = _area.y1 - _area.y0;
    const int64_t index = _flipY ? rows - 1 - y : y;
    if (_sums.empty()) {
      // bigger: the row is repeated
      int from = _area.y0 + static_cast<int>(index * size / rows);
      int to = _area.y0 + static_cast<int>((index + 1) * size / rows);
      if (_flipY ? to <= _visible.y0 : from >= _visible.y1) return false;
      from = std::max(from, _visible.y0);
      to = std::min(to, _visible.y1);
      if (from >= to) return true;
      scaleRow(colors, alpha);
      for (int pageY = from; pageY < to; ++pageY) paint(pageY, alpha != nullptr);
      return true;
    }
    int pageY = _area.y0 + static_cast<int>(index * size / rows);
    if (_rows > 0 && pageY != _pageY) finish();
    if (_flipY ? pageY < _visible.y0 : pageY >= _visible.y1) return false;
    if (pageY < _visible.y0 || pageY >= _visible.y1) return true;
    _pageY = pageY;
    addRow(colors, alpha);
    return true;
  }

  /// Call this after the last row
  void finish() {
    if (_rows == 0) return;
    for (size_t j = 0; j < _sums.size(); ++j) {
      Sum& sum = _sums[j];
      if (sum.count > 0) {
        _colors[j] = average(sum);
      }
      _alphas[j] = sum.pixels > 0 ? sum.count / sum.pixels : 0;
      sum = Sum();
    }
    _rows = 0;
    paint(_pageY, true);
  }

  /// Paints some pixels of the image
  void block(int x, int y, int w, int h, const PDFColor* colors, const uint8_t* alpha) {
    PDFPoint p[4] = {_toPage.apply(x, y), _toPage.apply(x + w, y),
                     _toPage.apply(x, y + h), _toPage.apply(x + w, y + h)};
    float top = p[0].y, bottom = p[0].y;
    for (const PDFPoint& q : p) {
      top = fminf(top, q.y);
      bottom = fmaxf(bottom, q.y);
    }
    const int y0 = std::max(_visible.y0, static_cast<int>(floorf(top)));
    const int y1 = std::min(_visible.y1, static_cast<int>(ceilf(bottom)));
    for (int pageY = y0; pageY < y1; ++pageY) {
      // position in the image: linear in x
      const PDFPoint start = _toImage.apply(0.5f, pageY + 0.5f);
      float from = _visible.x0, to = _visible.x1;
      if (!interval(start.x, _toImage.a, x, x + w, from, to) ||
          !interval(start.y, _toImage.b, y, y + h, from, to)) {
        continue;
      }
      const int x0 = std::max(_visible.x0, static_cast<int>(from) - 1);
      const int x1 = std::min(_visible.x1, static_cast<int>(to) + 2);
      int first = -1, count = 0;
      for (int pageX = x0; pageX < x1; ++pageX) {
        int imageX = static_cast<int>(floorf(start.x + pageX * _toImage.a)) - x;
        int imageY = static_cast<int>(floorf(start.y + pageX * _toImage.b)) - y;
        if (imageX < 0 || imageX >= w || imageY < 0 || imageY >= h) {
          if (count > 0) break;
          continue;
        }
        if (first < 0) first = pageX;
        const int index = imageY * w + imageX;
        if (colors != nullptr) _colors[count] = colors[index];
        _alphas[count++] = alpha != nullptr ? alpha[index] : 255;
      }
      if (count > 0) output(first, pageY, count, alpha != nullptr);
    }
  }

  /// Color of an image which provides only the coverage
  void setMaskColor(PDFColor color) {
    std::fill(_colors.begin(), _colors.end(), color);
    _maskColor = color;
    _isMask = true;
  }

 protected:
  /**
   * @brief Sum of the image pixels which belong to the same target pixel
   */
  struct Sum {
    uint32_t r = 0, g = 0, b = 0;
    uint32_t count = 0;   // sum of alpha
    uint32_t pixels = 0;
  };

  PDFRenderTarget& _target;
  const PDFClip& _clip;
  float _width, _height;
  uint8_t _alpha;
  PDFMatrix _toPage, _toImage;
  PDFRect _area, _visible;
  bool _isValid = false, _isUpright = false, _flipX = false, _flipY = false;
  bool _isMask = false;
  PDFColor _maskColor{0};
  std::vector<PDFColor> _colors;
  std::vector<uint8_t> _alphas;
  std::vector<uint8_t> _output;
  std::vector<Sum> _sums;
  int _rows = 0, _pageY = 0;

  /// Rounds to complete pixels: so there are no gaps between images
  static void limits(float a, float b, int& from, int& to) {
    float low = fminf(a, b), high = fmaxf(a, b);
    low = low < -30000 ? -30000 : low > 30000 ? 30000 : low;
    high = high < -30000 ? -30000 : high > 30000 ? 30000 : high;
    from = static_cast<int>(floorf(low + 0.05f));
    to = static_cast<int>(ceilf(high - 0.05f));
    if (to <= from) to = from + 1;
  }

  /// Limits x so that low <= start + x * step < high
  static bool interval(float start, float step, float low, float high, float& from,
                       float& to) {
    if (fabsf(step) < 1e-9f) return start >= low && start < high;
    float a = (low - start) / step, b = (high - start) / step;
    from = fmaxf(from, fminf(a, b));
    to = fminf(to, fmaxf(a, b));
    return from <= to;
  }

  /// Pixels of the image for the column of the page
  void columns(int pageX, int& from, int& to) const {
    const int64_t width = static_cast<int64_t>(_width), size = _area.x1 - _area.x0;
    int64_t index = pageX - _area.x0;
    if (_flipX) index = size - 1 - index;
    from = static_cast<int>(index * width / size);
    to = static_cast<int>((index + 1) * width / size);
    if (to <= from) to = from + 1;
  }

  /// Adds a range of source pixels to the sum
  void add(Sum& sum, int from, int to, const PDFColor* colors,
           const uint8_t* alpha) const {
    for (int x = from; x < to; ++x) {
      const uint32_t a = alpha != nullptr ? alpha[x] : 255;
      if (colors != nullptr) {
        sum.r += colors[x].r * a / 255;
        sum.g += colors[x].g * a / 255;
        sum.b += colors[x].b * a / 255;
      }
      sum.count += a;
    }
    sum.pixels += to - from;
  }

  /// Adds a source row to the sums of the target row
  void addRow(const PDFColor* colors, const uint8_t* alpha) {
    for (int pageX = _visible.x0; pageX < _visible.x1; ++pageX) {
      int from, to;
      columns(pageX, from, to);
      add(_sums[pageX - _visible.x0], from, to, colors, alpha);
    }
    ++_rows;
  }

  /// Scales a source row to the width of the target
  void scaleRow(const PDFColor* colors, const uint8_t* alpha) {
    for (int pageX = _visible.x0; pageX < _visible.x1; ++pageX) {
      int from, to;
      columns(pageX, from, to);
      const int j = pageX - _visible.x0;
      if (to == from + 1) {
        if (colors != nullptr) _colors[j] = colors[from];
        _alphas[j] = alpha != nullptr ? alpha[from] : 255;
        continue;
      }
      Sum sum;
      add(sum, from, to, colors, alpha);
      if (sum.count > 0 && colors != nullptr) {
        _colors[j] = average(sum);
      }
      _alphas[j] = sum.count / sum.pixels;
    }
  }

  /// Average color of the summed pixels
  static PDFColor average(const Sum& sum) {
    // the colors have been multiplied with alpha / 255
    const uint32_t half = sum.count / 2;
    return PDFColor(limit((sum.r * 255ULL + half) / sum.count),
                    limit((sum.g * 255ULL + half) / sum.count),
                    limit((sum.b * 255ULL + half) / sum.count));
  }
  /// Limits the value to 255
  static uint8_t limit(uint64_t v) { return v > 255 ? 255 : v; }

  /// Paints a completed target row
  void paint(int pageY, bool hasAlpha) {
    output(_visible.x0, pageY, _visible.x1 - _visible.x0, hasAlpha);
  }

  /// Sends pixels to the target: considers the clipping
  void output(int x, int y, int count, bool hasAlpha) {
    if (_isMask) std::fill(_colors.begin(), _colors.begin() + count, _maskColor);
    const bool needsCopy = _alpha != 255 || !_clip.isRectangle();
    if (!hasAlpha && !needsCopy) {
      _target.drawPixels(x, y, count, _colors.data(), nullptr);
      return;
    }
    // the values are needed again if the row is repeated
    _output.assign(_alphas.begin(), _alphas.begin() + count);
    if (!_clip.apply(y, x, x + count, _output.data())) return;
    if (_alpha != 255) {
      for (uint8_t& value : _output) value = value * _alpha / 255;
    }
    _target.drawPixels(x, y, count, _colors.data(), _output.data());
  }
};
