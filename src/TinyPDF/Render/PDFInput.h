/**
 * @file PDFInput.h
 * @brief Random access to the PDF file, and memory management
 */
#pragma once

#include "../PDFConfig.h"

#if defined(__AVR__)
#error "The PDF renderer needs a 32 bit processor"
#endif

#include <stdlib.h>

#include <memory>
#include <vector>

#if defined(ESP32)
#include <esp_heap_caps.h>
#endif

/// Edges of a shape which are processed together (16 bytes each). With less
/// edges a complex shape is processed in smaller parts, which is slower.
#ifndef TINYPDF_MAX_EDGES
#define TINYPDF_MAX_EDGES 2048
#endif

/// Max memory for the embedded fonts: other fonts are replaced by the built-in
/// font
#ifndef TINYPDF_FONT_MEMORY
#if defined(ESP32) || defined(ARDUINO_ARCH_RP2040) || defined(ESP8266)
#define TINYPDF_FONT_MEMORY 100000
#else
#define TINYPDF_FONT_MEMORY 8000000
#endif
#endif

/// Allocates bigger buffers: in the PSRAM if there is any
inline void* pdfMalloc(size_t bytes) {
#if defined(ESP32)
  void* result = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (result != nullptr) return result;
#endif
  return malloc(bytes);
}

/**
 * @brief Memory block, which is released automatically
 */
class PDFBuffer {
 public:
  /// Empty buffer
  PDFBuffer() = default;
  /// Releases the memory
  ~PDFBuffer() { free(_data); }
  /// A buffer can not be copied
  PDFBuffer(const PDFBuffer&) = delete;
  PDFBuffer& operator=(const PDFBuffer&) = delete;

  /// Replaces the content: returns false if there is not enough memory
  bool allocate(size_t size) {
    free(_data);
    _data = static_cast<uint8_t*>(pdfMalloc(size > 0 ? size : 1));
    _size = _data != nullptr ? size : 0;
    if (_data != nullptr) memset(_data, 0, size);
    return _data != nullptr;
  }

  /// Changes the size and keeps the content
  bool resize(size_t size) {
    void* data = pdfMalloc(size > 0 ? size : 1);
    if (data == nullptr) return false;
    if (_data != nullptr) memcpy(data, _data, size < _size ? size : _size);
    free(_data);
    _data = static_cast<uint8_t*>(data);
    _size = size;
    return true;
  }

  /// Reduces the size: the memory is not released
  void truncate(size_t size) {
    if (size < _size) _size = size;
  }

  /// Start of the memory
  uint8_t* data() { return _data; }
  /// Start of the memory
  const uint8_t* data() const { return _data; }
  /// Number of allocated bytes
  size_t size() const { return _size; }
  /// Access to a single byte
  uint8_t& operator[](size_t index) { return _data[index]; }

 protected:
  uint8_t* _data = nullptr;
  size_t _size = 0;
};

/**
 * @brief Random access to the PDF file. A PDF starts with its table at the end, so it
 * can not be processed from a sequential Stream.
 */
class PDFInput {
 public:
  /// Allows to delete subclasses
  virtual ~PDFInput() = default;
  /// Size of the document in bytes
  virtual uint32_t size() = 0;
  /// Reads up to len bytes from the indicated position
  virtual size_t read(uint32_t pos, uint8_t* data, size_t len) = 0;
};

/**
 * @brief PDF in the memory or in the flash (PROGMEM)
 */
class PDFMemoryInput : public PDFInput {
 public:
  /// The data must stay valid
  PDFMemoryInput(const void* data, uint32_t len)
      : _data(static_cast<const uint8_t*>(data)), _size(len) {}

  /// Size of the document in bytes
  uint32_t size() override { return _size; }
  /// Copies the data from the position
  size_t read(uint32_t pos, uint8_t* data, size_t len) override {
    if (pos >= _size) return 0;
    if (len > _size - pos) len = _size - pos;
    pdfReadFlash(data, _data + pos, len);
    return len;
  }

 protected:
  const uint8_t* _data;
  uint32_t _size;
};

/**
 * @brief PDF in an open file: any class with size(), seek(pos) and read(data, len),
 * like the File classes of SD, LittleFS and SdFat
 */
template <class FileT>
class PDFFileInput : public PDFInput {
 public:
  /// The file must be open and stay valid
  explicit PDFFileInput(FileT& file) : _file(file) {}

  /// Size of the file in bytes
  uint32_t size() override { return _file.size(); }
  /// Reads the data from the position in the file
  size_t read(uint32_t pos, uint8_t* data, size_t len) override {
    if (!_known || pos != _pos) {
      if (!_file.seek(pos)) {
        _known = false;
        return 0;
      }
    }
    int count = static_cast<int>(_file.read(data, len));
    _known = count > 0;
    if (count <= 0) return 0;
    _pos = pos + count;
    return count;
  }

 protected:
  FileT& _file;
  uint32_t _pos = 0;
  bool _known = false;
};

/**
 * @brief Sequence of bytes: a part of the file or the result of a decoder
 */
class PDFByteSource {
 public:
  /// Allows to delete subclasses
  virtual ~PDFByteSource() = default;
  /// Next byte: -1 at the end
  virtual int read() = 0;

  /// Reads up to len bytes: returns the number of bytes
  size_t read(uint8_t* data, size_t len) {
    size_t count = 0;
    for (; count < len; ++count) {
      int c = read();
      if (c < 0) break;
      data[count] = c;
    }
    return count;
  }
};

using PDFByteSourcePtr = std::unique_ptr<PDFByteSource>;

/**
 * @brief Part of the file
 */
class PDFInputByteSource : public PDFByteSource {
 public:
  /// Reads max len bytes, starting from the position
  PDFInputByteSource(PDFInput& in, uint32_t pos, uint32_t len = 0xFFFFFFFF)
      : _in(in), _next(pos), _left(len) {}

  /// Provides the next byte: -1 at the end
  int read() override {
    if (_index == _count) {
      if (_left == 0) return -1;
      size_t len = _left < sizeof(_buffer) ? _left : sizeof(_buffer);
      _count = _in.read(_next, _buffer, len);
      _index = 0;
      if (_count == 0) {
        _left = 0;
        return -1;
      }
      _next += _count;
      _left -= _count;
    }
    return _buffer[_index++];
  }

  /// Position of the next byte in the file
  uint32_t position() const { return _next - (_count - _index); }

 protected:
  PDFInput& _in;
  uint32_t _next;
  uint32_t _left;
  uint16_t _index = 0;
  uint16_t _count = 0;
  uint8_t _buffer[TINYPDF_READ_BUFFER];
};

/**
 * @brief Data in the memory
 */
class PDFMemoryByteSource : public PDFByteSource {
 public:
  /// The data must stay valid
  PDFMemoryByteSource(const void* data, size_t len)
      : _data(static_cast<const uint8_t*>(data)), _left(len) {}
  /// Provides the next byte: -1 at the end
  int read() override {
    if (_left == 0) return -1;
    --_left;
    return *_data++;
  }

 protected:
  const uint8_t* _data;
  size_t _left;
};
