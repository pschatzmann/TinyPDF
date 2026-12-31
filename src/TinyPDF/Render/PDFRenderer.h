/**
 * @file PDFRenderer.h
 * @brief Displays the pages of PDF documents
 */
#pragma once

#include "PDFImagePainter.h"
#include "PDFImageReader.h"
#include "PDFRenderFont.h"
#include "PDFGradient.h"

/**
 * @brief Reads a PDF document and paints its pages to a PDFRenderTarget.
 *
 * The content of the page and the images are streamed, and there is no buffer
 * for the page: see docs/render for the memory and for the supported
 * features.
 *
 * @code
 * PDFFileInput<File> input(file);
 * PDFRenderer pdf;
 * pdf.begin(input);
 * pdf.renderPage(1, target);
 * @endcode
 */
class PDFRenderer : protected PDFGlyphOutput {
 public:
  /// Renderer without document: call begin()
  PDFRenderer() = default;
  /// A renderer can not be copied
  PDFRenderer(const PDFRenderer&) = delete;
  PDFRenderer& operator=(const PDFRenderer&) = delete;

  /// Opens the document: the input must stay valid until end()
  bool begin(PDFInput& input) {
    end();
    return _objects.open(input);
  }

  /// Closes the document and releases the memory
  void end() {
    _fonts.clear();
    _objects.close();
  }

  /// Reason why begin() or renderPage() has failed
  PDFReadError error() const { return _objects.error(); }

  /// Features which could not be displayed on the last page: combination of
  /// PDFWarning
  uint16_t warnings() const { return _objects.warnings.value(); }

  /// Number of pages: 0 if there is no document
  uint32_t pageCount() { return _objects.isOpen() ? _objects.pageCount() : 0; }

  /// Size of the page in points: the first page is 1. The size is 0 if there is
  /// no such page.
  PDFPageSize pageSize(uint32_t page) {
    PDFValue dict;
    if (!loadPage(page, dict)) return PDFPageSize(0, 0);
    PageBox box = pageBox(dict);
    const float w = box.x1 - box.x0, h = box.y1 - box.y0;
    return box.rotate % 180 == 0 ? PDFPageSize(w, h) : PDFPageSize(h, w);
  }

  /// Pixels per point: 0 fits the page into the target (default)
  void setScale(float scale) { _scale = scale; }

  /// Scale so that the page fits into the indicated number of pixels
  float fitScale(uint32_t page, int width, int height) {
    PDFPageSize size = pageSize(page);
    if (size.width <= 0 || size.height <= 0) return 0;
    return fminf(width / size.width, height / size.height);
  }

  /// Position of the top left corner of the page in the target. Use negative
  /// values to display another part of the page.
  void setOffset(int x, int y) {
    _offsetX = x;
    _offsetY = y;
  }

  /// Color of the page: white by default
  void setBackground(PDFColor color) {
    _background = color;
    _hasBackground = true;
  }
  /// Keeps the content of the target
  void clearBackground() { _hasBackground = false; }

  /// Activates JPEG images: see TinyPDFJPEG.h
  void setJpegDecoder(PDFJpegDecoder& decoder) { _jpeg = &decoder; }

  /// Replaces the built-in fonts: see TinyPDFFonts.h
  void setTextRenderer(PDFTextRenderer& renderer) { _textRenderer = &renderer; }

  /// Paints the page: the first page is 1. Returns false if it does not exist.
  bool renderPage(uint32_t page, PDFRenderTarget& target) {
    _objects.warnings.clear();
    PDFValue dict;
    if (!loadPage(page, dict)) return false;
    _target = &target;
    _needsPixels = target.needsPixels();
    PageBox box = pageBox(dict);
    float width = box.x1 - box.x0, height = box.y1 - box.y0;
    if (box.rotate % 180 != 0) std::swap(width, height);
    float s = _scale > 0 ? _scale
                         : fminf(target.width() / width, target.height() / height);
    switch (box.rotate) {
      case 90:
        _base = PDFMatrix(0, s, s, 0, -box.y0 * s, -box.x0 * s);
        break;
      case 180:
        _base = PDFMatrix(-s, 0, 0, s, box.x1 * s, -box.y0 * s);
        break;
      case 270:
        _base = PDFMatrix(0, -s, -s, 0, box.y1 * s, box.x1 * s);
        break;
      default:
        _base = PDFMatrix(s, 0, 0, -s, -box.x0 * s, box.y1 * s);
        break;
    }
    _base.e += _offsetX;
    _base.f += _offsetY;
    _patternBase = _base;
    _active.clear();
    _nestedCount = 0;
    _glyphLevel = 0;

    _state = State();
    _state.ctm = _base;
    _state.fillSpace = _state.strokeSpace = PDFColorSpace::make(PDFColorSpace::Kind::Gray);
    PDFRect pageArea;
    pageArea.x0 = _offsetX;
    pageArea.y0 = _offsetY;
    pageArea.x1 = _offsetX + static_cast<int>(ceilf(width * s - 0.01f));
    pageArea.y1 = _offsetY + static_cast<int>(ceilf(height * s - 0.01f));
    _state.clip.rect.x1 = target.width();
    _state.clip.rect.y1 = target.height();
    // for the characters we do not need to look at the size of the target
    if (_needsPixels) {
      _state.clip.rect = _state.clip.rect.intersect(pageArea);
    } else {
      _state.clip.rect = pageArea;
    }
    if (_state.clip.rect.isEmpty()) return true;

    if (_needsPixels && _hasBackground) {
      const PDFRect& r = _state.clip.rect;
      for (int y = r.y0; y < r.y1; ++y) {
        target.fillSpan(r.x0, y, r.x1 - r.x0, _background, 255);
      }
    }

    State start = _state;
    PDFValue resources = _objects.get(dict, "Resources");
    ContentSource content(_objects, _objects.get(dict, "Contents"));
    run(content, resources, 0);
    _state = start;
    renderAnnotations(dict);
    _state = State();  // releases the memory
    _stack.clear();
    _path.clear();
    _rasterizer = PDFRasterizer();
    return true;
  }

 protected:
  /**
   * @brief Visible area of the page in points and its rotation
   */
  struct PageBox {
    float x0, y0, x1, y1;
    int rotate;
  };

  /**
   * @brief Graphics state
   */
  struct State {
    PDFMatrix ctm;
    PDFClip clip;
    PDFColorSpacePtr fillSpace, strokeSpace;
    PDFColor fill{0}, stroke{0};
    std::shared_ptr<PDFGradient> fillGradient, strokeGradient;
    bool noFill = false, noStroke = false;  // pattern is not supported
    float fillAlpha = 1, strokeAlpha = 1;
    float lineWidth = 1, miterLimit = 10, dashStart = 0;
    uint8_t cap = 0, join = 0;
    std::vector<float> dash;
    // text
    PDFRenderFontPtr font;
    float fontSize = 0, charSpace = 0, wordSpace = 0, scale = 1, leading = 0, rise = 0;
    uint8_t mode = 0;
  };

