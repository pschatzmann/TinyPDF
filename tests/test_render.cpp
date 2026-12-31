#include "RenderUtils.h"

/**
 * @brief Renders the content of a page with 100 x 100 points: 1 pixel per point
 */
struct Page {
  MemoryTarget target;
  PDFRenderer pdf;
  uint16_t warnings = 0;

  explicit Page(const std::string& content, const std::string& resources = "",
                const std::string& page = "",
                const std::vector<std::string>& objects = {}, int size = 100)
      : target(size, size) {
    std::string data = makePDF(content, resources, page, objects);
    PDFMemoryInput input(data.data(), data.size());
    CHECK(pdf.begin(input));
    CHECK(pdf.pageCount() == 1);
    CHECK(pdf.renderPage(1, target));
    CHECK(target.outside == 0);
    warnings = pdf.warnings();
    pdf.end();
  }
  bool is(int x, int y, int r, int g, int b, int tolerance = 3) const {
    return target.is(x, y, r, g, b, tolerance);
  }
};

static std::string stream(const std::string& dict, const std::string& data) {
  return "<<" + dict + "/Length " + std::to_string(data.size()) + ">>\nstream\n" + data +
         "\nendstream";
}

static void testShapes() {
  Page page(
      "1 0 0 rg 10 10 20 20 re f\n"          // bottom left
      "0 0 1 RG 4 w 50 10 m 90 10 l S\n"     // line
      "0 1 0 rg 10 60 30 30 re 20 70 10 10 re f*\n"
      "q 0.5 0 0 0.5 50 50 cm 0 g 0 0 40 40 re f Q\n"
      "0 0 0 1 k 80 80 10 10 re f");
  CHECK(page.is(20, 80, 255, 0, 0));
  CHECK(page.is(9, 80, 255, 255, 255));
  CHECK(page.is(31, 80, 255, 255, 255));
  CHECK(page.is(70, 88, 0, 0, 255));
  CHECK(page.is(70, 91, 0, 0, 255));
  CHECK(page.is(70, 87, 255, 255, 255));
  CHECK(page.is(12, 12, 0, 255, 0));
  CHECK(page.is(25, 25, 255, 255, 255));  // hole
  CHECK(page.is(60, 40, 0, 0, 0));
  CHECK(page.is(71, 40, 255, 255, 255));
  CHECK(page.is(85, 15, 0, 0, 0));
  CHECK(page.warnings == 0);

  // anti-aliasing: half pixels
  Page half("0 g 10.5 10 9 10 re f");
  CHECK(half.is(10, 85, 128, 128, 128, 4));
  CHECK(half.is(11, 85, 0, 0, 0));
  CHECK(half.is(19, 85, 128, 128, 128, 4));

  // thin lines are always visible
  Page thin("0 g 10 50 80 0.01 re f 0 w 10 20 m 90 20 l S");
  int dark = 0;
  for (int y = 0; y < 100; ++y) dark += thin.target.at(50, y).r < 200;
  CHECK(dark == 2 || dark == 3);
}

static void testClipping() {
  Page page(
      "q 20 20 30 30 re W n 1 0 0 rg 0 0 100 100 re f Q\n"
      "q 60 60 m 90 60 l 75 90 l h W n 0 0 1 rg 0 0 100 100 re f Q\n"
      "0 1 0 rg 0 0 5 5 re f");
  CHECK(page.is(35, 65, 255, 0, 0));
  CHECK(page.is(51, 65, 255, 255, 255));
  CHECK(page.is(75, 30, 0, 0, 255));
  CHECK(page.is(62, 15, 255, 255, 255));
  CHECK(page.is(2, 97, 0, 255, 0));
}

