/**
 * @file PDFCreator.h
 * @brief Generates a PDF document and streams it to an Arduino Print object
 */
#pragma once

#include <stdlib.h>

#include "PDFImageSource.h"
#include "../PDFLogger.h"
#include "../PDFText.h"
#include "../PDFTypes.h"
#include "PDFWriter.h"

/**
 * @brief PDF generator which streams the document to any Print: Serial, a file,
 * a network client etc. The output is written strictly sequentially.
 *
 * Neither the pages nor the images are kept in memory. We only need some small
 * buffers (see PDFConfig.h) and 4 bytes on the heap for each PDF object: that's
 * 12 bytes for a simple page and 20 bytes for a page with a new image.
 *
 * - All positions and sizes are in points (1/72 inch): use pdfMM() for
 *   millimeters. 0,0 is the top left corner and y grows downwards.
 * - The y position of a text is its baseline.
 * - All texts are UTF-8. The standard fonts support the characters of the
 *   Windows-1252 code page (Western Europe); others are replaced by '?'.
 *
 * The document is a Print itself: print() and println() write text at the
 * cursor, wrap the words at the right margin and add new pages.
 *
 * @code
 * PDFCreator pdf(Serial);
 * pdf.begin();
 * pdf.println("Hello World");
 * pdf.end();
 * @endcode
 */
class PDFCreator : public Print {
 public:
  /// Document without output: call begin(Print&)
  PDFCreator() = default;
  /// Document which is written to the indicated output
  explicit PDFCreator(Print& out) : _output(&out) {}
  /// Releases the object table
  ~PDFCreator() { free(_table); }

  /// A document can not be copied
  PDFCreator(const PDFCreator&) = delete;
  PDFCreator& operator=(const PDFCreator&) = delete;

  /// Defines the output: call it before begin()
  void setOutput(Print& out) { _output = &out; }

  /// Starts a new document. The same object can be used for many documents.
  bool begin(PDFPageSize size = PDFPageSize::a4()) {
    _isOpen = false;
    if (_output == nullptr) {
      PDFLogger.error(F("no output defined"));
      return false;
    }
    _out.begin(*_output);
    _objects = 0;
    _size = size;
    _pages = 0;
    _usedFonts = 0;
    _font = PDFFont::Helvetica;
    _fontSize = 12;
    _lineHeight = 0;
    _textColor = _strokeColor = _fillColor = PDFColor(0);
    _lineWidth = 1;
    _pageOpen = _contentOpen = _pathOpen = _imageOpen = false;
    _lineCount = 0;
    _lineUnits = 0;
    _utf8.reset();
    _palette = nullptr;
    _isOpen = true;
    _out.print(F("%PDF-1.5\n%"));
    for (uint8_t j = 0; j < 4; ++j) _out.write(static_cast<uint8_t>(0xE2 + j));
    _out.print('\n');
    // catalog, pages and resources: the last 2 are written at the end
    newObject(Other);
    _out.print(F("<</Type/Catalog/Pages 2 0 R>>\nendobj\n"));
    reserveObject();
    reserveObject();
    return isOk();
  }

  /// Completes the document. Returns false if there was any error. The output
  /// is not closed.
  bool end() {
    if (!_isOpen) return false;
    ensurePage();
    flushLine();
    closePage();
    writePages();
    writeResources();
    uint16_t info = writeInfo();
    writeTable(info);
    _out.flushBuffer();
    _isOpen = false;
    free(_table);
    _table = nullptr;
    _capacity = 0;
    return isOk();
  }

  /// true if there was no error so far
  bool isOk() const { return _out.error() == PDFError::None; }
  /// The first error which has occurred
  PDFError error() const { return _out.error(); }
  /// Size of the document so far in bytes
  uint32_t size() const { return _out.position(); }

  // ---- document information: the text must stay valid until end()

  /// Title in the document properties: call it before end()
  void setTitle(const char* title) { _title = title; }
  /// Author in the document properties: call it before end()
  void setAuthor(const char* author) { _author = author; }
  /// Subject in the document properties: call it before end()
  void setSubject(const char* subject) { _subject = subject; }

  // ---- pages

  /// Starts a new page. This is optional for the first page. The fonts and
  /// colors stay active.
  void addPage() { addPage(_size); }

  /// Starts a new page with a different size: valid for the next pages as well
  void addPage(PDFPageSize size) {
    if (!_isOpen) return;
    flushLine();
    newPage(size);
  }

  /// Number of the current page: starts with 1
  uint16_t pageNumber() const { return _pages; }
  /// Width of the current page in points
  float pageWidth() const { return _size.width; }
  /// Height of the current page in points
  float pageHeight() const { return _size.height; }

  /// Margins for print(). The default is 36 (= half an inch)
  void setMargins(float left, float top, float right, float bottom) {
    flushLine();
    // after println() the cursor is at the old margin
    const bool isLineStart = !_pageOpen || !_cursorSet || (_breakAllowed && _x == _left);
    _left = left;
    _top = top;
    _right = right;
    _bottom = bottom;
    if (isLineStart) _x = _left;
  }

  // ---- text

  /// Selects the font and its size in points
  void setFont(PDFFont font, float size) {
    flushLine();
    _font = font;
    _fontSize = size;
  }
  /// Changes only the size of the font
  void setFontSize(float size) { setFont(_font, size); }
  /// Color of the text
  void setTextColor(PDFColor color) {
    flushLine();
    _textColor = color;
  }
  /// Distance of the lines: 0 for the default, which is 1.2 * font size
  void setLineHeight(float height) {
    flushLine();
    _lineHeight = height;
  }
  /// Distance between two lines of text in points
  float lineHeight() const {
    return _lineHeight > 0 ? _lineHeight : _fontSize * 1.2f;
  }

  /// Width of the longest line of the text with the current font
  float textWidth(const char* text) const { return sourceWidth(text); }
  /// Width of the text in points
  float textWidth(const String& text) const { return textWidth(text.c_str()); }
  /// Width of a text in the flash memory in points
  float textWidth(const __FlashStringHelper* text) const {
    return sourceWidth(text);
  }

  /// Writes text at the indicated position. It can have multiple lines, but
  /// there is no automatic wrapping. The cursor of print() does not change.
  void drawText(float x, float y, const char* text,
                PDFAlign align = PDFAlign::Left) {
    drawSource(x, y, text, align);
  }
  /// Draws a String at the indicated position
  void drawText(float x, float y, const String& text,
                PDFAlign align = PDFAlign::Left) {
    drawText(x, y, text.c_str(), align);
  }
  /// Draws a text from the flash memory at the indicated position
  void drawText(float x, float y, const __FlashStringHelper* text,
                PDFAlign align = PDFAlign::Left) {
    drawSource(x, y, text, align);
  }

