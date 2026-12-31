#include "TestUtils.h"

static std::string bytes(std::initializer_list<int> values) {
  std::string result;
  for (int value : values) result += static_cast<char>(value);
  return result;
}

static void testFormats() {
  const uint16_t rgb565[] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
  struct {
    PDFPixelFormat format;
    int width, height;
    std::string in, out;
    const char* dictionary;
  } tests[] = {
      {PDFPixelFormat::Mask1, 9, 2, bytes({0xA5, 0x80, 1, 0}),
       bytes({0xA5, 0x80, 1, 0}), "/ImageMask true/Decode[1 0]"},
      {PDFPixelFormat::Mask1LSB, 9, 2, bytes({0x01, 0x01, 0xE2, 0}),
       bytes({0x80, 0x80, 0x47, 0}), "/BitsPerComponent 1/ImageMask"},
      {PDFPixelFormat::Gray1, 8, 1, bytes({0xF0}), bytes({0xF0}),
       "/BitsPerComponent 1/ColorSpace/DeviceGray"},
      {PDFPixelFormat::Gray2, 5, 1, bytes({0x1B, 0xC0}), bytes({0x1B, 0xC0}),
       "/BitsPerComponent 2/"},
      {PDFPixelFormat::Gray4, 3, 1, bytes({0x12, 0x30}), bytes({0x12, 0x30}),
       "/BitsPerComponent 4/"},
      {PDFPixelFormat::Gray8, 2, 2, bytes({1, 2, 3, 4}), bytes({1, 2, 3, 4}),
       "/Width 2/Height 2/BitsPerComponent 8/ColorSpace/DeviceGray"},
      {PDFPixelFormat::Indexed8, 2, 1, bytes({1, 0}), bytes({1, 0}),
       "/ColorSpace[/Indexed/DeviceRGB 1<0102030A0B0C>]"},
      {PDFPixelFormat::RGB565, 2, 2,
       std::string(reinterpret_cast<const char*>(rgb565), 8),
       bytes({255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255}),
       "/ColorSpace/DeviceRGB"},
      {PDFPixelFormat::RGB565BE, 1, 1, bytes({0xF8, 0x00}), bytes({255, 0, 0}),
       "/ColorSpace/DeviceRGB"},
      {PDFPixelFormat::RGB888, 1, 2, bytes({1, 2, 3, 4, 5, 6}),
       bytes({1, 2, 3, 4, 5, 6}), "/ColorSpace/DeviceRGB"},
      {PDFPixelFormat::BGR888, 1, 2, bytes({1, 2, 3, 4, 5, 6}),
       bytes({3, 2, 1, 6, 5, 4}), "/ColorSpace/DeviceRGB"},
      {PDFPixelFormat::RGBA8888, 1, 2, bytes({1, 2, 3, 4, 5, 6, 7, 8}),
       bytes({1, 2, 3, 5, 6, 7}), "/SMask "},
  };
  const uint8_t palette[] = {1, 2, 3, 10, 11, 12};
  for (bool compress : {false, true}) {
    StringPrint out;
    PDFCreator pdf(out);
    pdf.setImageCompression(compress);
    pdf.begin();
    pdf.setPalette(palette, 2);
    std::vector<PDFImage> images, copies;
    for (auto& test : tests) {
      pdf.print("x");  // interrupts the content of the page
      images.push_back(
          pdf.addImage(test.in.data(), test.width, test.height, test.format));
      CHECK(images.back());
      pdf.drawImage(images.back(), 0, 0);
      // the same image from a stream
      StringStream in(test.in);
      copies.push_back(pdf.addImage(in, test.width, test.height, test.format));
      CHECK(static_cast<bool>(copies.back()) ==
            (test.format != PDFPixelFormat::RGBA8888));
    }
    CHECK(pdf.end());
    PDFReader reader(out.text);
    size_t j = 0;
    for (auto& test : tests) {
      CHECK(reader.pixels(images[j]) == test.out);
      CHECK(reader.dictionary(images[j].id).find(test.dictionary) !=
            std::string::npos);
      if (copies[j]) CHECK(reader.pixels(copies[j]) == test.out);
      ++j;
    }
    PDFImage alpha;
    alpha.id = images.back().id - 2;
    CHECK(reader.pixels(alpha) == bytes({4, 8}));
  }
}

/// Random data with runs of all lengths
static void testCompression() {
  srand(1);
  for (int loop = 0; loop < 200; ++loop) {
    std::string data;
    const size_t size = 5000;
    int maxRun = 1 + rand() % 400;
    while (data.size() < size) {
      data.append(rand() % 3 ? 1 + rand() % 3 : 1 + rand() % maxRun,
                  static_cast<char>(rand()));
    }
    data.resize(size);
    StringPrint out;
    PDFCreator pdf(out);
    pdf.begin();
    PDFImage image = pdf.addImage(data.data(), 50, 100, PDFPixelFormat::Gray8);
    CHECK(pdf.end());
    CHECK(PDFReader(out.text).pixels(image) == data);
  }
}

