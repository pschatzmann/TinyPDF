/**
 * @file PDFOutlineFont.h
 * @brief Glyph outlines of TrueType and CFF fonts
 */
#pragma once

#include <string>

#include "PDFGlyphNames.h"
#include "PDFPath.h"

/// Reads a byte from the flash memory
inline uint8_t pdfFlashByte(const uint8_t* data) {
  uint8_t result;
  pdfReadFlash(&result, data, 1);
  return result;
}
/// Reads a 16 bit value from the flash memory
inline uint16_t pdfFlashWord(const uint16_t* data) {
  uint16_t result;
  pdfReadFlash(&result, data, 2);
  return result;
}

/// Index of the name in a list of zero terminated names: -1 if it is not found
inline int pdfFindName(const char* list, size_t size, const char* name) {
  const uint8_t* p = reinterpret_cast<const uint8_t*>(list);
  const uint8_t* end = p + size;
  for (int index = 0; p < end; ++index) {
    const char* n = name;
    bool same = true;
    uint8_t c;
    while (p < end && (c = pdfFlashByte(p)) != 0) {
      if (same && c != static_cast<uint8_t>(*n)) same = false;
      if (same) ++n;
      ++p;
    }
    if (same && *n == 0) return index;
    ++p;
  }
  return -1;
}

/// Name at the index
inline std::string pdfNameAt(const char* list, size_t size, int index) {
  const uint8_t* p = reinterpret_cast<const uint8_t*>(list);
  const uint8_t* end = p + size;
  for (; index > 0 && p < end; ++p) {
    if (pdfFlashByte(p) == 0) --index;
  }
  std::string result;
  for (; p < end; ++p) {
    char c = pdfFlashByte(p);
    if (c == 0) break;
    result += c;
  }
  return result;
}

/// Unicode value of a glyph name: 0 if it is not known
inline uint16_t pdfNameToUnicode(const std::string& fullName) {
  // variants like a.sc
  std::string name = fullName.substr(0, fullName.find('.'));
  if (name.empty()) return 0;
  int index = pdfFindName(pdfGlyphNames, sizeof(pdfGlyphNames) - 1, name.c_str());
  if (index >= 0) return pdfFlashWord(&pdfGlyphUnicodes[index]);
  std::string digits;
  if (name.compare(0, 3, "uni") == 0 && name.size() >= 7) {
    digits = name.substr(3, 4);  // the first character of a ligature
  } else if (name[0] == 'u' && name.size() >= 5) {
    digits = name.substr(1);
  }
  if (digits.empty()) return 0;
  char* end = nullptr;
  unsigned long value = strtoul(digits.c_str(), &end, 16);
  return *end == 0 && value <= 0xFFFF ? value : 0;
}

/// Glyph name of a unicode value
inline std::string pdfUnicodeToName(uint16_t unicode) {
  const int count = sizeof(pdfGlyphUnicodes) / sizeof(uint16_t);
  std::string result;
  for (int j = 0; j < count; ++j) {
    if (pdfFlashWord(&pdfGlyphUnicodes[j]) == unicode) {
      result = pdfNameAt(pdfGlyphNames, sizeof(pdfGlyphNames) - 1, j);
      // there can be alternative names: the standard one is needed for CFF
      if (pdfFindName(pdfCffStrings, sizeof(pdfCffStrings) - 1, result.c_str()) >= 0) {
        break;
      }
    }
  }
  return result;
}

/**
 * @brief Font with glyph outlines. The data can be in the memory or in the flash and
 * must stay valid.
 */
class PDFOutlineFont {
 public:
  /// Allows to delete subclasses
  virtual ~PDFOutlineFont() = default;
  /// Adds the outline to the path
  virtual bool outline(uint16_t glyph, const PDFMatrix& matrix, PDFPath& path) = 0;
  /// Glyph for the unicode value: 0 if it does not exist
  virtual uint16_t findUnicode(uint32_t unicode) = 0;
  /// Glyph for a character code with the encoding of the font
  virtual uint16_t findCode(uint8_t code) = 0;
  /// Glyph with the indicated name: 0 if there is none
  virtual uint16_t findName(const std::string& name) = 0;
  /// Glyph for the CID of a composite font
  virtual uint16_t findCID(uint16_t cid) { return cid; }
  /// Width for the font size 1: 0 if it is not known
  virtual float width(uint16_t) { return 0; }

  /// Opens a TrueType, OpenType or CFF font: nullptr if it is not supported
  static std::unique_ptr<PDFOutlineFont> open(const uint8_t* data, size_t size);
};

/**
 * @brief Reads numbers and protects against invalid positions
 */
