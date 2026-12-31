/**
 * @file PDFRenderFont.h
 * @brief Fonts of the document: encodings, widths and glyphs
 */
#pragma once

#include <algorithm>

#include "../PDFText.h"
#include "PDFColorSpace.h"
#include "PDFOutlineFont.h"

/// The built-in fonts for documents without embedded fonts. 2: all fonts (110 KB
/// flash), 1: only sans-serif (22 KB), 0: none
#ifndef TINYPDF_BUILTIN_FONTS
#define TINYPDF_BUILTIN_FONTS 2
#endif

#if TINYPDF_BUILTIN_FONTS >= 1
#include "../Fonts/PDFFontSans.h"
#endif
#if TINYPDF_BUILTIN_FONTS >= 2
#include "../Fonts/PDFFontMono.h"
#include "../Fonts/PDFFontSansBold.h"
#include "../Fonts/PDFFontSerif.h"
#include "../Fonts/PDFFontSerifBold.h"
#endif

/**
 * @brief Font of a document: maps the character codes to outlines, widths and unicode
 */
class PDFRenderFont {
 public:
  bool isComposite = false;  ///< Type0: 2 bytes per character
  bool isType3 = false;
  bool isBold = false, isItalic = false, isSerif = false, isFixed = false;
  bool isBoldBuiltIn = false;  ///< the built-in font is already bold
  bool isSymbolic = false;
  std::unique_ptr<PDFOutlineFont> embedded;
  std::unique_ptr<PDFOutlineFont> builtIn;
  // Type 3: glyphs are defined by drawing instructions
  PDFValue procedures, resources;
  PDFMatrix matrix;
  float height = 1;  ///< Type 3: height of the font for the size 1

  /// Memory for the embedded font
  size_t memory() const { return _data.size(); }

  /// maxMemory: limit for the embedded font. isTooBig is set if this is not
  /// sufficient.
  void load(PDFObjectReader& objects, const PDFValue& font, size_t maxMemory,
            PDFWarningLog& warnings, bool& isTooBig) {
    const std::string type = objects.get(font, "Subtype").text;
    isComposite = type == "Type0";
    isType3 = type == "Type3";
    PDFValue base = font;
    if (isComposite) base = objects.at(objects.get(font, "DescendantFonts"), 0);
    std::string name = objects.get(font, "BaseFont").text;
    if (name.size() > 7 && name[6] == '+') name = name.substr(7);
    PDFValue descriptor = objects.get(base, "FontDescriptor");
    loadStyle(objects, name, descriptor);
    loadUnicodes(objects, font);

    if (isType3) {
      procedures = objects.get(font, "CharProcs");
      resources = objects.get(font, "Resources");
      PDFValue m = objects.get(font, "FontMatrix");
      matrix = PDFMatrix(0.001f, 0, 0, 0.001f, 0, 0);
      if (m.size() == 6) {
        matrix = PDFMatrix(m.at(0).number(), m.at(1).number(), m.at(2).number(),
                           m.at(3).number(), m.at(4).number(), m.at(5).number());
      }
    } else {
      loadOutlines(objects, descriptor, maxMemory, warnings, isTooBig);
    }
    if (isComposite) {
      loadCompositeWidths(objects, base);
      PDFValue map = objects.get(base, "CIDToGIDMap");
      if (map.isStream() && embedded) loadGlyphMap(objects, map);
      const PDFValue encoding = objects.get(font, "Encoding");
      if (!encoding.isName("Identity-H") && !encoding.isName("Identity-V")) {
        warnings.add(PDFWarningGlyph, F("character map not supported"));
      }
    } else {
      loadEncoding(objects, font, name);
      loadWidths(objects, font, descriptor, name);
    }
    if (isType3) loadHeight(objects, font);
    if (!embedded && !isType3) openBuiltIn();
  }

  /// Width for the font size 1. The unit of Type 3 fonts is defined by the matrix.
  float width(uint16_t code) const {
    float result = _defaultWidth;
    if (isComposite) {
      auto it = std::upper_bound(
          _ranges.begin(), _ranges.end(), code,
          [](uint16_t value, const Range& range) { return value < range.first; });
      if (it != _ranges.begin() && code <= (it - 1)->last) result = (it - 1)->width;
    } else if (code >= _firstChar && code - _firstChar < static_cast<int>(_widths.size())) {
      result = _widths[code - _firstChar];
    }
    return isType3 ? result * matrix.a : result / 1000;
  }

