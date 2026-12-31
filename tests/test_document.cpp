#include "TestUtils.h"

static bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

static void testEmpty() {
  StringPrint out;
  PDFCreator pdf(out);
  CHECK(!pdf.end());  // not started
  CHECK(pdf.begin());
  CHECK(pdf.end());
  CHECK(!pdf.end());
  CHECK(pdf.size() == out.text.size());
  PDFReader reader(out.text);
  CHECK(contains(reader.objects[2], "/Count 1"));
  StringPrint log;
  PDFLogger.begin(log);
  PDFCreator undefined;
  CHECK(!undefined.begin());
  CHECK(log.text == "PDF E: no output defined\r\n");

  // an error of the output is logged once
  log.text.clear();
  StringPrint full;
  full.capacity = 200;
  pdf.setOutput(full);
  pdf.begin();
  for (int j = 0; j < 100; ++j) pdf.println("Hello");
  CHECK(!pdf.end());
  CHECK(log.text == "PDF E: the output did not accept the data\r\n");
  PDFLogger.end();
}

static void testPages() {
  StringPrint out;
  PDFCreator pdf(out);
  // more pages than the initial table; the object is used multiple times
  for (int loop = 0; loop < 2; ++loop) {
    out.text.clear();
    pdf.begin(PDFPageSize::letter().landscape());
    for (int j = 0; j < 500; ++j) {
      pdf.addPage();
      pdf.drawText(10, 20, String("Page ") + String(j));
    }
    CHECK(pdf.pageNumber() == 500);
    CHECK(pdf.end());
    PDFReader reader(out.text);
    CHECK(contains(reader.objects[2], "/Count 500/"));
    CHECK(count(out.text, "/Type/Page/") == 500);
    CHECK(count(out.text, "MediaBox[0 0 792 612 ]") == 500);
    CHECK(contains(reader.content(), "(Page 499)Tj"));
  }
}

static void testNumbers() {
  struct {
    float value;
    const char* text;
  } tests[] = {{0, "0 "},        {1, "1 "},           {-1.5, "-1.5 "},
               {0.05, "0.05 "},  {-0.0001, "0 "},     {0.9996, "1 "},
               {123.456, "123.456 "}, {10.007, "10.007 "}, {NAN, "0 "},
               {INFINITY, "1000000 "}, {-1e20, "-1000000 "}};
  for (auto& test : tests) {
    StringPrint out;
    PDFWriter writer;
    writer.begin(out);
    writer.number(test.value);
    writer.flushBuffer();
    CHECK(out.text == test.text);
  }
}

static void testText() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.setTitle("Tést €😀");
  pdf.begin();
  pdf.setFont(PDFFont::Helvetica, 10);
  CHECK(fabs(pdf.textWidth("Hello") - 22.78) < 0.001);
  CHECK(fabs(pdf.textWidth("i\nHello\nx") - 22.78) < 0.001);
  CHECK(fabs(pdf.textWidth(F("€")) - 5.56) < 0.001);
  pdf.drawText(100, 41.89, "a(b)\\ é€日\xff");
  pdf.drawText(100, 100, F("Hello"), PDFAlign::Right);
  pdf.drawText(100, 100, "Hello\nx", PDFAlign::Center);
  pdf.drawText(1, 1, static_cast<const char*>(nullptr));
  pdf.setFont(PDFFont::CourierBold, 10);
  CHECK(fabs(pdf.textWidth("abc") - 18) < 0.001);
  pdf.drawText(0, 0, "x");
  CHECK(pdf.end());
  PDFReader reader(out.text);
  std::string content = reader.content();
  CHECK(contains(content, "BT 100 800 Td(a\\(b\\)\\\\ \\351\\200?\?)Tj ET"));
  CHECK(contains(content, "BT 77.22 741.89 Td(Hello)Tj"));
  CHECK(contains(content, "BT 88.61 741.89 Td(Hello)Tj"));
  CHECK(contains(content, "BT 97.5 729.89 Td(x)Tj"));
  // only the used fonts
  CHECK(count(out.text, "/Type/Font") == 2);
  CHECK(contains(out.text, "/BaseFont/Courier-Bold/"));
  CHECK(contains(out.text, "/Title<FEFF005400E900730074002020ACD83DDE00>"));
}