class PDFFontData {
 public:
  /// The data must stay valid
  PDFFontData(const uint8_t* data = nullptr, size_t size = 0)
      : _data(data), _size(size) {}
  /// Size in bytes
  size_t size() const { return _size; }
  /// Start of the data
  const uint8_t* data() const { return _data; }
  /// Unsigned 8 bit value: 0 if the position is not valid
  uint8_t u8(size_t pos) const { return pos < _size ? pdfFlashByte(_data + pos) : 0; }
  /// Unsigned 16 bit value
  uint16_t u16(size_t pos) const { return (u8(pos) << 8) | u8(pos + 1); }
  /// Signed 16 bit value
  int16_t s16(size_t pos) const { return static_cast<int16_t>(u16(pos)); }
  /// Unsigned 32 bit value
  uint32_t u32(size_t pos) const {
    return (static_cast<uint32_t>(u16(pos)) << 16) | u16(pos + 2);
  }

  /// Table of a TrueType or OpenType file
  PDFFontData table(const char* name) const {
    uint16_t count = u16(4);
    for (uint16_t j = 0; j < count; ++j) {
      size_t pos = 12 + 16 * j;
      bool same = true;
      for (uint8_t k = 0; k < 4; ++k) same &= u8(pos + k) == static_cast<uint8_t>(name[k]);
      if (!same) continue;
      uint32_t offset = u32(pos + 8), length = u32(pos + 12);
      if (offset >= _size) break;
      if (length > _size - offset) length = _size - offset;
      return PDFFontData(_data + offset, length);
    }
    return PDFFontData();
  }

 protected:
  const uint8_t* _data;
  size_t _size;
};

/**
 * @brief The table which maps characters to glyphs
 */
class PDFCharacterMap {
 public:
  /// Selects the best tables of the cmap
  void open(const PDFFontData& data) {
    _data = data;
    uint16_t count = data.u16(2);
    for (uint16_t j = 0; j < count; ++j) {
      uint16_t platform = data.u16(4 + 8 * j), encoding = data.u16(6 + 8 * j);
      uint32_t offset = data.u32(8 + 8 * j);
      if (platform == 3 && encoding == 0) {
        _symbol = offset;
      } else if (platform == 0 || (platform == 3 && (encoding == 1 || encoding == 10))) {
        // prefer the table with all characters
        if (_unicode == 0 || data.u16(offset) == 12) _unicode = offset;
      } else if (platform == 1) {
        _mac = offset;
      }
    }
  }
  /// Glyph of a unicode character
  uint16_t findUnicode(uint32_t c) const {
    uint16_t result = find(_unicode, c);
    if (result != 0 || _mac == 0) return result;
    if (c < 0x80) return find(_mac, c);
    for (uint8_t j = 0; j < 128; ++j) {
      if (pdfFlashWord(&pdfMacRoman[j]) == c) return find(_mac, 0x80 + j);
    }
    return 0;
  }
  /// Glyph of a character in the Mac encoding
  uint16_t findMac(uint8_t c) const { return find(_mac, c); }
  /// Glyph of a character code in a symbol font
  uint16_t findSymbol(uint8_t c) const {
    uint16_t result = find(_symbol, 0xF000 + c);
    return result != 0 ? result : find(_symbol, c);
  }

 protected:
  PDFFontData _data;
  uint32_t _unicode = 0, _symbol = 0, _mac = 0;

  /// Glyph of a character in the indicated table
  uint16_t find(uint32_t table, uint32_t c) const {
    if (table == 0) return 0;
    switch (_data.u16(table)) {
      case 0:
        return c < 256 ? _data.u8(table + 6 + c) : 0;
      case 4: {
        if (c > 0xFFFF) return 0;
        uint16_t size = _data.u16(table + 6);  // number of segments * 2
        uint32_t ends = table + 14, starts = ends + size + 2, deltas = starts + size,
                 offsets = deltas + size;
        uint16_t low = 0, high = size / 2;
        while (low < high) {
          uint16_t middle = (low + high) / 2;
          if (_data.u16(ends + 2 * middle) < c) {
            low = middle + 1;
          } else {
            high = middle;
          }
        }
        if (low >= size / 2 || _data.u16(starts + 2 * low) > c) return 0;
        uint16_t offset = _data.u16(offsets + 2 * low), delta = _data.u16(deltas + 2 * low);
        if (offset == 0) return c + delta;
        uint16_t glyph = _data.u16(offsets + 2 * low + offset +
                                   2 * (c - _data.u16(starts + 2 * low)));
        return glyph == 0 ? 0 : glyph + delta;
      }
      case 6: {
        uint16_t first = _data.u16(table + 6), count = _data.u16(table + 8);
        return c >= first && c - first < count ? _data.u16(table + 10 + 2 * (c - first)) : 0;
      }
      case 12: {
        uint32_t low = 0, high = _data.u32(table + 12);
        while (low < high) {
          uint32_t middle = low + (high - low) / 2, pos = table + 16 + 12 * middle;
          if (_data.u32(pos + 4) < c) {
            low = middle + 1;
          } else if (_data.u32(pos) > c) {
            high = middle;
          } else {
            return _data.u32(pos + 8) + (c - _data.u32(pos));
          }
        }
        return 0;
      }
    }
    return 0;
  }
};

