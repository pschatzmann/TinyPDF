// Problems which have been found by code reviews: small documents and fonts which
// are created here
#include "RenderUtils.h"

using std::string;
using std::to_string;

static string stream(const string& dict, const string& data) {
  return "<<" + dict + "/Length " + to_string(data.size()) + ">>\nstream\n" + data +
         "\nendstream";
}

/**
 * @brief Renders the content of a page with 100 x 100 points: 1 pixel per point
 */
struct Page {
  MemoryTarget target;
  PDFRenderer pdf;
  string data;
  uint16_t warnings = 0;

  explicit Page(const string& content, const string& resources = "", const string& page = "",
                const std::vector<string>& objects = {}, PDFJpegDecoder* jpeg = nullptr)
      : target(100, 100), data(makePDF(content, resources, page, objects)) {
    PDFMemoryInput input(data.data(), data.size());
    CHECK(pdf.begin(input));
    if (jpeg != nullptr) pdf.setJpegDecoder(*jpeg);
    CHECK(pdf.renderPage(1, target));
    warnings = pdf.warnings();
    pdf.end();
  }
  bool is(int x, int y, int r, int g, int b, int tolerance = 3) const {
    return target.is(x, y, r, g, b, tolerance);
  }
};

static string textOf(const string& data) {
  PDFMemoryInput input(data.data(), data.size());
  PDFRenderer pdf;
  CHECK(pdf.begin(input));
  return extractText(pdf);
}

// ---- fonts

static string u16(int v) { return {static_cast<char>(v >> 8), static_cast<char>(v)}; }
static string u32(uint32_t v) { return u16(v >> 16) + u16(v & 0xFFFF); }

/// TrueType font with squares: glyph 1 is on the left, 2 on the right side. The cmap
/// contains only the Macintosh table: code 0x8E (e acute) is 1 and 0xE9 is 2
static string trueTypeFont() {
  auto square = [](int x0, int x1) {
    string g = u16(1) + u16(x0) + u16(0) + u16(x1) + u16(1000) + u16(3) + u16(0);
    g += string(4, '\x01');  // points on the curve with 16 bits
    g += u16(x0) + u16(0) + u16(x1 - x0) + u16(0);
    g += u16(0) + u16(1000) + u16(0) + u16(-1000);
    return g;
  };
  string g1 = square(0, 500), g2 = square(500, 1000);
  string codes(256, '\0');
  codes[0x8E] = 1;
  codes[0xE9] = 2;
  struct {
    const char* name;
    string data;
  } tables[] = {
      {"cmap", u16(0) + u16(1) + u16(1) + u16(0) + u32(12) + u16(0) + u16(262) + u16(0) + codes},
      {"glyf", g1 + g2},
      {"head", string(18, '\0') + u16(1000) + string(30, '\0') + u16(0) + u16(0)},
      {"hhea", string(34, '\0') + u16(3)},
      {"hmtx", u32(1000 << 16) + u32(1000 << 16) + u32(1000 << 16)},
      {"loca", u16(0) + u16(0) + u16(g1.size() / 2) + u16((g1 + g2).size() / 2)},
      {"maxp", u32(0x10000) + u16(3)}};
  string font = u32(0x10000) + u16(7) + u16(0) + u16(0) + u16(0), data;
  for (auto& table : tables) {
    while (data.size() % 4 != 0) data += '\0';
    font += table.name + u32(0) + u32(12 + 7 * 16 + data.size()) + u32(table.data.size());
    data += table.data;
  }
  return font + data;
}

