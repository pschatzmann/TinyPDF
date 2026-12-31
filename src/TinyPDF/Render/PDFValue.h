/**
 * @file PDFValue.h
 * @brief PDF values and the parser for them
 */
#pragma once

#include <string>
#include <vector>

#include "PDFFilters.h"

/**
 * @brief Any PDF value. Objects are read when they are needed and are not kept.
 */
class PDFValue {
 public:
  /**
   * @brief Supported types of values
   */
  enum class Type : uint8_t {
    Null,
    Bool,
    Int,
    Real,
    String,
    Name,
    Array,
    Dict,
    Ref,
    Keyword,  ///< operator
    End       ///< no more data
  };

  Type type = Type::Null;
  /**
   * @brief The value: depends on the type
   */
  union {
    int32_t integer = 0;  ///< also the bool and the object id of a Ref
    float real;
  };
  uint32_t streamPos = 0;       ///< position of the stream data of a Dict
  std::string text;             ///< String, Name and Keyword
  std::vector<PDFValue> items;  ///< Array. Dict: name, value, name, value...

  /// Null value
  PDFValue() = default;
  /// Empty value of the indicated type
  explicit PDFValue(Type t) : type(t) {}
  /// Integer value
  static PDFValue ofInt(int32_t v) {
    PDFValue result(Type::Int);
    result.integer = v;
    return result;
  }

  /// True if there is no value
  bool isNull() const { return type == Type::Null; }
  /// True for an integer
  bool isInt() const { return type == Type::Int; }
  /// True for an integer or a real number
  bool isNumber() const { return type == Type::Int || type == Type::Real; }
  /// True for a name
  bool isName() const { return type == Type::Name; }
  /// True for the indicated name
  bool isName(const char* name) const { return isName() && text == name; }
  /// True for a string
  bool isString() const { return type == Type::String; }
  /// True for an array
  bool isArray() const { return type == Type::Array; }
  /// True for a dictionary
  bool isDict() const { return type == Type::Dict; }
  /// True for a reference to an object
  bool isRef() const { return type == Type::Ref; }
  /// True for a dictionary with stream data
  bool isStream() const { return isDict() && streamPos != 0; }
  /// True for the indicated operator
  bool isKeyword(const char* name) const {
    return type == Type::Keyword && text == name;
  }

  /// Value as float: other if it is not a number
  float number(float other = 0) const {
    return type == Type::Int    ? static_cast<float>(integer)
           : type == Type::Real ? real
                                : other;
  }
  /// Value as integer: other if it is not a number
  int32_t asInt(int32_t other = 0) const {
    if (type == Type::Int) return integer;
    if (type != Type::Real || !(real > -2e9f && real < 2e9f)) return other;
    return static_cast<int32_t>(real);
  }
  /// Value as bool: other if it is not a bool
  bool asBool(bool other = false) const {
    return type == Type::Bool ? integer != 0 : other;
  }

  /// Number of entries of an array
  size_t size() const { return items.size(); }
  /// Entry of an array: null if it does not exist
  const PDFValue& at(size_t index) const {
    return index < items.size() ? items[index] : null();
  }
  /// Entry of a dictionary: not resolved
  const PDFValue& get(const char* name) const {
    if (type == Type::Dict) {
      for (size_t j = 0; j + 1 < items.size(); j += 2) {
        if (items[j].text == name) return items[j + 1];
      }
    }
    return null();
  }

  /// The null value
  static const PDFValue& null() {
    static const PDFValue value;
    return value;
  }
};

/**
 * @brief Splits the data into values and keywords
 */
class PDFLexer {
 public:
  /// Reads the values from the source
  explicit PDFLexer(PDFByteSource& in) : _in(in) {}