  /**
   * @brief Font which has already been loaded: identified by its object number
   */
  struct CachedFont {
    uint32_t id;
    PDFRenderFontPtr font;
    uint16_t warnings;  // reported again for each page
    const __FlashStringHelper* reason;
  };

  /**
   * @brief The content of a page can consist of multiple streams
   */
  class ContentSource : public PDFByteSource {
   public:
    /// contents: a stream or an array of streams
    ContentSource(PDFObjectReader& objects, const PDFValue& contents)
        : _objects(objects), _contents(contents) {}
    /// Provides the next byte of all streams: -1 at the end
    int read() override {
      while (true) {
        if (_in) {
          int c = _in->read();
          if (c >= 0) return c;
          _in.reset();
          return '\n';  // separates the streams
        }
        const size_t count = _contents.isArray() ? _contents.size() : 1;
        if (_index >= count) return -1;
        PDFValue stream =
            _contents.isArray() ? _objects.at(_contents, _index) : _contents;
        ++_index;
        _in = _objects.openStream(stream);
      }
    }

   protected:
    PDFObjectReader& _objects;
    const PDFValue _contents;
    PDFByteSourcePtr _in;
    size_t _index = 0;
  };

  /**
   * @brief Data of an image in the content: ends with EI
   */
  class InlineSource : public PDFByteSource {
   public:
    /// Reads the image data from the page content
    explicit InlineSource(PDFLexer& lexer) : _lexer(lexer) {}
    /// The size of the data is known
    void setLength(uint32_t length) {
      _mode = Mode::Length;
      _left = length;
    }
    /// The data ends with this character
    void setMarker(char marker) {
      _mode = Mode::Marker;
      _marker = marker;
    }
    /// Provides the next byte: -1 at the end of the image
    int read() override {
      if (_isEnd || _isComplete) return -1;
      if (_mode == Mode::Search) return search();
      if (_mode == Mode::Length && _left == 0) return complete();
      const int c = _lexer.get();
      if (c < 0) {
        _isEnd = true;
        return -1;
      }
      if (_mode == Mode::Length) {
        --_left;
        return c;
      }
      if (c == _marker) return complete();
      if (c == 'I' && _last[1] == 'E' && PDFLexer::isSpace(_last[0]) &&
          (_lexer.peek() < 0 || PDFLexer::isSpace(_lexer.peek()))) {
        _isEnd = true;  // the marker is missing
        return -1;
      }
      _last[0] = _last[1];
      _last[1] = c;
      return c;
    }
    /// Continues after EI
    void skip() {
      while (!_isEnd && !_isComplete) read();
      while (!_isEnd) search();
    }

   protected:
    enum class Mode : uint8_t { Search, Length, Marker };

    PDFLexer& _lexer;
    Mode _mode = Mode::Search;
    uint32_t _left = 0;
    char _marker = 0;
    int _last[2] = {0, 0};
    int _next[4];
    bool _hasNext = false;
    bool _isComplete = false;  // all data has been provided
    bool _isEnd = false;       // EI has been found

    /// End of the data: usually followed by EI
    int complete() {
      _isComplete = true;
      while (PDFLexer::isSpace(_lexer.peek()) || (_marker == '~' && _lexer.peek() == '>')) {
        _lexer.get();
      }
      if (_lexer.peek() == 'E') {
        _lexer.get();
        if (_lexer.peek() == 'I') {
          _lexer.get();
          _isEnd = true;
        }
      }
      return -1;
    }

    /// Reads up to a separate EI
    int search() {
      if (!_hasNext) {
        for (int& c : _next) c = _lexer.get();
        _hasNext = true;
      }
      if (_next[0] < 0 ||
          (PDFLexer::isSpace(_next[0]) && _next[1] == 'E' && _next[2] == 'I' &&
           (_next[3] < 0 || PDFLexer::isSpace(_next[3])))) {
        _isEnd = true;
        return -1;
      }
      int result = _next[0];
      for (uint8_t j = 0; j < 3; ++j) _next[j] = _next[j + 1];
      _next[3] = _lexer.get();
      return result;
    }
  };

  /**
   * @brief Keeps the inline data open so that we can read the rest
   */
  class SourceReference : public PDFByteSource {
   public:
    /// The source must stay valid
    explicit SourceReference(PDFByteSource& in) : _in(in) {}
    /// Provides the next byte: -1 at the end
    int read() override { return _in.read(); }

   protected:
    PDFByteSource& _in;
  };

  /**
   * @brief Forwards the decoded JPEG blocks to the image painter
   */
  class JpegOutput : public PDFJpegOutput {
   public:
    /// Sends the pixels to the painter
    explicit JpegOutput(PDFImagePainter& painter) : _painter(painter) {}
    /// Receives a decoded block
    bool block(int x, int y, int w, int h, const PDFColor* colors) override {
      _painter.block(x, y, w, h, colors, nullptr);
      return true;
    }

   protected:
    PDFImagePainter& _painter;
  };

  static constexpr uint8_t kMaxLevel = 10;
  static constexpr uint32_t kMaxNested = 50000;  // forms in forms per page
  static constexpr size_t kMaxStates = 100;

  PDFObjectReader _objects;
  PDFRenderTarget* _target = nullptr;
  PDFJpegDecoder* _jpeg = nullptr;
  PDFTextRenderer* _textRenderer = nullptr;
  float _scale = 0;
  int _offsetX = 0, _offsetY = 0;
  PDFColor _background{255};
  bool _hasBackground = true;
  bool _needsPixels = true;
  std::vector<CachedFont> _fonts;

  PDFMatrix _base;  // page to pixels
  PDFMatrix _patternBase;  // page or form to pixels
  // forms and glyphs which are currently executed: position of the stream
  std::vector<uint32_t> _active;
  uint32_t _nestedCount = 0;
  uint8_t _glyphLevel = 0;
  State _state;
  std::vector<State> _stack;
  PDFPath _path;
  PDFPoint _current{0, 0}, _pathStart{0, 0};
  uint8_t _pendingClip = 0;  // 1: nonzero, 2: even-odd
  PDFMatrix _textMatrix, _lineMatrix;
  PDFRasterizer _rasterizer;
  bool _isUncolored = false;  // the color of a Type 3 glyph is already defined

  /// Something can not be displayed
  void warn(uint16_t warnings, const __FlashStringHelper* reason) {
    _objects.warnings.add(warnings, reason);
  }

  // ---- page

  /// Loads the dictionary of the page: the first page is 1
  bool loadPage(uint32_t page, PDFValue& dict) {
    if (!_objects.isOpen()) {
      PDFLogger.error(F("no document"));
      return false;
    }
    // 0 is converted to an index which does not exist
    return _objects.loadPage(page - 1, dict);
  }