  /// Unicode of a character code: 0 if it is not known
  uint32_t unicode(uint16_t code) const {
    auto it = std::lower_bound(
        _map.begin(), _map.end(), code,
        [](const Mapping& mapping, uint16_t value) { return mapping.code < value; });
    if (it != _map.end() && it->code == code) {
      return isSurrogate(it->unicode) ? _others[it->unicode - 0xD800] : it->unicode;
    }
    return isComposite || code > 255 ? 0 : _unicodes[code];
  }

  /// Name of the glyph, if it is defined in the document
  const std::string& glyphName(uint8_t code) const {
    static const std::string none;
    for (const Name& name : _names) {
      if (name.code == code) return name.text;
    }
    return none;
  }

  /// Glyph in the embedded font
  uint16_t glyph(uint16_t code) {
    if (isComposite) {
      if (_glyphMap.size() > 0) {
        size_t pos = 2UL * code;
        return pos + 1 < _glyphMap.size() ? (_glyphMap[pos] << 8) | _glyphMap[pos + 1] : 0;
      }
      return embedded->findCID(code);
    }
    if (_glyphs.empty()) _glyphs.assign(256, 0xFFFF);
    uint16_t& result = _glyphs[code & 0xFF];
    if (result == 0xFFFF) result = findGlyph(code);
    return result;
  }

 protected:
  /**
   * @brief Character codes with the same width
   */
  struct Range {
    uint16_t first, last;
    float width;
  };
  /**
   * @brief Unicode of a character code
   */
  struct Mapping {
    uint16_t code;
    uint16_t unicode;  // 0xD800 + index: the value is in _others
  };
  /**
   * @brief Glyph name of a character code
   */
  struct Name {
    uint8_t code;
    std::string text;
  };

  PDFBuffer _data;  // the embedded font
  PDFBuffer _glyphMap;
  std::vector<Mapping> _map;
  std::vector<uint32_t> _others;  // values which need more than 16 bits
  std::vector<uint16_t> _unicodes;
  std::vector<Name> _names;
  std::vector<uint16_t> _glyphs;
  std::vector<float> _widths;
  std::vector<Range> _ranges;
  int _firstChar = 0;
  float _defaultWidth = 0;
  bool _hasEncoding = false;

  /// First or second half of a character with more than 16 bits
  static bool isSurrogate(uint32_t c) { return c >= 0xD800 && c <= 0xDFFF; }

  /// The glyphs of a Type 3 font can have any size: the usual unit is 1/1000
  void loadHeight(PDFObjectReader& objects, const PDFValue& font) {
    const float unit = sqrtf(matrix.c * matrix.c + matrix.d * matrix.d);
    if (unit >= 0.0005f && unit <= 0.002f) return;
    PDFValue box = objects.get(font, "FontBBox");
    float size = fabsf(objects.at(box, 3).number() - objects.at(box, 1).number());
    if (size == 0) {
      for (float width : _widths) size = fmaxf(size, fabsf(width));
    }
    if (size > 0 && unit > 0) height = size * unit;
  }

  /// Checks if the text contains the part
  static bool contains(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
  }

  /// Determines the style from the name and the flags
  void loadStyle(PDFObjectReader& objects, const std::string& name,
                 const PDFValue& descriptor) {
    int32_t flags = objects.get(descriptor, "Flags").asInt();
    isFixed = (flags & 1) || contains(name, "Courier") || contains(name, "Mono");
    isSerif = (flags & 2) || contains(name, "Times") || contains(name, "Serif") ||
              contains(name, "Roman");
    if (contains(name, "Sans") || contains(name, "Arial") || contains(name, "Helvetica")) {
      isSerif = false;
    }
    isSymbolic = (flags & 4) != 0 && (flags & 32) == 0;
    isItalic = (flags & 64) || contains(name, "Italic") || contains(name, "Oblique");
    isBold = (flags & 0x40000) || contains(name, "Bold") ||
             objects.get(descriptor, "FontWeight").asInt() >= 600;
  }