/// CFF font: A consists of e, which uses nested subroutines, and acute
static string cffFont() {
  auto number = [](int v) { return string(1, '\x1C') + u16(v); };
  auto index = [](const std::vector<string>& items) {
    string result = u16(items.size());
    if (items.empty()) return result;
    result += '\x02';
    int offset = 1;
    result += u16(offset);
    for (const string& item : items) result += u16(offset += item.size());
    for (const string& item : items) result += item;
    return result;
  };
  auto square = [&](int y) {
    return number(0) + number(y) + "\x15" + number(1000) + number(300) + number(-1000) + "\x06";
  };
  const string end = "\x0E", call = "\x1D", back = "\x0B";
  std::vector<string> glyphs(230, end);
  glyphs[34] = number(0) + number(600) + number(101) + number(194) + end;
  glyphs[70] = number(-107) + call + end;
  glyphs[125] = square(0) + end;
  std::vector<string> subroutines = {number(-106) + call + back, number(-105) + call + back,
                                     square(0) + back};
  string start = string("\x01\x00\x04\x02", 4) + index({"Test"});
  string rest = index({}) + index(subroutines);
  const size_t top = 2 + 1 + 4 + 4;  // INDEX with one entry of 4 bytes
  return start + index({number(start.size() + top + rest.size()) + "\x11"}) + rest +
         index(glyphs);
}

// ---- tests

static void testFunctionInputs() {
  // functions with more inputs than there are values
  const string function = stream(
      "/FunctionType 0/Domain[0 1 0 1 0 1]/Range[0 1 0 1 0 1]/Size[2 2 2]/BitsPerSample 8",
      string(24, '\x40'));
  Page gradient("/G sh", "/Shading<</G<</ShadingType 2/ColorSpace/DeviceRGB/Coords[0 0 100 0]"
                         "/Function 5 0 R>>>>", "", {function});
  CHECK(gradient.warnings == PDFWarningPattern);
  Page image("q 100 0 0 100 0 0 cm /I Do Q", "/XObject<</I 6 0 R>>", "",
             {function, stream("/Subtype/Image/Width 1/Height 1/BitsPerComponent 8/ColorSpace"
                               "[/Separation/X/DeviceRGB 5 0 R]", "x")});
  CHECK(image.warnings == PDFWarningColor);
  Page parts("/G sh", "/Shading<</G<</ShadingType 2/ColorSpace/DeviceRGB/Coords[0 0 100 0]"
                      "/Function<</FunctionType 3/Domain[0 1]/Bounds[]/Encode[0 1]/Functions"
                      "[5 0 R]>>>>>>", "", {function});
  CHECK(parts.warnings == PDFWarningPattern);
}

static void testRecursion() {
  const uint32_t start = millis();
  // a form which uses itself several times
  string calls;
  for (int j = 0; j < 8; ++j) calls += "/F Do ";
  Page self("/F Do 1 0 0 rg 0 0 100 100 re f", "/XObject<</F 5 0 R>>", "",
            {stream("/Subtype/Form/BBox[0 0 100 100]", calls)});
  CHECK(self.warnings == PDFWarningContent);
  CHECK(self.is(50, 50, 255, 0, 0));
  // each form uses the next one several times
  std::vector<string> forms;
  for (int j = 5; j < 15; ++j) {
    string next = to_string(j == 14 ? 14 : j + 1);
    forms.push_back(stream("/Subtype/Form/BBox[0 0 100 100]/Resources<</XObject<</F " + next +
                               " 0 R>>>>", j == 14 ? "" : calls));
  }
  Page chain("/F Do", "/XObject<</F 5 0 R>>", "", forms);
  CHECK(chain.warnings == PDFWarningContent);
  // the same with the glyphs of a font
  Page glyphs("BT /T 10 Tf 10 10 Td (aaaa) Tj ET", "/Font<</T 5 0 R>>", "",
              {"<</Type/Font/Subtype/Type3/FontMatrix[.1 0 0 .1 0 0]/FontBBox[0 0 10 10]"
               "/FirstChar 97/LastChar 97/Widths[1]/Encoding<</Differences[97/a]>>/CharProcs"
               "<</a 6 0 R>>/Resources<</Font<</T 5 0 R>>>>>>",
               stream("", "BT /T 10 Tf (aaaaaaaa) Tj ET")});
  CHECK(glyphs.warnings == PDFWarningContent);
  CHECK(millis() - start < 30000);
  // many uses of the same form are fine
  string many;
  for (int j = 0; j < 3000; ++j) many += "/F Do ";
  Page normal(many, "/XObject<</F 5 0 R>>", "",
              {stream("/Subtype/Form/BBox[0 0 100 100]", "0 0 5 5 re f")});
  CHECK(normal.warnings == 0);
}

