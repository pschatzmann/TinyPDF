/**
 * @file PDFImageReader.h
 * @brief Decodes the pixels of an image row by row
 */
#pragma once

#include "PDFColorSpace.h"

/**
 * @brief Provides the pixels of an image row by row in any of the supported formats
 */
class PDFImageReader {
 public:
  int width = 0, height = 0;
  bool isMask = false;  ///< the values are the coverage and not a color
  std::string format;   ///< image format which needs a separate decoder

  /// Prepares the image: inlineData is defined for images inside of the content
  bool open(PDFObjectReader& objects, const PDFValue& dict, const PDFValue& resources,
            PDFWarningLog& warnings, PDFByteSourcePtr inlineData = PDFByteSourcePtr()) {
    width = objects.get(dict, "Width", "W").asInt();
    height = objects.get(dict, "Height", "H").asInt();
    if (width <= 0 || height <= 0 || width > 65535 || height > 65535) {
      return fail(warnings, F("invalid image size"));
    }
    isMask = objects.get(dict, "ImageMask", "IM").asBool();
    _bits = isMask ? 1 : objects.get(dict, "BitsPerComponent", "BPC").asInt(8);
    if (_bits != 1 && _bits != 2 && _bits != 4 && _bits != 8 && _bits != 16) {
      return fail(warnings, F("invalid number of bits per color"));
    }
    _in = inlineData ? objects.addFilters(std::move(inlineData), dict, &format, nullptr)
                     : objects.openStream(dict, &format);
    if (!_in) return fail(warnings, F("image without data"));
    if (!isMask) {
      PDFValue space = objects.get(dict, "ColorSpace", "CS");
      _space = PDFColorSpace::load(objects, space, resources, warnings);
      if (_space->kind == PDFColorSpace::Kind::Pattern) {
        return fail(warnings, F("invalid color space of the image"));
      }
    } else {
      _space = PDFColorSpace::make(PDFColorSpace::Kind::Gray);
    }
    PDFValue decode = objects.get(dict, "Decode", "D");
    const uint8_t n = _space->components;
    for (uint8_t j = 0; j < n; ++j) {
      float low, high;
      _space->range(j, _bits, low, high);
      if (decode.size() >= 2U * n) {
        float newLow = objects.at(decode, 2 * j).number();
        float newHigh = objects.at(decode, 2 * j + 1).number();
        if (newLow != low || newHigh != high) _hasDecode = true;
        low = newLow;
        high = newHigh;
      }
      _low.push_back(low);
      _step.push_back((high - low) / ((1UL << _bits) - 1));
    }
    if (isMask) _invert = _low[0] != 0;
    // transparent colors
    PDFValue mask = objects.get(dict, "Mask");
    if (mask.isArray() && mask.size() >= 2U * n) {
      for (uint8_t j = 0; j < 2 * n; ++j) _colorMask.push_back(objects.at(mask, j).asInt());
    }
    if (n == 1 && !isMask) makeTable();
    return true;
  }

  /// The encoded data: for images with a separate decoder
  PDFByteSource& source() { return *_in; }
  /// Color space of the image
  const PDFColorSpace& space() const { return *_space; }
  /// True if some colors are transparent
  bool hasColorMask() const { return !_colorMask.empty(); }

  /// Decodes the next row: colors can be nullptr if they are not needed. alpha is
  /// used for masks and for transparent colors.
  bool readRow(PDFColor* colors, uint8_t* alpha) {
    const uint8_t n = _space->components;
    uint16_t raw[PDFColorSpace::kMaxComponents];
    float values[PDFColorSpace::kMaxComponents];
    _bitCount = 0;  // each row starts with a new byte
    for (int x = 0; x < width; ++x) {
      for (uint8_t j = 0; j < n; ++j) {
        int value = readValue();
        if (value < 0) {
          if (x == 0) return false;
          value = 0;
        }
        raw[j] = value;
      }
      if (isMask) {
        alpha[x] = (raw[0] != 0) == _invert ? 255 : 0;
        continue;
      }
      if (alpha != nullptr) alpha[x] = isTransparent(raw, n) ? 0 : 255;
      if (colors == nullptr) continue;
      if (n == 1) {
        colors[x] = _table[_bits == 16 ? raw[0] >> 8 : raw[0]];
      } else if (_bits == 8 && !_hasDecode && _space->kind == PDFColorSpace::Kind::RGB) {
        colors[x] = PDFColor(raw[0], raw[1], raw[2]);
      } else if (_bits == 8 && !_hasDecode && _space->kind == PDFColorSpace::Kind::CMYK) {
        colors[x] = PDFColorSpace::fromCMYK(raw[0], raw[1], raw[2], raw[3]);
      } else {
        for (uint8_t j = 0; j < n; ++j) values[j] = _low[j] + _step[j] * raw[j];
        colors[x] = _space->toRGB(values);
      }
    }
    return true;
  }

  /// Ignores a row: false at the end of the data
  bool skipRow() {
    const uint32_t size =
        (static_cast<uint32_t>(width) * _space->components * _bits + 7) / 8;
    for (uint32_t j = 0; j < size; ++j) {
      if (_in->read() < 0) return false;
    }
    return true;
  }

 protected:
  /// Reports why the image can not be displayed
  static bool fail(PDFWarningLog& warnings, const __FlashStringHelper* reason) {
    warnings.add(PDFWarningImage, reason);
    return false;
  }

  PDFByteSourcePtr _in;
  PDFColorSpacePtr _space;
  uint8_t _bits = 8;
  bool _invert = false, _hasDecode = false;
  std::vector<float> _low, _step;
  std::vector<int32_t> _colorMask;
  std::vector<PDFColor> _table;
  int _byte = 0;
  uint8_t _bitCount = 0;

  /// Reads the next color component: -1 at the end
  int readValue() {
    if (_bits == 8) return _in->read();
    if (_bits == 16) {
      int high = _in->read(), low = _in->read();
      return low < 0 ? -1 : (high << 8) | low;
    }
    if (_bitCount == 0) {
      _byte = _in->read();
      if (_byte < 0) return -1;
      _bitCount = 8;
    }
    _bitCount -= _bits;
    return (_byte >> _bitCount) & ((1 << _bits) - 1);
  }

  /// True if the color is in the range of the color mask
  bool isTransparent(const uint16_t* raw, uint8_t n) const {
    if (_colorMask.empty()) return false;
    for (uint8_t j = 0; j < n; ++j) {
      if (raw[j] < _colorMask[2 * j] || raw[j] > _colorMask[2 * j + 1]) return false;
    }
    return true;
  }

  /// Color of each possible value
  void makeTable() {
    const uint16_t count = _bits >= 8 ? 256 : 1 << _bits;
    for (uint16_t j = 0; j < count; ++j) {
      float value = _low[0] + _step[0] * (_bits == 16 ? j * 257.0f : j);
      _table.push_back(_space->toRGB(&value));
    }
  }
};
