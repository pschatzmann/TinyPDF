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

static void testFunctionSize() {
  // the number of samples does not fit into 32 bits: 2 * 32769 * 65535
  Page page("/G sh /C cs 1 1 sc 0 0 50 50 re f",
            "/ColorSpace<</C[/DeviceN[/X/Y]/DeviceGray 5 0 R]>>", "",
            {stream("/FunctionType 0/Domain[0 1 0 1]/Range[0 1 0 1]/Size[32769 65535]"
                    "/BitsPerSample 8", "xx")});
  CHECK(page.warnings & PDFWarningColor);
  // a function which contains itself several times
  const string part = "/Domain[0 1]/Bounds[.1 .2 .3 .4 .5 .6 .7]/Encode[0 1 0 1 0 1 0 1 0 1 0 1 "
                      "0 1 0 1]/Functions[5 0 R 5 0 R 5 0 R 5 0 R 5 0 R 5 0 R 5 0 R 5 0 R]";
  Page nested("/G sh", "/Shading<</G<</ShadingType 2/ColorSpace/DeviceGray/Coords[0 0 100 0]"
                       "/Function 5 0 R>>>>", "", {"<</FunctionType 3" + part + ">>"});
  CHECK(nested.warnings == PDFWarningPattern);
}

/// Composite glyph with 64 parts which are the glyph itself
static string recursiveFont() {
  string glyph = u16(-1) + u16(0) + u16(0) + u16(1000) + u16(1000);
  for (int j = 0; j < 64; ++j) glyph += u16(j < 63 ? 0x20 : 0) + u16(1) + u16(0);
  string font = trueTypeFont();
  while (font.size() % 4 != 0) font += '\0';
  const size_t pos = font.size();
  font += glyph;
  for (int j = 0; j < 7; ++j) {
    const size_t entry = 12 + 16 * j;
    const string name = font.substr(entry, 4);
    if (name == "glyf") font.replace(entry + 8, 8, u32(pos) + u32(glyph.size()));
    if (name == "loca") {
      const size_t loca = static_cast<uint8_t>(font[entry + 10]) * 256 +
                          static_cast<uint8_t>(font[entry + 11]);
      font.replace(loca, 8, u16(0) + u16(0) + u16(glyph.size() / 2) + u16(glyph.size() / 2));
    }
  }
  return font;
}

static void testNestedGlyphs() {
  Page page("BT /T 100 Tf 0 0 Td <8E> Tj ET 1 0 0 rg 0 0 100 100 re f", "/Font<</T 5 0 R>>", "",
            {"<</Type/Font/Subtype/TrueType/BaseFont/X/Encoding/MacRomanEncoding/FontDescriptor"
             "<</Flags 32/FontFile2 6 0 R>>>>",
             stream("", recursiveFont())});
  CHECK(page.warnings == PDFWarningFont);
  CHECK(page.is(50, 50, 255, 0, 0));
}

static void testNestedPages() {
  const string catalog = "%PDF-1.4\n1 0 obj<</Type/Catalog/Pages 2 0 R>>endobj ";
  const string end = " trailer<</Root 1 0 R>>";
  auto open = [](const string& data, uint32_t page) {
    PDFMemoryInput input(data.data(), data.size());
    PDFRenderer pdf;
    MemoryTarget target(10, 10);
    CHECK(pdf.begin(input));
    pdf.pageCount();
    return pdf.renderPage(page, target);
  };
  // the node contains itself
  CHECK(!open(catalog + "2 0 obj<</Type/Pages/Kids[2 0 R 2 0 R]>>endobj" + end, 1));
  // each node contains the next one several times
  string levels = catalog;
  for (int j = 2; j < 28; ++j) {
    const string next = to_string(j + 1) + " 0 R ";
    levels += to_string(j) + " 0 obj<</Type/Pages/Kids[" + next + next + next + "]>>endobj ";
  }
  CHECK(!open(levels + "28 0 obj<</Type/Pages/Kids[]>>endobj" + end, 1));
  // many pages in a single node without /Count
  string many = catalog + "2 0 obj<</Type/Pages/Kids[", pages;
  for (int j = 3; j < 503; ++j) {
    many += to_string(j) + " 0 R ";
    pages += to_string(j) + " 0 obj<</Type/Page/MediaBox[0 0 10 10]>>endobj ";
  }
  many += "]>>endobj " + pages + end;
  CHECK(open(many, 500));
  CHECK(!open(many, 501));
}

