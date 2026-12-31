// Writes a document with all features, which is checked by run_interop.sh
#include "TestUtils.h"

/**
 * @brief Writes to a file
 */
class FilePrint : public Print {
 public:
  explicit FilePrint(const char* name) : _file(fopen(name, "wb")) {}
  ~FilePrint() { close(); }
  using Print::write;
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    return _file ? fwrite(data, 1, len, _file) : 0;
  }
  bool close() {
    bool ok = _file != nullptr && fclose(_file) == 0;
    _file = nullptr;
    return ok;
  }

 private:
  FILE* _file;
};

static void addFile(PDFCreator& pdf, const char* name, float x, float y) {
  StringStream in(testFile(name));
  PDFImage image = pdf.addImageFile(in);
  CHECK(image);
  pdf.drawImage(image, x, y, 122);
  pdf.drawText(x, y + 92, name);
}

// Arduino.h declares main() without arguments
int main() {
  FilePrint out("interop.pdf");
  PDFCreator pdf(out);
  pdf.setTitle("TinyPDF Tést €");
  pdf.setAuthor("TinyPDF");
  CHECK(pdf.begin());

  // Page 1: text and graphics
  pdf.setFont(PDFFont::HelveticaBold, 24);
  pdf.println("TinyPDF");
  pdf.setFont(PDFFont::Times, 12);
  for (int j = 0; j < 4; ++j) {
    pdf.print("The quick brown fox jumps over the lazy dog. ");
  }
  pdf.setTextColor(PDFColor(200, 0, 0));
  pdf.print("Red text ");
  pdf.setTextColor(PDFColor(0));
  pdf.println("and black (with \\ brackets): äöü ß é € “quotes” – ™");
  // the boxes show if our character widths are correct
  for (int j = 0; j < 12; ++j) {
    const char* text = "Width ÄÖÜ @ Wâgemüt “iii” 123";
    pdf.setFont(static_cast<PDFFont>(j), 14);
    pdf.drawRect(40, 160 + j * 24, pdf.textWidth(text), 18);
    pdf.drawText(40, 174 + j * 24, text);
  }
  pdf.drawLine(450, 160, 450, 220);
  pdf.drawText(450, 174, "left");
  pdf.drawText(450, 194, "center", PDFAlign::Center);
  pdf.drawText(450, 214, "right", PDFAlign::Right);
  pdf.setFillColor(PDFColor(255, 200, 0));
  pdf.setStrokeColor(PDFColor(0, 0, 200));
  pdf.setLineWidth(3);
  pdf.fillRect(40, 480, 100, 60);
  pdf.drawRect(40, 480, 100, 60);
  pdf.fillCircle(200, 510, 30);
  pdf.drawEllipse(300, 510, 50, 20);
  pdf.moveTo(400, 540);
  pdf.lineTo(450, 480);
  pdf.curveTo(480, 480, 500, 500, 500, 540);
  pdf.closePath();
  pdf.fillAndStroke();

  // Page 2: image files
  pdf.addPage();
  pdf.setFont(PDFFont::Helvetica, 10);
  addFile(pdf, "rgb.jpg", 40, 40);
  addFile(pdf, "progressive.jpg", 180, 40);
  addFile(pdf, "gray.jpg", 320, 40);
  addFile(pdf, "cmyk.jpg", 460, 40);
  addFile(pdf, "rgb.png", 40, 160);
  addFile(pdf, "gray.png", 180, 160);
  addFile(pdf, "palette.png", 320, 160);
  addFile(pdf, "rgb24.bmp", 40, 280);
  addFile(pdf, "palette8.bmp", 180, 280);
  addFile(pdf, "topdown32.bmp", 320, 280);

  // raw pixels: the triangle shows the orientation
  uint8_t mask[8][1] = {{0x80}, {0xC0}, {0xE0}, {0xF0}, {0xF8}, {0xFC}, {0xFE}, {0xFF}};
  pdf.setFillColor(PDFColor(0, 150, 0));
  pdf.fillRect(40, 400, 80, 80);
  pdf.setFillColor(PDFColor(255, 255, 0));
  PDFImage image = pdf.addImage(mask, 8, 8, PDFPixelFormat::Mask1);
  pdf.drawImage(image, 40, 400, 80);
  pdf.drawImage(pdf.addImage(mask, 8, 8, PDFPixelFormat::Gray1), 140, 400, 80);
  static uint8_t rgba[64][64][4];
  static uint16_t rgb565[64][64];
  for (int y = 0; y < 64; ++y) {
    for (int x = 0; x < 64; ++x) {
      rgba[y][x][0] = 255;
      rgba[y][x][3] = x * 4;
      rgb565[y][x] = ((x / 2) << 11) | (y << 5);
    }
  }
  pdf.fillRect(240, 430, 80, 20);
  pdf.drawImage(pdf.addImage(rgba, 64, 64, PDFPixelFormat::RGBA8888), 240, 400, 80);
  pdf.drawImage(pdf.addImage(rgb565, 64, 64, PDFPixelFormat::RGB565), 340, 400, 80);

  // More pages with print()
  pdf.addPage();
  for (int j = 1; j <= 100; ++j) {
    pdf.print("Line ");
    pdf.println(j);
  }
  CHECK(pdf.pageNumber() == 4);
  CHECK(pdf.end());
  CHECK(out.close());
  return testResult();
}
