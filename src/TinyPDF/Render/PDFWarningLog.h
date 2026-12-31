/**
 * @file PDFWarningLog.h
 * @brief Problems which do not prevent that a page is displayed
 */
#pragma once

#include "../PDFLogger.h"

/**
 * @brief Features which could not be displayed: result of PDFRenderer::warnings()
 */
enum PDFWarning : uint16_t {
  PDFWarningFont = 1,         ///< embedded font replaced by the built-in font
  PDFWarningGlyph = 2,        ///< characters without glyph
  PDFWarningImage = 4,        ///< image format not supported
  PDFWarningPattern = 8,      ///< tiling pattern or shading not supported
  PDFWarningColor = 16,       ///< the color is an approximation
  PDFWarningTransparency = 32,  ///< blend modes and soft masks
  PDFWarningMemory = 64,      ///< not enough memory
  PDFWarningContent = 128     ///< damaged or too complex content
};

/**
 * @brief Collects the warnings of a page and logs each reason only once: otherwise
 * we would get a message for each character.
 */
class PDFWarningLog {
 public:
  /// Adds one or more PDFWarning bits and logs the reason
  void add(uint16_t warnings, const __FlashStringHelper* reason) {
    _value |= warnings;
    _recent |= warnings;
    _recentReason = reason;
    for (const __FlashStringHelper* logged : _logged) {
      if (logged == reason) return;
    }
    _logged[_next++ % kReasons] = reason;
    PDFLogger.warning(reason);
  }

  /// Combination of all PDFWarning bits
  uint16_t value() const { return _value; }

  /// Starts to record the warnings of a single object, e.g. of a font
  void startRecent() { _recent = 0; }
  /// Warnings since the last startRecent()
  uint16_t recent() const { return _recent; }
  /// Reason of the last warning
  const __FlashStringHelper* recentReason() const { return _recentReason; }

  /// Starts a new page
  void clear() { *this = PDFWarningLog(); }

 protected:
  static constexpr uint8_t kReasons = 16;
  const __FlashStringHelper* _logged[kReasons] = {};
  uint8_t _next = 0;
  uint16_t _value = 0;
  uint16_t _recent = 0;
  const __FlashStringHelper* _recentReason = nullptr;
};
