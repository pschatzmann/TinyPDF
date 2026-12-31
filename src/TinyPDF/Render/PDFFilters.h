/**
 * @file PDFFilters.h
 * @brief Streaming decoders: each one reads from the previous source
 */
#pragma once

#include "../PDFLogger.h"
#include "PDFInput.h"

/**
 * @brief FlateDecode: zlib. The window grows with the data up to 32 KB
 */
class PDFInflateDecoder : public PDFByteSource {
 public:
  /// Reads the header and allocates the memory
  explicit PDFInflateDecoder(PDFByteSourcePtr in) : _in(std::move(in)) {
    int cmf = _in->read(), flags = _in->read();
    if (cmf < 0 || flags < 0 || (cmf & 0x0F) != 8 || (cmf >> 4) > 7) {
      fail();
      return;
    }
    _windowSize = 1UL << ((cmf >> 4) + 8);
    if (!_window.allocate(_windowSize < 1024 ? _windowSize : 1024) ||
        !_tables.allocate(sizeof(Huffman) * 2)) {
      fail();
      return;
    }
    _literals = reinterpret_cast<Huffman*>(_tables.data());
    _distances = _literals + 1;
  }

  /// Provides the next decoded byte: -1 at the end
  int read() override {
    while (true) {
      switch (_state) {
        case State::Copy:
          if (_length == 0) {
            _state = State::Compressed;
            break;
          }
          --_length;
          return put(_window[(_pos - _distance) & (_window.size() - 1)]);
        case State::Compressed:
          if (!nextSymbol()) {
            if (_state == State::Literal) {
              _state = State::Compressed;
              return put(_length);
            }
          }
          break;
        case State::Stored: {
          if (_length == 0) {
            _state = State::Header;
            break;
          }
          --_length;
          int c = _in->read();
          if (c < 0) {
            _state = State::End;
            return -1;
          }
          return put(c);
        }
        case State::Header:
          nextBlock();
          break;
        default:
          return -1;
      }
    }
  }

 protected:
  enum class State : uint8_t { Header, Stored, Compressed, Literal, Copy, End };

  /**
   * @brief Table to decode the Huffman codes
   */
  struct Huffman {
    uint16_t fast[256];  // symbol << 4 | length: for up to 8 bits
    uint16_t count[16];
    uint16_t symbol[288];
  };

  PDFByteSourcePtr _in;
  PDFBuffer _window;
  PDFBuffer _tables;
  Huffman* _literals = nullptr;
  Huffman* _distances = nullptr;
  uint32_t _windowSize = 0;
  uint32_t _pos = 0;
  uint32_t _bits = 0;
  uint8_t _bitCount = 0;
  bool _last = false;
  State _state = State::Header;
  uint32_t _length = 0;
  uint32_t _distance = 0;

  /// Adds a byte to the window and returns it
  int put(uint8_t c) {
    if (_pos == _window.size() && _pos < _windowSize &&
        !_window.resize(_pos * 2)) {
      fail();
      return -1;
    }
    _window[_pos & (_window.size() - 1)] = c;
    ++_pos;
    return c;
  }

  /// The data is complete
  void end() { _state = State::End; }

  /// The data is damaged or there is not enough memory
  void fail() {
    if (_state != State::End) {
      PDFLogger.warning(F("compressed data can not be decoded"));
    }
    end();
  }

  /// Makes sure that we have enough bits: there are zeros after the end
  void need(uint8_t count) {
    while (_bitCount < count) {
      int c = _in->read();
      if (c < 0) {
        if (++_missing > 4) fail();
        c = 0;
      }
      _bits |= static_cast<uint32_t>(c) << _bitCount;
      _bitCount += 8;
    }
  }
  uint8_t _missing = 0;

  /// Reads the indicated number of bits
  uint32_t bits(uint8_t count) {
    if (count == 0) return 0;
    need(count);
    uint32_t result = _bits & ((1UL << count) - 1);
    _bits >>= count;
    _bitCount -= count;
    return result;
  }

  /// Reads the next symbol: -1 if it is not valid
  int decode(const Huffman& table) {
    need(15);
    uint16_t entry = table.fast[_bits & 0xFF];
    if (entry != 0) {
      uint8_t len = entry & 0x0F;
      _bits >>= len;
      _bitCount -= len;
      return entry >> 4;
    }
    int code = 0, first = 0, index = 0;
    uint32_t value = _bits;
    for (uint8_t len = 1; len <= 15; ++len) {
      code |= value & 1;
      value >>= 1;
      int count = table.count[len];
      if (code - count < first) {
        _bits >>= len;
        _bitCount -= len;
        return table.symbol[index + (code - first)];
      }
      index += count;
      first = (first + count) << 1;
      code <<= 1;
    }
    fail();
    return -1;
  }