  /// Defines the position for print(): y is the baseline of the text
  void setCursor(float x, float y) {
    if (!_isOpen) return;
    ensurePage();
    flushLine();
    _x = x;
    _y = y;
    _cursorSet = true;
    _breakAllowed = false;
  }
  /// Horizontal position of the next printed character
  float cursorX() const { return _x + _lineUnits * _fontSize / 1000.0f; }
  /// Baseline of the current line
  float cursorY() const {
    return _pageOpen && _cursorSet ? _y : _top + _fontSize;
  }

  using Print::write;

  /// Print interface: writes UTF-8 text at the cursor. \\n starts a new line and
  /// \\f a new page.
  size_t write(uint8_t c) override {
    if (!_isOpen || !isOk()) return 0;
    int32_t unicode = _utf8.decode(c);
    if (unicode >= 0) flowUnicode(unicode);
    return 1;
  }

  /// Prints UTF-8 text at the cursor
  size_t write(const uint8_t* data, size_t len) override {
    for (size_t j = 0; j < len; ++j) {
      if (write(data[j]) == 0) return j;
    }
    return len;
  }

  /**
   * @brief Prints the text of a Stream at the cursor: e.g. a text file or the
   * reply of a web server. It is processed in small chunks, so it can have any
   * size. Provide the length if the stream does not end after the text; otherwise
   * we read until there is no more data (within the timeout of the stream).
   * @return number of processed bytes
   */
  uint32_t printStream(Stream& in, uint32_t len = 0xFFFFFFFF) {
    PDFStreamImageSource source(in, len);
    uint8_t chunk[TINYPDF_READ_BUFFER];
    uint32_t result = 0;
    size_t count;
    while (_isOpen && isOk() &&
           (count = source.read(chunk, sizeof(chunk))) > 0) {
      result += write(chunk, count);
    }
    return result;
  }

  // ---- graphics

  /// Color of the lines
  void setStrokeColor(PDFColor color) { _strokeColor = color; }
  /// Color of the filled shapes and of the image masks
  void setFillColor(PDFColor color) { _fillColor = color; }
  /// Width of the lines in points
  void setLineWidth(float width) { _lineWidth = width; }

  /// Draws a line
  void drawLine(float x1, float y1, float x2, float y2) {
    moveTo(x1, y1);
    lineTo(x2, y2);
    stroke();
  }

  /// Rectangle: x, y is the top left corner
  void drawRect(float x, float y, float w, float h) {
    if (rect(x, y, w, h)) stroke();
  }
  /// Draws a filled rectangle
  void fillRect(float x, float y, float w, float h) {
    if (rect(x, y, w, h)) fill();
  }

  /// Draws the outline of a circle
  void drawCircle(float x, float y, float radius) {
    drawEllipse(x, y, radius, radius);
  }
  /// Draws a filled circle
  void fillCircle(float x, float y, float radius) {
    fillEllipse(x, y, radius, radius);
  }
  /// Ellipse: x, y is the center
  void drawEllipse(float x, float y, float rx, float ry) {
    ellipse(x, y, rx, ry);
    stroke();
  }
  /// Draws a filled ellipse
  void fillEllipse(float x, float y, float rx, float ry) {
    ellipse(x, y, rx, ry);
    fill();
  }

  /// Starts a path (or a new part of the path). Define the colors and the line
  /// width before you start the path.
  void moveTo(float x, float y) {
    if (!beginPath()) return;
    point(x, y);
    _out.print(F("m\n"));
  }
  /// Adds a line to the path
  void lineTo(float x, float y) {
    if (!_pathOpen) return;
    point(x, y);
    _out.print(F("l\n"));
  }
  /// Bezier curve with 2 control points to x, y
  void curveTo(float x1, float y1, float x2, float y2, float x, float y) {
    if (!_pathOpen) return;
    point(x1, y1);
    point(x2, y2);
    point(x, y);
    _out.print(F("c\n"));
  }
  /// Draws a line to the start of the path
  void closePath() {
    if (_pathOpen) _out.print(F("h\n"));
  }
  /// Draws the lines of the path
  void stroke() { endPath('S'); }
  /// Fills the path
  void fill() { endPath('f'); }
  /// Fills the path and draws the lines
  void fillAndStroke() { endPath('B'); }

  // ---- images

  /// Compresses the raw pixels (run length encoding): active by default. It is
  /// fast and very efficient for drawings, but useless for photos.
  void setImageCompression(bool active) { _compress = active; }

  /// Colors for PDFPixelFormat::Indexed8: count (max 256) * 3 bytes red, green, blue.
  /// The colors must stay valid until the image has been added.
  void setPalette(const uint8_t* rgb, uint16_t count) {
    _palette = rgb;
    _paletteSize = count > 256 ? 256 : count;
  }

  /// Writes raw pixels to the document. Use drawImage() to display the image.
  PDFImage addImage(const void* pixels, uint16_t width, uint16_t height,
                    PDFPixelFormat format) {
    return addMemory(pixels, width, height, format, false);
  }

  /// Raw pixels in the flash memory (PROGMEM)
  PDFImage addImage_P(const void* pixels, uint16_t width, uint16_t height,
                      PDFPixelFormat format) {
    return addMemory(pixels, width, height, format, true);
  }

  /// Raw pixels from a Stream: all formats except RGBA8888. The result is
  /// invalid if there was not enough data.
  PDFImage addImage(Stream& in, uint16_t width, uint16_t height,
                    PDFPixelFormat format) {
    if (!beginImage(width, height, format)) return PDFImage();
    PDFStreamImageSource source(in, _imageLeft);
    if (!copyPixels(source, _imageLeft)) {
      closeInvalidImage();
      return invalidImage(F("not enough image data"));
    }
    return endImage();
  }

  /**
   * @brief Starts an image where you provide the pixels in any number of steps:
   * for images which are calculated or which do not fit into the memory.
   * Supports all formats except RGBA8888. Call writeImage() for the pixels and
   * endImage() at the end; do not call any other methods in between.
   */
  bool beginImage(uint16_t width, uint16_t height, PDFPixelFormat format) {
    if (format == PDFPixelFormat::RGBA8888) {
      invalidImage(F("RGBA8888 is only supported for images in memory"));
      return false;
    }
    return startImage(width, height, static_cast<uint8_t>(format), 0);
  }

  /// Adds pixels: returns the number of used bytes
  size_t writeImage(const void* data, size_t len) {
    if (!_imageOpen) return 0;
    if (len > _imageLeft) len = _imageLeft;
    const uint8_t* bytes = static_cast<const uint8_t*>(data);
    for (size_t j = 0; j < len; ++j) pixelByte(bytes[j]);
    _imageLeft -= len;
    return len;
  }