  /// Loads the embedded font
  void loadOutlines(PDFObjectReader& objects, const PDFValue& descriptor, size_t maxMemory,
                    PDFWarningLog& warnings, bool& isTooBig) {
    PDFValue file = objects.get(descriptor, "FontFile2");
    if (file.isNull()) file = objects.get(descriptor, "FontFile3");
    if (file.isStream()) {
      if (objects.loadStream(file, _data, maxMemory)) {
        embedded = PDFOutlineFont::open(_data.data(), _data.size());
      } else {
        isTooBig = true;  // reported by the caller, if it can not free any memory
      }
      if (!embedded) _data.allocate(0);
    }
    const bool hasFile =
        file.isStream() || !objects.get(descriptor, "FontFile").isNull();
    if (hasFile && !embedded && !isTooBig) {
      warnings.add(PDFWarningFont, F("embedded font not supported: replaced"));
    }
  }

  /// Selects the built-in font with the most similar style
  void openBuiltIn() {
#if TINYPDF_BUILTIN_FONTS >= 1
    const uint8_t* data = pdfFontSans;
    size_t size = sizeof(pdfFontSans);
#if TINYPDF_BUILTIN_FONTS >= 2
    if (isFixed) {
      data = pdfFontMono;
      size = sizeof(pdfFontMono);
    } else if (isSerif) {
      data = isBold ? pdfFontSerifBold : pdfFontSerif;
      size = isBold ? sizeof(pdfFontSerifBold) : sizeof(pdfFontSerif);
      isBoldBuiltIn = isBold;
    } else if (isBold) {
      data = pdfFontSansBold;
      size = sizeof(pdfFontSansBold);
      isBoldBuiltIn = true;
    }
#endif
    builtIn = PDFOutlineFont::open(data, size);
#endif
  }

  /// Encoding of the standard font Symbol
  static uint16_t symbolToUnicode(uint8_t code) {
    static const uint16_t letters[52] PROGMEM = {
        0x391, 0x392, 0x3A7, 0x394, 0x395, 0x3A6, 0x393, 0x397, 0x399, 0x3D1, 0x39A,
        0x39B, 0x39C, 0x39D, 0x39F, 0x3A0, 0x398, 0x3A1, 0x3A3, 0x3A4, 0x3A5, 0x3C2,
        0x3A9, 0x39E, 0x3A8, 0x396, 0x3B1, 0x3B2, 0x3C7, 0x3B4, 0x3B5, 0x3C6, 0x3B3,
        0x3B7, 0x3B9, 0x3D5, 0x3BA, 0x3BB, 0x3BC, 0x3BD, 0x3BF, 0x3C0, 0x3B8, 0x3C1,
        0x3C3, 0x3C4, 0x3C5, 0x3D6, 0x3C9, 0x3BE, 0x3C8, 0x3B6};
    if (code >= 'A' && code <= 'Z') return pdfFlashWord(&letters[code - 'A']);
    if (code >= 'a' && code <= 'z') return pdfFlashWord(&letters[code - 'a' + 26]);
    switch (code) {
      case 0x2D:
        return 0x2212;
      case 0xA3:
        return 0x2264;
      case 0xA5:
        return 0x221E;
      case 0xAC:
        return 0x2190;
      case 0xAE:
        return 0x2192;
      case 0xB0:
        return 0xB0;
      case 0xB1:
        return 0xB1;
      case 0xB3:
        return 0x2265;
      case 0xB4:
        return 0xD7;
      case 0xB7:
        return 0x2022;
      case 0xB9:
        return 0x2260;
      case 0xBB:
        return 0x2248;
      case 0xD6:
        return 0x221A;
      case 0xE5:
        return 0x2211;
      case 0xF2:
        return 0x222B;
    }
    return code < 0x40 ? code : 0;
  }

  /// Converts a character of the standard encoding
  static uint16_t standardToUnicode(uint8_t code) {
    if (code >= 0x20 && code < 0x7F && code != 0x27 && code != 0x60) return code;
    uint8_t id = pdfFlashByte(&pdfStandardEncoding[code]);
    if (id == 0) return 0;
    return pdfNameToUnicode(pdfNameAt(pdfCffStrings, sizeof(pdfCffStrings) - 1, id));
  }

  /// Converts a character of the Windows encoding
  static uint16_t winToUnicode(uint8_t code) {
    if (code < 0x80 || code >= 0xA0) return code;
    uint16_t result = pdfFlashWord(&pdfWinAnsi[code - 0x80]);
    return result != 0 ? result : 0x2022;
  }