  /// Creates the table from the code lengths
  static bool build(Huffman& table, const uint8_t* lengths, uint16_t count) {
    memset(&table, 0, sizeof(table));
    for (uint16_t j = 0; j < count; ++j) ++table.count[lengths[j]];
    table.count[0] = 0;
    uint16_t offsets[16], codes[16];
    offsets[1] = 0;
    codes[1] = 0;
    int left = 1;
    for (uint8_t len = 1; len < 16; ++len) {
      left = (left << 1) - table.count[len];
      if (left < 0) return false;
      if (len < 15) {
        offsets[len + 1] = offsets[len] + table.count[len];
        codes[len + 1] = (codes[len] + table.count[len]) << 1;
      }
    }
    for (uint16_t j = 0; j < count; ++j) {
      uint8_t len = lengths[j];
      if (len == 0) continue;
      table.symbol[offsets[len]++] = j;
      uint16_t code = codes[len]++;
      if (len > 8) continue;
      uint16_t reversed = 0;
      for (uint8_t k = 0; k < len; ++k) reversed |= ((code >> k) & 1) << (len - 1 - k);
      for (; reversed < 256; reversed += 1 << len) {
        table.fast[reversed] = (j << 4) | len;
      }
    }
    return true;
  }

  /// Reads the header of the next block
  void nextBlock() {
    if (_last) return end();
    _last = bits(1);
    uint8_t type = bits(2);
    if (_state == State::End) return;
    if (type == 0) {
      bits(_bitCount & 7);
      _length = bits(16);
      uint32_t check = bits(16);
      if (_length != (check ^ 0xFFFF) || _bitCount != 0) return fail();
      _state = State::Stored;
    } else if (type == 1) {
      uint8_t lengths[288];
      for (uint16_t j = 0; j < 288; ++j) {
        lengths[j] = j < 144 ? 8 : j < 256 ? 9 : j < 280 ? 7 : 8;
      }
      build(*_literals, lengths, 288);
      memset(lengths, 5, 30);
      build(*_distances, lengths, 30);
      _state = State::Compressed;
    } else if (type == 2) {
      dynamicTables();
    } else {
      fail();
    }
  }

  /// Reads the code tables of a block
  void dynamicTables() {
    static const uint8_t order[19] = {16, 17, 18, 0, 8,  7, 9,  6, 10, 5,
                                      11, 4,  12, 3, 13, 2, 14, 1, 15};
    uint8_t lengths[320] = {};
    uint16_t literals = bits(5) + 257, distances = bits(5) + 1;
    uint8_t count = bits(4) + 4;
    if (literals > 286 || distances > 30) return fail();
    for (uint8_t j = 0; j < count; ++j) lengths[order[j]] = bits(3);
    if (!build(*_literals, lengths, 19)) return fail();
    memset(lengths, 0, sizeof(lengths));
    uint16_t index = 0;
    while (index < literals + distances) {
      int symbol = decode(*_literals);
      if (symbol < 0 || _state == State::End) return fail();
      if (symbol < 16) {
        lengths[index++] = symbol;
        continue;
      }
      uint8_t value = 0;
      uint16_t repeat;
      if (symbol == 16) {
        if (index == 0) return fail();
        value = lengths[index - 1];
        repeat = 3 + bits(2);
      } else if (symbol == 17) {
        repeat = 3 + bits(3);
      } else {
        repeat = 11 + bits(7);
      }
      if (index + repeat > literals + distances) return fail();
      while (repeat-- > 0) lengths[index++] = value;
    }
    if (!build(*_literals, lengths, literals) ||
        !build(*_distances, lengths + literals, distances)) {
      return fail();
    }
    _state = State::Compressed;
  }