  /// Visible area and rotation of a page
  PageBox pageBox(const PDFValue& page) {
    PageBox result{0, 0, 612, 792, 0};
    PageBox media;
    if (readBox(_objects.get(page, "MediaBox"), media, 1)) result = media;
    PageBox crop;
    if (readBox(_objects.get(page, "CropBox"), crop, 1)) {
      crop.x0 = fmaxf(crop.x0, result.x0);
      crop.y0 = fmaxf(crop.y0, result.y0);
      crop.x1 = fminf(crop.x1, result.x1);
      crop.y1 = fminf(crop.y1, result.y1);
      if (crop.x1 > crop.x0 && crop.y1 > crop.y0) result = crop;
    }
    int rotate = _objects.get(page, "Rotate").asInt() % 360;
    if (rotate < 0) rotate += 360;
    result.rotate = rotate / 90 * 90;
    return result;
  }

  /// Reads a rectangle: false if it is not valid or not bigger than minSize
  bool readBox(const PDFValue& value, PageBox& box, float minSize = 0) {
    if (value.size() < 4) return false;
    float v[4];
    for (uint8_t j = 0; j < 4; ++j) v[j] = _objects.at(value, j).number();
    box = {fminf(v[0], v[2]), fminf(v[1], v[3]), fmaxf(v[0], v[2]), fmaxf(v[1], v[3]), 0};
    return box.x1 - box.x0 > minSize && box.y1 - box.y0 > minSize && box.x1 - box.x0 < 20000 &&
           box.y1 - box.y0 < 20000;
  }

  /// Form fields, stamps etc.
  void renderAnnotations(const PDFValue& page) {
    PDFValue annotations = _objects.get(page, "Annots");
    const State start = _state;
    for (size_t j = 0; j < annotations.size(); ++j) {
      PDFValue annotation = _objects.at(annotations, j);
      const int32_t flags = _objects.get(annotation, "F").asInt();
      if ((flags & 2) || (flags & 32) ||
          _objects.get(annotation, "Subtype").isName("Popup")) {
        continue;  // hidden
      }
      PDFValue form = _objects.get(_objects.get(annotation, "AP"), "N");
      if (form.isDict() && !form.isStream()) {
        // one for each state
        const std::string state = _objects.get(annotation, "AS").text;
        form = _objects.get(form, state.c_str());
      }
      PageBox target, box;
      if (!form.isStream() || !readBox(_objects.get(annotation, "Rect"), target) ||
          !readBox(_objects.get(form, "BBox"), box)) {
        continue;
      }
      // the transformed box must fit to the rectangle
      PDFMatrix m = readMatrix(_objects.get(form, "Matrix"));
      PDFPoint p[4] = {m.apply(box.x0, box.y0), m.apply(box.x1, box.y0),
                       m.apply(box.x0, box.y1), m.apply(box.x1, box.y1)};
      float x0 = p[0].x, x1 = x0, y0 = p[0].y, y1 = y0;
      for (const PDFPoint& q : p) {
        x0 = fminf(x0, q.x);
        x1 = fmaxf(x1, q.x);
        y0 = fminf(y0, q.y);
        y1 = fmaxf(y1, q.y);
      }
      if (x1 <= x0 || y1 <= y0) continue;
      float sx = (target.x1 - target.x0) / (x1 - x0);
      float sy = (target.y1 - target.y0) / (y1 - y0);
      _state = start;
      _state.ctm = PDFMatrix(sx, 0, 0, sy, target.x0 - x0 * sx, target.y0 - y0 * sy)
                       .then(_state.ctm);
      runForm(form, PDFValue(), 0);
    }
    _state = start;
  }

  /// Converts an array to a matrix
  PDFMatrix readMatrix(const PDFValue& value) {
    if (value.size() < 6) return PDFMatrix();
    float v[6];
    for (uint8_t j = 0; j < 6; ++j) v[j] = _objects.at(value, j).number();
    return PDFMatrix(v[0], v[1], v[2], v[3], v[4], v[5]);
  }

  // ---- content

  /// Converts the name of an operator to a number
  static constexpr uint32_t op(const char* text) {
    return text[0] == 0   ? 0
           : text[1] == 0 ? static_cast<uint8_t>(text[0])
           : text[2] == 0 ? static_cast<uint8_t>(text[0]) |
                                static_cast<uint32_t>(static_cast<uint8_t>(text[1])) << 8
                          : static_cast<uint8_t>(text[0]) |
                                static_cast<uint32_t>(static_cast<uint8_t>(text[1])) << 8 |
                                static_cast<uint32_t>(static_cast<uint8_t>(text[2])) << 16;
  }

  /// Executes the commands of a page, form or glyph
  void run(PDFByteSource& source, const PDFValue& resources, uint8_t level) {
    if (level > kMaxLevel) return warn(PDFWarningContent, F("too many nested forms"));
    const size_t base = _stack.size();
    PDFLexer lexer(source);
    std::vector<PDFValue> args;
    uint16_t count = 0;
    while (true) {
      PDFValue value = lexer.next();
      if (value.type == PDFValue::Type::End) break;
      if (value.type != PDFValue::Type::Keyword) {
        if (args.size() < 100) args.push_back(std::move(value));
        continue;
      }
      if (value.text == "BI") {
        inlineImage(lexer, resources);
      } else if (value.text.size() <= 3) {
        execute(op(value.text.c_str()), args, resources, level, base);
      }
      args.clear();
      if (++count % 64 == 0) yield();  // for the watchdog
    }
    // restores missing Q
    if (_stack.size() > base) {
      _state = _stack[base];
      _stack.resize(base);
    }
  }

  /// Parameter of a command as number: 0 if it is missing
  static float number(const std::vector<PDFValue>& args, size_t index) {
    return index < args.size() ? args[index].number() : 0;
  }
  /// Two parameters of a command as position in pixels
  PDFPoint point(const std::vector<PDFValue>& args, size_t index) {
    _current = {number(args, index), number(args, index + 1)};
    return _state.ctm.apply(_current.x, _current.y);
  }