  /// Ends the image: missing pixels are filled with 0
  PDFImage endImage() {
    if (!_imageOpen) return PDFImage();
    for (; _imageLeft > 0 && isOk(); --_imageLeft) pixelByte(0);
    if (_compress) _runLength.end(_out);
    _imageOpen = false;
    closeStream();
    return completeImage(_image);
  }

  /**
   * @brief Adds a JPEG, PNG or BMP file which is in memory.
   *
   * JPEG and PNG are copied without decoding them, so this needs neither time
   * nor memory:
   * - JPEG: baseline and progressive; gray, color and CMYK
   * - PNG: gray, RGB and palette. Not supported: alpha channel, interlaced.
   * - BMP: uncompressed with 1, 4, 8, 24 or 32 bits
   *
   * The result is invalid if the image is not supported.
   */
  PDFImage addImageFile(const void* data, size_t len) {
    PDFMemoryImageSource source(data, len);
    return addSource(source);
  }

  /// JPEG, PNG or BMP file in the flash memory (PROGMEM)
  PDFImage addImageFile_P(const void* data, size_t len) {
    PDFMemoryImageSource source(data, len, true);
    return addSource(source);
  }

  /// Adds a JPEG, PNG or BMP file from a Stream: e.g. a file on a SD card. Provide
  /// the length if the stream does not end after the image.
  PDFImage addImageFile(Stream& in, uint32_t len = 0xFFFFFFFF) {
    PDFStreamImageSource source(in, len);
    return addSource(source);
  }

  /// Draws the image: x, y is the top left corner. If only one of w and h is
  /// defined we keep the proportions; without both a pixel is 1 point.
  void drawImage(const PDFImage& image, float x, float y, float w = 0,
                 float h = 0) {
    if (!image || !beginDrawing()) return;
    if (w <= 0 && h <= 0) {
      w = image.width;
      h = image.height;
    } else if (w <= 0) {
      w = h * image.width / image.height;
    } else if (h <= 0) {
      h = w * image.height / image.width;
    }
    if (image.isMask) useFillColor(_fillColor);
    _out.print(F("q "));
    _out.number(w);
    _out.print(F("0 0 "));
    _out.number(image.bottomUp ? -h : h);
    point(x, image.bottomUp ? y : y + h);
    _out.print(F("cm /I"));
    _out.integer(image.id);
    _out.print(F(" Do Q\n"));
  }

 protected:
  /// Object types: stored in the upper 2 bits of the table
  enum ObjectType : uint8_t { Other = 0, Page = 1, Content = 2, Image = 3 };
  static constexpr uint32_t kOffsetMask = 0x3FFFFFFF;
  static constexpr uint16_t kMaxObjects = 65000;
  static constexpr uint8_t kFonts = 12;
  /// Internal pixel formats in addition to PDFPixelFormat
  static constexpr uint8_t kAlphaOfRGBA = 100;
  static constexpr uint8_t kBGRX = 101;

  Print* _output = nullptr;
  PDFWriter _out;
  bool _isOpen = false;

  // the position and type of each object
  uint32_t* _table = nullptr;
  uint16_t _objects = 0;
  uint16_t _capacity = 0;

  const char* _title = nullptr;
  const char* _author = nullptr;
  const char* _subject = nullptr;

  // page
  PDFPageSize _size = PDFPageSize::a4();
  uint16_t _pages = 0;
  uint16_t _pageStart = 0;  // objects before the page
  uint32_t _streamStart = 0;
  bool _pageOpen = false;
  bool _contentOpen = false;
  bool _pathOpen = false;

  // requested settings
  PDFFont _font = PDFFont::Helvetica;
  float _fontSize = 12;
  float _lineHeight = 0;
  float _lineWidth = 1;
  PDFColor _textColor{0};
  PDFColor _strokeColor{0};
  PDFColor _fillColor{0};

  // settings which are active in the content of the page
  bool _hasFont = false;
  bool _hasColors = false;
  PDFFont _activeFont = PDFFont::Helvetica;
  float _activeSize = 0;
  float _activeWidth = 1;
  PDFColor _activeStroke{0};
  PDFColor _activeFill{0};
  uint16_t _usedFonts = 0;

  // print()
  float _left = 36, _top = 36, _right = 36, _bottom = 36;
  float _x = 36, _y = 0;
  bool _cursorSet = false;     // false: y is defined by the first text
  bool _breakAllowed = false;  // y has been reached with new lines
  PDFUtf8Decoder _utf8;
  uint16_t _lineCount = 0;
  uint32_t _lineUnits = 0;  // width of the line buffer
  uint8_t _line[TINYPDF_LINE_BUFFER];

  // current image
  PDFRunLengthEncoder _runLength;
  PDFImage _image;
  bool _compress = true;
  bool _imageOpen = false;
  uint8_t _pixelFormat = 0;
  uint8_t _pixelSize = 1;
  uint8_t _pixelCount = 0;
  uint8_t _pixel[4];
  uint32_t _imageLeft = 0;
  const uint8_t* _palette = nullptr;
  uint16_t _paletteSize = 0;

  // ---- objects

  /// Adds an entry to the object table
  uint16_t reserveObject() {
    if (!isOk()) return 0;
    if (_objects >= kMaxObjects) {
      _out.setError(PDFError::TooLarge);
      return 0;
    }
    if (_objects == _capacity) {
      uint32_t capacity = static_cast<uint32_t>(_capacity) + TINYPDF_TABLE_INCREMENT;
      if (capacity > kMaxObjects) capacity = kMaxObjects;
      const size_t size = capacity * sizeof(uint32_t);
      // size_t has only 16 bits on AVR
      void* table = size / sizeof(uint32_t) == capacity ? realloc(_table, size) : nullptr;
      if (table == nullptr) {
        _out.setError(PDFError::OutOfMemory);
        return 0;
      }
      _table = static_cast<uint32_t*>(table);
      _capacity = capacity;
    }
    _table[_objects] = 0;
    return ++_objects;
  }

  /// Starts an object and records its position
  void beginObject(uint16_t id, ObjectType type) {
    if (id == 0 || !isOk()) return;
    if (_out.position() > kOffsetMask) {
      _out.setError(PDFError::TooLarge);
      return;
    }
    _table[id - 1] = _out.position() | (static_cast<uint32_t>(type) << 30);
    _out.integer(id);
    _out.print(F(" 0 obj\n"));
  }

  /// Starts an object with the next free id
  uint16_t newObject(ObjectType type) {
    uint16_t id = reserveObject();
    beginObject(id, type);
    return id;
  }

  /// Ends the current object
  void endObject() { _out.print(F("\nendobj\n")); }