  /// Next value or keyword. References (1 0 R) are recognized inside of arrays
  /// and dictionaries.
  PDFValue next(uint8_t depth = 0) {
    PDFValue result;
    int c = skipSpace();
    if (c < 0 || depth > kMaxDepth) {
      result.type = PDFValue::Type::End;
      return result;
    }
    switch (c) {
      case '/':
        result.type = PDFValue::Type::Name;
        readName(result.text);
        return result;
      case '(':
        result.type = PDFValue::Type::String;
        readString(result.text);
        return result;
      case '[':
        result.type = PDFValue::Type::Array;
        readItems(result, "]", depth);
        return result;
      case '<':
        if (peek() == '<') {
          get();
          result.type = PDFValue::Type::Dict;
          readItems(result, ">>", depth);
          fixDictionary(result);
        } else {
          result.type = PDFValue::Type::String;
          readHex(result.text);
        }
        return result;
      case ']':
      case '{':
      case '}':
      case ')':
        result.type = PDFValue::Type::Keyword;
        result.text = static_cast<char>(c);
        return result;
      case '>':
        if (peek() == '>') get();
        result.type = PDFValue::Type::Keyword;
        result.text = ">>";
        return result;
    }
    if ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.') {
      readNumber(result, c);
      return result;
    }
    result.type = PDFValue::Type::Keyword;
    result.text = static_cast<char>(c);
    while (isRegular(peek()) && result.text.size() < 127) {
      result.text += static_cast<char>(get());
    }
    if (result.text == "true" || result.text == "false") {
      result.type = PDFValue::Type::Bool;
      result.integer = result.text == "true";
    } else if (result.text == "null") {
      result.type = PDFValue::Type::Null;
    }
    return result;
  }

  /// Reads the next character
  int get() {
    if (_peeked) {
      _peeked = false;
      return _next;
    }
    return _in.read();
  }
  /// Next character without reading it
  int peek() {
    if (!_peeked) {
      _next = _in.read();
      _peeked = true;
    }
    return _next;
  }
  /// Number of bytes which have been read from the source, but are not used
  uint8_t pending() const { return _peeked && _next >= 0 ? 1 : 0; }

  /// True for white space
  static bool isSpace(int c) {
    return c == ' ' || c == '\n' || c == '\r' || c == '\t' || c == '\f' || c == 0;
  }
  /// True if the character can be part of a name
  static bool isRegular(int c) {
    if (c < 0 || isSpace(c)) return false;
    switch (c) {
      case '(':
      case ')':
      case '<':
      case '>':
      case '[':
      case ']':
      case '{':
      case '}':
      case '/':
      case '%':
        return false;
    }
    return true;
  }

 protected:
  static constexpr uint8_t kMaxDepth = 24;
  static constexpr size_t kMaxItems = 100000;
  static constexpr size_t kMaxText = 65535;
  PDFByteSource& _in;
  int _next = -1;
  bool _peeked = false;

  /// Skips white space and comments
  int skipSpace() {
    while (true) {
      int c = get();
      if (c == '%') {
        while (c >= 0 && c != '\n' && c != '\r') c = get();
      }
      if (!isSpace(c)) return c;
    }
  }

  /// Reads a name
  void readName(std::string& text) {
    while (isRegular(peek())) {
      int c = get();
      if (c == '#') {
        int high = PDFHexDecoder::digit(peek());
        if (high >= 0) {
          get();
          int low = PDFHexDecoder::digit(peek());
          if (low >= 0) {
            get();
            c = (high << 4) | low;
          }
        }
      }
      if (text.size() < 127) text += static_cast<char>(c);
    }
  }

  /// Reads a string in brackets
  void readString(std::string& text) {
    int level = 1;
    while (true) {
      int c = get();
      if (c < 0) return;
      if (c == '(') ++level;
      if (c == ')' && --level == 0) return;
      if (c == '\\') {
        c = get();
        switch (c) {
          case 'n':
            c = '\n';
            break;
          case 'r':
            c = '\r';
            break;
          case 't':
            c = '\t';
            break;
          case 'b':
            c = '\b';
            break;
          case 'f':
            c = '\f';
            break;
          case '\r':
            if (peek() == '\n') get();
            continue;
          case '\n':
            continue;
          default:
            if (c >= '0' && c <= '7') {
              c -= '0';
              for (uint8_t j = 0; j < 2 && peek() >= '0' && peek() <= '7'; ++j) {
                c = c * 8 + (get() - '0');
              }
            }
        }
      }
      if (text.size() < kMaxText) text += static_cast<char>(c);
    }
  }

  /// Reads a string with hex digits
  void readHex(std::string& text) {
    int value = 0;
    bool half = false;
    while (true) {
      int c = get();
      if (c < 0 || c == '>') break;
      int digit = PDFHexDecoder::digit(c);
      if (digit < 0) continue;
      value = ((value & 0x0F) << 4) | digit;
      if (half && text.size() < kMaxText) text += static_cast<char>(value);
      half = !half;
    }
    if (half) text += static_cast<char>(value << 4);
  }

  /// Reads a number
  void readNumber(PDFValue& result, int c) {
    bool negative = false, real = false;
    uint32_t value = 0;
    float decimals = 0, scale = 1;
    while (true) {
      if (c == '-') {
        negative = true;
      } else if (c == '.') {
        real = true;
      } else if (c >= '0' && c <= '9') {
        if (real) {
          if (scale > 1e-7f) {
            scale /= 10;
            decimals += (c - '0') * scale;
          }
        } else {
          value = value > 200000000UL ? 2000000000UL : value * 10 + (c - '0');
        }
      }
      c = peek();
      if (!((c >= '0' && c <= '9') || c == '.' || c == '-')) break;
      get();
    }
    if (real) {
      result.type = PDFValue::Type::Real;
      result.real = value + decimals;
      if (negative) result.real = -result.real;
    } else {
      result.type = PDFValue::Type::Int;
      result.integer = negative ? -static_cast<int32_t>(value) : value;
    }
  }

  /// Reads the entries of an array or dictionary
  void readItems(PDFValue& result, const char* end, uint8_t depth) {
    std::vector<PDFValue>& items = result.items;
    while (items.size() < kMaxItems) {
      PDFValue value = next(depth + 1);
      if (value.type == PDFValue::Type::End) return;
      if (value.type == PDFValue::Type::Keyword) {
        if (value.text == end) return;
        size_t n = items.size();
        if (value.text == "R" && n >= 2 && items[n - 1].isInt() &&
            items[n - 2].isInt()) {
          items.pop_back();
          items.back().type = PDFValue::Type::Ref;
        } else if (value.text == "endobj" || value.text == "stream") {
          return;  // the end is missing
        }
        continue;
      }
      items.push_back(std::move(value));
    }
  }

  /// Removes entries without name
  static void fixDictionary(PDFValue& result) {
    std::vector<PDFValue>& items = result.items;
    size_t used = 0;
    for (size_t j = 0; j + 1 < items.size();) {
      if (!items[j].isName()) {
        ++j;
        continue;
      }
      if (used != j) {
        items[used] = std::move(items[j]);
        items[used + 1] = std::move(items[j + 1]);
      }
      used += 2;
      j += 2;
    }
    items.resize(used);
  }
};