static void testState() {
  // missing and additional Q, unknown operators, wrong parameters
  Page page("Q Q q q 1 0 0 rg 10 10 20 20 re f xyz (a) 5 foo /N gs cm 0 0 1 rg l\n"
            "10 50 m 20 50 l 20 60 l h f");
  CHECK(page.is(15, 85, 255, 0, 0));
  // transparency and dashes
  Page alpha("/A gs 1 0 0 rg 0 0 50 100 re f 0 G 4 w [10 10] 0 d 50 50 m 100 50 l S",
             "/ExtGState<</A<</ca 0.5>>>>");
  CHECK(alpha.is(20, 20, 255, 127, 127));
  CHECK(alpha.is(55, 50, 0, 0, 0));
  CHECK(alpha.is(65, 50, 255, 255, 255));
  CHECK(alpha.is(75, 50, 0, 0, 0));
  // most of the line is not visible: the position of the dashes is still correct
  Page dashes("4 w [10 10] 0 d -20000 50 m 20000 50 l S [5] 0 d 20 -1000 m 20 1000 l S");
  for (int x = 5; x < 100; x += 10) {
    int color = x % 20 == 5 ? 0 : 255;
    if (x != 25) CHECK(dashes.is(x, 50, color, color, color));
  }
  CHECK(dashes.is(20, 97, 0, 0, 0) && dashes.is(20, 92, 255, 255, 255));
  // a line which consists of many separate strokes
  std::string dots = "0.1 w ";
  for (int j = 100; j < 900; ++j) {
    char part[60];
    snprintf(part, sizeof(part), "%d.%d 50 m %d.%d 50 l S ", j / 10, j % 10, (j + 1) / 10,
             (j + 1) % 10);
    dots += part;
  }
  Page dotted(dots);
  CHECK(dotted.is(50, 49, 0, 0, 0) || dotted.is(50, 50, 0, 0, 0));
  // thin horizontal and vertical lines are aligned to the pixels
  Page aligned("1 w 10 20 m 90 20 l S 10 40 30 30 re S 60 40.3 m 90 40.3 l 90 60 l S");
  CHECK(aligned.is(50, 80, 0, 0, 0) || aligned.is(50, 79, 0, 0, 0));
  int black = 0, grey = 0;
  for (int y = 0; y < 100; ++y) {
    for (int x = 0; x < 100; ++x) {
      int value = aligned.target.at(x, y).r;
      black += value < 5;
      grey += value >= 5 && value < 250;
    }
  }
  CHECK(black > 240 && grey < 8);
}

static void testRotation() {
  const std::string content = "1 0 0 rg 0 0 50 50 re f";  // bottom left
  struct {
    const char* rotate;
    int x, y;
  } tests[] = {{"0", 25, 75}, {"90", 25, 25}, {"180", 75, 25}, {"270", 75, 75}, {"-90", 75, 75}};
  for (auto& test : tests) {
    Page page(content, "", std::string("/Rotate ") + test.rotate);
    for (int x : {25, 75}) {
      for (int y : {25, 75}) {
        CHECK(x == test.x && y == test.y ? page.is(x, y, 255, 0, 0)
                                         : page.is(x, y, 255, 255, 255));
      }
    }
  }
  // the visible area is smaller than the page
  Page crop(content, "", "/CropBox[25 25 75 75]");
  CHECK(crop.is(25, 75, 255, 0, 0));
  CHECK(crop.is(75, 75, 255, 255, 255));
}

static void testColors() {
  Page page(
      "/S cs 0.5 scn 0 0 20 20 re f\n/I cs 1 sc 20 0 20 20 re f\n"
      "/L cs 100 0 0 sc 40 0 20 20 re f /P cs /P1 scn 0 50 100 50 re f\n"
      "/P2 scn 60 0 20 20 re f",
      "/ColorSpace<</S[/Separation/X/DeviceRGB 5 0 R]/I[/Indexed/DeviceRGB 1<000000 "
      "0A141E>]/L[/Lab<</WhitePoint[0.95 1 1.09]>>]/P/Pattern>>"
      "/Pattern<</P1<</PatternType 2/Shading<</ShadingType 2/ColorSpace/DeviceRGB"
      "/Coords[0 0 100 0]/Function 5 0 R>>>>/P2<</PatternType 1>>>>",
      "", {"<</FunctionType 2/Domain[0 1]/C0[1 1 1]/C1[1 0 0]/N 1>>"});
  CHECK(page.is(10, 90, 255, 128, 128));
  CHECK(page.is(30, 90, 10, 20, 30));
  CHECK(page.is(50, 90, 255, 255, 255, 5));
  CHECK(page.is(0, 25, 255, 254, 254, 4));
  CHECK(page.is(50, 25, 255, 127, 127, 4));
  CHECK(page.is(99, 25, 255, 1, 1, 4));
  CHECK(page.warnings == PDFWarningPattern);
}