  /// Type of an object which has already been defined
  ObjectType objectType(uint16_t id) const {
    return static_cast<ObjectType>(_table[id - 1] >> 30);
  }

  /// Writes the reference to an object
  void reference(uint16_t id) {
    _out.integer(id);
    _out.print(F(" 0 R"));
  }

  /// Completes the dictionary and starts the data. We do not know the length
  /// yet: it is written to the next object.
  void openStream(uint16_t id) {
    _out.print(F("/Length "));
    reference(id + 1);
    _out.print(F(">>\nstream\n"));
    _streamStart = _out.position();
  }

  /// Ends the stream of the current object
  void closeStream() {
    uint32_t len = _out.position() - _streamStart;
    _out.print(F("\nendstream"));
    endObject();
    integerObject(len);
  }

  /// Writes an object which contains only a number
  void integerObject(uint32_t value) {
    newObject(Other);
    _out.integer(value);
    endObject();
  }

  // ---- pages

  /// Starts the first page if there is none
  void ensurePage() {
    if (!_pageOpen) newPage(_size);
  }

  /// Starts a page with the indicated size
  void newPage(PDFPageSize size) {
    closePage();
    _size = size;
    ++_pages;
    _pageStart = _objects;
    _pageOpen = true;
    _hasFont = _hasColors = false;
    _x = _left;
    _cursorSet = false;
    _breakAllowed = false;
  }

  /// Starts the content stream of the page
  void openContent() {
    if (_contentOpen) return;
    if (_imageOpen) endImage();
    uint16_t id = newObject(Content);
    _out.print(F("<<"));
    openStream(id);
    _contentOpen = true;
  }

  /// An object can not be written inside of another one: so we interrupt the
  /// content of the page. A page can have any number of contents.
  void closeContent() {
    if (!_contentOpen) return;
    cancelPath();
    _contentOpen = false;
    closeStream();
  }

  /// Completes the page
  void closePage() {
    if (_imageOpen) endImage();
    if (!_pageOpen) return;
    closeContent();
    _pageOpen = false;
    uint16_t last = _objects;
    newObject(Page);
    if (!isOk()) return;
    _out.print(F("<</Type/Page/Parent 2 0 R/Resources 3 0 R/MediaBox[0 0 "));
    _out.number(_size.width);
    _out.number(_size.height);
    _out.print(F("]/Contents["));
    writeReferences(_pageStart + 1, last, Content);
    _out.print(F("]>>"));
    endObject();
  }

  /// Writes the references to all objects of a type
  void writeReferences(uint16_t from, uint16_t to, ObjectType type) {
    for (uint16_t id = from; id <= to; ++id) {
      if (objectType(id) == type) {
        reference(id);
        _out.print(' ');
      }
    }
  }

  // ---- end of the document

  /// Writes the list of all pages
  void writePages() {
    if (!isOk()) return;
    beginObject(2, Other);
    _out.print(F("<</Type/Pages/Count "));
    _out.integer(_pages);
    _out.print(F("/Kids["));
    writeReferences(1, _objects, Page);
    _out.print(F("]>>"));
    endObject();
  }

  /// Writes the fonts and images which can be used by the pages
  void writeResources() {
    uint16_t id = _objects;
    for (uint8_t font = 0; font < kFonts; ++font) {
      if (!isUsed(font)) continue;
      newObject(Other);
      _out.print(F("<</Type/Font/Subtype/Type1/BaseFont/"));
      _out.print(pdfFontName(font));
      _out.print(F("/Encoding/WinAnsiEncoding>>"));
      endObject();
    }
    if (!isOk()) return;
    beginObject(3, Other);
    _out.print(F("<</Font<<"));
    for (uint8_t font = 0; font < kFonts; ++font) {
      if (!isUsed(font)) continue;
      _out.print(F("/F"));
      _out.integer(font);
      _out.print(' ');
      reference(++id);
    }
    _out.print(F(">>/XObject<<"));
    for (id = 1; id <= _objects; ++id) {
      if (objectType(id) != Image) continue;
      _out.print(F("/I"));
      _out.integer(id);
      _out.print(' ');
      reference(id);
    }
    _out.print(F(">>>>"));
    endObject();
  }

  /// True if the document uses the font
  bool isUsed(uint8_t font) const { return (_usedFonts >> font) & 1; }

  /// Writes the document properties: returns the object id
  uint16_t writeInfo() {
    uint16_t id = newObject(Other);
    _out.print(F("<</Producer(TinyPDF)"));
    writeInfo(F("/Title"), _title);
    writeInfo(F("/Author"), _author);
    writeInfo(F("/Subject"), _subject);
    _out.print(F(">>"));
    endObject();
    return id;
  }

  /// Writes a single document property
  void writeInfo(const __FlashStringHelper* name, const char* text) {
    if (text == nullptr || *text == 0) return;
    _out.print(name);
    // UTF-16 supports all characters
    _out.print(F("<FEFF"));
    PDFUtf8Decoder utf8;
    for (; *text != 0; ++text) {
      int32_t unicode = utf8.decode(static_cast<uint8_t>(*text));
      if (unicode < 0) continue;
      if (unicode > 0x10FFFF) unicode = 0xFFFD;
      if (unicode >= 0x10000) {
        unicode -= 0x10000;
        hex16(0xD800 | (unicode >> 10));
        hex16(0xDC00 | (unicode & 0x3FF));
      } else {
        hex16(unicode);
      }
    }
    _out.print('>');
  }

  /// Writes a 16 bit value as 4 hex digits
  void hex16(uint16_t value) {
    _out.hex(value >> 8);
    _out.hex(value & 0xFF);
  }

  /// Writes the object table and the trailer
  void writeTable(uint16_t info) {
    if (!isOk()) return;
    uint32_t start = _out.position();
    _out.print(F("xref\n0 "));
    _out.integer(_objects + 1UL);
    _out.print(F("\n0000000000 65535 f \n"));
    for (uint16_t j = 0; j < _objects; ++j) {
      uint32_t offset = _table[j] & kOffsetMask;
      for (uint32_t digit = 1000000000UL; digit > 0; digit /= 10) {
        _out.write(static_cast<uint8_t>('0' + (offset / digit) % 10));
      }
      _out.print(F(" 00000 n \n"));
    }
    _out.print(F("trailer\n<</Size "));
    _out.integer(_objects + 1UL);
    _out.print(F("/Root 1 0 R/Info "));
    reference(info);
    _out.print(F(">>\nstartxref\n"));
    _out.integer(start);
    _out.print(F("\n%%EOF\n"));
  }

  // ---- content

  /// Makes sure that we can write to the content of a page
  bool openPageContent() {
    if (!_isOpen) return false;
    ensurePage();
    cancelPath();
    openContent();
    return isOk();
  }