/**
 * @brief Outlines of a TrueType font (glyf table)
 */
class PDFTrueTypeFont : public PDFOutlineFont {
 public:
  /// Finds the tables of the font: false if it is not valid
  bool open(const PDFFontData& data) {
    PDFFontData head = data.table("head"), hhea = data.table("hhea");
    _glyf = data.table("glyf");
    _loca = data.table("loca");
    _hmtx = data.table("hmtx");
    _units = head.u16(18);
    _isLong = head.s16(50) != 0;
    _widths = hhea.u16(34);
    _map.open(data.table("cmap"));
    PDFFontData maxp = data.table("maxp");
    _glyphs = maxp.u16(4);
    return _glyf.size() > 0 && _loca.size() > 0 && _units > 0 && _glyphs > 0;
  }

  /// Glyph of a unicode character
  uint16_t findUnicode(uint32_t unicode) override {
    return check(_map.findUnicode(unicode));
  }
  /// Glyph of a character code
  uint16_t findCode(uint8_t code) override {
    uint16_t result = _map.findSymbol(code);
    if (result == 0) result = _map.findMac(code);
    return check(result);
  }
  /// Glyph with the indicated name: 0 if there is none
  uint16_t findName(const std::string& name) override {
    // subsets often use the glyph id as name
    if (name.size() > 1 && name[0] == 'g' && name[1] >= '0' && name[1] <= '9') {
      return check(atoi(name.c_str() + 1));
    }
    return 0;
  }
  /// Width of the glyph for the font size 1
  float width(uint16_t glyph) override {
    if (_widths == 0) return 0;
    if (glyph >= _widths) glyph = _widths - 1;
    return static_cast<float>(_hmtx.u16(4 * glyph)) / _units;
  }

  /// Adds the glyph to the path
  bool outline(uint16_t glyph, const PDFMatrix& matrix, PDFPath& path) override {
    float s = 1.0f / _units;
    _partCount = 0;
    return addGlyph(glyph, PDFMatrix(s, 0, 0, s, 0, 0).then(matrix), path, 0);
  }

 protected:
  PDFFontData _glyf, _loca, _hmtx;
  PDFCharacterMap _map;
  uint16_t _units = 0, _widths = 0, _glyphs = 0;
  bool _isLong = false;
  static constexpr uint16_t kMaxParts = 256;
  uint16_t _partCount = 0;  // parts of the current glyph on all levels

  /// Replaces glyphs which do not exist by 0
  uint16_t check(uint16_t glyph) const { return glyph < _glyphs ? glyph : 0; }

  /// Adds a simple or composite glyph
  bool addGlyph(uint16_t glyph, const PDFMatrix& m, PDFPath& path, uint8_t depth) {
    if (glyph >= _glyphs || depth > 6) return false;
    uint32_t start = _isLong ? _loca.u32(4 * glyph) : 2UL * _loca.u16(2 * glyph);
    uint32_t end = _isLong ? _loca.u32(4 * glyph + 4) : 2UL * _loca.u16(2 * glyph + 2);
    if (end <= start || start + 10 > _glyf.size()) return true;  // empty: space
    int16_t contours = _glyf.s16(start);
    if (contours < 0) {
      return addParts(start + 10, m, path, depth) && _partCount <= kMaxParts;
    }
    if (contours == 0) return true;

    uint32_t ends = start + 10;
    uint16_t points = _glyf.u16(ends + 2 * (contours - 1)) + 1;
    uint32_t flags = ends + 2 * contours;
    flags += 2 + _glyf.u16(flags);  // skip the hinting
    // find the start of the coordinates
    uint32_t pos = flags, xSize = 0;
    for (uint16_t j = 0; j < points;) {
      if (pos >= _glyf.size()) return false;
      uint8_t flag = _glyf.u8(pos++);
      uint16_t repeat = flag & 8 ? _glyf.u8(pos++) + 1 : 1;
      xSize += repeat * (flag & 2 ? 1 : flag & 16 ? 0 : 2);
      j += repeat;
    }
    uint32_t xPos = pos, yPos = pos + xSize;
    pos = flags;
    int x = 0, y = 0;
    uint8_t flag = 0;
    uint16_t repeat = 0, point = 0;
    for (int16_t contour = 0; contour < contours; ++contour) {
      uint16_t last = _glyf.u16(ends + 2 * contour);
      Contour part(path);
      for (; point <= last && point < points; ++point) {
        if (repeat == 0) {
          flag = _glyf.u8(pos++);
          repeat = flag & 8 ? _glyf.u8(pos++) + 1 : 1;
        }
        --repeat;
        if (flag & 2) {
          x += flag & 16 ? _glyf.u8(xPos) : -_glyf.u8(xPos);
          ++xPos;
        } else if (!(flag & 16)) {
          x += _glyf.s16(xPos);
          xPos += 2;
        }
        if (flag & 4) {
          y += flag & 32 ? _glyf.u8(yPos) : -_glyf.u8(yPos);
          ++yPos;
        } else if (!(flag & 32)) {
          y += _glyf.s16(yPos);
          yPos += 2;
        }
        part.add(m.apply(x, y), flag & 1);
      }
      part.end();
    }
    return true;
  }

