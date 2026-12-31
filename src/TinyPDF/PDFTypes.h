/**
 * @file PDFTypes.h
 * @brief Colors, page sizes, fonts and image formats
 */
#pragma once

#include "PDFConfig.h"

/// Converts millimeters to points
constexpr float pdfMM(float mm) { return mm * 72.0f / 25.4f; }

/// Converts inches to points
constexpr float pdfInch(float inch) { return inch * 72.0f; }

/**
 * @brief RGB color
 */
struct PDFColor {
  uint8_t r, g, b;

  /// Color with red, green and blue: 0 to 255
  constexpr PDFColor(uint8_t red, uint8_t green, uint8_t blue)
      : r(red), g(green), b(blue) {}
  /// Gray: 0 = black, 255 = white
  explicit constexpr PDFColor(uint8_t gray) : r(gray), g(gray), b(gray) {}

  /// Color from a RGB565 value as used by most display libraries
  static PDFColor fromRGB565(uint16_t c) {
    uint8_t r5 = c >> 11, g6 = (c >> 5) & 0x3F, b5 = c & 0x1F;
    return PDFColor((r5 << 3) | (r5 >> 2), (g6 << 2) | (g6 >> 4),
                    (b5 << 3) | (b5 >> 2));
  }

  /// True if the colors are the same
  bool operator==(const PDFColor& o) const {
    return r == o.r && g == o.g && b == o.b;
  }
  /// True if the colors are different
  bool operator!=(const PDFColor& o) const { return !(*this == o); }
};

/**
 * @brief Page size in points (1/72 inch)
 */
struct PDFPageSize {
  float width, height;

  /// Size in points: 1/72 inch
  constexpr PDFPageSize(float w, float h) : width(w), height(h) {}

  /// A3 portrait
  static constexpr PDFPageSize a3() { return PDFPageSize(841.89f, 1190.55f); }
  /// A4 portrait
  static constexpr PDFPageSize a4() { return PDFPageSize(595.28f, 841.89f); }
  /// A5 portrait
  static constexpr PDFPageSize a5() { return PDFPageSize(419.53f, 595.28f); }
  /// US letter portrait
  static constexpr PDFPageSize letter() { return PDFPageSize(612, 792); }
  /// US legal portrait
  static constexpr PDFPageSize legal() { return PDFPageSize(612, 1008); }
  /// Size in millimeters
  static constexpr PDFPageSize mm(float w, float h) {
    return PDFPageSize(pdfMM(w), pdfMM(h));
  }

  /// The same size with exchanged width and height
  constexpr PDFPageSize landscape() const { return PDFPageSize(height, width); }
};

/**
 * @brief The standard fonts: they are part of every PDF viewer, so they do not need
 * any space in the document or in the sketch
 */
enum class PDFFont : uint8_t {
  Helvetica,
  HelveticaBold,
  HelveticaOblique,
  HelveticaBoldOblique,
  Times,
  TimesBold,
  TimesItalic,
  TimesBoldItalic,
  Courier,
  CourierBold,
  CourierOblique,
  CourierBoldOblique
};

/// Position of the text relative to the x coordinate
enum class PDFAlign : uint8_t { Left, Center, Right };

/**
 * @brief Formats of raw pixels. The rows start at the top. With less than 8 bits
 * per pixel each row starts with a new byte.
 */
enum class PDFPixelFormat : uint8_t {
  Mask1,     ///< 1 bit, MSB first: 1 = painted with the fill color, 0 =
             ///< transparent, like drawBitmap() of Adafruit GFX
  Mask1LSB,  ///< the same with the LSB first: XBM files
  Gray1,     ///< 1 bit, MSB first: 0 = black, 1 = white
  Gray2,     ///< 2 bits: 0 = black, 3 = white
  Gray4,     ///< 4 bits: 0 = black, 15 = white
  Gray8,     ///< 8 bits: 0 = black, 255 = white
  Indexed8,  ///< 8 bit index into the colors defined with setPalette()
  RGB565,    ///< uint16_t values in memory (little endian)
  RGB565BE,  ///< big endian: e.g. the ESP32 camera and many display buffers
  RGB888,    ///< 3 bytes: red, green, blue
  BGR888,    ///< 3 bytes: blue, green, red
  RGBA8888   ///< 4 bytes with transparency. Needs 2 passes: only for images in
             ///< memory
};

/**
 * @brief Result of PDFCreator::error()
 */
enum class PDFError : uint8_t {
  None,
  Output,       ///< the output did not accept the data
  OutOfMemory,  ///< no memory for the object table
  TooLarge      ///< more than 1 GB or more than 65000 objects
};

/**
 * @brief Image which has been added to the document. It is just a small handle: the
 * data is already written. It can be drawn on any number of pages.
 */
struct PDFImage {
  uint16_t id = 0;
  uint16_t width = 0;   ///< pixels
  uint16_t height = 0;  ///< pixels
  bool bottomUp = false;
  bool isMask = false;

  /// false if the image could not be added
  explicit operator bool() const { return id != 0; }
};