  /// Prepares the page for a graphics command
  bool beginDrawing() {
    if (!_isOpen) return false;
    flushLine();
    return openPageContent();
  }

  /// Writes a position in PDF coordinates
  void point(float x, float y) {
    _out.number(x);
    _out.number(_size.height - y);
  }

  /// Writes a command which selects the color
  void color(PDFColor c, bool stroke) {
    _out.number(c.r / 255.0f);
    if (c.r == c.g && c.g == c.b) {
      _out.print(stroke ? F("G\n") : F("g\n"));
      return;
    }
    _out.number(c.g / 255.0f);
    _out.number(c.b / 255.0f);
    _out.print(stroke ? F("RG\n") : F("rg\n"));
  }

  /// Each page starts with the default: black and line width 1
  void resetColors() {
    if (_hasColors) return;
    _hasColors = true;
    _activeStroke = _activeFill = PDFColor(0);
    _activeWidth = 1;
  }

  /// Selects the fill color if it has changed
  void useFillColor(PDFColor c) {
    resetColors();
    if (c == _activeFill) return;
    _activeFill = c;
    color(c, false);
  }

  /// Selects the color and width of the lines if they have changed
  void useStroke() {
    resetColors();
    if (_strokeColor != _activeStroke) {
      _activeStroke = _strokeColor;
      color(_strokeColor, true);
    }
    if (_lineWidth != _activeWidth) {
      _activeWidth = _lineWidth;
      _out.number(_lineWidth);
      _out.print(F("w\n"));
    }
  }

  /// Selects the font if it has changed
  void useFont() {
    if (_hasFont && _activeFont == _font && _activeSize == _fontSize) return;
    _hasFont = true;
    _activeFont = _font;
    _activeSize = _fontSize;
    _usedFonts |= 1U << static_cast<uint8_t>(_font);
    _out.print(F("/F"));
    _out.integer(static_cast<uint8_t>(_font));
    _out.print(' ');
    _out.number(_fontSize);
    _out.print(F("Tf\n"));
  }

  // ---- paths

  /// Starts a path: false if we can not draw
  bool beginPath() {
    if (_pathOpen) return true;
    if (!beginDrawing()) return false;
    useFillColor(_fillColor);
    useStroke();
    _pathOpen = true;
    return true;
  }

  /// Paints the path with the indicated operator
  void endPath(char op) {
    if (!_pathOpen) return;
    _pathOpen = false;
    _out.print(op);
    _out.print('\n');
  }

  /// Forgets the current path
  void cancelPath() { endPath('n'); }

  /// Adds a rectangle to the page content
  bool rect(float x, float y, float w, float h) {
    if (!beginPath()) return false;
    point(x, y + h);
    _out.number(w);
    _out.number(h);
    _out.print(F("re\n"));
    return true;
  }

  /// Adds an ellipse which consists of 4 curves
  void ellipse(float x, float y, float rx, float ry) {
    const float cx = rx * 0.5522848f, cy = ry * 0.5522848f;
    moveTo(x + rx, y);
    curveTo(x + rx, y + cy, x + cx, y + ry, x, y + ry);
    curveTo(x - cx, y + ry, x - rx, y + cy, x - rx, y);
    curveTo(x - rx, y - cy, x - cx, y - ry, x, y - ry);
    curveTo(x + cx, y - ry, x + rx, y - cy, x + rx, y);
    closePath();
  }

  // ---- text

  /// Starts a text at the indicated position
  void beginText(float x, float y) {
    useFillColor(_textColor);
    useFont();
    _out.print(F("BT "));
    point(x, y);
    _out.print(F("Td("));
  }

  /// Writes a character of a text and escapes it if necessary
  void textChar(uint8_t c) {
    if (c == '(' || c == ')' || c == '\\') {
      _out.print('\\');
      _out.write(c);
    } else if (c < 0x20 || c > 0x7E) {
      _out.print('\\');
      _out.write(static_cast<uint8_t>('0' + (c >> 6)));
      _out.write(static_cast<uint8_t>('0' + ((c >> 3) & 7)));
      _out.write(static_cast<uint8_t>('0' + (c & 7)));
    } else {
      _out.write(c);
    }
  }

  /// Ends the text
  void endText() { _out.print(F(")Tj ET\n")); }

  /// Width of the next line of the text in 1/1000 of the font size
  uint32_t lineUnits(PDFTextSource& source, uint8_t& last) const {
    uint32_t result = 0;
    while ((last = source.next()) != 0 && last != '\n') {
      result += pdfCharWidth(_font, last);
    }
    return result;
  }

  /// Width of a text in points
  float sourceWidth(PDFTextSource source) const {
    uint32_t longest = 0;
    uint8_t last;
    do {
      uint32_t units = lineUnits(source, last);
      if (units > longest) longest = units;
    } while (last != 0);
    return longest * _fontSize / 1000.0f;
  }

  /// Draws a text with the requested alignment
  void drawSource(float x, float y, PDFTextSource source, PDFAlign align) {
    if (!beginDrawing()) return;
    uint8_t c;
    do {
      float start = x;
      if (align != PDFAlign::Left) {
        PDFTextSource copy = source;
        float width = lineUnits(copy, c) * _fontSize / 1000.0f;
        start -= align == PDFAlign::Center ? width / 2 : width;
      }
      beginText(start, y);
      while ((c = source.next()) != 0 && c != '\n') {
        if (c >= 0x20) textChar(c);
      }
      endText();
      y += lineHeight();
    } while (c != 0);
  }

  // ---- print()

  /// Prints a unicode character at the cursor
  void flowUnicode(uint32_t unicode) {
    switch (unicode) {
      case '\n':
        flushLine();
        newLine();
        break;
      case '\f':
        addPage();
        break;
      case '\t':
        for (uint8_t j = 0; j < 4; ++j) flowChar(' ');
        break;
      default:
        if (unicode >= 0x20 && unicode != 0x7F) flowChar(pdfToWinAnsi(unicode));
        break;
    }
  }

  /// Prints a character at the cursor and wraps the line if necessary
  void flowChar(uint8_t c) {
    ensurePage();
    if (_lineCount == TINYPDF_LINE_BUFFER) {
      // the line continues, so we try to keep the last word
      uint16_t count = lastWord();
      flushChars(count > 0 ? count : _lineCount);
    }
    uint16_t width = pdfCharWidth(_font, c);
    // Spaces at the end of a line do not matter
    while (c != ' ' && isTooWide(width)) {
      uint16_t count = lastWord();
      if (count > 0) {
        flushChars(count);
        newLine();
      } else if (_x > _left) {
        newLine();  // moves the word to the next line
      } else if (_lineCount > 0) {
        flushLine();  // the word is longer than the line
        newLine();
      } else {
        break;
      }
    }
    _line[_lineCount++] = c;
    _lineUnits += width;
  }