  /**
   * @brief Converts the points of a TrueType contour
   */
  struct Contour {
    /// Adds the lines and curves to the path
    explicit Contour(PDFPath& p) : path(p) {}
    PDFPath& path;
    uint16_t count = 0;
    PDFPoint first{0, 0}, last{0, 0}, control{0, 0}, firstControl{0, 0};
    bool hasControl = false, hasFirstControl = false;

    /// Point between two points
    static PDFPoint middle(PDFPoint a, PDFPoint b) {
      return {(a.x + b.x) / 2, (a.y + b.y) / 2};
    }
    /// Adds a point of the font: on the curve or a control point
    void add(PDFPoint p, bool onCurve) {
      if (count++ == 0) {
        if (onCurve) {
          start(p);
        } else {
          firstControl = p;  // the start is not known yet
          hasFirstControl = true;
        }
        return;
      }
      if (count == 2 && hasFirstControl) {
        start(onCurve ? p : middle(firstControl, p));
        if (onCurve) return;
      }
      if (onCurve) {
        if (hasControl) {
          quad(control, p);
        } else {
          path.lineTo(p);
          last = p;
        }
        hasControl = false;
      } else {
        if (hasControl) quad(control, middle(control, p));
        control = p;
        hasControl = true;
      }
    }
    /// Closes the contour
    void end() {
      if (count < 2) return;
      if (hasFirstControl) {
        if (hasControl) quad(control, middle(control, firstControl));
        quad(firstControl, first);
      } else if (hasControl) {
        quad(control, first);
      }
      path.close();
    }
    /// Starts the contour
    void start(PDFPoint p) {
      first = last = p;
      path.moveTo(p);
    }
    /// Adds a quadratic curve
    void quad(PDFPoint c, PDFPoint p) {
      path.curveTo({last.x + (c.x - last.x) * 2 / 3, last.y + (c.y - last.y) * 2 / 3},
                   {p.x + (c.x - p.x) * 2 / 3, p.y + (c.y - p.y) * 2 / 3}, p);
      last = p;
    }
  };

  /// Adds the parts of a composite glyph
  bool addParts(uint32_t pos, const PDFMatrix& m, PDFPath& path, uint8_t depth) {
    uint16_t flags;
    uint8_t count = 0;
    do {
      flags = _glyf.u16(pos);
      uint16_t glyph = _glyf.u16(pos + 2);
      pos += 4;
      PDFMatrix part;
      if (flags & 1) {
        part.e = _glyf.s16(pos);
        part.f = _glyf.s16(pos + 2);
        pos += 4;
      } else {
        part.e = static_cast<int8_t>(_glyf.u8(pos));
        part.f = static_cast<int8_t>(_glyf.u8(pos + 1));
        pos += 2;
      }
      if (!(flags & 2)) part.e = part.f = 0;  // positioned by points: rare
      const float unit = 1 / 16384.0f;
      if (flags & 8) {
        part.a = part.d = _glyf.s16(pos) * unit;
        pos += 2;
      } else if (flags & 0x40) {
        part.a = _glyf.s16(pos) * unit;
        part.d = _glyf.s16(pos + 2) * unit;
        pos += 4;
      } else if (flags & 0x80) {
        part.a = _glyf.s16(pos) * unit;
        part.b = _glyf.s16(pos + 2) * unit;
        part.c = _glyf.s16(pos + 4) * unit;
        part.d = _glyf.s16(pos + 6) * unit;
        pos += 8;
      }
      if (++_partCount > kMaxParts) return false;  // e.g. contains itself
      addGlyph(glyph, part.then(m), path, depth + 1);
    } while ((flags & 0x20) && pos < _glyf.size() && ++count < 64);
    return true;
  }
};

/**
 * @brief Compact Font Format with Type 2 outlines
 */