static void testGlyphNames() {
  CHECK(pdfNameToUnicode("uni0041") == 0x41);
  CHECK(pdfNameToUnicode("uni00410042") == 0x41);
  CHECK(pdfNameToUnicode("u0416") == 0x416);
  CHECK(pdfNameToUnicode("u1F600") == 0);  // more than 16 bits
  CHECK(pdfNameToUnicode("uniXYZ1") == 0);
  CHECK(pdfNameToUnicode("eacute") == 0xE9);
  CHECK(textOf(makePDF("BT /T 10 Tf 10 10 Td (AB) Tj ET",
                       "/Font<</T<</Type/Font/Subtype/Type1/BaseFont/Helvetica/Encoding"
                       "<</Differences[65/uni0058/u0059]>>>>>>")) == "XY\n");
}

/**
 * @brief Image with 2 x 2 pixels (red and blue, green and black) and a mask
 */
struct MaskedImage : public Page {
  MaskedImage(const string& entry, const string& mask, const string& matrix)
      : Page("q " + matrix + " cm /I Do Q", "/XObject<</I 5 0 R>>", "",
             {stream("/Subtype/Image/Width 2/Height 2/BitsPerComponent 8/ColorSpace/DeviceRGB/" +
                         entry + " 6 0 R",
                     string("\xFF\0\0\0\0\xFF\0\xFF\0\0\0\0", 12)),
              mask}) {}
};

static void testBigMask() {
  const string gray = "/Subtype/Image/BitsPerComponent 8/ColorSpace/DeviceGray";
  const string row1("\0\xFF\xFF\0", 4), row2("\xFF\0\0\xFF", 4);
  {
    MaskedImage page("SMask", stream(gray + "/Width 4/Height 4", row1 + row2 + row1 + row2),
                            "100 0 0 100 0 0");
    CHECK(page.is(10, 10, 255, 255, 255) && page.is(35, 10, 255, 0, 0));
    CHECK(page.is(60, 10, 0, 0, 255) && page.is(90, 10, 255, 255, 255));
    CHECK(page.is(10, 35, 255, 0, 0) && page.is(35, 35, 255, 255, 255));
    CHECK(page.is(35, 60, 0, 255, 0) && page.is(60, 60, 0, 0, 0));
    CHECK(page.is(10, 90, 0, 255, 0) && page.is(90, 90, 0, 0, 0));
  }
  {  // 1 bit: 0 is painted
    MaskedImage page("Mask", stream("/Subtype/Image/ImageMask true/Width 4/Height 1", "\x90"),
                            "100 0 0 100 0 0");
    CHECK(page.is(10, 10, 255, 255, 255) && page.is(35, 10, 255, 0, 0));
    CHECK(page.is(60, 10, 0, 0, 255) && page.is(90, 90, 255, 255, 255));
    CHECK(page.is(35, 90, 0, 255, 0) && page.is(60, 90, 0, 0, 0));
  }
  {  // smaller than the image
    MaskedImage page("SMask", stream(gray + "/Width 1/Height 2", string("\xFF\0", 2)),
                            "100 0 0 100 0 0");
    CHECK(page.is(25, 25, 255, 0, 0) && page.is(75, 25, 0, 0, 255));
    CHECK(page.is(25, 75, 255, 255, 255) && page.is(75, 75, 255, 255, 255));
  }
  {  // wider, but not as high
    MaskedImage page("SMask", stream(gray + "/Width 4/Height 1", row1), "100 0 0 100 0 0");
    CHECK(page.is(10, 90, 255, 255, 255) && page.is(35, 90, 0, 255, 0));
    CHECK(page.is(35, 10, 255, 0, 0));
  }
  {  // rotated by 90 degrees: the left side is at the bottom
    MaskedImage page("SMask", stream(gray + "/Width 4/Height 1", row1), "0 100 -100 0 100 0");
    CHECK(page.is(25, 90, 255, 255, 255) && page.is(25, 60, 255, 0, 0));
    CHECK(page.is(75, 60, 0, 255, 0) && page.is(25, 35, 0, 0, 255));
  }
}

