/**
 * @file PDFText.h
 * @brief Text sources, character encoding and font information
 */
#pragma once

#include "PDFFontMetrics.h"
#include "PDFTypes.h"

/// Unicode values of the WinAnsi characters 0x80 - 0x9F
static const uint16_t pdfWinAnsi[32] PROGMEM = {
    0x20AC, 0,      0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0,      0x017D, 0,
    0,      0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0,      0x017E, 0x0178};

/// Character code for the standard fonts: '?' if the character does not exist
inline uint8_t pdfToWinAnsi(uint32_t unicode) {
  if (unicode < 0x80 || (unicode >= 0xA0 && unicode <= 0xFF)) return unicode;
  for (uint8_t j = 0; j < 32; ++j) {
    uint16_t value;
    pdfReadFlash(&value, &pdfWinAnsi[j], sizeof(value));
    if (value != 0 && value == unicode) return 0x80 + j;
  }
  return '?';
}

/**
 * @brief Decodes UTF-8 byte by byte
 */
class PDFUtf8Decoder {
 public:
  /// Provides the unicode value or -1 if more bytes are needed
  int32_t decode(uint8_t c) {
    if (_missing > 0 && (c & 0xC0) == 0x80) {
      _value = (_value << 6) | (c & 0x3F);
      return --_missing == 0 ? static_cast<int32_t>(_value) : -1;
    }
    _missing = 0;
    if (c < 0x80) return c;
    if ((c & 0xE0) == 0xC0) return start(c & 0x1F, 1);
    if ((c & 0xF0) == 0xE0) return start(c & 0x0F, 2);
    if ((c & 0xF8) == 0xF0) return start(c & 0x07, 3);
    return 0xFFFD;  // invalid
  }

  /// Forgets an incomplete character
  void reset() { _missing = 0; }

 protected:
  uint32_t _value = 0;
  uint8_t _missing = 0;

  /// Starts a character which consists of multiple bytes
  int32_t start(uint8_t bits, uint8_t missing) {
    _value = bits;
    _missing = missing;
    return -1;
  }
};

/**
 * @brief Zero terminated UTF-8 text in the normal or in the flash memory
 */
class PDFTextSource {
 public:
  /// Text in the RAM
  PDFTextSource(const char* text) : _text(text) {}
  /// Text in the flash memory
  PDFTextSource(const __FlashStringHelper* text)
      : _text(reinterpret_cast<const char*>(text)), _flash(true) {}

  /// Next WinAnsi character: 0 at the end
  uint8_t next() {
    int32_t unicode;
    do {
      char c = 0;
      if (_text != nullptr) {
        if (_flash) {
          pdfReadFlash(&c, _text, 1);
        } else {
          c = *_text;
        }
      }
      if (c == 0) return 0;
      ++_text;
      unicode = _utf8.decode(static_cast<uint8_t>(c));
    } while (unicode < 0);
    return unicode == 0 ? '?' : pdfToWinAnsi(unicode);
  }

 protected:
  const char* _text;
  bool _flash = false;
  PDFUtf8Decoder _utf8;
};

/// Width of a WinAnsi character in 1/1000 of the font size
inline uint16_t pdfCharWidth(PDFFont font, uint8_t c) {
  const uint16_t* table;
  switch (font) {
    case PDFFont::Helvetica:
    case PDFFont::HelveticaOblique:
      table = pdfWidthsHelvetica;
      break;
    case PDFFont::HelveticaBold:
    case PDFFont::HelveticaBoldOblique:
      table = pdfWidthsHelveticaBold;
      break;
    case PDFFont::Times:
      table = pdfWidthsTimes;
      break;
    case PDFFont::TimesBold:
      table = pdfWidthsTimesBold;
      break;
    case PDFFont::TimesItalic:
      table = pdfWidthsTimesItalic;
      break;
    case PDFFont::TimesBoldItalic:
      table = pdfWidthsTimesBoldItalic;
      break;
    default:
      return 600;  // Courier
  }
  if (c < 0x20) return 0;
  uint16_t result;
  pdfReadFlash(&result, table + (c - 0x20), sizeof(result));
  return result;
}

/// Name of a standard font in the flash memory
inline const __FlashStringHelper* pdfFontName(uint8_t font) {
  switch (static_cast<PDFFont>(font)) {
    case PDFFont::Helvetica:
      return F("Helvetica");
    case PDFFont::HelveticaBold:
      return F("Helvetica-Bold");
    case PDFFont::HelveticaOblique:
      return F("Helvetica-Oblique");
    case PDFFont::HelveticaBoldOblique:
      return F("Helvetica-BoldOblique");
    case PDFFont::Times:
      return F("Times-Roman");
    case PDFFont::TimesBold:
      return F("Times-Bold");
    case PDFFont::TimesItalic:
      return F("Times-Italic");
    case PDFFont::TimesBoldItalic:
      return F("Times-BoldItalic");
    case PDFFont::Courier:
      return F("Courier");
    case PDFFont::CourierBold:
      return F("Courier-Bold");
    case PDFFont::CourierOblique:
      return F("Courier-Oblique");
    default:
      return F("Courier-BoldOblique");
  }
}