class PDFCffFont : public PDFOutlineFont {
 public:
  /// Reads the structure of the font: false if it is not valid
  bool open(const PDFFontData& data, const PDFFontData& cmap = PDFFontData()) {
    _data = data;
    if (cmap.size() > 0) _map.open(cmap);
    if (data.u8(0) != 1) return false;
    Index names = index(data.u8(2));
    Index tops = index(names.end);
    _strings = index(tops.end);
    _globals = index(_strings.end);
    if (tops.count == 0) return false;
    uint32_t start = item(tops, 0), end = item(tops, 1);
    float v[6];
    if (find(start, end, 17, v) < 1) return false;
    _glyphs = index(static_cast<uint32_t>(v[0]));
    if (find(start, end, 15, v) == 1) _charset = v[0];
    if (find(start, end, 16, v) == 1) _encoding = v[0];
    bool hasMatrix = readMatrix(start, end, _matrix);
    if (find(start, end, 0x0C1E, v) >= 1) {
      _isCID = true;
      if (find(start, end, 0x0C24, v) < 1) return false;
      _fonts = index(static_cast<uint32_t>(v[0]));
      if (find(start, end, 0x0C25, v) == 1) _select = v[0];
      if (!hasMatrix && _fonts.count > 0) {
        // often it is only defined in the parts
        PDFMatrix part;
        if (readMatrix(item(_fonts, 0), item(_fonts, 1), part)) _matrix = part;
      }
    } else {
      _locals = subroutines(start, end);
    }
    return _glyphs.count > 0;
  }

  /// True if the glyphs are selected by a CID
  bool isCID() const { return _isCID; }

  /// Glyph of a unicode character
  uint16_t findUnicode(uint32_t unicode) override {
    uint16_t result = _map.findUnicode(unicode);
    if (result != 0 || _isCID || unicode > 0xFFFF) return result;
    return findName(pdfUnicodeToName(unicode));
  }

  /// Glyph with the indicated name: 0 if there is none
  uint16_t findName(const std::string& name) override {
    if (_isCID || name.empty()) return 0;
    int id = pdfFindName(pdfCffStrings, sizeof(pdfCffStrings) - 1, name.c_str());
    for (uint32_t j = 0; id < 0 && j < _strings.count; ++j) {
      uint32_t start = item(_strings, j), end = item(_strings, j + 1);
      if (end - start != name.size()) continue;
      bool same = true;
      for (size_t k = 0; same && k < name.size(); ++k) {
        same = _data.u8(start + k) == static_cast<uint8_t>(name[k]);
      }
      if (same) id = 391 + j;
    }
    return id > 0 ? findString(id) : 0;
  }

  /// Glyph of a CID
  uint16_t findCID(uint16_t cid) override { return _isCID ? findString(cid) : cid; }

  /// Glyph of a character code in the encoding of the font
  uint16_t findCode(uint8_t code) override {
    if (_encoding == 0) return findString(pdfFlashByte(&pdfStandardEncoding[code]));
    if (_encoding == 1) return 0;
    uint8_t format = _data.u8(_encoding), count = _data.u8(_encoding + 1);
    uint32_t pos = _encoding + 2;
    uint16_t result = 0;
    if ((format & 0x7F) == 0) {
      for (uint16_t j = 0; j < count; ++j) {
        if (_data.u8(pos + j) == code) result = j + 1;
      }
      pos += count;
    } else {
      uint16_t glyph = 1;
      for (uint16_t j = 0; j < count; ++j, pos += 2) {
        uint8_t first = _data.u8(pos), left = _data.u8(pos + 1);
        if (code >= first && code <= first + left) result = glyph + code - first;
        glyph += left + 1;
      }
    }
    if (result == 0 && (format & 0x80)) {
      count = _data.u8(pos++);
      for (uint16_t j = 0; j < count; ++j, pos += 3) {
        if (_data.u8(pos) == code) return findString(_data.u16(pos + 1));
      }
    }
    return result;
  }

  /// Adds the glyph to the path
  bool outline(uint16_t glyph, const PDFMatrix& matrix, PDFPath& path) override {
    if (glyph >= _glyphs.count) return false;
    Index locals = _locals;
    if (_isCID) {
      uint8_t part = selectFont(glyph);
      if (part < _fonts.count) {
        locals = subroutines(item(_fonts, part), item(_fonts, part + 1));
      }
    }
    Interpreter interpreter(*this, locals, _matrix.then(matrix), path);
    interpreter.run(item(_glyphs, glyph), item(_glyphs, glyph + 1), 0);
    interpreter.close();
    return !interpreter.failed;
  }

 protected:
  /**
   * @brief Position of an INDEX structure: a list of objects with variable size
   */
  struct Index {
    uint32_t count = 0;
    uint8_t size = 1;      // of the offsets
    uint32_t offsets = 0;  // position
    uint32_t data = 0;
    uint32_t end = 0;
  };

  PDFFontData _data;
  PDFCharacterMap _map;
  Index _strings, _globals, _glyphs, _fonts, _locals;
  uint32_t _charset = 0, _encoding = 0, _select = 0;
  bool _isCID = false;
  PDFMatrix _matrix{0.001f, 0, 0, 0.001f, 0, 0};

