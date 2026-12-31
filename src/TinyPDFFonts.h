/**
 * @file TinyPDFFonts.h
 * @brief Text with TinyFonts: https://github.com/pschatzmann/TinyFonts
 */
#pragma once

#include <TinyFonts.h>

#include "TinyPDFRenderer.h"

/**
 * @brief Uses the bitmap fonts of TinyFonts for documents which do not contain
 * their fonts: this is faster than the built-in outline fonts and the small sizes
 * are easier to read. Embedded fonts are not affected.
 *
 * Add some sizes: the best one is selected for each character and scaled if
 * necessary. TinyFonts provides only sans-serif fonts: so this is used for all
 * styles. Define TINYPDF_BUILTIN_FONTS 0 before you include this file to remove
 * the built-in fonts, which saves 110 KB flash.
 *
 * @code
 * PDFTinyFontsRenderer fonts;
 * fonts.add(tinyfonts::Arial10, 10);
 * fonts.add(tinyfonts::Arial16, 16);
 * pdf.setTextRenderer(fonts);
 * @endcode
 */
class PDFTinyFontsRenderer : public PDFTextRenderer {
 public:
  /// size: font size in pixels. The font must stay valid.
  void add(const tinyfonts::Font& font, float size, bool bold = false) {
    _fonts.push_back({&font, size, bold});
  }

  /// Paints the character: false if it is not supported
  bool drawChar(const PDFCharInfo& info, PDFGlyphOutput& out) override {
    // only horizontal text
    if (fabsf(info.angle) > 0.5f || info.size <= 0) return false;
    const Entry* entry = select(info);
    if (entry == nullptr) return false;
    float scale = info.size / entry->size;
#if TINYPDF_BUILTIN_FONTS >= 1
    if (scale > 1.6f) return false;  // the outlines look better
#endif
    if (fabsf(scale - 1) < 0.08f) scale = 1;
    const tinyfonts::Font& font = *entry->font;
    tinyfonts::Glyph glyph;
    if (!tinyfonts::lookupGlyph(font, info.unicode, glyph)) return false;
    if (glyph.width == 0 || glyph.height == 0) return true;

    // adapt the position to the width of the original font
    float x = info.x + (info.width - glyph.advance * scale) / 2 + glyph.left * scale;
    float y = info.y - glyph.top * scale;
    if (scale == 1) {
      x = floorf(x + 0.5f);
      y = floorf(y + 0.5f);
    }
    const int x0 = static_cast<int>(floorf(x)), y0 = static_cast<int>(floorf(y));
    // without a bold font we make the lines a pixel wider
    const bool makeBold = info.bold && !entry->bold;
    const int x1 = static_cast<int>(ceilf(x + glyph.width * scale)) + makeBold;
    const int y1 = static_cast<int>(ceilf(y + glyph.height * scale));
    _row.resize(x1 - x0);
    for (int pageY = y0; pageY < y1; ++pageY) {
      for (int pageX = x0; pageX < x1; ++pageX) {
        _row[pageX - x0] =
            scale == 1 ? coverage(font, glyph, pageX - x0, pageY - y0)
                       : average(font, glyph, (pageX - x) / scale, (pageY - y) / scale,
                                 1 / scale);
      }
      for (int j = x1 - x0 - 1; makeBold && j > 0; --j) {
        _row[j] = std::max(_row[j], _row[j - 1]);
      }
      out.drawRow(x0, pageY, x1 - x0, _row.data());
    }
    return true;
  }

 protected:
  /**
   * @brief Font with its size in pixels
   */
  struct Entry {
    const tinyfonts::Font* font;
    float size;
    bool bold;
  };
  std::vector<Entry> _fonts;
  std::vector<uint8_t> _row;

  /// Prefers the next bigger font, unless a smaller one is nearly the same
  const Entry* select(const PDFCharInfo& info) const {
    const Entry* result = nullptr;
    float best = 0;
    for (const Entry& entry : _fonts) {
      const float ratio = entry.size / info.size;
      float cost = ratio >= 0.93f ? ratio : 3 / ratio;
      if (entry.bold != info.bold) cost += 100;
      if (result == nullptr || cost < best) {
        result = &entry;
        best = cost;
      }
    }
    return result;
  }

  /// Coverage (0-255) of a pixel of the glyph
  static uint8_t coverage(const tinyfonts::Font& font, const tinyfonts::Glyph& glyph,
                          int x, int y) {
    if (x < 0 || y < 0 || x >= glyph.width || y >= glyph.height) return 0;
    const uint8_t bits = font.bitsPerPixel();
    const size_t rowSize = (static_cast<size_t>(glyph.width) * bits + 7) / 8;
    const size_t bit = static_cast<size_t>(x) * bits;
    const uint8_t data =
        font.u8(font.bitmapBase() + glyph.bitmapOffset + y * rowSize + bit / 8);
    const uint16_t max = (1U << bits) - 1;
    return ((data >> (8 - bits - bit % 8)) & max) * 255 / max;
  }

  /// Average of the pixels in the square at x, y
  static uint8_t average(const tinyfonts::Font& font, const tinyfonts::Glyph& glyph,
                         float x, float y, float size) {
    float sum = 0;
    const float right = x + size, bottom = y + size;
    for (int row = static_cast<int>(floorf(y)); row < bottom; ++row) {
      const float h = fminf(row + 1, bottom) - fmaxf(row, y);
      for (int column = static_cast<int>(floorf(x)); column < right; ++column) {
        const float w = fminf(column + 1, right) - fmaxf(column, x);
        sum += w * h * coverage(font, glyph, column, row);
      }
    }
    const float result = sum / (size * size);
    return result >= 255 ? 255 : static_cast<uint8_t>(result);
  }
};