  /// True if the text does not fit into the current line
  bool isTooWide(uint16_t units) const {
    // tolerance for the float calculation
    return _x + (_lineUnits + units) * _fontSize / 1000.0f >
           _size.width - _right + 0.01f;
  }

  /// Start of the last word in the line buffer: 0 if there is only one
  uint16_t lastWord() const {
    uint16_t pos = _lineCount;
    while (pos > 0 && _line[pos - 1] != ' ') --pos;
    return pos;
  }

  /// Moves the cursor to the next line or page
  void newLine() {
    ensurePage();
    startCursor();
    _x = _left;
    _y += lineHeight();
    _breakAllowed = true;
  }

  /// Moves the cursor to the start of the page if it is not defined
  void startCursor() {
    if (_cursorSet) return;
    _y = _top + _fontSize;
    _cursorSet = true;
  }

  /// Writes the characters which have been held back
  void flushLine() { flushChars(_lineCount); }

  /// Writes the first characters of the line buffer
  void flushChars(uint16_t count) {
    if (count == 0) return;
    ensurePage();
    if (_breakAllowed && _cursorSet && _y > _size.height - _bottom) {
      float x = _x;
      newPage(_size);
      _x = x;
    }
    startCursor();
    uint32_t units = 0;
    if (openPageContent()) {
      beginText(_x, _y);
      for (uint16_t j = 0; j < count; ++j) {
        textChar(_line[j]);
        units += pdfCharWidth(_font, _line[j]);
      }
      endText();
    }
    _x += units * _fontSize / 1000.0f;
    _lineCount -= count;
    _lineUnits = _lineCount > 0 ? _lineUnits - units : 0;
    memmove(_line, _line + count, _lineCount);
  }

  // ---- raw images

  /// Size of a pixel in the source data
  static uint8_t bitsPerPixel(uint8_t format) {
    switch (format) {
      case static_cast<uint8_t>(PDFPixelFormat::Mask1):
      case static_cast<uint8_t>(PDFPixelFormat::Mask1LSB):
      case static_cast<uint8_t>(PDFPixelFormat::Gray1):
        return 1;
      case static_cast<uint8_t>(PDFPixelFormat::Gray2):
        return 2;
      case static_cast<uint8_t>(PDFPixelFormat::Gray4):
        return 4;
      case static_cast<uint8_t>(PDFPixelFormat::Gray8):
      case static_cast<uint8_t>(PDFPixelFormat::Indexed8):
        return 8;
      case static_cast<uint8_t>(PDFPixelFormat::RGB565):
      case static_cast<uint8_t>(PDFPixelFormat::RGB565BE):
        return 16;
      case static_cast<uint8_t>(PDFPixelFormat::RGB888):
      case static_cast<uint8_t>(PDFPixelFormat::BGR888):
        return 24;
      default:
        return 32;
    }
  }

  /// Size of the source data in bytes
  static uint32_t imageSize(uint16_t width, uint16_t height, uint8_t format) {
    return ((static_cast<uint32_t>(width) * bitsPerPixel(format) + 7) / 8) *
           height;
  }

  /// Images are limited to 16384 * 16384, so that the size fits into 32 bits
  static bool isValidSize(uint32_t width, uint32_t height) {
    return width > 0 && height > 0 && width <= 16384 && height <= 16384;
  }

  /// Writes the start of the image dictionary
  PDFImage openImage(uint16_t width, uint16_t height) {
    closeContent();
    PDFImage result;
    // it becomes an Image when it is complete
    result.id = newObject(Other);
    result.width = width;
    result.height = height;
    _out.print(F("<</Type/XObject/Subtype/Image"));
    return result;
  }

  /// Writes the image size and the number of bits
  void writeSize(const PDFImage& image, uint8_t bits) {
    _out.print(F("/Width "));
    _out.integer(image.width);
    _out.print(F("/Height "));
    _out.integer(image.height);
    _out.print(F("/BitsPerComponent "));
    _out.integer(bits);
  }

  /// Starts an image object with compressed pixels
  void openRaster(uint16_t id) {
    if (_compress) _out.print(F("/Filter/RunLengthDecode"));
    openStream(id);
    _runLength.begin();
    _imageOpen = true;
  }

  /// Selects the format of the incoming pixels
  void setPixelFormat(uint8_t format) {
    _pixelFormat = format;
    _pixelSize = (bitsPerPixel(format) + 7) / 8;
    _pixelCount = 0;
  }

  /// Logs the reason, if it was not already reported as error of the document
  PDFImage invalidImage(const __FlashStringHelper* reason) const {
    if (isOk()) PDFLogger.error(reason);
    return PDFImage();
  }

  /// Marks the image as usable
  PDFImage completeImage(const PDFImage& image) {
    if (!isOk() || image.id == 0) return PDFImage();
    _table[image.id - 1] |= static_cast<uint32_t>(Image) << 30;
    return image;
  }

  /// Starts an image: false if the parameters are not valid
  bool startImage(uint16_t width, uint16_t height, uint8_t format,
                  uint16_t alpha) {
    const bool indexed = format == static_cast<uint8_t>(PDFPixelFormat::Indexed8);
    if (!_isOpen || !isOk()) {
      invalidImage(F("the document was not started"));
      return false;
    }
    if (!isValidSize(width, height)) {
      invalidImage(F("invalid image size"));
      return false;
    }
    if (indexed && (_palette == nullptr || _paletteSize == 0)) {
      invalidImage(F("the palette is missing"));
      return false;
    }
    if (_imageOpen) endImage();

    _image = openImage(width, height);
    _image.isMask = format == static_cast<uint8_t>(PDFPixelFormat::Mask1) ||
                    format == static_cast<uint8_t>(PDFPixelFormat::Mask1LSB);
    setPixelFormat(format);
    _imageLeft = imageSize(width, height, format);
    uint8_t bits = bitsPerPixel(format);
    writeSize(_image, bits < 8 ? bits : 8);
    if (_image.isMask) {
      _out.print(F("/ImageMask true/Decode[1 0]"));
    } else if (indexed) {
      openPalette(_paletteSize);
      for (uint16_t j = 0; j < _paletteSize * 3; ++j) _out.hex(_palette[j]);
      closePalette();
    } else if (bits <= 8 || format == kAlphaOfRGBA) {
      _out.print(F("/ColorSpace/DeviceGray"));
    } else {
      _out.print(F("/ColorSpace/DeviceRGB"));
    }
    if (alpha != 0) {
      _out.print(F("/SMask "));
      reference(alpha);
    }
    openRaster(_image.id);
    return isOk();
  }

