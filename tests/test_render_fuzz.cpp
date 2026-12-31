// Damaged documents must never crash. SEED selects the changes, FILE the document
#include "RenderUtils.h"

int main() {
  const char* seed = getenv("SEED");
  const char* name = getenv("PDF_FILE");
  srand(seed != nullptr ? atoi(seed) : 1);
  const std::string original = testFile(name != nullptr ? name : "render-cff.pdf");
  // limited by the time, because the speed depends on the options of the compiler
  const uint32_t end = millis() + 8000;
  int count = 0;
  for (; count < 3000 && millis() < end; ++count) {
    std::string data = original;
    int changes = 1 + rand() % 20;
    for (int j = 0; j < changes; ++j) {
      size_t pos = rand() % data.size();
      switch (rand() % 4) {
        case 0:
          data[pos] = rand();
          break;
        case 1:
          data[pos] = '0' + rand() % 10;
          break;
        case 2:
          data[pos] ^= 1 << (rand() % 8);
          break;
        case 3:
          if (rand() % 10 == 0) data.resize(pos + 1);
          break;
      }
    }
    PDFMemoryInput input(data.data(), data.size());
    PDFRenderer pdf;
    if (!pdf.begin(input)) continue;
    MemoryTarget target(60, 60);
    for (uint32_t page = 1; page <= 2; ++page) pdf.renderPage(page, target);
    CHECK(target.outside == 0);
  }
  CHECK(count > 20);
  printf("%d documents\n", count);
  return testResult();
}
