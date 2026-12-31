/**
 * Renders a page with callbacks, so you can use any display or graphics library.
 * Here we "display" the page with characters on Serial.
 */
#include <TinyPDF.h>
#include <TinyPDFRenderer.h>

const int width = 76, height = 24;
uint8_t gray[height][width];

/**
 * @brief Collects the document in the memory
 */
class MemoryPrint : public Print {
 public:
  std::vector<uint8_t> data;
  size_t write(uint8_t c) override {
    data.push_back(c);
    return 1;
  }
};

MemoryPrint document;

void createDocument() {
  PDFCreator pdf(document);
  pdf.begin(PDFPageSize(width, height));
  pdf.setFont(PDFFont::HelveticaBold, 22);
  pdf.drawText(4, 19, "PDF");
  pdf.setFillColor(PDFColor(150));
  pdf.fillCircle(63, 12, 9);
  pdf.end();
}

/// Paints w pixels: alpha is 255 if the color is not transparent
void drawSpan(int x, int y, int w, PDFColor color, uint8_t alpha) {
  int value = (color.r * 77 + color.g * 150 + color.b * 29) >> 8;
  for (int j = x; j < x + w; j++) {
    gray[y][j] = (value * alpha + gray[y][j] * (255 - alpha)) / 255;
  }
}

void setup() {
  Serial.begin(115200);
  createDocument();

  PDFMemoryInput input(document.data.data(), document.data.size());
  PDFRenderer pdf;
  if (!pdf.begin(input)) {
    Serial.println("Not a valid document");
    return;
  }

  PDFCallbackTarget target(width, height);
  target.onSpan(drawSpan);
  pdf.renderPage(1, target);

  for (int y = 0; y < height; y++) {
    for (int x = 0; x < width; x++) {
      Serial.print("#*+-. "[gray[y][x] * 5 / 255]);
    }
    Serial.println();
  }
}

void loop() {}