/// We only keep the small buffers: everything else is already written
static void testStreaming() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.setImageCompression(false);
  pdf.begin();
  CHECK(!pdf.beginImage(10, 10, PDFPixelFormat::RGBA8888));
  CHECK(!pdf.beginImage(0, 10, PDFPixelFormat::Gray8));
  CHECK(!pdf.beginImage(10, 10, PDFPixelFormat::Indexed8));  // no palette
  CHECK(pdf.beginImage(1000, 1000, PDFPixelFormat::RGB888));
  uint8_t row[3000] = {};
  size_t start = out.text.size();
  for (size_t j = 1; j <= 1000; ++j) {
    CHECK(pdf.writeImage(row, sizeof(row)) == sizeof(row));
    CHECK(out.text.size() + TINYPDF_OUTPUT_BUFFER >= start + j * sizeof(row));
  }
  CHECK(pdf.writeImage(row, 1) == 0);  // complete
  CHECK(pdf.endImage());
  CHECK(!pdf.endImage());
  CHECK(pdf.end());
  CHECK(sizeof(PDFCreator) < 1000);
  printf("RAM: %d bytes for the document\n", (int)sizeof(PDFCreator));
}

static void testIncomplete() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.begin();
  pdf.beginImage(2, 2, PDFPixelFormat::RGB888);
  pdf.writeImage("abcd", 4);
  PDFImage padded = pdf.endImage();
  CHECK(padded);
  StringStream tooShort("abcd");
  CHECK(!pdf.addImage(tooShort, 2, 2, PDFPixelFormat::RGB888));
  pdf.beginImage(4, 4, PDFPixelFormat::Gray8);  // closed by the next operation
  pdf.println("Hello");
  CHECK(pdf.end());
  PDFReader reader(out.text);
  CHECK(reader.pixels(padded) ==
        std::string("abcd") + std::string(8, '\0'));
}

static void testPlacement() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.begin(PDFPageSize(100, 100));
  uint8_t data[2] = {};
  PDFImage image = pdf.addImage(data, 2, 1, PDFPixelFormat::Gray8);
  pdf.drawImage(image, 10, 20);
  pdf.drawImage(image, 10, 20, 50);
  pdf.drawImage(image, 10, 20, 0, 50);
  pdf.drawImage(image, 10, 20, 7, 8);
  pdf.drawImage(PDFImage(), 1, 1);  // ignored
  pdf.end();
  std::string content = PDFReader(out.text).content();
  CHECK(content.find("q 2 0 0 1 10 79 cm /I") == 0);
  CHECK(count(content, "q 50 0 0 25 10 55 cm") == 1);
  CHECK(count(content, "q 100 0 0 50 10 30 cm") == 1);
  CHECK(count(content, "q 7 0 0 8 10 72 cm") == 1);
  CHECK(count(content, " Do ") == 4);
}

static const char* files[] = {"rgb.jpg",   "progressive.jpg", "gray.jpg",
                              "cmyk.jpg",  "rgb.png",         "gray.png",
                              "palette.png", "rgb24.bmp",     "palette8.bmp",
                              "topdown32.bmp"};

static void testFiles() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.begin();
  std::vector<PDFImage> images;
  for (const char* name : files) {
    std::string data = testFile(name);
    PDFImage image = pdf.addImageFile(data.data(), data.size());
    CHECK(image && image.width == 61 && image.height == 40);
    CHECK(image.bottomUp == (std::string(name) == "rgb24.bmp" ||
                             std::string(name) == "palette8.bmp"));
    images.push_back(image);
    StringStream in(data + "garbage");
    CHECK(pdf.addImageFile(in, data.size()));
  }
  std::string alpha = testFile("alpha.png");
  CHECK(!pdf.addImageFile(alpha.data(), alpha.size()));
  StringPrint log;
  PDFLogger.begin(log);
  CHECK(!pdf.addImageFile("GIF89a", 6));
  CHECK(log.text == "PDF E: the image file is invalid or not supported\r\n");
  log.text.clear();
  CHECK(!pdf.beginImage(0, 1, PDFPixelFormat::Gray8));
  CHECK(log.text == "PDF E: invalid image size\r\n");
  PDFLogger.end();
  CHECK(!pdf.addImageFile("", 0));
  CHECK(pdf.end());
  PDFReader reader(out.text);
  // JPEG files are copied
  CHECK(reader.stream(images[0].id) == testFile("rgb.jpg"));
  // the pixels of the PPM file start after the header
  std::string expected = testFile("rgb.ppm");
  expected = expected.substr(expected.size() - 61 * 40 * 3);
  CHECK(reader.pixels(images[9]) == expected);
}

/// Truncated and damaged files must never crash or lead to an invalid document
static void testDamagedFiles() {
  srand(1);
  for (const char* name : files) {
    const std::string data = testFile(name);
    for (size_t j = 0; j < 400; ++j) {
      std::string damaged = data;
      if (j % 2 == 0) {
        damaged.resize(j < 200 ? j / 2 : rand() % data.size());
      } else {
        for (int k = 0; k < 3; ++k) damaged[1 + rand() % 100] = rand();
      }
      StringPrint out;
      PDFCreator pdf(out);
      pdf.begin();
      PDFImage image;
      if (j % 4 < 2) {
        image = pdf.addImageFile(damaged.data(), damaged.size());
      } else {
        StringStream in(damaged);
        image = pdf.addImageFile(in, damaged.size());
      }
      if (j % 2 == 0 && j < 100) CHECK(!image);
      pdf.drawImage(image, 0, 0);
      CHECK(pdf.end());
      PDFReader reader(out.text);
      CHECK(count(reader.objects[3], "/I") == (image ? 1u : 0u));
    }
  }
}

int main() {
  testFormats();
  testCompression();
  testStreaming();
  testIncomplete();
  testPlacement();
  testFiles();
  testDamagedFiles();
  return testResult();
}