  /// Offset of an INDEX entry
  uint32_t offset(const Index& index, uint32_t n) const {
    uint32_t result = 0;
    for (uint8_t j = 0; j < index.size; ++j) {
      result = (result << 8) | _data.u8(index.offsets + n * index.size + j);
    }
    return result;
  }
  /// Reads the header of an INDEX
  Index index(uint32_t pos) const {
    Index result;
    result.count = _data.u16(pos);
    result.end = pos + 2;
    if (result.count == 0) return result;
    result.size = _data.u8(pos + 2);
    if (result.size < 1 || result.size > 4) {
      result.count = 0;
      return result;
    }
    result.offsets = pos + 3;
    result.data = result.offsets + (result.count + 1) * result.size - 1;
    result.end = result.data + offset(result, result.count);
    return result;
  }
  /// Position of an INDEX entry
  uint32_t item(const Index& index, uint32_t n) const {
    if (n > index.count) return 0;
    uint32_t result = index.data + offset(index, n);
    return result < _data.size() ? result : _data.size();
  }

  /// Finds the values of an operator in a dictionary: returns their number
  int find(uint32_t pos, uint32_t end, uint16_t wanted, float* values) const {
    float stack[48];
    int count = 0;
    while (pos < end) {
      uint8_t c = _data.u8(pos++);
      if (c <= 21) {
        uint16_t op = c == 12 ? 0x0C00 | _data.u8(pos++) : c;
        if (op == wanted) {
          for (int j = 0; j < count && j < 6; ++j) values[j] = stack[j];
          return count;
        }
        count = 0;
        continue;
      }
      float value = 0;
      if (c == 28) {
        value = _data.s16(pos);
        pos += 2;
      } else if (c == 29) {
        value = static_cast<int32_t>(_data.u32(pos));
        pos += 4;
      } else if (c == 30) {
        std::string text;
        for (bool isEnd = false; !isEnd && pos < end;) {
          uint8_t b = _data.u8(pos++);
          for (uint8_t n : {static_cast<uint8_t>(b >> 4), static_cast<uint8_t>(b & 15)}) {
            if (n == 15) {
              isEnd = true;
              break;
            }
            if (n < 10) text += static_cast<char>('0' + n);
            if (n == 10) text += '.';
            if (n == 11) text += 'E';
            if (n == 12) text += "E-";
            if (n == 14) text += '-';
          }
        }
        value = strtof(text.c_str(), nullptr);
      } else if (c >= 32 && c <= 246) {
        value = c - 139;
      } else if (c >= 247 && c <= 250) {
        value = (c - 247) * 256 + _data.u8(pos++) + 108;
      } else if (c >= 251 && c <= 254) {
        value = -(c - 251) * 256 - _data.u8(pos++) - 108;
      }
      if (count < 48) stack[count++] = value;
    }
    return 0;
  }

  /// Reads the font matrix of a dictionary
  bool readMatrix(uint32_t start, uint32_t end, PDFMatrix& result) const {
    float v[6];
    if (find(start, end, 0x0C07, v) != 6) return false;
    PDFMatrix matrix(v[0], v[1], v[2], v[3], v[4], v[5]);
    if (!matrix.isValid()) return false;
    result = matrix;
    return true;
  }

  /// Finds the local subroutines of a private dictionary
  Index subroutines(uint32_t start, uint32_t end) const {
    float v[6];
    if (find(start, end, 18, v) != 2) return Index();
    uint32_t size = v[0], pos = v[1];
    if (find(pos, pos + size, 19, v) != 1) return Index();
    return index(pos + static_cast<uint32_t>(v[0]));
  }

  /// Number of the sub font which contains the glyph
  uint8_t selectFont(uint16_t glyph) const {
    if (_select == 0) return 0;
    if (_data.u8(_select) == 0) return _data.u8(_select + 1 + glyph);
    uint16_t ranges = _data.u16(_select + 1);
    for (uint16_t j = 0; j < ranges; ++j) {
      uint32_t pos = _select + 3 + 3 * j;
      if (glyph < _data.u16(pos + 3)) return _data.u8(pos + 2);
    }
    return 0;
  }

  /// Glyph for the string id or CID
  uint16_t findString(uint16_t id) const {
    if (id == 0) return 0;
    if (_charset <= 2) return id < _glyphs.count ? id : 0;
    uint8_t format = _data.u8(_charset);
    uint32_t pos = _charset + 1;
    if (format == 0) {
      for (uint32_t glyph = 1; glyph < _glyphs.count; ++glyph, pos += 2) {
        if (_data.u16(pos) == id) return glyph;
      }
      return 0;
    }
    for (uint32_t glyph = 1; glyph < _glyphs.count;) {
      uint16_t first = _data.u16(pos);
      uint16_t left = format == 1 ? _data.u8(pos + 2) : _data.u16(pos + 2);
      pos += format == 1 ? 3 : 4;
      if (id >= first && id - first <= left) return glyph + id - first;
      glyph += left + 1UL;
    }
    return 0;
  }