  /// Provides a literal in _length (and returns false) or prepares a copy
  bool nextSymbol() {
    static const uint16_t lengthBase[29] = {
        3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
        31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t lengthBits[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1,
                                           1, 1, 2, 2, 2, 2, 3, 3, 3, 3,
                                           4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t distanceBase[30] = {
        1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
        33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
        1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    int symbol = decode(*_literals);
    if (symbol < 0 || _state == State::End) return true;
    if (symbol < 256) {
      _length = symbol;
      _state = State::Literal;
      return false;
    }
    if (symbol == 256) {
      _state = State::Header;
      return true;
    }
    symbol -= 257;
    if (symbol >= 29) {
      fail();
      return true;
    }
    uint32_t length = lengthBase[symbol] + bits(lengthBits[symbol]);
    symbol = decode(*_distances);
    if (symbol < 0 || symbol >= 30 || _state == State::End) {
      fail();
      return true;
    }
    _distance = distanceBase[symbol] + bits(symbol < 2 ? 0 : (symbol >> 1) - 1);
    _length = length;
    if (_distance > _pos || _distance > _windowSize) {
      fail();
      return true;
    }
    _state = State::Copy;
    return true;
  }
};

/**
 * @brief LZWDecode
 */
class PDFLzwDecoder : public PDFByteSource {
 public:
  /// earlyChange: the code width grows one code earlier
  PDFLzwDecoder(PDFByteSourcePtr in, bool earlyChange) : _in(std::move(in)), _early(earlyChange) {
    _isOk = _memory.allocate(sizeof(Table));
    if (!_isOk) PDFLogger.warning(F("not enough memory"));
    _table = reinterpret_cast<Table*>(_memory.data());
  }

  /// Provides the next decoded byte: -1 at the end
  int read() override {
    while (_isOk && _stack == 0) next();
    return _isOk ? _table->stack[--_stack] : -1;
  }

 protected:
  /**
   * @brief Dictionary: each entry extends a previous one by one character
   */
  struct Table {
    uint16_t prefix[4096];
    uint8_t suffix[4096];
    uint8_t stack[4097];
  };
  PDFByteSourcePtr _in;
  PDFBuffer _memory;
  Table* _table = nullptr;
  bool _early;
  bool _isOk;
  uint16_t _stack = 0;
  uint16_t _next = 258;
  int _previous = -1;
  uint8_t _first = 0;
  uint8_t _width = 9;
  uint32_t _bits = 0;
  uint8_t _bitCount = 0;

  /// Decodes the next code to the stack
  void next() {
    while (_bitCount < _width) {
      int c = _in->read();
      if (c < 0) {
        _isOk = false;
        return;
      }
      _bits = (_bits << 8) | c;
      _bitCount += 8;
    }
    uint16_t code = (_bits >> (_bitCount - _width)) & ((1U << _width) - 1);
    _bitCount -= _width;
    if (code == 256) {
      _next = 258;
      _width = 9;
      _previous = -1;
      return;
    }
    if (code == 257 || code > _next || (code == _next && _previous < 0) ||
        (_previous < 0 && code > 255)) {
      if (code != 257) {
        PDFLogger.warning(F("compressed data can not be decoded"));
      }
      _isOk = false;
      return;
    }
    uint16_t current = code;
    if (code == _next) {
      _table->stack[_stack++] = _first;
      current = _previous;
    }
    while (current > 257) {
      _table->stack[_stack++] = _table->suffix[current];
      current = _table->prefix[current];
    }
    _first = current;
    _table->stack[_stack++] = _first;
    if (_previous >= 0 && _next < 4096) {
      _table->prefix[_next] = _previous;
      _table->suffix[_next] = _first;
      ++_next;
    }
    _previous = code;
    uint16_t limit = _next + (_early ? 1 : 0);
    _width = limit >= 2048 ? 12 : limit >= 1024 ? 11 : limit >= 512 ? 10 : 9;
  }
};

/**
 * @brief RunLengthDecode
 */
class PDFRunLengthDecoder : public PDFByteSource {
 public:
  /// Decodes the data of the source
  explicit PDFRunLengthDecoder(PDFByteSourcePtr in) : _in(std::move(in)) {}

  /// Provides the next decoded byte: -1 at the end
  int read() override {
    if (_count == 0) {
      int len = _in->read();
      if (len < 0 || len == 128) {
        _in.reset(new PDFMemoryByteSource(nullptr, 0));
        return -1;
      }
      _isRun = len > 128;
      _count = _isRun ? 257 - len : len + 1;
      if (_isRun) _value = _in->read();
    }
    --_count;
    return _isRun ? _value : _in->read();
  }

 protected:
  PDFByteSourcePtr _in;
  uint8_t _count = 0;
  bool _isRun = false;
  int _value = 0;
};

/**
 * @brief ASCIIHexDecode
 */
class PDFHexDecoder : public PDFByteSource {
 public:
  /// Decodes the data of the source
  explicit PDFHexDecoder(PDFByteSourcePtr in) : _in(std::move(in)) {}

  /// Value of a hex digit: -1 if it is none
  static int digit(int c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
  }

  /// Provides the next decoded byte: -1 at the end
  int read() override {
    int high = nextDigit();
    if (high < 0) return -1;
    int low = nextDigit();
    return (high << 4) | (low < 0 ? 0 : low);
  }

 protected:
  PDFByteSourcePtr _in;
  bool _isEnd = false;

  /// Value of the next digit: ignores spaces
  int nextDigit() {
    while (!_isEnd) {
      int c = _in->read();
      if (c < 0 || c == '>') {
        _isEnd = true;
      } else if (digit(c) >= 0) {
        return digit(c);
      }
    }
    return -1;
  }
};

/**
 * @brief ASCII85Decode
 */
class PDFAscii85Decoder : public PDFByteSource {
 public:
  /// Decodes the data of the source
  explicit PDFAscii85Decoder(PDFByteSourcePtr in) : _in(std::move(in)) {}

  /// Provides the next decoded byte: -1 at the end
  int read() override {
    if (_index == _count) decode();
    return _index < _count ? _data[_index++] : -1;
  }

 protected:
  PDFByteSourcePtr _in;
  uint8_t _data[4];
  uint8_t _index = 0;
  uint8_t _count = 0;
  bool _isEnd = false;

  /// Decodes the next group of 5 characters
  void decode() {
    uint32_t value = 0;
    uint8_t count = 0;
    _index = _count = 0;
    while (!_isEnd && count < 5) {
      int c = _in->read();
      if (c < 0 || c == '~') {
        _isEnd = true;
      } else if (c == 'z' && count == 0) {
        count = 5;
      } else if (c >= '!' && c <= 'u') {
        value = value * 85 + (c - '!');
        ++count;
      }
    }
    if (count < 2) return;
    _count = count - 1;
    for (; count < 5; ++count) value = value * 85 + 84;
    for (uint8_t j = 0; j < 4; ++j) _data[j] = value >> (24 - 8 * j);
  }
};

/**
 * @brief Predictors of PNG and TIFF
 */
class PDFPredictorDecoder : public PDFByteSource {
 public:
  /// png: PNG filters, otherwise TIFF
  PDFPredictorDecoder(PDFByteSourcePtr in, bool png, uint8_t colors, uint8_t bits,
               uint32_t columns)
      : _in(std::move(in)), _isPng(png), _bits(bits), _colors(colors) {
    _rowSize = (static_cast<uint32_t>(colors) * bits * columns + 7) / 8;
    _pixelSize = (colors * bits + 7) / 8;
    if (!_row.allocate(_rowSize)) _rowSize = 0;
    _index = _count = _rowSize;
  }

  /// Provides the next decoded byte: -1 at the end
  int read() override {
    if (_index == _count && !nextRow()) return -1;
    return _row[_index++];
  }

 protected:
  PDFByteSourcePtr _in;
  PDFBuffer _row;  // contains the previous row until it is replaced
  bool _isPng;
  uint8_t _bits, _colors, _pixelSize;
  uint32_t _rowSize, _index, _count;

  /// Decodes the next row: false at the end
  bool nextRow() {
    if (_rowSize == 0) return false;
    int type = _isPng ? _in->read() : 0;
    if (type < 0) return false;
    // the left pixels of the previous row
    uint8_t upperLeft[64] = {};
    uint32_t j = 0;
    for (; j < _rowSize; ++j) {
      int c = _in->read();
      if (c < 0) break;
      uint8_t up = _row[j];
      uint8_t left = j >= _pixelSize ? _row[j - _pixelSize] : 0;
      uint8_t& corner = upperLeft[j % _pixelSize];
      if (_isPng) {
        switch (type) {
          case 1:
            c += left;
            break;
          case 2:
            c += up;
            break;
          case 3:
            c += (left + up) / 2;
            break;
          case 4:
            c += paeth(left, up, corner);
            break;
        }
      } else if (_bits == 8) {
        c += left;
      }
      corner = up;
      _row[j] = c;
    }
    _index = 0;
    _count = j;
    return j > 0;
  }

  /// Prediction of the PNG filter 4
  static uint8_t paeth(int a, int b, int c) {
    int pa = abs(b - c), pb = abs(a - c), pc = abs(a + b - 2 * c);
    return pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
  }
};