static void testImages() {
  // 2 x 2 pixels: red, green / blue, white
  const std::string rgb("\xFF\0\0\0\xFF\0\0\0\xFF\xFF\xFF\xFF", 12);
  const std::string image =
      stream("/Subtype/Image/Width 2/Height 2/BitsPerComponent 8/ColorSpace/DeviceRGB", rgb);
  const std::string resources = "/XObject<</I 5 0 R>>";
  Page page("q 80 0 0 80 10 10 cm /I Do Q", resources, "", {image});
  CHECK(page.is(30, 30, 255, 0, 0));
  CHECK(page.is(70, 30, 0, 255, 0));
  CHECK(page.is(30, 70, 0, 0, 255));
  CHECK(page.is(49, 49, 255, 0, 0));
  CHECK(page.is(50, 50, 255, 255, 255));
  // mirrored and rotated by 90 degrees
  Page mirrored("q -80 0 0 -80 90 90 cm /I Do Q", resources, "", {image});
  CHECK(mirrored.is(30, 70, 0, 255, 0));
  CHECK(mirrored.is(70, 70, 255, 0, 0));
  CHECK(mirrored.is(70, 30, 0, 0, 255));
  Page rotated("q 0 80 -80 0 90 10 cm /I Do Q", resources, "", {image});
  CHECK(rotated.is(30, 70, 255, 0, 0));
  CHECK(rotated.is(30, 30, 0, 255, 0));
  CHECK(rotated.is(70, 70, 0, 0, 255));
  // reduced to a single pixel
  Page small("q 1 0 0 1 10 10 cm /I Do Q", resources, "", {image});
  CHECK(small.is(10, 89, 128, 128, 128));

  // inline image as mask: 1 is transparent
  Page inlined("1 0 0 rg q 80 0 0 80 10 10 cm BI /W 2/H 2/IM true/F/AHx ID 80 40> EI Q "
               "0 0 1 rg 0 0 5 5 re f");
  CHECK(inlined.is(30, 30, 255, 255, 255));
  CHECK(inlined.is(70, 30, 255, 0, 0));
  CHECK(inlined.is(30, 70, 255, 0, 0));
  CHECK(inlined.is(2, 97, 0, 0, 255));

  // transparency with a different size, and transparent colors
  Page masked("q 80 0 0 80 10 10 cm /I Do Q", resources, "",
              {stream("/Subtype/Image/Width 2/Height 2/BitsPerComponent 8/ColorSpace"
                      "/DeviceRGB/SMask 6 0 R",
                      rgb),
               stream("/Subtype/Image/Width 1/Height 4/BitsPerComponent 8/ColorSpace"
                      "/DeviceGray",
                      std::string("\x80\x80\0\0", 4))});
  CHECK(masked.is(30, 30, 255, 127, 127));
  CHECK(masked.is(30, 70, 255, 255, 255));
  Page keyed("0 g 0 0 100 100 re f q 80 0 0 80 10 10 cm /I Do Q", resources, "",
             {stream("/Subtype/Image/Width 2/Height 2/BitsPerComponent 8/ColorSpace"
                     "/DeviceRGB/Mask[255 255 0 0 0 0]",
                     rgb)});
  CHECK(keyed.is(30, 30, 0, 0, 0));
  CHECK(keyed.is(70, 30, 0, 255, 0));

  // JPEG needs a decoder
  Page jpeg("q 80 0 0 80 10 10 cm /I Do Q", resources, "",
            {stream("/Subtype/Image/Width 2/Height 2/BitsPerComponent 8/ColorSpace"
                    "/DeviceRGB/Filter/DCTDecode",
                    rgb)});
  CHECK(jpeg.warnings == PDFWarningImage);
}

static void testForms() {
  const std::string form =
      stream("/Subtype/Form/BBox[0 0 10 10]/Matrix[2 0 0 2 0 0]", "1 0 0 rg 0 0 50 50 re f");
  Page page("q 1 0 0 1 10 10 cm /F Do Q 0 0 5 5 re f", "/XObject<</F 5 0 R>>",
            "/Annots[<</Subtype/Widget/Rect[60 60 90 90]/AP<</N 5 0 R>>>>"
            "<</Subtype/Widget/F 2/Rect[0 60 30 90]/AP<</N 5 0 R>>>>]",
            {form});
  CHECK(page.is(20, 80, 255, 0, 0));
  CHECK(page.is(31, 80, 255, 255, 255));  // clipped
  CHECK(page.is(2, 97, 0, 0, 0));         // the color is restored
  CHECK(page.is(75, 25, 255, 0, 0));      // annotation
  CHECK(page.is(15, 25, 255, 255, 255));  // hidden
  // a form which uses itself
  Page recursive("/F Do", "/XObject<</F 5 0 R>>", "",
                 {stream("/Subtype/Form/BBox[0 0 100 100]", "0 0 5 5 re f /F Do")});
  CHECK(recursive.warnings & PDFWarningContent);
}