  /// Starts the color table of an image
  void openPalette(uint16_t count) {
    _out.print(F("/ColorSpace[/Indexed/DeviceRGB "));
    _out.integer(count - 1);
    _out.print('<');
  }
  /// Ends the color table of an image
  void closePalette() { _out.print(F(">]")); }

  /// Processes a byte of the source data
  void imageByte(uint8_t c) {
    if (_compress) {
      _runLength.write(_out, c);
    } else {
      _out.write(c);
    }
  }

  /// Converts the pixels to the format which is used by PDF
  void pixelByte(uint8_t c) {
    if (_pixelSize == 1) {
      if (_pixelFormat == static_cast<uint8_t>(PDFPixelFormat::Mask1LSB)) {
        c = (c >> 4) | (c << 4);
        c = ((c & 0xCC) >> 2) | ((c & 0x33) << 2);
        c = ((c & 0xAA) >> 1) | ((c & 0x55) << 1);
      }
      imageByte(c);
      return;
    }
    _pixel[_pixelCount++] = c;
    if (_pixelCount < _pixelSize) return;
    _pixelCount = 0;
    switch (_pixelFormat) {
      case static_cast<uint8_t>(PDFPixelFormat::RGB565):
        rgb565((_pixel[1] << 8) | _pixel[0]);
        break;
      case static_cast<uint8_t>(PDFPixelFormat::RGB565BE):
        rgb565((_pixel[0] << 8) | _pixel[1]);
        break;
      case static_cast<uint8_t>(PDFPixelFormat::BGR888):
      case kBGRX:
        rgb(_pixel[2], _pixel[1], _pixel[0]);
        break;
      case kAlphaOfRGBA:
        imageByte(_pixel[3]);
        break;
      default:  // RGB888, RGBA8888
        rgb(_pixel[0], _pixel[1], _pixel[2]);
        break;
    }
  }

  /// Writes a pixel
  void rgb(uint8_t r, uint8_t g, uint8_t b) {
    imageByte(r);
    imageByte(g);
    imageByte(b);
  }

  /// Converts and writes a RGB565 pixel
  void rgb565(uint16_t value) {
    PDFColor c = PDFColor::fromRGB565(value);
    rgb(c.r, c.g, c.b);
  }

  /// Copies the pixels of the current image
  bool copyPixels(PDFImageSource& source, uint32_t len) {
    uint8_t chunk[TINYPDF_READ_BUFFER];
    while (len > 0 && isOk()) {
      size_t count = source.read(chunk, len < sizeof(chunk) ? len : sizeof(chunk));
      if (count == 0) return false;
      writeImage(chunk, count);
      len -= count;
    }
    return isOk();
  }

  /// Adds raw pixels from the RAM or flash
  PDFImage addMemory(const void* pixels, uint16_t width, uint16_t height,
                     PDFPixelFormat format, bool flash) {
    if (pixels == nullptr || !isValidSize(width, height))
      return invalidImage(F("invalid image"));
    uint8_t pixelFormat = static_cast<uint8_t>(format);
    size_t len = imageSize(width, height, pixelFormat);
    uint16_t alpha = 0;
    if (format == PDFPixelFormat::RGBA8888) {
      // PDF needs the transparency in a separate image
      if (!startImage(width, height, kAlphaOfRGBA, 0)) return PDFImage();
      PDFMemoryImageSource source(pixels, len, flash);
      copyPixels(source, _imageLeft);
      alpha = endImage().id;
      if (alpha == 0) return PDFImage();
    }
    if (!startImage(width, height, pixelFormat, alpha)) return PDFImage();
    PDFMemoryImageSource source(pixels, len, flash);
    copyPixels(source, _imageLeft);
    return endImage();
  }

  // ---- image files

  /// Adds an image file and reports errors
  PDFImage addSource(PDFImageSource& source) {
    if (!_isOpen || !isOk())
      return invalidImage(F("the document was not started"));
    if (_imageOpen) endImage();
    PDFImage image = readImageFile(source);
    if (image) return image;
    return invalidImage(F("the image file is invalid or not supported"));
  }

  /// Detects the format of the image file and adds it
  PDFImage readImageFile(PDFImageSource& source) {
    switch (source.peek()) {
      case 0xFF:
        return addJpeg(source);
      case 0x89:
        return addPng(source);
      case 'B':
        return addBmp(source);
      default:
        return PDFImage();
    }
  }

  /// The size can be anywhere in the file, but we must write the dictionary
  /// first: so it refers to objects which are written after the image.
  PDFImage addJpeg(PDFImageSource& source) {
    uint8_t chunk[TINYPDF_READ_BUFFER];
    PDFJpegParser parser;
    size_t count = source.read(chunk, sizeof(chunk));
    // the first read provides a single byte: get some more
    count += source.read(chunk + count, sizeof(chunk) - count);
    for (size_t j = 0; j < count; ++j) parser.parse(chunk[j]);
    if (parser.isError()) return PDFImage();

    PDFImage image = openImage(0, 0);
    const uint16_t id = image.id;
    _out.print(F("/Width "));
    reference(id + 2);
    _out.print(F("/Height "));
    reference(id + 3);
    _out.print(F("/ColorSpace "));
    reference(id + 4);
    _out.print(F("/Decode "));
    reference(id + 5);
    _out.print(F("/BitsPerComponent 8/Filter/DCTDecode"));
    openStream(id);
    while (count > 0 && isOk()) {
      _out.write(chunk, count);
      count = source.read(chunk, sizeof(chunk));
      for (size_t j = 0; j < count && !parser.isDone(); ++j) {
        parser.parse(chunk[j]);
      }
    }
    closeStream();

    const bool valid = parser.isDone();
    image.width = valid ? parser.width : 1;
    image.height = valid ? parser.height : 1;
    integerObject(image.width);
    integerObject(image.height);
    newObject(Other);
    _out.print(parser.components == 1   ? F("/DeviceGray")
               : parser.components == 4 ? F("/DeviceCMYK")
                                        : F("/DeviceRGB"));
    endObject();
    newObject(Other);
    _out.print('[');
    for (uint8_t j = 0; j < (valid ? parser.components : 3); ++j) {
      _out.print(parser.components == 4 && parser.isAdobe ? F("1 0 ")
                                                          : F("0 1 "));
    }
    _out.print(']');
    endObject();
    return valid ? completeImage(image) : PDFImage();
  }

  /// Converts 4 bytes: the first one is the highest
  static uint32_t bigEndian(const uint8_t* data) {
    return (static_cast<uint32_t>(data[0]) << 24) |
           (static_cast<uint32_t>(data[1]) << 16) |
           (static_cast<uint32_t>(data[2]) << 8) | data[3];
  }