static void testGlyphMap() {
  // the map has the max size: CID 5 is glyph 2
  string map(131072, '\0');
  map[11] = 2;
  Page page("BT /T 100 Tf 0 0 Td <0005> Tj ET", "/Font<</T 5 0 R>>", "",
            {"<</Type/Font/Subtype/Type0/BaseFont/X/Encoding/Identity-H/DescendantFonts[6 0 R]>>",
             "<</Type/Font/Subtype/CIDFontType2/BaseFont/X/CIDToGIDMap 7 0 R/FontDescriptor"
             "<</Flags 4/FontFile2 8 0 R>>>>",
             stream("", map), stream("", trueTypeFont())});
  CHECK(page.is(25, 50, 255, 255, 255));
  CHECK(page.is(75, 50, 0, 0, 0));
  CHECK(page.warnings == 0);
}

static void testMacTable() {
  Page page("BT /T 100 Tf 0 0 Td <E9> Tj ET", "/Font<</T 5 0 R>>", "",
            {"<</Type/Font/Subtype/TrueType/BaseFont/X/Encoding/WinAnsiEncoding/FontDescriptor"
             "<</Flags 32/FontFile2 6 0 R>>>>",
             stream("", trueTypeFont())});
  CHECK(page.is(25, 50, 0, 0, 0));
  CHECK(page.is(75, 50, 255, 255, 255));
}

static void testAccent() {
  Page page("BT /T 100 Tf 0 0 Td (A) Tj ET", "/Font<</T 5 0 R>>", "",
            {"<</Type/Font/Subtype/Type1/BaseFont/X/FontDescriptor<</Flags 32/FontFile3 6 0 R>>>>",
             stream("/Subtype/Type1C", cffFont())});
  CHECK(page.is(50, 85, 0, 0, 0));        // e
  CHECK(page.is(50, 25, 0, 0, 0));        // acute
  CHECK(page.is(50, 55, 255, 255, 255));  // between
  CHECK(page.warnings == 0);
}

static void testGradientInForm() {
  const string resources =
      "/Resources<</Pattern<</P<</PatternType 2/Shading<</ShadingType 2/ColorSpace/DeviceRGB"
      "/Coords[0 0 100 0]/Extend[true true]/Function<</FunctionType 2/Domain[0 1]/C0[1 0 0]"
      "/C1[0 0 1]/N 1>>>>>>>>>>";
  Page page("q 0.5 0 0 0.5 50 0 cm /F Do Q /Pattern cs /P scn 0 60 100 40 re f",
            "/XObject<</F 5 0 R>>" + resources.substr(12, resources.size() - 14), "",
            {stream("/Subtype/Form/BBox[0 0 100 100]" + resources,
                    "/Pattern cs /P scn 0 0 100 100 re f")});
  CHECK(page.is(51, 75, 250, 0, 5, 6));
  CHECK(page.is(75, 75, 127, 0, 127, 6));
  CHECK(page.is(98, 75, 5, 0, 250, 6));
  CHECK(page.is(50, 10, 127, 0, 127, 6));  // the page is not affected
}

/**
 * @brief Provides a gray image: rounds down like TinyJPEG
 */
class TestDecoder : public PDFJpegDecoder {
 public:
  int width = 0;
  bool decode(PDFByteSource&, uint8_t shift, PDFJpegOutput& out) override {
    const int size = width >> shift;
    std::vector<PDFColor> row(size, PDFColor(100));
    for (int y = 0; y < size; ++y) out.block(0, y, size, 1, row.data());
    return true;
  }
};

static void testReducedJpeg() {
  TestDecoder decoder;
  for (int size : {100, 807, 401, 333}) {
    decoder.width = size;
    Page page("q 100 0 0 100 0 0 cm /I Do Q", "/XObject<</I 5 0 R>>", "",
              {stream("/Subtype/Image/BitsPerComponent 8/ColorSpace/DeviceRGB/Filter/DCTDecode"
                      "/Width " + to_string(size) + "/Height " + to_string(size), "x")},
              &decoder);
    CHECK(page.is(0, 0, 100, 100, 100));
    CHECK(page.is(99, 50, 100, 100, 100));
    CHECK(page.is(50, 99, 100, 100, 100));
  }
}