  /// Reads the encoding of a simple font
  void loadEncoding(PDFObjectReader& objects, const PDFValue& font, const std::string& name) {
    PDFValue encoding = objects.get(font, "Encoding");
    std::string base =
        encoding.isName() ? encoding.text : objects.get(encoding, "BaseEncoding").text;
    const bool isSymbolFont = name.compare(0, 6, "Symbol") == 0;
    _hasEncoding = !base.empty();
    _unicodes.resize(256);
    for (uint16_t code = 0; code < 256; ++code) {
      uint16_t unicode;
      if (base == "WinAnsiEncoding") {
        unicode = winToUnicode(code);
      } else if (base == "MacRomanEncoding") {
        unicode = code < 0x80 ? code : pdfFlashWord(&pdfMacRoman[code - 0x80]);
      } else if (isSymbolFont) {
        unicode = symbolToUnicode(code);
      } else if (embedded || contains(name, "Dingbats")) {
        unicode = isSymbolic || !embedded ? 0 : standardToUnicode(code);
      } else {
        unicode = standardToUnicode(code);
      }
      _unicodes[code] = unicode < 0x20 ? 0 : unicode;
    }
    PDFValue differences = objects.get(encoding, "Differences");
    uint16_t code = 0;
    for (size_t j = 0; j < differences.size(); ++j) {
      PDFValue value = objects.at(differences, j);
      if (value.isInt()) {
        code = value.integer;
      } else if (value.isName() && code < 256) {
        _names.push_back({static_cast<uint8_t>(code), value.text});
        _unicodes[code] = pdfNameToUnicode(value.text);
        ++code;
      }
    }
  }

  /// Finds the glyph of a character code in the embedded font
  uint16_t findGlyph(uint8_t code) {
    uint16_t result = 0;
    const std::string& name = glyphName(code);
    if (!name.empty()) {
      result = embedded->findName(name);
      if (result == 0 && _unicodes[code] != 0) {
        result = embedded->findUnicode(_unicodes[code]);
      }
      if (result != 0 || name == ".notdef") return result;
    }
    if (_hasEncoding && !isSymbolic && _unicodes[code] != 0) {
      result = embedded->findUnicode(_unicodes[code]);
    }
    if (result == 0) result = embedded->findCode(code);
    if (result == 0 && _unicodes[code] != 0) {
      result = embedded->findUnicode(_unicodes[code]);
    }
    // incomplete tables of some programs
    if (result == 0 && code >= 0x20) result = embedded->findUnicode(winToUnicode(code));
    return result;
  }

  /// Reads the widths of a simple font
  void loadWidths(PDFObjectReader& objects, const PDFValue& font, const PDFValue& descriptor,
                  const std::string& name) {
    PDFValue widths = objects.get(font, "Widths");
    _firstChar = objects.get(font, "FirstChar").asInt();
    _defaultWidth = objects.get(descriptor, "MissingWidth").number(0);
    if (widths.isArray()) {
      _widths.reserve(widths.size());
      for (size_t j = 0; j < widths.size() && j < 256; ++j) {
        _widths.push_back(objects.at(widths, j).number());
      }
      return;
    }
    // the standard fonts do not need any widths
    const bool symbol = name.compare(0, 6, "Symbol") == 0;
    PDFFont standard = isFixed            ? PDFFont::Courier
                       : isSerif || symbol ? (isBold ? (isItalic ? PDFFont::TimesBoldItalic
                                                                 : PDFFont::TimesBold)
                                              : isItalic ? PDFFont::TimesItalic
                                                         : PDFFont::Times)
                       : isBold ? PDFFont::HelveticaBold
                                : PDFFont::Helvetica;
    _firstChar = 0;
    _widths.resize(256);
    for (uint16_t code = 0; code < 256; ++code) {
      uint16_t unicode = _unicodes[code];
      _widths[code] = unicode == 0 ? 0 : pdfCharWidth(standard, pdfToWinAnsi(unicode));
    }
  }

  /// Defines the width of multiple character codes
  void addRange(uint16_t first, uint16_t last, float width) {
    if (!_ranges.empty() && _ranges.back().width == width &&
        _ranges.back().last + 1 == first) {
      _ranges.back().last = last;
    } else {
      _ranges.push_back({first, last, width});
    }
  }