  /// Executes a single command
  void execute(uint32_t code, std::vector<PDFValue>& args, const PDFValue& resources,
               uint8_t level, size_t base) {
    State& s = _state;
    switch (code) {
      // state
      case op("q"):
        if (_stack.size() < kMaxStates) {
          _stack.push_back(s);
        } else {
          warn(PDFWarningContent, F("too many saved states"));
        }
        break;
      case op("Q"):
        if (_stack.size() > base) {
          s = _stack.back();
          _stack.pop_back();
        }
        break;
      case op("cm"):
        s.ctm = PDFMatrix(number(args, 0), number(args, 1), number(args, 2),
                          number(args, 3), number(args, 4), number(args, 5))
                    .then(s.ctm);
        break;
      case op("w"):
        s.lineWidth = fabsf(number(args, 0));
        break;
      case op("J"):
        s.cap = number(args, 0);
        break;
      case op("j"):
        s.join = number(args, 0);
        break;
      case op("M"):
        s.miterLimit = number(args, 0);
        break;
      case op("d"):
        if (args.size() >= 2) setDash(args[0], args[1].number());
        break;
      case op("gs"):
        if (!args.empty()) {
          setState(_objects.get(_objects.get(resources, "ExtGState"),
                                args[0].text.c_str()));
        }
        break;

      // path
      case op("m"):
        _path.moveTo(point(args, 0));
        _pathStart = _current;
        break;
      case op("l"):
        _path.lineTo(point(args, 0));
        break;
      case op("c"): {
        PDFPoint p1 = point(args, 0), p2 = point(args, 2);
        _path.curveTo(p1, p2, point(args, 4));
        break;
      }
      case op("v"): {
        PDFPoint p1 = s.ctm.apply(_current.x, _current.y), p2 = point(args, 0);
        _path.curveTo(p1, p2, point(args, 2));
        break;
      }
      case op("y"): {
        PDFPoint p1 = point(args, 0), p2 = point(args, 2);
        _path.curveTo(p1, p2, p2);
        break;
      }
      case op("h"):
        _path.close();
        _current = _pathStart;
        break;
      case op("re"): {
        float x = number(args, 0), y = number(args, 1), w = number(args, 2),
              h = number(args, 3);
        _path.moveTo(s.ctm.apply(x, y));
        _path.lineTo(s.ctm.apply(x + w, y));
        _path.lineTo(s.ctm.apply(x + w, y + h));
        _path.lineTo(s.ctm.apply(x, y + h));
        _path.close();
        _current = _pathStart = {x, y};
        break;
      }
      case op("s"):
        _path.close();
        paintPath(0, true);
        break;
      case op("S"):
        paintPath(0, true);
        break;
      case op("f"):
      case op("F"):
        paintPath(1, false);
        break;
      case op("f*"):
        paintPath(2, false);
        break;
      case op("B"):
        paintPath(1, true);
        break;
      case op("B*"):
        paintPath(2, true);
        break;
      case op("b"):
        _path.close();
        paintPath(1, true);
        break;
      case op("b*"):
        _path.close();
        paintPath(2, true);
        break;
      case op("n"):
        paintPath(0, false);
        break;
      case op("W"):
        _pendingClip = 1;
        break;
      case op("W*"):
        _pendingClip = 2;
        break;

      // colors
      case op("g"):
      case op("rg"):
      case op("k"):
        setColorSpace(PDFColorSpace::make(simpleSpace(code)), false);
        setColor(args, resources, false);
        break;
      case op("G"):
      case op("RG"):
      case op("K"):
        setColorSpace(PDFColorSpace::make(simpleSpace(code)), true);
        setColor(args, resources, true);
        break;
      case op("cs"):
      case op("CS"):
        if (!args.empty()) {
          setColorSpace(PDFColorSpace::load(_objects, args[0], resources, _objects.warnings),
                        code == op("CS"));
        }
        break;
      case op("sc"):
      case op("scn"):
        setColor(args, resources, false);
        break;
      case op("SC"):
      case op("SCN"):
        setColor(args, resources, true);
        break;
      case op("sh"):
        if (!args.empty()) paintShading(args[0].text, resources);
        break;

      // text
      case op("BT"):
        _textMatrix = _lineMatrix = PDFMatrix();
        break;
      case op("Tc"):
        s.charSpace = number(args, 0);
        break;
      case op("Tw"):
        s.wordSpace = number(args, 0);
        break;
      case op("Tz"):
        s.scale = number(args, 0) / 100;
        break;
      case op("TL"):
        s.leading = number(args, 0);
        break;
      case op("Tf"):
        if (args.size() >= 2) {
          s.font = findFont(
              _objects.get(resources, "Font").get(args[0].text.c_str()));
          s.fontSize = args[1].number();
        }
        break;
      case op("Tr"):
        s.mode = number(args, 0);
        break;
      case op("Ts"):
        s.rise = number(args, 0);
        break;
      case op("TD"):
        s.leading = -number(args, 1);
        moveText(number(args, 0), number(args, 1));
        break;
      case op("Td"):
        moveText(number(args, 0), number(args, 1));
        break;
      case op("Tm"):
        _textMatrix = _lineMatrix =
            PDFMatrix(number(args, 0), number(args, 1), number(args, 2), number(args, 3),
                      number(args, 4), number(args, 5));
        break;
      case op("T*"):
        moveText(0, -s.leading);
        break;
      case op("Tj"):
        if (!args.empty()) showText(args[0].text, resources, level);
        break;
      case op("'"):
        moveText(0, -s.leading);
        if (!args.empty()) showText(args[0].text, resources, level);
        break;
      case op("\""):
        s.wordSpace = number(args, 0);
        s.charSpace = number(args, 1);
        moveText(0, -s.leading);
        if (args.size() > 2) showText(args[2].text, resources, level);
        break;
      case op("TJ"):
        if (args.empty()) break;
        for (const PDFValue& item : args[0].items) {
          if (item.isString()) {
            showText(item.text, resources, level);
          } else {
            advance(-item.number() / 1000 * s.fontSize * s.scale);
          }
        }
        break;
      case op("d1"):
        _isUncolored = true;
        break;

      case op("Do"):
        if (!args.empty()) {
          PDFValue object =
              _objects.get(_objects.get(resources, "XObject"), args[0].text.c_str());
          const PDFValue type = _objects.get(object, "Subtype");
          if (type.isName("Image")) paintImage(object, resources);
          if (type.isName("Form")) runForm(object, resources, level + 1);
        }
        break;
    }
  }

  /// Checks if a form or glyph can be executed: avoids endless recursions and an
  /// extreme number of nested executions. Call _active.pop_back() at the end.
  bool enter(const PDFValue& stream, bool isNested) {
    if (std::find(_active.begin(), _active.end(), stream.streamPos) != _active.end()) {
      warn(PDFWarningContent, F("form or glyph which uses itself"));
      return false;
    }
    if (isNested && ++_nestedCount > kMaxNested) {
      warn(PDFWarningContent, F("too many nested forms"));
      return false;
    }
    _active.push_back(stream.streamPos);
    return true;
  }