static void testLab() {
  const string space = "[/Lab<</WhitePoint[0.95 1 1.09]/Range[-128 127 -128 127]>>]";
  Page page("q 50 0 0 100 0 0 cm /I Do Q /L cs 50.2 80 0 sc 50 0 50 100 re f",
            "/ColorSpace<</L " + space + ">>/XObject<</I 5 0 R>>", "",
            {stream("/Subtype/Image/Width 1/Height 1/BitsPerComponent 8/ColorSpace" + space,
                    "\x80\xD0\x80")});
  PDFColor fill = page.target.at(75, 50);
  CHECK(page.is(25, 50, fill.r, fill.g, fill.b, 3));
}

static void testThinAnnotation() {
  Page page("", "", "/Annots[<</Subtype/Underline/Rect[10 50 90 50.6]/AP<</N 5 0 R>>>>]",
            {stream("/Subtype/Form/BBox[0 0 80 0.6]", "1 0 0 rg 0 0 80 0.6 re f")});
  CHECK(page.is(50, 49, 255, 0, 0));
  CHECK(page.is(50, 45, 255, 255, 255));
}

static void testDamagedUpdate() {
  // object 5 has been replaced, but the table is damaged. The stream with the new
  // version has the lower id
  auto objects = [](const string& color) {
    return stream("/Type/ObjStm/N 1/First 4", "5 0 " + color);
  };
  auto render = [](string pdf) {
    pdf.replace(pdf.find("startxref\n") + 10, 1, "x");
    PDFMemoryInput input(pdf.data(), pdf.size());
    PDFRenderer renderer;
    MemoryTarget target(10, 10);
    CHECK(renderer.begin(input));
    CHECK(renderer.renderPage(1, target));
    return target.at(5, 5);
  };
  const string start =
      "%PDF-1.5\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj 2 0 obj<</Type/Pages/Kids[3 0 R]"
      "/Count 1/MediaBox[0 0 100 100]>>endobj 3 0 obj<</Type/Page/Parent 2 0 R/Contents 4 0 R"
      "/Resources<</ColorSpace<</C 5 0 R>>>>>>endobj 4 0 obj" +
      stream("", "/C cs 0 sc 0 0 100 100 re f") + "endobj ";
  const string red = "[/Indexed/DeviceRGB 0<FF0000>]", blue = "[/Indexed/DeviceRGB 0<0000FF>]";
  const string end = "startxref\n0\n%%EOF";
  for (const char* ids : {"67", "76"}) {
    string pdf = start + ids[0] + " 0 obj" + objects(red) + "endobj " + ids[1] + " 0 obj" +
                 objects(blue) + "endobj " + end;
    CHECK(render(pdf) == PDFColor(0, 0, 255));
  }
  // a normal object at the end replaces a compressed one, and the other way round
  CHECK(render(start + "6 0 obj" + objects(red) + "endobj 5 0 obj" + blue + "endobj " + end) ==
        PDFColor(0, 0, 255));
  CHECK(render(start + "5 0 obj" + red + "endobj 6 0 obj" + objects(blue) + "endobj " + end) ==
        PDFColor(0, 0, 255));
}

static void testRotatedText() {
  const string font = "/Font<</T<</Type/Font/Subtype/Type1/BaseFont/Helvetica>>>>";
  for (const char* matrix : {"1 0 0 1 20 50", "0 1 -1 0 50 20", "0 -1 1 0 50 80", "-1 0 0 -1 80 50",
                             "0.7 0.7 -0.7 0.7 20 20"}) {
    CHECK(textOf(makePDF(string("BT /T 10 Tf ") + matrix +
                             " Tm (Hello) Tj 28 0 Td (World) Tj 0 -14 Td (Next) Tj ET", font)) ==
          "Hello World\nNext\n");
  }
  // the direction changes: a label at the side and the characters of a curve
  CHECK(textOf(makePDF("BT /T 10 Tf 20 50 Td (A) Tj 0 1 -1 0 26 80 Tm (B) Tj ET", font)) ==
        "A\nB\n");
  CHECK(textOf(makePDF("BT /T 10 Tf 20 50 Td (A) Tj 0.9 0.4 -0.4 0.9 26.7 50 Tm (B) Tj ET",
                       font)) == "AB\n");
}