  /**
   * @brief Executes the Type 2 instructions of a glyph
   */
  struct Interpreter {
    /// Paints a glyph with the indicated subroutines
    Interpreter(PDFCffFont& f, const Index& l, const PDFMatrix& m, PDFPath& p)
        : font(f), locals(l), matrix(m), path(p) {}
    PDFCffFont& font;
    const Index& locals;
    PDFMatrix matrix;
    PDFPath& path;
    float stack[48];
    int count = 0;
    float x = 0, y = 0;
    uint16_t hints = 0;
    uint32_t steps = 0;
    bool hasWidth = false, isOpen = false, isEnd = false, failed = false;
    bool isAccent = false;  // the parts can not be accented characters

    /// Closes the current contour
    void close() {
      if (isOpen) path.close();
      isOpen = false;
    }
    /// Starts a contour: relative to the current position
    void move(float dx, float dy) {
      close();
      x += dx;
      y += dy;
      path.moveTo(matrix.apply(x, y));
      isOpen = true;
    }
    /// Adds a line: relative to the current position
    void line(float dx, float dy) {
      x += dx;
      y += dy;
      path.lineTo(matrix.apply(x, y));
    }
    /// Adds a curve: relative to the current position
    void curve(float x1, float y1, float x2, float y2, float x3, float y3) {
      x1 += x;
      y1 += y;
      x2 += x1;
      y2 += y1;
      x = x2 + x3;
      y = y2 + y3;
      path.curveTo(matrix.apply(x1, y1), matrix.apply(x2, y2), matrix.apply(x, y));
    }
    /// The first operator can have the width as additional value
    int first(int expected) {
      int start = !hasWidth && count > expected ? 1 : 0;
      hasWidth = true;
      return start;
    }
    /// Counts the hints: they are not used
    void hint() {
      if (!hasWidth) hasWidth = true;
      hints += count / 2;
      count = 0;
    }
    /// Executes a subroutine
    void call(const Index& index, uint8_t depth) {
      if (count == 0) return;
      int n = static_cast<int>(stack[--count]) +
              (index.count < 1240 ? 107 : index.count < 33900 ? 1131 : 32768);
      if (n >= 0 && n < static_cast<int>(index.count)) {
        run(font.item(index, n), font.item(index, n + 1), depth + 1);
      }
    }

    /// Executes the commands of the glyph
    void run(uint32_t pos, uint32_t end, uint8_t depth) {
      const PDFFontData& data = font._data;
      if (depth > 10) failed = true;
      while (pos < end && !isEnd && !failed) {
        if (++steps > 200000) failed = true;
        uint8_t c = data.u8(pos++);
        if (c >= 32 || c == 28) {
          float value;
          if (c == 28) {
            value = data.s16(pos);
            pos += 2;
          } else if (c <= 246) {
            value = c - 139;
          } else if (c <= 250) {
            value = (c - 247) * 256 + data.u8(pos++) + 108;
          } else if (c <= 254) {
            value = -(c - 251) * 256 - data.u8(pos++) - 108;
          } else {
            value = static_cast<int32_t>(data.u32(pos)) / 65536.0f;
            pos += 4;
          }
          if (count < 48) stack[count++] = value;
          continue;
        }
        const float* s = stack;
        int j = 0;
        switch (c) {
          case 1:   // hstem
          case 3:   // vstem
          case 18:  // hstemhm
          case 23:  // vstemhm
            hint();
            break;
          case 19:  // hintmask
          case 20:  // cntrmask
            hint();
            pos += (hints + 7) / 8;
            break;
          case 21:  // rmoveto
            j = first(2);
            if (count >= j + 2) move(s[j], s[j + 1]);
            break;
          case 22:  // hmoveto
            j = first(1);
            if (count >= j + 1) move(s[j], 0);
            break;
          case 4:  // vmoveto
            j = first(1);
            if (count >= j + 1) move(0, s[j]);
            break;
          case 5:  // rlineto
            for (; j + 1 < count; j += 2) line(s[j], s[j + 1]);
            break;
          case 6:  // hlineto
          case 7:  // vlineto
            for (bool horizontal = c == 6; j < count; ++j, horizontal = !horizontal) {
              line(horizontal ? s[j] : 0, horizontal ? 0 : s[j]);
            }
            break;
          case 8:  // rrcurveto
            for (; j + 5 < count; j += 6) curves(s + j);
            break;
          case 24:  // rcurveline
            for (; j + 7 < count; j += 6) curves(s + j);
            if (j + 1 < count) line(s[j], s[j + 1]);
            break;
          case 25:  // rlinecurve
            for (; j + 7 < count; j += 2) line(s[j], s[j + 1]);
            if (j + 5 < count) curves(s + j);
            break;
          case 26: {  // vvcurveto
            float dx = count & 1 ? s[j++] : 0;
            for (; j + 3 < count; j += 4) {
              curve(dx, s[j], s[j + 1], s[j + 2], 0, s[j + 3]);
              dx = 0;
            }
            break;
          }
          case 27: {  // hhcurveto
            float dy = count & 1 ? s[j++] : 0;
            for (; j + 3 < count; j += 4) {
              curve(s[j], dy, s[j + 1], s[j + 2], s[j + 3], 0);
              dy = 0;
            }
            break;
          }
          case 30:  // vhcurveto
          case 31:  // hvcurveto
            for (bool horizontal = c == 31; j + 3 < count;
                 j += 4, horizontal = !horizontal) {
              float extra = count - j == 5 ? s[j + 4] : 0;
              if (horizontal) {
                curve(s[j], 0, s[j + 1], s[j + 2], extra, s[j + 3]);
              } else {
                curve(0, s[j], s[j + 1], s[j + 2], s[j + 3], extra);
              }
            }
            break;
          case 10:  // callsubr
            call(locals, depth);
            continue;  // keeps the values
          case 29:     // callgsubr
            call(font._globals, depth);
            continue;
          case 11:  // return
            return;
          case 14:  // endchar
            j = first(count >= 4 ? 4 : 0);
            if (count >= j + 4) accent(s + j, depth);
            isEnd = true;
            break;
          case 12:
            flex(data.u8(pos++));
            break;
        }
        count = 0;
      }
    }