static void testPrint() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.begin(PDFPageSize(200, 200));
  pdf.setMargins(20, 20, 20, 20);
  pdf.setFont(PDFFont::Courier, 10);  // 6 points: 26 characters per line
  CHECK(fabs(pdf.cursorY() - 30) < 0.001);
  // split over several calls
  pdf.print("The quick brown fox jumps ov");
  pdf.print("er the lazy dog ");
  pdf.println(42);
  pdf.println("12345678901234567890123456789012345678");
  pdf.print("A");
  CHECK(fabs(pdf.cursorX() - 26) < 0.001);
  pdf.setTextColor(PDFColor(255, 0, 0));  // same line
  pdf.println("B");
  CHECK(fabs(pdf.cursorX() - 20) < 0.001);
  CHECK(pdf.pageNumber() == 1);
  for (int j = 0; j < 8; ++j) pdf.println("line");
  CHECK(pdf.pageNumber() == 1);  // the last baseline is 174: 180 is the limit
  pdf.println("next");
  CHECK(pdf.pageNumber() == 2);
  pdf.setCursor(20, 195);  // in the margin: no page break
  pdf.print("footer");
  pdf.end();
  std::string content = PDFReader(out.text).content();
#if TINYPDF_LINE_BUFFER >= 32  // otherwise the lines are written in parts
  CHECK(contains(content, "BT 20 170 Td(The quick brown fox jumps )Tj"));
  CHECK(contains(content, "BT 20 158 Td(over the lazy dog 42)Tj"));
  CHECK(contains(content, "BT 20 146 Td(12345678901234567890123456)Tj"));
  CHECK(contains(content, "BT 20 134 Td(789012345678)Tj"));
#endif
  CHECK(contains(content, "BT 20 122 Td(A)Tj"));
  CHECK(contains(content, "1 0 0 rg\nBT 26 122 Td(B)Tj"));
  CHECK(contains(content, "BT 20 170 Td(next)Tj"));
  CHECK(contains(content, "BT 20 5 Td(footer)Tj"));
  CHECK(count(out.text, "/Type/Page/") == 2);
}

/// A text from a stream gives the same result as print()
static void testPrintStream() {
  std::string text;
  for (int j = 0; j < 500; ++j) {
    text += "Line " + std::to_string(j) + " with some \xC3\xA4\xE2\x82\xAC text";
    text += j % 3 == 0 ? "\r\n" : " ";
  }
  StringPrint expected, out;
  PDFCreator pdf(expected);
  pdf.begin();
  pdf.print(text.c_str());
  CHECK(pdf.end());
  CHECK(count(expected.text, "/Type/Page/") > 1);
  pdf.setOutput(out);
  StringStream in(text + "xx");
  CHECK(pdf.printStream(in) == 0);  // not started
  pdf.begin();
  CHECK(pdf.printStream(in, text.size()) == text.size());
  CHECK(pdf.end());
  CHECK(out.text == expected.text);
  CHECK(in.available() == 2);
}

/// No text is lost, for any width and font size
static void testWrapping() {
  srand(1);
  for (int loop = 0; loop < 300; ++loop) {
    StringPrint out;
    PDFCreator pdf(out);
    pdf.begin(PDFPageSize(80 + rand() % 900, 300));
    pdf.setFont(static_cast<PDFFont>(rand() % 12), 1 + rand() % 30);
    std::string text;
    for (int j = 0; j < 1000; ++j) {
      text += rand() % 7 == 0 ? ' ' : static_cast<char>('a' + rand() % 26);
    }
    pdf.print(text.c_str());
    CHECK(pdf.end());
    std::string content = PDFReader(out.text).content(), result;
    size_t p = 0;
    while ((p = content.find("Td(", p)) != std::string::npos) {
      size_t end = content.find(")Tj", p);
      std::string line = content.substr(p + 3, end - p - 3);
      size_t start = content.rfind("BT ", p);
      size_t len = line.find_last_not_of(' ');
      line.resize(len == std::string::npos ? 0 : len + 1);
      CHECK(line.size() <= 1 || atof(content.c_str() + start + 3) +
                                        pdf.textWidth(line.c_str()) <=
                                    pdf.pageWidth() - 36 + 0.02);
      result += content.substr(p + 3, end - p - 3);
      p = end;
    }
    CHECK(result == text);
  }
}

