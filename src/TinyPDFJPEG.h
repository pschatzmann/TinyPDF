/**
 * @file TinyPDFJPEG.h
 * @brief JPEG images with TinyJPEG: https://github.com/pschatzmann/TinyJPEG
 */
#pragma once

#include <TinyJPEGDecoder.h>

#include "TinyPDFRenderer.h"

/**
 * @brief Decodes the JPEG images of a document: baseline only, no progressive
 * images. Needs about 5 KB, so do not define it on the stack.
 *
 * @code
 * PDFTinyJPEGDecoder jpeg;
 * pdf.setJpegDecoder(jpeg);
 * @endcode
 */
class PDFTinyJPEGDecoder : public PDFJpegDecoder {
 public:
  /// Decodes the image
  bool decode(PDFByteSource& in, uint8_t shift, PDFJpegOutput& out) override {
    _out = &out;
    _decoder.setUserData(this);
    _decoder.setCallback(onBlock);
    _decoder.setJpgScale(1 << shift);
    _decoder.setSwapBytes(false);
    return _decoder.drawJpg(0, 0, onRead, &in) == JDR_OK;
  }

 protected:
  tinyjpeg::TinyJPEGDecoder _decoder;
  PDFJpegOutput* _out = nullptr;
  std::vector<PDFColor> _colors;

  /// Provides or skips encoded data
  static size_t onRead(void* userData, uint8_t* data, size_t len) {
    PDFByteSource& in = *static_cast<PDFByteSource*>(userData);
    if (data != nullptr) return in.read(data, len);
    size_t count = 0;
    while (count < len && in.read() >= 0) ++count;
    return count;
  }

  /// Receives the decoded pixels
  static bool onBlock(tinyjpeg::TinyJPEGDecoder& decoder, int16_t x, int16_t y,
                      uint16_t w, uint16_t h, uint16_t* data) {
    PDFTinyJPEGDecoder& self = *static_cast<PDFTinyJPEGDecoder*>(decoder.getUserData());
    const size_t count = static_cast<size_t>(w) * h;
    if (self._colors.size() < count) self._colors.resize(count, PDFColor(0));
    for (size_t j = 0; j < count; ++j) {
#if JD_FORMAT == 0
      const uint8_t* p = reinterpret_cast<const uint8_t*>(data) + 3 * j;
      self._colors[j] = PDFColor(p[0], p[1], p[2]);
#elif JD_FORMAT == 1
      self._colors[j] = PDFColor::fromRGB565(data[j]);
#else
      self._colors[j] = PDFColor(reinterpret_cast<const uint8_t*>(data)[j]);
#endif
    }
    return self._out->block(x, y, w, h, self._colors.data());
  }
};