static void testFilters() {
  // the same content with different filters
  const char* text = "1 0 0 rg 0 0 100 100 re f";
  std::string hex;
  for (const char* p = text; *p; ++p) {
    char digits[4];
    snprintf(digits, sizeof(digits), "%02x ", *p);
    hex += digits;
  }
  auto check = [](const std::string& dict, const std::string& data) {
    std::string pdf = makePDF("", "", "/Contents[5 0 R]", {stream(dict, data)});
    // the first entry is used: remove it
    size_t p = pdf.find("/Contents 4 0 R");
    pdf.replace(p, 15, "               ");
    PDFMemoryInput input(pdf.data(), pdf.size());
    PDFRenderer renderer;
    MemoryTarget target(10, 10);
    CHECK(renderer.begin(input));
    CHECK(renderer.renderPage(1, target));
    CHECK(target.is(5, 5, 255, 0, 0));
  };
  check("", text);
  check("/Filter/ASCIIHexDecode", hex + ">");
  check("/Filter/RunLengthDecode", std::string("\x18") + text + "\x80");
  // LZW with 9 bit codes: clear, the characters, end
  std::string lzw;
  uint32_t bits = 0;
  int count = 0;
  auto put = [&](uint32_t code) {
    bits = (bits << 9) | code;
    for (count += 9; count >= 8; count -= 8) lzw += static_cast<char>(bits >> (count - 8));
  };
  put(256);
  for (const char* p = text; *p; ++p) put(*p);
  put(257);
  lzw += static_cast<char>(bits << (8 - count));
  check("/Filter/LZWDecode", lzw);
  // ASCII85 of the hex data
  std::string a85;
  hex += ">";
  while (hex.size() % 4 != 0) hex += ' ';
  for (size_t j = 0; j < hex.size(); j += 4) {
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k) v = (v << 8) | static_cast<uint8_t>(hex[j + k]);
    char block[6] = {};
    for (int k = 4; k >= 0; --k, v /= 85) block[k] = '!' + v % 85;
    a85 += block;
  }
  check("/Filter[/ASCII85Decode/ASCIIHexDecode]", a85 + "~>");
}

static void testText() {
  // the texts of our own documents
  StringPrint out;
  PDFCreator doc(out);
  doc.begin();
  doc.println("Hello Wörld €");
  doc.drawText(100, 200, "(Second) line");
  doc.addPage(PDFPageSize(200, 100));
  doc.setFont(PDFFont::CourierBold, 20);
  doc.setTextColor(PDFColor(255, 0, 0));
  doc.drawText(50, 50, "Page 2");
  doc.end();
  PDFMemoryInput input(out.text.data(), out.text.size());
  PDFRenderer pdf;
  CHECK(pdf.begin(input));
  CHECK(pdf.pageCount() == 2);
  CHECK(fabs(pdf.pageSize(1).width - 595.28) < 0.01);
  CHECK(pdf.pageSize(2).width == 200);
  CHECK(pdf.pageSize(3).width == 0);
  CHECK(extractText(pdf) == "Hello Wörld €\n(Second) line\nPage 2\n");

  // information for each character
  std::vector<PDFCharInfo> chars;
  PDFCallbackTarget target(200, 100);
  target.onChar([&](const PDFCharInfo& info) {
    chars.push_back(info);
    return true;
  });
  CHECK(pdf.renderPage(2, target));
  CHECK(chars.size() == 6);
  CHECK(chars[0].unicode == 'P' && chars[0].bold && chars[0].fixedWidth);
  CHECK(!chars[0].embedded && chars[0].color == PDFColor(255, 0, 0));
  CHECK(fabs(chars[1].x - 62) < 0.01 && fabs(chars[1].y - 50) < 0.01);
  CHECK(fabs(chars[1].size - 20) < 0.01 && fabs(chars[1].width - 12) < 0.01);
  CHECK(!pdf.renderPage(3, target));
  CHECK(pdf.error() == PDFReadError::NoPage);
  CHECK(!pdf.renderPage(0, target));

  // the characters are painted at the right place
  size_t painted = 0;
  int x0 = 1000, x1 = 0, y0 = 1000, y1 = 0;
  PDFCallbackTarget pixels(200, 100);
  pixels.onSpan([&](int x, int y, int w, PDFColor color, uint8_t alpha) {
    if (color != PDFColor(255, 0, 0) || alpha < 128) return;
    painted += w;
    x0 = std::min(x0, x);
    x1 = std::max(x1, x + w);
    y0 = std::min(y0, y);
    y1 = std::max(y1, y + 1);
  });
  CHECK(pdf.renderPage(2, pixels));
  CHECK(painted > 200 && painted < 700);
  CHECK(x0 >= 50 && x0 < 54 && x1 > 115 && x1 <= 123);
  CHECK(y0 >= 34 && y0 < 40 && y1 > 50 && y1 < 57);  // the g is below the line
}

