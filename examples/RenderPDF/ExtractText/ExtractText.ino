/**
 * Prints the text of a PDF document to Serial. To be independent from any
 * hardware we create the document in the memory: use a PDFFileInput to read a
 * file, see the DisplayTinyGPU example.
 */
#include <TinyPDF.h>
#include <TinyPDFRenderer.h>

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
  pdf.begin();
  pdf.println("Hello from the first page");
  pdf.println("with a second line");
  pdf.addPage();
  pdf.println("This is page 2");
  pdf.end();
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

  PDFTextExtractor text(Serial);
  for (uint32_t page = 1; page <= pdf.pageCount(); page++) {
    Serial.print("--- page ");
    Serial.println(page);
    pdf.renderPage(page, text);
    text.endPage();
  }
}

void loop() {}
