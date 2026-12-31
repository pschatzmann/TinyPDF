/**
 * @file PDFRenderTarget.h
 * @brief Interfaces which receive the content of a page
 */
#pragma once

#include <functional>

#include "../PDFTypes.h"
#include "PDFPath.h"

/**
 * @brief Character on the page: the positions are in pixels
 */
struct PDFCharInfo {
  uint32_t unicode = 0;  ///< 0 if it is not known
  float x = 0, y = 0;    ///< start of the baseline
  float size = 0;        ///< font size
  float width = 0;       ///< distance to the next character
  float angle = 0;       ///< direction of the text in degrees, clockwise
  bool bold = false, italic = false, serif = false, fixedWidth = false;
  bool embedded = false;  ///< the document contains the shape of the character
  bool visible = true;
  PDFColor color{0};
};

/**
 * @brief Receives the pixels of a page. Implement this class to use any display
 * or graphics library: you need only width(), height() and fillSpan().
 *
 * We never write outside of the target. The pixels are not sorted: later calls
 * overwrite the earlier ones.
 */
class PDFRenderTarget {
 public:
  /// Allows to delete subclasses
  virtual ~PDFRenderTarget() = default;

  /// Width in pixels
  virtual int width() = 0;
  /// Height in pixels
  virtual int height() = 0;

  /// Paints w pixels of a row. alpha: 255 replaces the pixels, smaller values
  /// must be mixed with the existing ones. Displays which can not do this could
  /// ignore all values below 128.
  virtual void fillSpan(int x, int y, int w, PDFColor color, uint8_t alpha) = 0;

  /// Paints different pixels: used for images. alpha is nullptr if all pixels
  /// are opaque. Overwrite this if your display can do it faster.
  virtual void drawPixels(int x, int y, int w, const PDFColor* colors,
                          const uint8_t* alpha) {
    for (int start = 0; start < w;) {
      const uint8_t a = alpha != nullptr ? alpha[start] : 255;
      int end = start + 1;
      while (end < w && colors[end] == colors[start] &&
             (alpha == nullptr || alpha[end] == a)) {
        ++end;
      }
      if (a > 0) fillSpan(x + start, y, end - start, colors[start], a);
      start = end;
    }
  }

  /// Called for each character before it is painted. Return true if you have
  /// processed it, so that we do not paint it.
  virtual bool onChar(const PDFCharInfo&) { return false; }

  /// Return false to get only the characters: we do not paint anything
  virtual bool needsPixels() { return true; }
};

/**
 * @brief Render target which uses callbacks
 */
class PDFCallbackTarget : public PDFRenderTarget {
 public:
  using SpanCallback =
      std::function<void(int x, int y, int w, PDFColor color, uint8_t alpha)>;
  using PixelsCallback = std::function<void(int x, int y, int w, const PDFColor* colors,
                                            const uint8_t* alpha)>;
  using CharCallback = std::function<bool(const PDFCharInfo& info)>;

  /// Size of the output in pixels
  PDFCallbackTarget(int width, int height) : _width(width), _height(height) {}

  /// See PDFRenderTarget::fillSpan(). Without this callback you get only the
  /// characters.
  void onSpan(SpanCallback callback) { _span = callback; }
  /// Optional: see PDFRenderTarget::drawPixels()
  void onPixels(PixelsCallback callback) { _pixels = callback; }
  /// Optional: see PDFRenderTarget::onChar()
  void onChar(CharCallback callback) { _char = callback; }

  /// Width in pixels
  int width() override { return _width; }
  /// Height in pixels
  int height() override { return _height; }
  /// Calls the onSpan() callback
  void fillSpan(int x, int y, int w, PDFColor color, uint8_t alpha) override {
    if (_span) _span(x, y, w, color, alpha);
  }
  /// Calls the onPixels() callback or fillSpan()
  void drawPixels(int x, int y, int w, const PDFColor* colors,
                  const uint8_t* alpha) override {
    if (_pixels) {
      _pixels(x, y, w, colors, alpha);
    } else {
      PDFRenderTarget::drawPixels(x, y, w, colors, alpha);
    }
  }
  /// Calls the onChar() callback
  bool onChar(const PDFCharInfo& info) override { return _char && _char(info); }
  /// False if there is only an onChar() callback
  bool needsPixels() override { return _span || _pixels; }

 protected:
  int _width, _height;
  SpanCallback _span;
  PixelsCallback _pixels;
  CharCallback _char;
};

/**
 * @brief Writes the text of a page as UTF-8 to a Print. The text has the order of
 * the document, which is usually, but not always, the reading order.
 */