static void testView() {
  // the page in parts must be the same as the complete page
  std::string data = testFile("render-cairo.pdf");
  PDFMemoryInput input(data.data(), data.size());
  PDFRenderer pdf;
  CHECK(pdf.begin(input));
  MemoryTarget all(300, 300);
  CHECK(pdf.renderPage(1, all));
  pdf.setScale(pdf.fitScale(1, 300, 300));
  int different = 0;
  for (int y = 0; y < 300; y += 50) {
    for (int x = 0; x < 300; x += 100) {
      MemoryTarget part(100, 50);
      pdf.setOffset(-x, -y);
      CHECK(pdf.renderPage(1, part));
      CHECK(part.outside == 0);
      for (int j = 0; j < 50; ++j) {
        for (int i = 0; i < 100; ++i) {
          PDFColor a = part.at(i, j), b = all.at(x + i, y + j);
          different += abs(a.r - b.r) > 2 || abs(a.g - b.g) > 2 || abs(a.b - b.b) > 2;
        }
      }
    }
  }
  CHECK(different == 0);
  // nothing is visible
  MemoryTarget part(10, 10, PDFColor(7));
  pdf.setOffset(1000, 0);
  CHECK(pdf.renderPage(1, part));
  CHECK(part.is(5, 5, 7, 7, 7, 0));
  // page inside of a bigger target
  MemoryTarget big(400, 400, PDFColor(7));
  pdf.setOffset(50, 50);
  CHECK(pdf.renderPage(1, big));
  CHECK(big.is(20, 20, 7, 7, 7, 0) && big.is(52, 52, 255, 255, 255));
}

/// Documents from other programs
static void testDocuments() {
  StringPrint log;
  PDFLogger.begin(log);
  struct {
    const char* file;
    const char* text;
  } tests[] = {{"render-cairo.pdf", "Rotated Text äöü"},
               {"render-truetype.pdf", "LibreOffice Test\nSome bold, italic text with äöü €."},
               {"render-type3.pdf", "Dashes & alpha é"},
               {"render-cff.pdf", "Dashes & alpha é"}};
  for (auto& test : tests) {
    std::string data = testFile(test.file);
    PDFMemoryInput input(data.data(), data.size());
    PDFRenderer pdf;
    CHECK(pdf.begin(input));
    CHECK(extractText(pdf).find(test.text) != std::string::npos);
    MemoryTarget target(300, 300);
    CHECK(pdf.renderPage(1, target));
    CHECK(pdf.warnings() == 0);
    CHECK(target.outside == 0);
  }
  PDFLogger.end();
  if (!log.text.empty()) printf("%s", log.text.c_str());
  CHECK(log.text.empty());
}

