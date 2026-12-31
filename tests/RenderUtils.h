// Target in memory for the tests of the renderer
#pragma once

#include "TestUtils.h"
#include <TinyPDFRenderer.h>

/**
 * @brief Render target which keeps all pixels in memory
 */
class MemoryTarget : public PDFRenderTarget {
 public:
  MemoryTarget(int w, int h, PDFColor color = PDFColor(0))
      : pixels(w * h, color), _width(w), _height(h) {}

  std::vector<PDFColor> pixels;
  size_t outside = 0;  // must stay 0

  int width() override { return _width; }
  int height() override { return _height; }
  void fillSpan(int x, int y, int w, PDFColor color, uint8_t alpha) override {
    if (x < 0 || y < 0 || w <= 0 || x + w > _width || y >= _height) {
      ++outside;
      return;
    }
    for (int j = x; j < x + w; ++j) {
      PDFColor& p = pixels[y * _width + j];
      p = PDFColor(mix(color.r, alpha, p.r), mix(color.g, alpha, p.g),
                   mix(color.b, alpha, p.b));
    }
  }
  PDFColor at(int x, int y) const { return pixels[y * _width + x]; }
  /// Checks the color with a tolerance
  bool is(int x, int y, int r, int g, int b, int tolerance = 3) const {
    PDFColor c = at(x, y);
    bool ok = abs(c.r - r) <= tolerance && abs(c.g - g) <= tolerance &&
              abs(c.b - b) <= tolerance;
    if (!ok) printf("pixel %d,%d: %d,%d,%d\n", x, y, c.r, c.g, c.b);
    return ok;
  }

 private:
  int _width, _height;
  static uint8_t mix(uint8_t a, uint8_t alpha, uint8_t b) {
    return (a * alpha + b * (255 - alpha) + 127) / 255;
  }
};

inline std::string extractText(PDFRenderer& pdf) {
  StringPrint out;
  PDFTextExtractor text(out);
  for (uint32_t page = 1; page <= pdf.pageCount(); ++page) {
    pdf.renderPage(page, text);
    text.endPage();
  }
  return out.text;
}

/// Document with one page of 100 x 100 points and the indicated content
inline std::string makePDF(const std::string& content, const std::string& resources = "",
                           const std::string& page = "",
                           const std::vector<std::string>& objects = {}) {
  std::string pdf = "%PDF-1.4\n";
  std::vector<size_t> offsets;
  auto add = [&](const std::string& body) {
    offsets.push_back(pdf.size());
    pdf += std::to_string(offsets.size()) + " 0 obj\n" + body + "\nendobj\n";
  };
  add("<</Type/Catalog/Pages 2 0 R>>");
  add("<</Type/Pages/Kids[3 0 R]/Count 1/MediaBox[0 0 100 100]>>");
  add("<</Type/Page/Parent 2 0 R/Contents 4 0 R/Resources<<" + resources + ">>" + page +
      ">>");
  add("<</Length " + std::to_string(content.size()) + ">>\nstream\n" + content +
      "\nendstream");
  for (const std::string& object : objects) add(object);  // starts with 5
  size_t table = pdf.size();
  pdf += "xref\n0 " + std::to_string(offsets.size() + 1) + "\n0000000000 65535 f \n";
  for (size_t offset : offsets) {
    char line[24];
    snprintf(line, sizeof(line), "%010u 00000 n \n", (unsigned)offset);
    pdf += line;
  }
  pdf += "trailer\n<</Size " + std::to_string(offsets.size() + 1) +
         "/Root 1 0 R>>\nstartxref\n" + std::to_string(table) + "\n%%EOF\n";
  return pdf;
}