static void testGraphics() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.begin(PDFPageSize(100, 100));
  pdf.lineTo(1, 1);  // no path: ignored
  pdf.stroke();
  pdf.drawRect(10, 20, 30, 40);
  pdf.setFillColor(PDFColor(255, 0, 51));
  pdf.fillRect(0, 0, 10, 10);
  pdf.setStrokeColor(PDFColor(51));
  pdf.setLineWidth(2.5);
  pdf.drawLine(0, 0, 100, 100);
  pdf.moveTo(1, 1);
  pdf.lineTo(2, 2);
  pdf.drawText(1, 1, "x");  // ends the open path
  pdf.addPage();
  pdf.fillCircle(50, 50, 10);  // the settings are repeated on the new page
  pdf.end();
  std::string content = PDFReader(out.text).content();
  CHECK(content.compare(0, 18, "10 40 30 40 re\nS\n1") == 0);
  CHECK(contains(content, "1 0 0.2 rg\n0 90 10 10 re\nf\n"));
  CHECK(contains(content, "0.2 G\n2.5 w\n0 100 m\n100 0 l\nS\n"));
  CHECK(contains(content, "2 98 l\nn\n"));
  CHECK(contains(content, "ET\n1 0 0.2 rg\n0.2 G\n2.5 w\n60 50 m\n"));
}

static void testOutput() {
  // The result does not depend on the size of the writes
  std::string expected;
  for (size_t maxWrite : {SIZE_MAX, size_t(1), size_t(7)}) {
    StringPrint out;
    out.maxWrite = maxWrite;
    PDFCreator pdf(out);
    pdf.begin();
    pdf.println("Hello");
    CHECK(pdf.end());
    if (expected.empty()) expected = out.text;
    CHECK(out.text == expected);
  }
  // Every possible size of a full disk is reported
  for (size_t capacity = 0; capacity < expected.size(); ++capacity) {
    StringPrint out;
    out.capacity = capacity;
    PDFCreator pdf(out);
    pdf.begin();
    pdf.println("Hello");
    CHECK(!pdf.end());
    CHECK(pdf.error() == PDFError::Output);
  }
}

static void testTooLarge() {
  StringPrint out;
  PDFCreator pdf(out);
  pdf.begin();
  for (int j = 0; j < 70000; ++j) pdf.addPage();
  CHECK(!pdf.end());
  CHECK(pdf.error() == PDFError::TooLarge);
  out.text.clear();
  CHECK(pdf.begin());  // can be used again
  CHECK(pdf.end());
  PDFReader reader(out.text);
}

/// Horizontal positions of the texts
static std::vector<float> textPositions(const std::string& pdf) {
  std::vector<float> result;
  for (size_t pos = 0; (pos = pdf.find(" Td", pos)) != std::string::npos; ++pos) {
    const size_t line = pdf.rfind('\n', pos) + 1;
    float x = -1, y;
    const std::string text = pdf.substr(line, pos - line);
    const size_t start = text.find_last_not_of("-.0123456789 ");
    sscanf(text.c_str() + (start == std::string::npos ? 0 : start + 1), "%f %f", &x, &y);
    result.push_back(x);
  }
  return result;
}

static void testMargins() {
  StringPrint out;
  PDFCreator pdf(out);
  CHECK(pdf.begin());
  pdf.println("a");
  pdf.setMargins(100, 36, 36, 36);  // used by the next line
  pdf.println("b");
  pdf.println("c");
  pdf.setMargins(50, 36, 36, 36);
  pdf.println("d");
  pdf.print("e");
  const float x = pdf.cursorX();
  pdf.setMargins(70, 36, 36, 36);  // not at the start of a line
  CHECK(pdf.cursorX() == x);
  pdf.println("f");
  pdf.println("g");
  pdf.setCursor(70, 300);  // the defined position is not changed
  pdf.setMargins(90, 36, 36, 36);
  pdf.println("h");
  CHECK(pdf.end());
  const std::vector<float> expected = {36, 100, 100, 50, 50, x, 70, 70};
  const std::vector<float> positions = textPositions(out.text);
  CHECK(positions.size() == expected.size());
  for (size_t j = 0; j < positions.size() && j < expected.size(); ++j) {
    CHECK(fabsf(positions[j] - expected[j]) < 0.01f);
  }
}

int main() {
  testEmpty();
  testPages();
  testNumbers();
  testText();
  testPrint();
  testPrintStream();
  testWrapping();
  testMargins();
  testGraphics();
  testOutput();
  testTooLarge();
  return testResult();
}