static void testDamaged() {
  // wrong table: the objects are searched
  std::string good = makePDF("1 0 0 rg 0 0 100 100 re f");
  std::string data = good;
  data.replace(data.find("startxref\n") + 10, 1, "9");
  std::string noTable = good.substr(0, good.find("xref\n"));
  std::string wrongLength = good;
  wrongLength.replace(wrongLength.find("/Length 2"), 9, "/Length 9");
  for (const std::string& text : {data, noTable, wrongLength, "\n\n" + good}) {
    PDFMemoryInput input(text.data(), text.size());
    PDFRenderer pdf;
    MemoryTarget target(10, 10);
    CHECK(pdf.begin(input));
    CHECK(pdf.renderPage(1, target));
    CHECK(target.is(5, 5, 255, 0, 0));
  }
  // object streams without a table
  std::string compressed = testFile("render-cff.pdf");
  compressed.replace(compressed.rfind("startxref\n") + 10, 1, "x");
  PDFMemoryInput input(compressed.data(), compressed.size());
  PDFRenderer pdf;
  CHECK(pdf.begin(input));
  CHECK(pdf.pageCount() == 2);
  CHECK(extractText(pdf).find("Rotated Text") != std::string::npos);

  for (const std::string& text : {std::string(), std::string("Hello"), std::string("%PDF-1.4")}) {
    PDFMemoryInput invalid(text.data(), text.size());
    CHECK(!pdf.begin(invalid));
    CHECK(pdf.error() == PDFReadError::NotPDF);
    CHECK(pdf.pageCount() == 0);
  }
  std::string encrypted = good;
  size_t p = encrypted.rfind("/Root 1 0 R");
  encrypted.insert(p, "/Encrypt<<>>");
  PDFMemoryInput encryptedInput(encrypted.data(), encrypted.size());
  CHECK(!pdf.begin(encryptedInput));
  CHECK(pdf.error() == PDFReadError::Encrypted);
}

/**
 * @brief File like the ones of SD or LittleFS
 */
struct TestFile {
  std::string data;
  size_t pos = 0;
  size_t size() { return data.size(); }
  bool seek(uint32_t p) {
    pos = p;
    return p <= data.size();
  }
  int read(uint8_t* to, size_t len) {
    len = std::min(len, data.size() - pos);
    memcpy(to, data.data() + pos, len);
    pos += len;
    return len;
  }
};

static void testFileInput() {
  TestFile file;
  file.data = makePDF("1 0 0 rg 0 0 100 100 re f");
  PDFFileInput<TestFile> input(file);
  PDFRenderer pdf;
  MemoryTarget target(10, 10);
  CHECK(pdf.begin(input));
  CHECK(pdf.renderPage(1, target));
  CHECK(target.is(5, 5, 255, 0, 0));
}

static void testLogging() {
  StringPrint log;
  PDFLogger.begin(log);
  auto expect = [&](const char* text) {
    if (log.text != text) printf("log: %s\n", log.text.c_str());
    CHECK(log.text == text);
    log.text.clear();
  };
  PDFRenderer pdf;
  MemoryTarget target(10, 10);
  CHECK(!pdf.renderPage(1, target));
  expect("PDF E: no document\r\n");
  std::string data = "Hello";
  PDFMemoryInput invalid(data.data(), data.size());
  CHECK(!pdf.begin(invalid));
  expect("PDF E: not a valid PDF document\r\n");

  // each reason is logged once per page
  const std::string content = "/Pattern cs /X scn /X scn /I Do /I Do";
  std::string text = makePDF(content, "/XObject<</I 5 0 R>>", "",
                             {stream("/Subtype/Image/Width 2/Height 2/BitsPerComponent 8"
                                     "/ColorSpace/DeviceRGB/Filter/DCTDecode",
                                     "x")});
  PDFMemoryInput input(text.data(), text.size());
  CHECK(pdf.begin(input));
  expect("");
  for (int j = 0; j < 2; ++j) {
    CHECK(pdf.renderPage(1, target));
    CHECK(pdf.warnings() == (PDFWarningPattern | PDFWarningImage));
    expect("PDF W: pattern not supported\r\n"
           "PDF W: no JPEG decoder: see setJpegDecoder()\r\n");
  }
  CHECK(!pdf.renderPage(2, target));
  expect("PDF E: page does not exist\r\n");
  CHECK(!pdf.renderPage(0, target));
  expect("PDF E: page does not exist\r\n");

  // damaged compressed data
  text = makePDF("", "", "", {});
  text.replace(text.find("<</Length 0>>"), 13, "<</Length 0/Filter/FlateDecode>>");
  PDFMemoryInput damaged(text.data(), text.size());
  CHECK(pdf.begin(damaged));
  log.text.clear();
  CHECK(pdf.renderPage(1, target));
  expect("PDF W: compressed data can not be decoded\r\n");
  PDFLogger.end();
}

int main() {
  testShapes();
  testClipping();
  testState();
  testRotation();
  testColors();
  testImages();
  testForms();
  testFilters();
  testText();
  testView();
  testDocuments();
  testDamaged();
  testLogging();
  testFileInput();
  return testResult();
}