  /// Converts 4 bytes: the first one is the lowest
  static uint32_t littleEndian(const uint8_t* data) {
    return (static_cast<uint32_t>(data[3]) << 24) |
           (static_cast<uint32_t>(data[2]) << 16) |
           (static_cast<uint32_t>(data[1]) << 8) | data[0];
  }

  /// PDF supports the compression and the prediction of PNG
  PDFImage addPng(PDFImageSource& source) {
    static constexpr uint32_t kIHDR = 0x49484452, kPLTE = 0x504C5445,
                              kIDAT = 0x49444154;
    uint8_t head[13];
    if (!source.readAll(head, 8) || bigEndian(head) != 0x89504E47 ||
        bigEndian(head + 4) != 0x0D0A1A0A) {
      return PDFImage();
    }
    if (!source.readAll(head, 8) || bigEndian(head) != 13 ||
        bigEndian(head + 4) != kIHDR || !source.readAll(head, 13) ||
        !source.skip(4)) {
      return PDFImage();
    }
    const uint32_t width = bigEndian(head), height = bigEndian(head + 4);
    const uint8_t bits = head[8], type = head[9];
    const bool interlaced = head[12] != 0;
    if (width == 0 || height == 0 || width > 0xFFFF || height > 0xFFFF ||
        interlaced || (type != 0 && type != 2 && type != 3)) {
      return PDFImage();
    }

    PDFImage image;
    bool hasData = false, complete = false;
    while (isOk() && source.readAll(head, 8)) {
      const uint32_t len = bigEndian(head), chunk = bigEndian(head + 4);
      if (hasData && chunk != kIDAT) {
        complete = true;
        break;
      }
      if (chunk == kPLTE && type == 3) {
        if (image || len == 0 || len > 768 || len % 3 != 0) break;
        image = openImage(width, height);
        openPalette(len / 3);
        for (uint16_t j = 0; j < len; ++j) {
          uint8_t value = 0;
          source.readAll(&value, 1);
          _out.hex(value);
        }
        closePalette();
        if (!source.skip(4)) break;
      } else if (chunk == kIDAT) {
        if (!hasData) {
          if (type == 3 && !image) break;  // no palette
          if (!image) {
            image = openImage(width, height);
            _out.print(type == 0 ? F("/ColorSpace/DeviceGray")
                                 : F("/ColorSpace/DeviceRGB"));
          }
          writeSize(image, bits);
          _out.print(F("/Filter/FlateDecode/DecodeParms<</Predictor 15/Colors "));
          _out.integer(type == 2 ? 3 : 1);
          _out.print(F("/BitsPerComponent "));
          _out.integer(bits);
          _out.print(F("/Columns "));
          _out.integer(width);
          _out.print(F(">>"));
          openStream(image.id);
          hasData = true;
        }
        if (!copyBytes(source, len) || !source.skip(4)) break;
      } else if (!source.skip(len) || !source.skip(4)) {
        break;
      }
    }
    if (hasData) {
      closeStream();
    } else if (image) {
      _out.print(F(">>"));
      endObject();
    }
    return complete ? completeImage(image) : PDFImage();
  }

  /// Copies image data to the output without changing it
  bool copyBytes(PDFImageSource& source, uint32_t len) {
    uint8_t chunk[TINYPDF_READ_BUFFER];
    while (len > 0 && isOk()) {
      size_t count = source.read(chunk, len < sizeof(chunk) ? len : sizeof(chunk));
      if (count == 0) return false;
      _out.write(chunk, count);
      len -= count;
    }
    return isOk();
  }

  /// Adds a BMP image
  PDFImage addBmp(PDFImageSource& source) {
    // file header (14 bytes) and the start of the BITMAPINFOHEADER
    uint8_t file[14], head[36];
    if (!source.readAll(file, sizeof(file)) || file[1] != 'M' ||
        !source.readAll(head, sizeof(head))) {
      return PDFImage();
    }
    const uint32_t offset = littleEndian(file + 10);
    const uint32_t headSize = littleEndian(head);
    const uint32_t width = littleEndian(head + 4);
    uint32_t height = littleEndian(head + 8);
    const uint16_t bits = head[14] | (head[15] << 8);
    const bool bottomUp = (height & 0x80000000UL) == 0;
    if (!bottomUp) height = 0 - height;
    uint32_t pos = sizeof(file) + sizeof(head);
    const bool indexed = bits == 1 || bits == 4 || bits == 8;
    if (headSize < 40 || headSize > 1024 || littleEndian(head + 16) != 0 ||
        !isValidSize(width, height) || (!indexed && bits != 24 && bits != 32)) {
      return PDFImage();
    }
    uint32_t colors = 0;
    if (indexed) {
      colors = littleEndian(head + 32);
      if (colors == 0) colors = 1UL << bits;
      if (colors > (1UL << bits)) return PDFImage();
    }
    const uint32_t paletteStart = 14 + headSize;
    if (offset < pos || offset < paletteStart + colors * 4) return PDFImage();

    if (indexed) {
      if (!source.skip(paletteStart - pos)) return PDFImage();
      pos = paletteStart + colors * 4;
    }
    _image = openImage(width, height);
    _image.isMask = false;
    _image.bottomUp = bottomUp;
    writeSize(_image, indexed ? bits : 8);
    if (indexed) {
      openPalette(colors);
      for (uint16_t j = 0; j < colors; ++j) {
        uint8_t color[4] = {0, 0, 0, 0};
        source.readAll(color, 4);
        _out.hex(color[2]);
        _out.hex(color[1]);
        _out.hex(color[0]);
      }
      closePalette();
      setPixelFormat(static_cast<uint8_t>(PDFPixelFormat::Indexed8));
    } else {
      _out.print(F("/ColorSpace/DeviceRGB"));
      setPixelFormat(bits == 24 ? static_cast<uint8_t>(PDFPixelFormat::BGR888)
                                : kBGRX);
    }
    openRaster(_image.id);
    const uint32_t rowSize = (width * bits + 7) / 8;
    const uint8_t padding = (4 - rowSize % 4) % 4;
    _imageLeft = rowSize * height;
    bool valid = source.skip(offset - pos);
    for (uint16_t row = 0; row < height && valid; ++row) {
      valid = copyPixels(source, rowSize);
      // some programs do not write the padding of the last row
      if (valid && row + 1U < height) valid = source.skip(padding);
    }
    if (!valid) {
      closeInvalidImage();
      return PDFImage();
    }
    return endImage();
  }

  /// Ends the object without making the image available
  void closeInvalidImage() {
    _imageLeft = 0;
    if (_compress) _runLength.end(_out);
    _imageOpen = false;
    closeStream();
  }
};
