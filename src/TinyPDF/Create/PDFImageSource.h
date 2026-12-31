/**
 * @file PDFImageSource.h
 * @brief Image data from memory, flash or a Stream, and the JPEG header parser
 */
#pragma once

#include "../PDFTypes.h"

/**
 * @brief Provides the image data in small chunks
 */
class PDFImageSource {
 public:
  /// Reads up to len bytes: 0 at the end
  size_t read(uint8_t* data, size_t len) {
    if (len == 0) return 0;
    if (_peeked) {
      _peeked = false;
      data[0] = _first;
      return 1;
    }
    return readData(data, len);
  }

  /// Provides the next byte without consuming it: -1 at the end
  int peek() {
    if (!_peeked) _peeked = readData(&_first, 1) == 1;
    return _peeked ? _first : -1;
  }

  /// Reads exactly len bytes: false if there is not enough data
  bool readAll(uint8_t* data, size_t len) {
    while (len > 0) {
      size_t count = read(data, len);
      if (count == 0) return false;
      data += count;
      len -= count;
    }
    return true;
  }

  /// Ignores the indicated number of bytes
  bool skip(uint32_t len) {
    uint8_t chunk[16];
    while (len > 0) {
      size_t count = read(chunk, len < sizeof(chunk) ? len : sizeof(chunk));
      if (count == 0) return false;
      len -= count;
    }
    return true;
  }

 protected:
  bool _peeked = false;
  uint8_t _first = 0;

  /// Reads up to len bytes: returns the number of bytes
  virtual size_t readData(uint8_t* data, size_t len) = 0;
};

/**
 * @brief Data in the normal memory or in the flash
 */
class PDFMemoryImageSource : public PDFImageSource {
 public:
  /// Data in the RAM or (with flash = true) in the flash memory
  PDFMemoryImageSource(const void* data, size_t len, bool flash = false)
      : _data(static_cast<const uint8_t*>(data)), _left(len), _flash(flash) {}

 protected:
  const uint8_t* _data;
  size_t _left;
  bool _flash;

  /// Copies the next bytes
  size_t readData(uint8_t* data, size_t len) override {
    if (len > _left) len = _left;
    if (_flash) {
      pdfReadFlash(data, _data, len);
    } else if (len > 0) {
      memcpy(data, _data, len);
    }
    _data += len;
    _left -= len;
    return len;
  }
};

/**
 * @brief Data from a file, a network client etc.
 */
class PDFStreamImageSource : public PDFImageSource {
 public:
  /// Reads max len bytes from the stream
  PDFStreamImageSource(Stream& in, uint32_t len) : _in(in), _left(len) {}

 protected:
  Stream& _in;
  uint32_t _left;

  /// Reads the next bytes and waits for them if necessary
  size_t readData(uint8_t* data, size_t len) override {
    if (len > _left) len = _left;
    if (len == 0) return 0;
    // waits for the data up to the timeout of the stream
    size_t count = _in.readBytes(reinterpret_cast<char*>(data), len);
    _left -= count;
    return count;
  }
};

/**
 * @brief Finds the image size in the JPEG data, without storing the data
 */
class PDFJpegParser {
 public:
  uint16_t width = 0, height = 0;
  uint8_t components = 0;
  bool isAdobe = false;  ///< Adobe stores inverted CMYK values

  /// True if the image is complete
  bool isDone() const { return _state == State::Done; }
  /// True if the data is not valid
  bool isError() const { return _state == State::Error; }

  /// Processes the next byte of the file
  void parse(uint8_t c) {
    switch (_state) {
      case State::Start1:
        _state = c == 0xFF ? State::Start2 : State::Error;
        break;
      case State::Start2:
        _state = c == 0xD8 ? State::Marker : State::Error;
        break;
      case State::Marker:
        _state = c == 0xFF ? State::Code : State::Error;
        break;
      case State::Code:
        if (c == 0xFF) break;  // fill byte
        if (c == 0xD9 || c == 0xDA || c == 0) {
          _state = State::Error;  // image data without header
        } else if (c == 0x01 || (c >= 0xD0 && c <= 0xD8)) {
          _state = State::Marker;  // no content
        } else {
          _code = c;
          _state = State::Length1;
        }
        break;
      case State::Length1:
        _left = c << 8;
        _state = State::Length2;
        break;
      case State::Length2:
        _left |= c;
        _index = 0;
        if (_left < 2) {
          _state = State::Error;
        } else {
          _left -= 2;
          _state = _left == 0 ? State::Marker : State::Content;
        }
        break;
      case State::Content:
        parseContent(c);
        break;
      default:
        break;
    }
  }

 protected:
  /**
   * @brief Position in the structure of the JPEG file
   */
  enum class State : uint8_t {
    Start1,
    Start2,
    Marker,
    Code,
    Length1,
    Length2,
    Content,
    Done,
    Error
  };
  State _state = State::Start1;
  uint8_t _code = 0;
  uint8_t _match = 0;
  uint16_t _left = 0;
  uint16_t _index = 0;

  /// True if the current segment contains the image size
  bool isFrame() const {
    return _code >= 0xC0 && _code <= 0xCF && _code != 0xC4 && _code != 0xC8 &&
           _code != 0xCC;
  }

  /// Processes a byte inside of a segment
  void parseContent(uint8_t c) {
    if (isFrame()) {
      // PDF supports only baseline, extended and progressive
      if (_code > 0xC2) _state = State::Error;
      switch (_index) {
        case 0:
          if (c != 8) _state = State::Error;
          break;
        case 1:
        case 2:
          height = (height << 8) | c;
          break;
        case 3:
        case 4:
          width = (width << 8) | c;
          break;
        case 5:
          components = c;
          _state = width > 0 && height > 0 && (c == 1 || c == 3 || c == 4)
                       ? State::Done
                       : State::Error;
          break;
      }
      if (_state != State::Content) return;
    } else if (_code == 0xEE && _index < 5) {
      const char adobe[] = {'A', 'd', 'o', 'b', 'e'};
      if (_index == 0) _match = 0;
      if (c == static_cast<uint8_t>(adobe[_index])) ++_match;
      if (_match == 5) isAdobe = true;
    }
    ++_index;
    if (--_left == 0) _state = isFrame() ? State::Error : State::Marker;
  }
};