class PDFTextExtractor : public PDFRenderTarget {
 public:
  /// Writes the text to the indicated output
  explicit PDFTextExtractor(Print& out) : _out(out) {}

  /// Not relevant for the text
  int width() override { return 1000; }
  /// Not relevant for the text
  int height() override { return 1000; }
  /// Graphics are ignored
  void fillSpan(int, int, int, PDFColor, uint8_t) override {}
  /// We need only the characters
  bool needsPixels() override { return false; }

  /// Writes the character and adds missing spaces and new lines
  bool onChar(const PDFCharInfo& info) override {
    if (info.unicode == 0 || (info.unicode >= 0xD800 && info.unicode <= 0xDFFF)) {
      return true;  // not a character
    }
    // distances in the direction of the text and across
    const float angle = info.angle / 57.29578f, c = cosf(angle), s = sinf(angle);
    const float x = info.x - _x, y = info.y - _y;
    const float dx = x * c + y * s, dy = y * c - x * s;
    if (_hasText) {
      // text with a different direction: only the characters of a curve are adjacent
      const bool isOther =
          fabsf(info.angle - _angle) > 1 && fabsf(x) + fabsf(y) > info.size;
      if (isOther || fabsf(dy) > info.size * 0.5f || dx < -info.size) {
        _out.print('\n');
        _isSpace = true;
      } else if (dx > info.size * 0.2f && !_isSpace && info.unicode != ' ') {
        _out.print(' ');
      }
    }
    write(info.unicode);
    _hasText = true;
    _isSpace = info.unicode == ' ';
    _x = info.x + info.width * c;
    _y = info.y + info.width * s;
    _angle = info.angle;
    return true;
  }

  /// Call this after each page
  void endPage() {
    if (_hasText) _out.print('\n');
    _hasText = false;
  }

 protected:
  Print& _out;
  float _x = 0, _y = 0, _angle = 0;
  bool _hasText = false, _isSpace = true;

  /// Writes a byte
  void put(uint32_t c) { _out.write(static_cast<uint8_t>(c)); }
  /// Writes a character as UTF-8
  void write(uint32_t c) {
    // ligatures are not useful in a text
    static const char* const ligatures[] = {"ff", "fi", "fl", "ffi", "ffl"};
    if (c >= 0xFB00 && c <= 0xFB04) {
      _out.print(ligatures[c - 0xFB00]);
    } else if (c < 0x80) {
      put(c < 0x20 ? ' ' : c);
    } else if (c < 0x800) {
      put(0xC0 | (c >> 6));
      put(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
      put(0xE0 | (c >> 12));
      put(0x80 | ((c >> 6) & 0x3F));
      put(0x80 | (c & 0x3F));
    } else {
      put(0xF0 | ((c >> 18) & 7));
      put(0x80 | ((c >> 12) & 0x3F));
      put(0x80 | ((c >> 6) & 0x3F));
      put(0x80 | (c & 0x3F));
    }
  }
};

/**
 * @brief Accepts the pixels of a character: takes care of the clipping and the color
 */
class PDFGlyphOutput {
 public:
  /// Allows to delete subclasses
  virtual ~PDFGlyphOutput() = default;
  /// Paints a row of pixels with the coverage 0-255. The coverage is changed.
  virtual void drawRow(int x, int y, int w, uint8_t* coverage) = 0;
};

/**
 * @brief Paints the characters if the document does not contain the font: replaces the
 * built-in fonts
 */
class PDFTextRenderer {
 public:
  /// Allows to delete subclasses
  virtual ~PDFTextRenderer() = default;
  /// Return false to use the built-in font
  virtual bool drawChar(const PDFCharInfo& info, PDFGlyphOutput& out) = 0;
};

/**
 * @brief Receives the decoded blocks of a JPEG image
 */
class PDFJpegOutput {
 public:
  /// Allows to delete subclasses
  virtual ~PDFJpegOutput() = default;
  /// Position in the (reduced) image. Return false to stop.
  virtual bool block(int x, int y, int w, int h, const PDFColor* colors) = 0;
};

/**
 * @brief Interface for the JPEG decoder: see TinyPDFJPEG.h
 */
class PDFJpegDecoder {
 public:
  /// Allows to delete subclasses
  virtual ~PDFJpegDecoder() = default;
  /// Decodes the image with the size reduced to 1 / (1 << shift) and rounded
  /// down: shift is 0 to 3. Returns false if the image is not supported.
  virtual bool decode(class PDFByteSource& in, uint8_t shift, PDFJpegOutput& out) = 0;
};