static void testInlineImages() {
  const string after = " Q 1 0 0 rg 70 70 20 20 re f";
  auto render = [&](const string& dict, const string& data, bool isComplete = true) {
    Page page("q 50 0 0 50 0 0 cm BI /W 2 /H 2 /BPC 8 /CS /G " + dict + " ID " + data + after);
    CHECK(page.is(12, 62, 0, 0, 0));
    CHECK(page.is(37, 62, 255, 255, 255));
    CHECK(page.is(12, 87, 128, 128, 128));
    if (isComplete) CHECK(page.is(37, 87, 64, 64, 64));
    CHECK(page.is(80, 20, 255, 0, 0));
  };
  const string raw("\0\xFF\x80\x40", 4);
  render("", raw + " EI");
  render("", raw + "\nEI");
  render("", raw + "EI");
  render("/F /AHx", "00FF8040>EI");
  render("/F [/AHx]", "00 FF 80 40 > EI");
  render("/F /AHx", "00FF8040 EI");  // the marker is missing
  render("/F /A85", "!<7R7~>EI");
  render("/F /A85", "!<7R7~>\nEI");
  render("/F /A85 /L 7", "!<7R7~>\nEI");
  // EI is part of the data
  Page data("q 60 0 0 10 0 0 cm BI /W 6 /H 1 /BPC 8 /CS /G ID \xFF EI \x80\nEI" + after);
  CHECK(data.is(5, 95, 255, 255, 255));
  CHECK(data.is(55, 95, 128, 128, 128));
  CHECK(data.is(80, 20, 255, 0, 0));
  // not visible: the data must be ignored as well
  Page hidden("q 50 0 0 50 500 0 cm BI /W 2 /H 2 /BPC 8 /CS /G /F /AHx ID 00FF8040>EI" + after);
  CHECK(hidden.is(80, 20, 255, 0, 0));
}

static void testGradientBox() {
  const string shading = "<</ShadingType 2/ColorSpace/DeviceRGB/BBox[60 60 20 20]/Coords"
                         "[0 0 100 0]/Extend[true true]/Function<</FunctionType 2/Domain[0 1]"
                         "/C0[1 0 0]/C1[0 0 1]/N 1>>>>";
  Page page("/G sh", "/Shading<</G " + shading + ">>");
  Page pattern("/Pattern cs /P scn 0 0 100 100 re f",
               "/Pattern<</P<</PatternType 2/Shading" + shading + ">>>>");
  for (const Page* p : {&page, &pattern}) {
    CHECK(p->warnings == 0);
    CHECK(p->is(21, 78, 200, 0, 55, 6) && p->is(58, 41, 106, 0, 149, 6));
    CHECK(p->is(18, 60, 255, 255, 255) && p->is(62, 60, 255, 255, 255));
    CHECK(p->is(40, 38, 255, 255, 255) && p->is(40, 82, 255, 255, 255));
  }
}

static void testShortGlyphMap() {
  // 700 entries: the others are glyph 0
  string data = makePDF("", "", "", {stream("", string(1400, '\x01'))});
  PDFMemoryInput input(data.data(), data.size());
  PDFObjectReader objects;
  CHECK(objects.open(input));
  PDFValue reference(PDFValue::Type::Ref);
  reference.integer = 5;
  for (size_t limit : {1400, 5000}) {
    PDFBuffer buffer;
    CHECK(objects.loadStream(objects.resolve(reference), buffer, limit));
    CHECK(buffer.size() == 1400);
    CHECK(buffer[1399] == 1);
  }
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
               {"bitmap-font", testBitmapFont},         {"font-warnings", testFontWarnings},
               {"function-size", testFunctionSize},     {"nested-glyphs", testNestedGlyphs},
               {"nested-pages", testNestedPages},       {"glyph-names", testGlyphNames},
               {"big-mask", testBigMask},               {"inline-images", testInlineImages},
               {"gradient-box", testGradientBox},       {"short-glyph-map", testShortGlyphMap}};
  const char* selected = getenv("TEST");
  for (auto& test : tests) {
    if (selected == nullptr || strcmp(selected, test.name) == 0) test.test();
  }
  return testResult();
}