  /// Paints a form: content which can be used multiple times
  void runForm(const PDFValue& form, const PDFValue& parentResources, uint8_t level) {
    if (level > kMaxLevel || _stack.size() >= kMaxStates) {
      return warn(PDFWarningContent, F("too many nested forms"));
    }
    PDFByteSourcePtr content = _objects.openStream(form);
    if (!content || !enter(form, !_active.empty())) return;
    const PDFMatrix patternBase = _patternBase;
    const State saved = _state;
    PDFPath path;
    std::swap(path, _path);
    const PDFMatrix textMatrix = _textMatrix, lineMatrix = _lineMatrix;
    _state.ctm = readMatrix(_objects.get(form, "Matrix")).then(_state.ctm);
    _patternBase = _state.ctm;  // patterns are relative to the form
    PageBox box;
    if (readBox(_objects.get(form, "BBox"), box)) {
      PDFPath clip;
      clip.moveTo(_state.ctm.apply(box.x0, box.y0));
      clip.lineTo(_state.ctm.apply(box.x1, box.y0));
      clip.lineTo(_state.ctm.apply(box.x1, box.y1));
      clip.lineTo(_state.ctm.apply(box.x0, box.y1));
      clip.close();
      _state.clip.add(clip, false);
    }
    if (!_state.clip.rect.isEmpty()) {
      PDFValue resources = _objects.get(form, "Resources");
      run(*content, resources.isDict() ? resources : parentResources, level);
    }
    _active.pop_back();
    _patternBase = patternBase;
    _state = saved;
    _path = path;
    _textMatrix = textMatrix;
    _lineMatrix = lineMatrix;
  }

  /// Defines the dashes
  void setDash(const PDFValue& array, float start) {
    _state.dash.clear();
    for (size_t j = 0; j < array.size() && j < 32; ++j) {
      _state.dash.push_back(fabsf(_objects.at(array, j).number()));
    }
    _state.dashStart = start;
  }

  /// Applies the entries of a graphics state dictionary
  void setState(const PDFValue& dict) {
    State& s = _state;
    for (size_t j = 0; j + 1 < dict.size(); j += 2) {
      const std::string& name = dict.at(j).text;
      PDFValue value = _objects.at(dict, j + 1);
      if (name == "ca") {
        s.fillAlpha = value.number(1);
      } else if (name == "CA") {
        s.strokeAlpha = value.number(1);
      } else if (name == "LW") {
        s.lineWidth = value.number(1);
      } else if (name == "LC") {
        s.cap = value.asInt();
      } else if (name == "LJ") {
        s.join = value.asInt();
      } else if (name == "ML") {
        s.miterLimit = value.number(10);
      } else if (name == "D") {
        setDash(_objects.at(value, 0), _objects.at(value, 1).number());
      } else if (name == "Font") {
        s.font = findFont(value.at(0));
        s.fontSize = _objects.at(value, 1).number();
      } else if (name == "SMask") {
        if (value.isDict()) {
          warn(PDFWarningTransparency, F("soft masks are not supported"));
        }
      } else if (name == "BM") {
        if (value.isArray()) value = _objects.at(value, 0);
        if (!value.isName("Normal") && !value.isName("Compatible")) {
          warn(PDFWarningTransparency, F("blend mode not supported"));
        }
      }
    }
  }

  // ---- colors

  /// Color space of the commands g, rg and k
  static PDFColorSpace::Kind simpleSpace(uint32_t code) {
    return code == op("g") || code == op("G")     ? PDFColorSpace::Kind::Gray
           : code == op("rg") || code == op("RG") ? PDFColorSpace::Kind::RGB
                                                  : PDFColorSpace::Kind::CMYK;
  }

  /// Selects the color space and its initial color
  void setColorSpace(PDFColorSpacePtr space, bool stroke) {
    if (_isUncolored) return;
    float values[PDFColorSpace::kMaxComponents];
    space->initialColor(values);
    PDFColor color =
        space->kind == PDFColorSpace::Kind::Pattern ? PDFColor(0) : space->toRGB(values);
    (stroke ? _state.strokeSpace : _state.fillSpace) = space;
    (stroke ? _state.stroke : _state.fill) = color;
    (stroke ? _state.strokeGradient : _state.fillGradient).reset();
    (stroke ? _state.noStroke : _state.noFill) = false;
  }

  /// Selects the color or pattern
  void setColor(const std::vector<PDFValue>& args, const PDFValue& resources,
                bool stroke) {
    if (_isUncolored) return;
    const PDFColorSpacePtr& space = stroke ? _state.strokeSpace : _state.fillSpace;
    if (space->kind == PDFColorSpace::Kind::Pattern) {
      std::shared_ptr<PDFGradient> gradient;
      if (!args.empty() && args.back().isName()) {
        PDFValue pattern = _objects.get(_objects.get(resources, "Pattern"),
                                        args.back().text.c_str());
        if (_objects.get(pattern, "PatternType").asInt() == 2) {
          PDFMatrix matrix = readMatrix(_objects.get(pattern, "Matrix")).then(_patternBase);
          gradient = PDFGradient::load(_objects, _objects.get(pattern, "Shading"), resources,
                                   matrix, _objects.warnings);
        }
      }
      if (!gradient) warn(PDFWarningPattern, F("pattern not supported"));
      (stroke ? _state.noStroke : _state.noFill) = !gradient;
      (stroke ? _state.strokeGradient : _state.fillGradient) = gradient;
      return;
    }
    float values[PDFColorSpace::kMaxComponents] = {};
    for (uint8_t j = 0; j < space->components; ++j) values[j] = number(args, j);
    (stroke ? _state.stroke : _state.fill) = space->toRGB(values);
  }

  /// Converts 0.0 - 1.0 to 0 - 255
  static uint8_t toAlpha(float v) { return PDFColorSpace::toByte(v); }

  // ---- painting

  /// Settings of the lines in pixels
  PDFStroke strokeSettings(float scale) const {
    PDFStroke result;
    result.width = fmaxf(_state.lineWidth * scale, 1);  // always visible
    result.miterLimit = _state.miterLimit;
    result.cap = _state.cap;
    result.join = _state.join;
    result.dashStart = _state.dashStart * scale;
    for (float len : _state.dash) result.dash.push_back(len * scale);
    return result;
  }

  /// fill: 0 no, 1 nonzero, 2 even-odd
  void paintPath(uint8_t fill, bool stroke) {
    if (_needsPixels && !_path.isEmpty()) {
      if (fill != 0 && !_state.noFill) {
        fillPath(_path, fill == 2, _state.fill, toAlpha(_state.fillAlpha),
                 _state.fillGradient.get());
      }
      if (stroke && !_state.noStroke) {
        PDFStroke settings = strokeSettings(_state.ctm.scale());
        if (settings.width < 2.5f) _path.alignLines(settings.width);
        strokePath(_path, settings);
      }
      if (_pendingClip != 0) _state.clip.add(_path, _pendingClip == 2);
    }
    _pendingClip = 0;
    _path.clear();
  }

