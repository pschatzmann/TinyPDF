/**
 * @file TinyPDFGPU.h
 * @brief Displays PDF documents with TinyGPU: https://github.com/pschatzmann/TinyGPU
 */
#pragma once

#include <TinyGPU/Color/RGB565.h>
#include <TinyGPU/Color/RGB666.h>
#include <TinyGPU/Color/RGB888.h>
#include <TinyGPU/Surface/ISurface.h>

#include "TinyPDFRenderer.h"

/**
 * @brief Converts the colors of TinyGPU
 */
template <class ColorT>
struct PDFTinyGPUColor {
  /// Converts the color
  static ColorT make(PDFColor c) { return ColorT(c.r, c.g, c.b); }
  /// Combines the color with the existing one
  static ColorT mix(PDFColor c, uint8_t alpha, const ColorT& old) {
    return ColorT(mix(c.r, alpha, old.getRed()), mix(c.g, alpha, old.getGreen()),
                  mix(c.b, alpha, old.getBlue()));
  }
  /// Combines a single color component
  static uint8_t mix(uint8_t a, uint8_t alpha, uint8_t b) {
    return (a * alpha + b * (255 - alpha) + 127) / 255;
  }
};

/**
 * @brief Monochrome surfaces: true is white
 */
template <>
struct PDFTinyGPUColor<bool> {
  /// Converts the color: true for bright colors
  static bool make(PDFColor c) { return (c.r * 77 + c.g * 150 + c.b * 29) >> 8 >= 128; }
  /// Replaces the existing color if it is mostly covered
  static bool mix(PDFColor c, uint8_t alpha, bool old) {
    return alpha >= 128 ? make(c) : old;
  }
};

/**
 * @brief Paints to a surface of TinyGPU: Surface, SurfaceMonochrome, FrameBuffer
 * or any other class which implements ISurface.
 *
 * @code
 * Surface<RGB565> surface(320, 240, FontRGB565);
 * PDFTinyGPUTarget<RGB565> target(surface);
 * pdf.renderPage(1, target);
 * @endcode
 */
template <class ColorT>
class PDFTinyGPUTarget : public PDFRenderTarget {
 public:
  /// Paints to the surface, which must stay valid
  explicit PDFTinyGPUTarget(tinygpu::ISurface<ColorT>& surface) : _surface(surface) {}

  /// Width of the surface
  int width() override { return static_cast<int>(_surface.width()); }
  /// Height of the surface
  int height() override { return static_cast<int>(_surface.height()); }

  /// Paints a horizontal line
  void fillSpan(int x, int y, int w, PDFColor color, uint8_t alpha) override {
    if (alpha == 255) {
      const ColorT value = Color::make(color);
      for (int j = 0; j < w; ++j) _surface.setPixel(x + j, y, value);
    } else {
      for (int j = 0; j < w; ++j) {
        _surface.setPixel(x + j, y, Color::mix(color, alpha, _surface.getPixel(x + j, y)));
      }
    }
  }

 protected:
  using Color = PDFTinyGPUColor<ColorT>;
  tinygpu::ISurface<ColorT>& _surface;
};
