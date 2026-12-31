/**
 * @file PDFWriter.h
 * @brief Output with position, and the run length compression
 */
#pragma once

#include "../PDFLogger.h"
#include "../PDFTypes.h"

/**
 * @brief Forwards the data to the final output and counts the bytes: we need
 * the positions for the table at the end of the document. After an error nothing
 * is written anymore.
 */
class PDFWriter : public Print {
 public:
  /// Defines the output and resets the position
  void begin(Print& out) {
    _out = &out;
    _pos = 0;
    _count = 0;
    _error = PDFError::None;
  }

  using Print::write;

  /// Writes a byte via the buffer
  size_t write(uint8_t c) override {
    if (_error != PDFError::None) return 0;
    _buffer[_count++] = c;
    ++_pos;
    if (_count == TINYPDF_OUTPUT_BUFFER) flushBuffer();
    return 1;
  }

  /// Writes multiple bytes via the buffer
  size_t write(const uint8_t* data, size_t len) override {
    for (size_t j = 0; j < len; ++j) {
      if (write(data[j]) == 0) return j;
    }
    return len;
  }

  /// Number with up to 3 decimals: independent of the Print implementation
  void number(float value) {
    if (!(value == value)) value = 0;  // NaN
    if (value > 1000000.0f) value = 1000000.0f;
    if (value < -1000000.0f) value = -1000000.0f;
    bool negative = value < 0;
    if (negative) value = -value;
    uint32_t scaled = static_cast<uint32_t>(value * 1000.0f + 0.5f);
    if (negative && scaled != 0) write(static_cast<uint8_t>('-'));
    integer(scaled / 1000);
    uint16_t rest = scaled % 1000;
    if (rest != 0) {
      write(static_cast<uint8_t>('.'));
      for (uint16_t digit = 100; rest != 0; digit /= 10) {
        write(static_cast<uint8_t>('0' + rest / digit));
        rest %= digit;
      }
    }
    write(static_cast<uint8_t>(' '));
  }

  /// Writes a number
  void integer(uint32_t value) { print(static_cast<unsigned long>(value)); }

  /// Writes a byte as 2 hex digits
  void hex(uint8_t value) {
    hexDigit(value >> 4);
    hexDigit(value & 0x0F);
  }

  /// Sends the content of the buffer to the output
  void flushBuffer() {
    size_t done = 0;
    while (done < _count) {
      size_t len = _out->write(_buffer + done, _count - done);
      if (len == 0 || len > _count - done) {
        setError(PDFError::Output);
        break;
      }
      done += len;
    }
    _count = 0;
  }

  /// Number of written bytes
  uint32_t position() const { return _pos; }

  /// Records the first error
  void setError(PDFError error) {
    if (_error != PDFError::None || error == PDFError::None) return;
    _error = error;
    PDFLogger.error(
        error == PDFError::Output ? F("the output did not accept the data")
        : error == PDFError::OutOfMemory ? F("out of memory")
                                         : F("the document is too large"));
  }
  /// The first error which has occurred
  PDFError error() const { return _error; }

 protected:
  Print* _out = nullptr;
  uint32_t _pos = 0;
  uint16_t _count = 0;
  PDFError _error = PDFError::None;
  uint8_t _buffer[TINYPDF_OUTPUT_BUFFER];

  /// Writes a single hex digit
  void hexDigit(uint8_t v) {
    write(static_cast<uint8_t>(v < 10 ? '0' + v : 'A' + v - 10));
  }
};

/**
 * @brief Encoder for the RunLengthDecode filter
 */
class PDFRunLengthEncoder {
 public:
  /// Starts new data
  void begin() { _literals = _run = 0; }

  /// Adds a byte
  void write(PDFWriter& out, uint8_t c) {
    if (_run > 0 && c == _value && _run < 128) {
      ++_run;
      return;
    }
    endRun(out);
    _value = c;
    _run = 1;
  }

  /// Writes the remaining data and the end marker
  void end(PDFWriter& out) {
    endRun(out);
    writeLiterals(out);
    out.write(static_cast<uint8_t>(128));  // end of data
  }

 protected:
  uint8_t _buffer[TINYPDF_RLE_BUFFER];
  uint8_t _literals = 0;
  uint8_t _run = 0;
  uint8_t _value = 0;

  /// Writes the current sequence of identical bytes
  void endRun(PDFWriter& out) {
    if (_run >= 3 || (_run == 2 && _literals == 0)) {
      writeLiterals(out);
      out.write(static_cast<uint8_t>(257 - _run));
      out.write(_value);
    } else {
      for (; _run > 0; --_run) {
        _buffer[_literals++] = _value;
        if (_literals == TINYPDF_RLE_BUFFER) writeLiterals(out);
      }
    }
    _run = 0;
  }

  /// Writes the collected bytes which are not repeated
  void writeLiterals(PDFWriter& out) {
    if (_literals == 0) return;
    out.write(static_cast<uint8_t>(_literals - 1));
    out.write(_buffer, _literals);
    _literals = 0;
  }
};