  /// Paints the line of a path
  void strokePath(const PDFPath& path, const PDFStroke& settings) {
    PDFShape shape;
    shape.path = &path;
    shape.stroke = &settings;
    paintShape(shape, settings.extent(), _state.stroke, toAlpha(_state.strokeAlpha),
               _state.strokeGradient.get());
  }

  /// Paints the area of a path
  void fillPath(const PDFPath& path, bool evenOdd, PDFColor color, uint8_t alpha,
                const PDFGradient* gradient) {
    PDFShape shape;
    shape.evenOdd = evenOdd;
    float x0, y0, x1, y1;
    PDFPath line;
    if (path.isRectangle(x0, y0, x1, y1) && (x1 - x0 < 1 || y1 - y0 < 1)) {
      // thin lines must be visible
      if (x1 - x0 < 1) {
        x0 = floorf((x0 + x1) / 2);
        x1 = x0 + 1;
      }
      if (y1 - y0 < 1) {
        y0 = floorf((y0 + y1) / 2);
        y1 = y0 + 1;
      }
      line.moveTo({x0, y0});
      line.lineTo({x1, y0});
      line.lineTo({x1, y1});
      line.lineTo({x0, y1});
      line.close();
      shape.path = &line;
    } else {
      shape.path = &path;
    }
    paintShape(shape, 0, color, alpha, gradient);
  }

  /// Paints a shape row by row
  void paintShape(const PDFShape& shape, float extra, PDFColor color, uint8_t alpha,
                  const PDFGradient* gradient) {
    float x0, y0, x1, y1;
    if (alpha == 0 || !shape.path->bounds(x0, y0, x1, y1)) return;
    PDFRect area;
    area.x0 = static_cast<int>(floorf(x0 - extra));
    area.y0 = static_cast<int>(floorf(y0 - extra));
    area.x1 = static_cast<int>(ceilf(x1 + extra)) + 1;
    area.y1 = static_cast<int>(ceilf(y1 + extra)) + 1;
    area = area.intersect(_state.clip.rect);
    if (area.isEmpty()) return;
    _rasterizer.begin(shape, area);
    for (int y = area.y0; y < area.y1; ++y) {
      uint8_t* coverage = _rasterizer.row(y);
      if (coverage == nullptr) continue;
      paintRow(area.x0, y, area.x1 - area.x0, coverage, color, alpha, gradient);
    }
  }

  /// Paints a row inside of the clipping rectangle
  void paintRow(int x, int y, int w, uint8_t* coverage, PDFColor color, uint8_t alpha,
                const PDFGradient* gradient) {
    if (!_state.clip.apply(y, x, x + w, coverage)) return;
    for (int start = 0; start < w;) {
      const uint8_t value = coverage[start];
      int end = start + 1;
      while (end < w && coverage[end] == value) ++end;
      if (value > 0) {
        const uint8_t a = (value * alpha + 127) / 255;
        if (gradient == nullptr) {
          _target->fillSpan(x + start, y, end - start, color, a);
        } else {
          PDFColor pixel(0);
          for (int j = start; j < end; ++j) {
            if (gradient->color(x + j, y, pixel)) _target->fillSpan(x + j, y, 1, pixel, a);
          }
        }
      }
      start = end;
    }
  }

  /// Fills the visible area with a gradient
  void paintShading(const std::string& name, const PDFValue& resources) {
    if (!_needsPixels) return;
    PDFValue shading = _objects.get(_objects.get(resources, "Shading"), name.c_str());
    std::shared_ptr<PDFGradient> gradient =
        PDFGradient::load(_objects, shading, resources, _state.ctm, _objects.warnings);
    if (!gradient) return;  // already reported
    const PDFRect& r = _state.clip.rect;
    if (r.isEmpty()) return;
    std::vector<uint8_t> coverage(r.x1 - r.x0);
    for (int y = r.y0; y < r.y1; ++y) {
      std::fill(coverage.begin(), coverage.end(), 255);
      paintRow(r.x0, y, r.x1 - r.x0, coverage.data(), PDFColor(0),
               toAlpha(_state.fillAlpha), gradient.get());
    }
  }

  // ---- images

  /// Paints an image which is part of the page content
  void inlineImage(PDFLexer& lexer, const PDFValue& resources) {
    PDFValue dict(PDFValue::Type::Dict);
    while (true) {
      PDFValue value = lexer.next();
      if (value.type == PDFValue::Type::End) return;
      if (value.isKeyword("ID")) break;
      if (dict.items.size() < 60) dict.items.push_back(std::move(value));
    }
    if (dict.items.size() % 2 != 0) dict.items.pop_back();
    // a single space or line end
    if (lexer.get() == '\r' && lexer.peek() == '\n') lexer.get();
    InlineSource data(lexer);
    findInlineEnd(dict, resources, data);
    paintImage(dict, resources, &data);
    data.skip();
  }

  /// Defines how to find the end of the image data
  void findInlineEnd(const PDFValue& dict, const PDFValue& resources, InlineSource& data) {
    constexpr uint32_t kMaxLength = 1000000;  // a bigger size is probably wrong
    const int32_t length = _objects.get(dict, "Length", "L").asInt();
    if (length > 0 && static_cast<uint32_t>(length) <= kMaxLength) {
      return data.setLength(length);
    }
    PDFValue filter = _objects.get(dict, "Filter", "F");
    if (filter.isArray() && filter.size() > 0) filter = _objects.at(filter, 0);
    if (filter.isName("ASCIIHexDecode") || filter.isName("AHx")) return data.setMarker('>');
    if (filter.isName("ASCII85Decode") || filter.isName("A85")) return data.setMarker('~');
    if (!filter.isNull() && !filter.isArray()) return;
    // not compressed: the size of the image defines the length
    const int32_t width = _objects.get(dict, "Width", "W").asInt();
    const int32_t height = _objects.get(dict, "Height", "H").asInt();
    if (width <= 0 || height <= 0 || width > 65535 || height > 65535) return;
    uint32_t bits = 1;
    if (!_objects.get(dict, "ImageMask", "IM").asBool()) {
      const int32_t depth = _objects.get(dict, "BitsPerComponent", "BPC").asInt(8);
      if (depth < 1 || depth > 16) return;
      bits = depth * PDFColorSpace::load(_objects, _objects.get(dict, "ColorSpace", "CS"),
                                         resources, _objects.warnings)
                         ->components;
    }
    const uint64_t size = static_cast<uint64_t>((width * bits + 7) / 8) * height;
    if (size <= kMaxLength) data.setLength(size);
  }