    /// Adds a curve with 6 parameters
    void curves(const float* s) { curve(s[0], s[1], s[2], s[3], s[4], s[5]); }

    /// Executes the flex commands: 2 curves
    void flex(uint8_t op) {
      const float* s = stack;
      if (op == 35 && count >= 12) {  // flex
        curves(s);
        curves(s + 6);
      } else if (op == 34 && count >= 7) {  // hflex
        curve(s[0], 0, s[1], s[2], s[3], 0);
        curve(s[4], 0, s[5], -s[2], s[6], 0);
      } else if (op == 36 && count >= 9) {  // hflex1
        curve(s[0], s[1], s[2], s[3], s[4], 0);
        curve(s[5], 0, s[6], s[7], s[8], -(s[1] + s[3] + s[7]));
      } else if (op == 37 && count >= 11) {  // flex1
        float dx = s[0] + s[2] + s[4] + s[6] + s[8];
        float dy = s[1] + s[3] + s[5] + s[7] + s[9];
        curves(s);
        if (fabsf(dx) > fabsf(dy)) {
          curve(s[6], s[7], s[8], s[9], s[10], -dy);
        } else {
          curve(s[6], s[7], s[8], s[9], -dx, s[10]);
        }
      }
    }

    /// Character which consists of 2 others
    void accent(const float* s, uint8_t depth) {
      if (isAccent) return;
      isAccent = true;
      float dx = s[0], dy = s[1];
      uint8_t codes[2] = {static_cast<uint8_t>(s[2]), static_cast<uint8_t>(s[3])};
      for (uint8_t k = 0; k < 2; ++k) {
        uint16_t glyph = font.findString(pdfFlashByte(&pdfStandardEncoding[codes[k]]));
        close();
        x = k == 0 ? 0 : dx;
        y = k == 0 ? 0 : dy;
        count = hints = 0;
        hasWidth = isEnd = false;
        run(font.item(font._glyphs, glyph), font.item(font._glyphs, glyph + 1), depth + 1);
      }
    }
  };
};

/// Detects the format of the font
inline std::unique_ptr<PDFOutlineFont> PDFOutlineFont::open(const uint8_t* data,
                                                            size_t size) {
  std::unique_ptr<PDFOutlineFont> result;
  PDFFontData font(data, size);
  uint32_t type = font.u32(0);
  if (type == 0x00010000 || type == 0x74727565 || type == 0x4F54544F) {
    PDFFontData cff = font.table("CFF ");
    if (cff.size() > 0) {
      PDFCffFont* outline = new PDFCffFont();
      result.reset(outline);
      if (!outline->open(cff, font.table("cmap"))) result.reset();
    } else {
      PDFTrueTypeFont* outline = new PDFTrueTypeFont();
      result.reset(outline);
      if (!outline->open(font)) result.reset();
    }
  } else if (font.u8(0) == 1 && font.u8(1) == 0) {
    PDFCffFont* outline = new PDFCffFont();
    result.reset(outline);
    if (!outline->open(font)) result.reset();
  }
  return result;
}
