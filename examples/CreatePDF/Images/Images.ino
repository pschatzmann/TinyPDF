/**
 * Different ways to add raster images. The document is written to Serial.
 *
 * On the desktop: ./Images > images.pdf
 */
#include <TinyPDF.h>

// 8x8 bitmap in the format of drawBitmap() of the Adafruit GFX library
const uint8_t smiley[] PROGMEM = {0x3C, 0x42, 0xA5, 0x81, 0xA5, 0x99, 0x42, 0x3C};

PDFCreator pdf(Serial);

void setup() {
  Serial.begin(115200);
  pdf.begin();

  // 1) Bitmap from the flash: the set pixels are painted with the fill color.
  // The data is written only once and can be drawn many times
  PDFImage image = pdf.addImage_P(smiley, 8, 8, PDFPixelFormat::Mask1);
  pdf.setFillColor(PDFColor(200, 0, 0));
  pdf.drawImage(image, 50, 50, 100);
  pdf.setFillColor(PDFColor(0, 0, 200));
  pdf.drawImage(image, 170, 50, 50);

  // 2) Image which is bigger than the memory: we calculate it line by line
  const int width = 320, height = 240;
  uint16_t line[width];
  pdf.beginImage(width, height, PDFPixelFormat::RGB565);
  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      uint16_t red = x * 31 / (width - 1), green = y * 63 / (height - 1);
      line[x] = (red << 11) | (green << 5) | 8;
    }
    pdf.writeImage(line, sizeof(line));
  }
  PDFImage gradient = pdf.endImage();
  pdf.drawImage(gradient, 50, 200, 400);

  pdf.end();
}

void loop() {}