  /// Paints an image
  void paintImage(const PDFValue& dict, const PDFValue& resources,
                  PDFByteSource* inlineData = nullptr) {
    if (!_needsPixels) return;
    PDFImageReader reader;
    PDFByteSourcePtr data;
    if (inlineData != nullptr) data.reset(new SourceReference(*inlineData));
    if (!reader.open(_objects, dict, resources, _objects.warnings, std::move(data))) {
      return;  // already reported
    }
    if (reader.isMask && _state.noFill) return;
    const uint8_t alpha = toAlpha(_state.fillAlpha);
    if (!reader.format.empty()) return paintJpeg(reader, dict, alpha);

    // transparency
    PDFImageReader mask;
    bool hasMask = false;
    PDFValue maskDict = _objects.get(dict, "SMask");
    if (!maskDict.isStream()) maskDict = _objects.get(dict, "Mask");
    if (maskDict.isStream() && !reader.isMask) {
      hasMask = mask.open(_objects, maskDict, resources, _objects.warnings) &&
                mask.format.empty() && mask.space().components == 1;
      if (!hasMask) warn(PDFWarningTransparency, F("image mask not supported"));
    }

    // the mask can have a different size: we use the bigger one
    const int width = hasMask ? std::max(reader.width, mask.width) : reader.width;
    const int height = hasMask ? std::max(reader.height, mask.height) : reader.height;
    PDFImagePainter painter(*_target, _state.clip, _state.ctm, width, height, alpha);
    if (!painter.isVisible()) return;
    if (reader.isMask) {
      if (_state.fillGradient) {
        warn(PDFWarningPattern, F("image masks with a pattern are not supported"));
      }
      painter.setMaskColor(_state.fill);
    }

    std::vector<PDFColor> colors, maskColors;
    if (!reader.isMask) colors.resize(width, PDFColor(0));
    std::vector<uint8_t> alphas;
    const bool hasAlpha = hasMask || reader.isMask || reader.hasColorMask();
    if (hasAlpha) alphas.resize(width);
    if (hasMask && !mask.isMask) maskColors.resize(mask.width, PDFColor(0));
    int imageRow = -1, maskRow = -1;
    for (int y = 0; y < height; ++y) {
      // the rows are repeated if the other image is bigger
      const int nextImageRow = static_cast<int64_t>(y) * reader.height / height;
      if (nextImageRow != imageRow) {
        imageRow = nextImageRow;
        if (!reader.readRow(colors.empty() ? nullptr : colors.data(),
                            hasAlpha && !hasMask ? alphas.data() : nullptr)) {
          warn(PDFWarningContent, F("image data is not complete"));
          break;
        }
        stretch(colors, reader.width);
      }
      const int nextMaskRow = hasMask ? static_cast<int64_t>(y) * mask.height / height : -1;
      if (nextMaskRow != maskRow) {
        maskRow = nextMaskRow;
        if (mask.readRow(maskColors.empty() ? nullptr : maskColors.data(),
                         mask.isMask ? alphas.data() : nullptr)) {
          for (size_t x = 0; x < maskColors.size(); ++x) alphas[x] = maskColors[x].r;
          stretch(alphas, mask.width);
        }
      }
      if (!painter.row(y, colors.empty() ? nullptr : colors.data(),
                       hasAlpha ? alphas.data() : nullptr)) {
        break;
      }
      if (y % 16 == 0) yield();
    }
    painter.finish();
  }

  /// Repeats the first values so that they fill the complete row
  template <typename T>
  static void stretch(std::vector<T>& row, size_t used) {
    const size_t size = row.size();
    if (used >= size) return;
    // from the end: so we do not overwrite the values which are still needed
    for (size_t x = size; x-- > 0;) row[x] = row[static_cast<uint64_t>(x) * used / size];
  }

  /// Paints an image with the JPEG decoder
  void paintJpeg(PDFImageReader& reader, const PDFValue& dict, uint8_t alpha) {
    if (reader.format != "DCTDecode" && reader.format != "DCT") {
      return warn(PDFWarningImage, F("image format not supported"));
    }
    if (_jpeg == nullptr) {
      return warn(PDFWarningImage, F("no JPEG decoder: see setJpegDecoder()"));
    }
    if (reader.isMask || (reader.space().kind != PDFColorSpace::Kind::Gray &&
                          reader.space().kind != PDFColorSpace::Kind::RGB)) {
      return warn(PDFWarningImage, F("JPEG color space not supported"));
    }
    if (!dict.get("SMask").isNull() || !dict.get("Mask").isNull()) {
      warn(PDFWarningTransparency, F("masks of JPEG images are not supported"));
    }
    uint8_t shift = 0;
    {
      PDFImagePainter painter(*_target, _state.clip, _state.ctm, reader.width,
                              reader.height, alpha);
      if (!painter.isVisible()) return;
      while (shift < 3 && (reader.width >> (shift + 1)) >= painter.pageWidth() &&
             (reader.height >> (shift + 1)) >= painter.pageHeight()) {
        ++shift;
      }
    }
    // the decoder does not provide incomplete pixels
    PDFImagePainter painter(*_target, _state.clip, _state.ctm, reader.width >> shift,
                            reader.height >> shift, alpha);
    JpegOutput sink(painter);
    if (!_jpeg->decode(reader.source(), shift, sink)) {
      warn(PDFWarningImage, F("JPEG could not be decoded"));
    }
  }

  // ---- text

  /// Provides the font from the cache or loads it
  PDFRenderFontPtr findFont(const PDFValue& reference) {
    const uint32_t id = reference.isRef() ? reference.integer : 0;
    size_t used = 0;
    for (size_t j = 0; j < _fonts.size(); ++j) {
      if (id != 0 && _fonts[j].id == id) {
        // the last one is the most recently used
        std::rotate(_fonts.begin() + j, _fonts.begin() + j + 1, _fonts.end());
        const CachedFont& cached = _fonts.back();
        if (cached.warnings != 0) warn(cached.warnings, cached.reason);
        return cached.font;
      }
      used += _fonts[j].font->memory();
    }
    PDFValue dict = _objects.resolve(reference);
    if (!dict.isDict()) {
      warn(PDFWarningFont, F("font not found"));
      return PDFRenderFontPtr();
    }
    PDFRenderFontPtr result;
    while (true) {
      bool isTooBig = false;
      const size_t limit = TINYPDF_FONT_MEMORY;
      result = std::make_shared<PDFRenderFont>();
      _objects.warnings.startRecent();
      result->load(_objects, dict, used < limit ? limit - used : 1024, _objects.warnings, isTooBig);
      if (!isTooBig) break;
      if (_fonts.empty()) {
        warn(PDFWarningFont | PDFWarningMemory, F("embedded font too big: replaced"));
        break;
      }
      // forget the font which has not been used for the longest time
      used -= _fonts.front().font->memory();
      _fonts.erase(_fonts.begin());
    }
    if (id != 0) {
      if (_fonts.size() >= 32) _fonts.erase(_fonts.begin());
      _fonts.push_back({id, result, _objects.warnings.recent(),
                        _objects.warnings.recentReason()});
    }
    return result;
  }