  /// Reads the widths of a composite font
  void loadCompositeWidths(PDFObjectReader& objects, const PDFValue& font) {
    _defaultWidth = objects.get(font, "DW").number(1000);
    PDFValue widths = objects.get(font, "W");
    for (size_t j = 0; j + 1 < widths.size();) {
      int32_t first = objects.at(widths, j).asInt();
      PDFValue second = objects.at(widths, j + 1);
      if (second.isArray()) {
        for (size_t k = 0; k < second.size(); ++k) {
          addRange(first + k, first + k, objects.at(second, k).number());
        }
        j += 2;
      } else {
        addRange(first, second.asInt(), objects.at(widths, j + 2).number());
        j += 3;
      }
    }
    std::sort(_ranges.begin(), _ranges.end(),
              [](const Range& a, const Range& b) { return a.first < b.first; });
  }

  /// Loads the table which converts a CID to a glyph
  void loadGlyphMap(PDFObjectReader& objects, const PDFValue& map) {
    if (!objects.loadStream(map, _glyphMap, 131072)) _glyphMap.allocate(0);
  }

  /// Converts the bytes of a string to a number
  static uint32_t toNumber(const std::string& text) {
    uint32_t result = 0;
    for (char c : text) result = (result << 8) | static_cast<uint8_t>(c);
    return result;
  }
  /// Converts UTF-16 text to a single character
  static uint32_t toUnicode(const std::string& text) {
    // ligatures are often described by their characters
    static const char* const ligatures[] = {"ff", "fi", "fl", "ffi", "ffl"};
    for (uint8_t j = 0; j < 5 && text.size() >= 4; ++j) {
      const char* p = ligatures[j];
      bool same = text.size() == 2 * strlen(p);
      for (size_t k = 0; same && k < text.size(); k += 2) {
        same = text[k] == 0 && text[k + 1] == p[k / 2];
      }
      if (same) return 0xFB00 + j;
    }
    if (text.size() >= 4) {
      const uint32_t high = toNumber(text.substr(0, 2)), low = toNumber(text.substr(2, 2));
      if (high >= 0xD800 && high < 0xDC00 && low >= 0xDC00 && low < 0xE000) {
        return 0x10000 + ((high - 0xD800) << 10) + (low - 0xDC00);
      }
    }
    return text.size() == 1 ? static_cast<uint8_t>(text[0])
           : text.size() < 2 ? 0
                             : toNumber(text.substr(0, 2));
  }

  /// The table which is used to copy text
  void loadUnicodes(PDFObjectReader& objects, const PDFValue& font) {
    PDFValue stream = objects.get(font, "ToUnicode");
    PDFByteSourcePtr in = objects.openStream(stream);
    if (!in) return;
    PDFLexer lexer(*in);
    std::vector<PDFValue> values;
    while (true) {
      PDFValue value = lexer.next();
      if (value.type == PDFValue::Type::End || _map.size() > 65535) break;
      if (value.type != PDFValue::Type::Keyword) {
        if (values.size() < 400) values.push_back(std::move(value));
        continue;
      }
      if (value.text == "endbfchar") {
        for (size_t j = 0; j + 1 < values.size(); j += 2) {
          addMapping(toNumber(values[j].text), toUnicode(values[j + 1].text));
        }
      } else if (value.text == "endbfrange") {
        for (size_t j = 0; j + 2 < values.size(); j += 3) {
          uint32_t first = toNumber(values[j].text), last = toNumber(values[j + 1].text);
          const PDFValue& target = values[j + 2];
          for (uint32_t code = first; code <= last && code - first < 65536; ++code) {
            addMapping(code, target.isArray()
                                 ? toUnicode(target.at(code - first).text)
                                 : toUnicode(target.text) + (code - first));
          }
        }
      }
      values.clear();
    }
    std::stable_sort(_map.begin(), _map.end(), [](const Mapping& a, const Mapping& b) {
      return a.code < b.code;
    });
  }

  /// Defines the unicode of a character code
  void addMapping(uint32_t code, uint32_t unicode) {
    if (code > 0xFFFF || unicode == 0 || unicode > 0x10FFFF || isSurrogate(unicode) ||
        _map.size() > 65535) {
      return;
    }
    if (unicode > 0xFFFF) {
      if (_others.size() >= 2048) return;
      _others.push_back(unicode);
      unicode = 0xD800 + _others.size() - 1;
    }
    _map.push_back({static_cast<uint16_t>(code), static_cast<uint16_t>(unicode)});
  }
};

using PDFRenderFontPtr = std::shared_ptr<PDFRenderFont>;
