// Integration of TinyGPU, TinyJPEG and TinyFonts
#include "RenderUtils.h"
#include <TinyGPU.h>
#include <TinyPDFFonts.h>
#include <TinyPDFGPU.h>
#include <TinyPDFJPEG.h>
#include <TinyFonts/Fonts/Arial16.h>

static bool near(int a, int b, int tolerance) {
  if (abs(a - b) > tolerance) printf("%d instead of %d\n", a, b);
  return abs(a - b) <= tolerance;
}

template <class ColorT>
static void testSurface(tinygpu::IFont<ColorT>& font, int tolerance) {
  std::string data = makePDF("1 0 0 rg 0 0 50 100 re f /A gs 0 0 1 rg 50 0 50 100 re f",
                             "/ExtGState<</A<</ca 0.5>>>>");
  PDFMemoryInput input(data.data(), data.size());
  PDFRenderer pdf;
  CHECK(pdf.begin(input));
  tinygpu::Surface<ColorT> surface(20, 20, font);
  surface.begin();
  PDFTinyGPUTarget<ColorT> target(surface);
  CHECK(pdf.renderPage(1, target));
  ColorT left = surface.getPixel(5, 5), right = surface.getPixel(15, 5);
  CHECK(near(left.getRed(), 255, tolerance) && near(left.getGreen(), 0, tolerance));
  CHECK(near(right.getRed(), 127, tolerance) && near(right.getBlue(), 255, tolerance));
}

static void testJpeg() {
  std::string photo = testFile("rgb.jpg");
  StringPrint out;
  PDFCreator doc(out);
  doc.begin(PDFPageSize(100, 100));
  PDFImage image = doc.addImageFile(photo.data(), photo.size());
  CHECK(image);
  doc.drawImage(image, 0, 0, 100, 100);
  doc.end();
  PDFMemoryInput input(out.text.data(), out.text.size());
  PDFRenderer pdf;
  static PDFTinyJPEGDecoder jpeg;
  pdf.setJpegDecoder(jpeg);
  CHECK(pdf.begin(input));
  MemoryTarget target(50, 50);
  CHECK(pdf.renderPage(1, target));
  CHECK(pdf.warnings() == 0);
  size_t painted = 0;
  for (PDFColor c : target.pixels) painted += c != PDFColor(255);
  CHECK(painted > 1000);
}

static void testFonts() {
  StringPrint out;
  PDFCreator doc(out);
  doc.begin(PDFPageSize(100, 40));
  doc.setFont(PDFFont::Helvetica, 16);
  doc.drawText(10, 25, "Hello");
  doc.end();
  PDFMemoryInput input(out.text.data(), out.text.size());
  PDFRenderer pdf;
  PDFTinyFontsRenderer fonts;
  fonts.add(tinyfonts::Arial16, 16);
  CHECK(pdf.begin(input));
  MemoryTarget outlines(100, 40), bitmaps(100, 40);
  CHECK(pdf.renderPage(1, outlines));
  pdf.setTextRenderer(fonts);
  CHECK(pdf.renderPage(1, bitmaps));
  size_t ink[2] = {}, different = 0;
  for (size_t j = 0; j < outlines.pixels.size(); ++j) {
    ink[0] += 255 - outlines.pixels[j].r;
    ink[1] += 255 - bitmaps.pixels[j].r;
    different += outlines.pixels[j] != bitmaps.pixels[j];
  }
  CHECK(different > 0);  // the fonts have been used
  CHECK(ink[1] > ink[0] / 2 && ink[1] < ink[0] * 2);
}

int main() {
  testSurface<tinygpu::RGB565>(tinygpu::FontRGB565, 8);
  testSurface<tinygpu::RGB888>(tinygpu::FontRGB888, 2);
  testJpeg();
  testFonts();
  return testResult();
}