  /// Starts a new line of text
  void moveText(float x, float y) {
    _lineMatrix = PDFMatrix(1, 0, 0, 1, x, y).then(_lineMatrix);
    _textMatrix = _lineMatrix;
  }

  /// Moves the text position
  void advance(float x) { _textMatrix = PDFMatrix(1, 0, 0, 1, x, 0).then(_textMatrix); }

  /// Paints a text
  void showText(const std::string& text, const PDFValue& resources, uint8_t level) {
    PDFRenderFontPtr font = _state.font;  // a Type 3 glyph could change it
    if (!font) return;
    const size_t step = font->isComposite ? 2 : 1;
    for (size_t j = 0; j + step <= text.size(); j += step) {
      uint16_t code = static_cast<uint8_t>(text[j]);
      if (step == 2) code = (code << 8) | static_cast<uint8_t>(text[j + 1]);
      const float width = font->width(code);
      showChar(*font, code, width, resources, level);
      float distance = width * _state.fontSize + _state.charSpace;
      if (step == 1 && code == ' ') distance += _state.wordSpace;
      advance(distance * _state.scale);
    }
  }

  /// Paints a single character
  void showChar(PDFRenderFont& font, uint16_t code, float width,
                const PDFValue& resources, uint8_t level) {
    State& s = _state;
    // glyph -> page. The glyph has the size 1
    const PDFMatrix matrix =
        PDFMatrix(s.fontSize * s.scale, 0, 0, s.fontSize, 0, s.rise)
            .then(_textMatrix)
            .then(s.ctm);
    PDFCharInfo info;
    info.unicode = font.unicode(code);
    info.x = matrix.e;
    info.y = matrix.f;
    info.size = sqrtf(matrix.c * matrix.c + matrix.d * matrix.d) * font.height;
    info.width = sqrtf(matrix.a * matrix.a + matrix.b * matrix.b) * width;
    info.angle = atan2f(matrix.b, matrix.a) * 57.29578f;
    info.bold = font.isBold;
    info.italic = font.isItalic;
    info.serif = font.isSerif;
    info.fixedWidth = font.isFixed;
    info.embedded = font.embedded || font.isType3;
    info.visible = s.mode != 3 && s.mode != 7;
    info.color = s.mode == 1 ? s.stroke : s.fill;
    if (_target->onChar(info) || !_needsPixels || !info.visible) return;
    if (!matrix.isValid()) return;
    // skip characters which are not visible
    const float reach = 3 * info.size + info.width;
    const PDFRect& clip = s.clip.rect;
    if (info.x + reach < clip.x0 || info.x - reach > clip.x1 ||
        info.y + reach < clip.y0 || info.y - reach > clip.y1) {
      return;
    }

    if (font.isType3) return showType3(font, code, matrix, resources, level);
    PDFPath path;
    if (font.embedded) {
      const uint16_t glyph = font.glyph(code);
      if (glyph == 0 && info.unicode == ' ') return;
      if (glyph == 0) warn(PDFWarningGlyph, F("character not in the embedded font"));
      if (!font.embedded->outline(glyph, matrix, path)) {
        warn(PDFWarningFont, F("invalid glyph in the embedded font"));
      }
      return paintGlyph(path, 0);
    }

    // the document does not contain the font
    if (info.unicode == 0) {
      return warn(PDFWarningGlyph, F("character without unicode"));
    }
    if (info.unicode == ' ' || info.unicode == 0xA0) return;
    if (_textRenderer != nullptr && _textRenderer->drawChar(info, *this)) return;
    const uint16_t glyph = font.builtIn ? font.builtIn->findUnicode(info.unicode) : 0;
    if (glyph == 0) {
      return warn(PDFWarningGlyph, F("character not in the built-in font"));
    }
    // adapt the width to the original font
    const float glyphWidth = font.builtIn->width(glyph);
    float stretch = glyphWidth > 0 && width > 0 ? width / glyphWidth : 1;
    stretch = fmaxf(0.5f, fminf(stretch, 1.6f));
    const float slant = font.isItalic ? 0.21f : 0;
    font.builtIn->outline(glyph, PDFMatrix(stretch, 0, slant, 1, 0, 0).then(matrix), path);
    paintGlyph(path, font.isBold && !font.isBoldBuiltIn ? info.size * 0.04f : 0);
  }

  /// bold: width of an additional line
  void paintGlyph(const PDFPath& path, float bold) {
    if (path.isEmpty()) return;
    const uint8_t mode = _state.mode & 3;
    if ((mode == 0 || mode == 2) && !_state.noFill) {
      fillPath(path, false, _state.fill, toAlpha(_state.fillAlpha),
               _state.fillGradient.get());
      if (bold > 0) {
        PDFStroke settings;
        settings.width = bold;
        PDFShape shape;
        shape.path = &path;
        shape.stroke = &settings;
        paintShape(shape, bold, _state.fill, toAlpha(_state.fillAlpha),
                   _state.fillGradient.get());
      }
    }
    if ((mode == 1 || mode == 2) && !_state.noStroke) {
      strokePath(path, strokeSettings(_state.ctm.scale()));
    }
    if (_state.mode > 3) {
      warn(PDFWarningContent, F("text as clipping path is not supported"));
    }
  }

  /// Paints a character which is defined by page commands
  void showType3(PDFRenderFont& font, uint16_t code, const PDFMatrix& matrix,
                 const PDFValue& resources, uint8_t level) {
    const std::string& name = font.glyphName(code);
    const PDFValue procedure = _objects.get(font.procedures, name.c_str());
    PDFByteSourcePtr content = _objects.openStream(procedure);
    if (!content || level >= kMaxLevel || !enter(procedure, _glyphLevel > 0)) return;
    ++_glyphLevel;
    const State saved = _state;
    const PDFMatrix textMatrix = _textMatrix, lineMatrix = _lineMatrix;
    const bool wasUncolored = _isUncolored;
    _isUncolored = false;
    _state.ctm = font.matrix.then(matrix);
    _state.stroke = _state.fill;
    run(*content, font.resources.isDict() ? font.resources : resources, level + 1);
    _active.pop_back();
    --_glyphLevel;
    _state = saved;
    _isUncolored = wasUncolored;
    _textMatrix = textMatrix;
    _lineMatrix = lineMatrix;
  }

  /// PDFGlyphOutput: used by the text renderer
  void drawRow(int x, int y, int w, uint8_t* coverage) override {
    const PDFRect& clip = _state.clip.rect;
    if (y < clip.y0 || y >= clip.y1 || _state.noFill) return;
    if (x < clip.x0) {
      coverage += clip.x0 - x;
      w -= clip.x0 - x;
      x = clip.x0;
    }
    if (x + w > clip.x1) w = clip.x1 - x;
    if (w <= 0) return;
    paintRow(x, y, w, coverage, _state.fill, toAlpha(_state.fillAlpha),
             _state.fillGradient.get());
  }
};