static void testSurrogates() {
  const string map = "2 beginbfchar <41><D835DC65> <42><D800> endbfchar "
                     "1 beginbfrange <43><44><D83DDE00> endbfrange";
  CHECK(textOf(makePDF("BT /T 10 Tf 10 10 Td (ACD) Tj ET", "/Font<</T 5 0 R>>", "",
                       {"<</Type/Font/Subtype/Type1/BaseFont/Helvetica/ToUnicode 6 0 R>>",
                        stream("", map)})) == "\xF0\x9D\x91\xA5\xF0\x9F\x98\x80\xF0\x9F\x98\x81\n");
}

static string bitmapFont(const string& box) {
  return "<</Type/Font/Subtype/Type3/FontMatrix[1 0 0 1 0 0]/FontBBox" + box +
         "/FirstChar 97/LastChar 97/Widths[10]/Encoding<</Differences[97/a]>>/CharProcs"
         "<</a 6 0 R>>/ToUnicode 7 0 R>>";
}

static void testBitmapFont() {
  for (const char* box : {"[0 0 10 40]", "[0 0 0 0]"}) {
    const std::vector<string> objects = {bitmapFont(box), stream("", "10 0 d0 0 0 10 40 re f"),
                                         stream("", "1 beginbfchar <61><0061> endbfchar")};
    // small distances are not spaces
    string data = makePDF("BT /T 1 Tf 10 10 Td [(a)-1(a)] TJ ET", "/Font<</T 5 0 R>>", "", objects);
    CHECK(textOf(data) == "aa\n");
  }
  // the character starts below the strip
  string data = makePDF("BT /T 1 Tf 10 10 Td (a) Tj ET", "/Font<</T 5 0 R>>", "",
                        {bitmapFont("[0 0 10 40]"), stream("", "10 0 d0 0 0 10 40 re f"),
                         stream("", "")});
  PDFMemoryInput input(data.data(), data.size());
  PDFRenderer pdf;
  CHECK(pdf.begin(input));
  MemoryTarget strip(100, 60);
  pdf.setScale(1);
  CHECK(pdf.renderPage(1, strip));
  CHECK(strip.is(15, 55, 0, 0, 0));
}

static void testFontWarnings() {
  string data = makePDF("BT /T 10 Tf 10 10 Td (a) Tj ET", "/Font<</T 5 0 R>>", "",
                        {"<</Type/Font/Subtype/Type1/BaseFont/X/FontDescriptor<</Flags 32/FontFile"
                         " 6 0 R>>>>", stream("", "%!")});
  PDFMemoryInput input(data.data(), data.size());
  PDFRenderer pdf;
  StringPrint log;
  PDFLogger.begin(log);
  CHECK(pdf.begin(input));
  for (int j = 0; j < 3; ++j) {
    MemoryTarget target(100, 100);
    log.text.clear();
    CHECK(pdf.renderPage(1, target));
    CHECK(pdf.warnings() == PDFWarningFont);
    CHECK(log.text == "PDF W: embedded font not supported: replaced\r\n");
  }
  PDFLogger.end();
}

int main() {
  // TEST selects a single test
  struct {
    const char* name;
    void (*test)();
  } tests[] = {{"function-inputs", testFunctionInputs}, {"recursion", testRecursion},
               {"glyph-map", testGlyphMap},             {"mac-table", testMacTable},
               {"accent", testAccent},                  {"gradient-in-form", testGradientInForm},
               {"reduced-jpeg", testReducedJpeg},       {"lab", testLab},
               {"thin-annotation", testThinAnnotation}, {"damaged-update", testDamagedUpdate},
               {"rotated-text", testRotatedText},       {"surrogates", testSurrogates},
               {"bitmap-font", testBitmapFont},         {"font-warnings", testFontWarnings}};
  const char* selected = getenv("TEST");
  for (auto& test : tests) {
    if (selected == nullptr || strcmp(selected, test.name) == 0) test.test();
  }
  return testResult();
}
