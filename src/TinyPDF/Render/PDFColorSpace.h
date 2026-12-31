/**
 * @file PDFColorSpace.h
 * @brief Functions and color spaces
 */
#pragma once

#include <memory>

#include "../PDFTypes.h"
#include "PDFObjectReader.h"

/**
 * @brief PDF functions of the types 0, 2 and 3
 */
class PDFFunction {
 public:
  static constexpr uint8_t kMaxOutputs = 8;

  /// Returns nullptr if the function is not supported
  static std::shared_ptr<PDFFunction> load(PDFObjectReader& objects, const PDFValue& value) {
    uint16_t count = 0;
    return load(objects, value, 0, count);
  }

  /// Number of results
  uint8_t outputs() const { return _outputs; }
  /// Number of input values which are needed by evaluate()
  uint8_t inputs() const { return _inputs; }

  /// Calculates the results for the input values
  void evaluate(const float* in, float* out) const {
    if (!_parts.empty() && _type == kArray) {
      for (size_t j = 0; j < _parts.size() && j < kMaxOutputs; ++j) {
        float values[kMaxOutputs];
        _parts[j]->evaluate(in, values);
        out[j] = values[0];
      }
      return;
    }
    float x = clamp(in[0], _domain[0], _domain[1]);
    if (_type == 0) {
      sample(in, out);
    } else if (_type == 2) {
      float t = _exponent == 1 ? x : powf(x, _exponent);
      for (uint8_t j = 0; j < _outputs; ++j) {
        out[j] = _values[j] + t * (_values[_outputs + j] - _values[j]);
      }
    } else {
      size_t k = 0;
      while (k < _bounds.size() && x >= _bounds[k]) ++k;
      float low = k == 0 ? _domain[0] : _bounds[k - 1];
      float high = k < _bounds.size() ? _bounds[k] : _domain[1];
      float e0 = _values[2 * k], e1 = _values[2 * k + 1];
      x = high > low ? e0 + (x - low) * (e1 - e0) / (high - low) : e0;
      _parts[k]->evaluate(&x, out);
    }
  }

 protected:
  static constexpr uint8_t kArray = 100;
  static constexpr uint16_t kMaxFunctions = 300;  // including all parts
  static constexpr size_t kMaxSamples = 70000;
  uint8_t _type = 0;
  uint8_t _outputs = 1;
  uint8_t _inputs = 1;
  std::vector<float> _domain;
  std::vector<float> _values;  // C0 and C1, Encode, or Decode
  std::vector<float> _bounds;
  std::vector<std::shared_ptr<PDFFunction>> _parts;
  float _exponent = 1;
  // samples
  std::vector<uint16_t> _size;
  std::vector<float> _encode;
  std::vector<uint8_t> _samples;  // reduced to 8 bits

  /// Loads a function or a part of it: count is the number of functions so far
  static std::shared_ptr<PDFFunction> load(PDFObjectReader& objects, const PDFValue& value,
                                           uint8_t depth, uint16_t& count) {
    if (depth > 4 || ++count > kMaxFunctions) return nullptr;
    std::shared_ptr<PDFFunction> result = std::make_shared<PDFFunction>();
    if (!result->read(objects, value, depth, count)) result.reset();
    return result;
  }

  /// Limits the value to the range: also if it is not a number
  static float clamp(float v, float low, float high) {
    return !(v >= low) ? low : v > high ? high : v;
  }

  /// Converts an array to numbers
  static std::vector<float> numbers(PDFObjectReader& objects, const PDFValue& array) {
    std::vector<float> result;
    for (size_t j = 0; j < array.size(); ++j) {
      result.push_back(objects.at(array, j).number());
    }
    return result;
  }

  /// Reads the definition of the function
  bool read(PDFObjectReader& objects, const PDFValue& value, uint8_t depth,
            uint16_t& count) {
    if (value.isArray()) {
      // one function for each output
      _type = kArray;
      if (value.size() == 0 || value.size() > kMaxOutputs) return false;
      for (size_t j = 0; j < value.size(); ++j) {
        _parts.push_back(load(objects, objects.at(value, j), depth + 1, count));
        if (!_parts.back() || _parts.back()->inputs() != _parts[0]->inputs()) return false;
      }
      _inputs = _parts[0]->inputs();
      _outputs = _parts.size();
      return true;
    }
    if (!value.isDict()) return false;
    _type = objects.get(value, "FunctionType").asInt(255);
    _domain = numbers(objects, objects.get(value, "Domain"));
    if (_domain.size() < 2) return false;
    if (_type == 2) {
      _exponent = objects.get(value, "N").number(1);
      std::vector<float> c0 = numbers(objects, objects.get(value, "C0"));
      std::vector<float> c1 = numbers(objects, objects.get(value, "C1"));
      if (c0.empty()) c0.push_back(0);
      if (c1.empty()) c1.push_back(1);
      if (c0.size() != c1.size() || c0.size() > kMaxOutputs) return false;
      _outputs = c0.size();
      _values = c0;
      _values.insert(_values.end(), c1.begin(), c1.end());
      return true;
    }
    if (_type == 3) {
      PDFValue parts = objects.get(value, "Functions");
      _bounds = numbers(objects, objects.get(value, "Bounds"));
      _values = numbers(objects, objects.get(value, "Encode"));
      if (parts.size() == 0 || parts.size() > 100 ||
          _bounds.size() + 1 != parts.size() || _values.size() < 2 * parts.size()) {
        return false;
      }
      for (size_t j = 0; j < parts.size(); ++j) {
        _parts.push_back(load(objects, objects.at(parts, j), depth + 1, count));
        if (!_parts.back() || _parts.back()->inputs() != 1) return false;
      }
      _outputs = _parts[0]->outputs();
      for (auto& part : _parts) {
        if (part->outputs() != _outputs) return false;
      }
      return true;
    }
    return _type == 0 && readSamples(objects, value);
  }

  /// Reads the table of a function of type 0
  bool readSamples(PDFObjectReader& objects, const PDFValue& value) {
    std::vector<float> range = numbers(objects, objects.get(value, "Range"));
    std::vector<float> size = numbers(objects, objects.get(value, "Size"));
    int32_t bits = objects.get(value, "BitsPerSample").asInt();
    const size_t inputs = _domain.size() / 2;
    if (range.size() < 2 || range.size() / 2 > kMaxOutputs || size.size() != inputs ||
        inputs > 4 || (bits != 8 && bits != 16 && bits != 32)) {
      return false;
    }
    _outputs = range.size() / 2;
    _inputs = inputs;
    _values = numbers(objects, objects.get(value, "Decode"));
    if (_values.size() < range.size()) _values = range;
    _encode = numbers(objects, objects.get(value, "Encode"));
    size_t count = _outputs;
    for (size_t j = 0; j < inputs; ++j) {
      if (size[j] < 1 || size[j] > 65535) return false;
      _size.push_back(static_cast<uint16_t>(size[j]));
      if (_size[j] > kMaxSamples / count) return false;  // count could overflow
      count *= _size[j];
      if (_encode.size() < 2 * (j + 1)) {
        _encode.resize(2 * j);
        _encode.push_back(0);
        _encode.push_back(size[j] - 1);
      }
    }
    PDFByteSourcePtr in = objects.openStream(value);
    if (!in) return false;
    _samples.resize(count);
    for (size_t j = 0; j < count; ++j) {
      int c = in->read();
      _samples[j] = c < 0 ? 0 : c;
      for (int32_t k = 8; k < bits; k += 8) in->read();
    }
    return true;
  }

  /// Linear interpolation for the first input, the others are rounded
  void sample(const float* in, float* out) const {
    size_t index = 0, step = 1;
    float rest = 0;
    size_t next = 0;
    for (size_t j = 0; j < _size.size(); ++j) {
      float low = _domain[2 * j], high = _domain[2 * j + 1];
      float x = clamp(in[j], low, high);
      x = high > low ? _encode[2 * j] + (x - low) *
                                            (_encode[2 * j + 1] - _encode[2 * j]) /
                                            (high - low)
                     : 0;
      x = clamp(x, 0, _size[j] - 1);
      if (j == 0) {
        size_t pos = static_cast<size_t>(x);
        rest = x - pos;
        next = pos + 1U < _size[0] ? 1 : 0;
        index = pos;
      } else {
        index += step * static_cast<size_t>(x + 0.5f);
      }
      step *= _size[j];
    }
    for (uint8_t j = 0; j < _outputs; ++j) {
      float a = _samples[index * _outputs + j];
      float b = _samples[(index + next) * _outputs + j];
      float v = (a + (b - a) * rest) / 255.0f;
      out[j] = _values[2 * j] + v * (_values[2 * j + 1] - _values[2 * j]);
    }
  }
};

/**
 * @brief Converts color values to RGB
 */
class PDFColorSpace {
 public:
  enum class Kind : uint8_t { Gray, RGB, CMYK, Lab, Indexed, Tint, Pattern };
  static constexpr uint8_t kMaxComponents = 32;

  Kind kind = Kind::Gray;
  uint8_t components = 1;

  /// Color space without parameters
  static std::shared_ptr<PDFColorSpace> make(Kind kind) {
    std::shared_ptr<PDFColorSpace> result = std::make_shared<PDFColorSpace>();
    result->kind = kind;
    result->components = kind == Kind::RGB || kind == Kind::Lab ? 3
                         : kind == Kind::CMYK                   ? 4
                                                                : 1;
    return result;
  }

  /// Color space with the indicated number of components
  static std::shared_ptr<PDFColorSpace> ofComponents(int32_t count) {
    return make(count == 3 ? Kind::RGB : count == 4 ? Kind::CMYK : Kind::Gray);
  }

  /// Value: name or array. The names can be defined in the resources.
  static std::shared_ptr<PDFColorSpace> load(PDFObjectReader& objects, PDFValue value,
                                             const PDFValue& resources,
                                             PDFWarningLog& warnings, uint8_t depth = 0) {
    if (depth > 6) {
      warnings.add(PDFWarningColor, F("too many nested color spaces"));
      return make(Kind::Gray);
    }
    if (value.isName()) {
      const std::string& name = value.text;
      if (name == "DeviceGray" || name == "G" || name == "CalGray") {
        return make(Kind::Gray);
      }
      if (name == "DeviceRGB" || name == "RGB" || name == "CalRGB") {
        return make(Kind::RGB);
      }
      if (name == "DeviceCMYK" || name == "CMYK") return make(Kind::CMYK);
      if (name == "Pattern") return make(Kind::Pattern);
      PDFValue other =
          objects.get(objects.get(resources, "ColorSpace"), name.c_str());
      if (other.isNull()) {
        warnings.add(PDFWarningColor, F("color space not found"));
        return make(Kind::Gray);
      }
      return load(objects, other, resources, warnings, depth + 1);
    }
    if (!value.isArray() || value.size() == 0) return make(Kind::Gray);
    const std::string type = objects.at(value, 0).text;
    if (value.size() == 1 || type == "CalGray" || type == "CalRGB") {
      return load(objects, objects.at(value, 0), PDFValue(), warnings, depth + 1);
    }
    if (type == "ICCBased") {
      PDFValue profile = objects.at(value, 1);
      return ofComponents(objects.get(profile, "N").asInt(3));
    }
    if (type == "Lab") {
      std::shared_ptr<PDFColorSpace> result = make(Kind::Lab);
      PDFValue parameters = objects.at(value, 1);
      PDFValue white = objects.get(parameters, "WhitePoint");
      for (uint8_t j = 0; j < 3; ++j) {
        result->_white[j] = objects.at(white, j).number(1);
      }
      PDFValue range = objects.get(parameters, "Range");
      for (uint8_t j = 0; j < 4 && range.size() >= 4; ++j) {
        result->_range[j] = objects.at(range, j).number();
      }
      return result;
    }
    if (type == "Pattern") {
      std::shared_ptr<PDFColorSpace> result = make(Kind::Pattern);
      result->_base =
          load(objects, objects.at(value, 1), resources, warnings, depth + 1);
      return result;
    }
    if (type == "Indexed" || type == "I") {
      std::shared_ptr<PDFColorSpace> result = make(Kind::Indexed);
      result->_base =
          load(objects, objects.at(value, 1), resources, warnings, depth + 1);
      int32_t last = objects.at(value, 2).asInt();
      last = last < 0 ? 0 : last > 255 ? 255 : last;
      result->loadPalette(objects, objects.at(value, 3), last + 1);
      return result;
    }
    if (type == "Separation" || type == "DeviceN") {
      std::shared_ptr<PDFColorSpace> result = make(Kind::Tint);
      PDFValue names = objects.at(value, 1);
      size_t count = names.isArray() ? names.size() : 1;
      result->components = count < 1                ? 1
                           : count > kMaxComponents ? kMaxComponents
                                                    : count;
      result->_isNone = names.isName("None");
      result->_base =
          load(objects, objects.at(value, 2), resources, warnings, depth + 1);
      result->_function = PDFFunction::load(objects, objects.at(value, 3));
      if (result->_function &&
          (result->_function->outputs() < result->_base->components ||
           result->_function->inputs() != result->components)) {
        result->_function.reset();
      }
      if (!result->_function) {
        warnings.add(PDFWarningColor, F("color function not supported"));
      }
      return result;
    }
    warnings.add(PDFWarningColor, F("color space not supported"));
    return make(Kind::Gray);
  }

  /// Color space of the palette, tint or pattern
  const std::shared_ptr<PDFColorSpace>& base() const { return _base; }

  /// Color values at the start
  void initialColor(float* values) const {
    for (uint8_t j = 0; j < components; ++j) {
      values[j] = kind == Kind::Tint || (kind == Kind::CMYK && j == 3) ? 1 : 0;
    }
  }

  /// Range of the values in images
  void range(uint8_t component, uint8_t bits, float& low, float& high) const {
    low = 0;
    high = 1;
    if (kind == Kind::Indexed) high = (1U << bits) - 1;
    if (kind == Kind::Lab) {
      low = component == 0 ? 0 : _range[2 * component - 2];
      high = component == 0 ? 100 : _range[2 * component - 1];
    }
  }

  /// Converts the components of a color
  PDFColor toRGB(const float* v) const {
    switch (kind) {
      case Kind::Gray:
        return PDFColor(toByte(v[0]));
      case Kind::RGB:
        return PDFColor(toByte(v[0]), toByte(v[1]), toByte(v[2]));
      case Kind::CMYK:
        return fromCMYK(toByte(v[0]), toByte(v[1]), toByte(v[2]), toByte(v[3]));
      case Kind::Lab:
        return fromLab(v);
      case Kind::Indexed: {
        int index = static_cast<int>(v[0] + 0.5f), count = _palette.size() / 3;
        if (count == 0) return PDFColor(0);
        index = index < 0 ? 0 : index >= count ? count - 1 : index;
        const uint8_t* c = &_palette[index * 3];
        return PDFColor(c[0], c[1], c[2]);
      }
      case Kind::Tint: {
        if (_function) {
          float out[PDFFunction::kMaxOutputs] = {};
          _function->evaluate(v, out);
          return _base->toRGB(out);
        }
        float sum = 0;
        for (uint8_t j = 0; j < components; ++j) sum += v[j];
        return PDFColor(toByte(1 - sum));
      }
      default:
        return PDFColor(128);
    }
  }

  /// Converts a CMYK color
  static PDFColor fromCMYK(uint8_t c, uint8_t m, uint8_t y, uint8_t k) {
    const uint16_t white = 255 - k;
    return PDFColor((255 - c) * white / 255, (255 - m) * white / 255,
                    (255 - y) * white / 255);
  }

  /// Converts 0.0 - 1.0 to 0 - 255
  static uint8_t toByte(float v) {
    return !(v > 0) ? 0 : v >= 1 ? 255 : static_cast<uint8_t>(v * 255 + 0.5f);
  }

 protected:
  std::shared_ptr<PDFColorSpace> _base;
  std::shared_ptr<PDFFunction> _function;
  std::vector<uint8_t> _palette;  // RGB
  float _white[3] = {0.95f, 1, 1.09f};
  float _range[4] = {-100, 100, -100, 100};  // a and b of Lab
  bool _isNone = false;

  /// Reads the colors of an indexed color space
  void loadPalette(PDFObjectReader& objects, const PDFValue& data, uint16_t count) {
    PDFByteSourcePtr in =
        data.isString()
            ? PDFByteSourcePtr(new PDFMemoryByteSource(data.text.data(), data.text.size()))
            : objects.openStream(data);
    if (!in) return;
    const uint8_t n = _base->components;
    float values[kMaxComponents];
    for (uint16_t j = 0; j < count; ++j) {
      for (uint8_t k = 0; k < n; ++k) {
        float low, high;
        _base->range(k, 8, low, high);
        int c = in->read();
        if (c < 0) return;
        values[k] = low + (high - low) * c / 255.0f;
      }
      PDFColor color = _base->toRGB(values);
      _palette.push_back(color.r);
      _palette.push_back(color.g);
      _palette.push_back(color.b);
    }
  }

  /// Converts a CIE L*a*b* color
  PDFColor fromLab(const float* v) const {
    float m = (v[0] + 16) / 116, l = m + v[1] / 500, n = m - v[2] / 200;
    float x = _white[0] * labValue(l), y = _white[1] * labValue(m),
          z = _white[2] * labValue(n);
    // adapt the white point to D65
    x *= 0.9505f / _white[0];
    z *= 1.089f / _white[2];
    return PDFColor(gamma(3.2406f * x - 1.5372f * y - 0.4986f * z),
                    gamma(-0.9689f * x + 1.8758f * y + 0.0415f * z),
                    gamma(0.0557f * x - 0.2040f * y + 1.0570f * z));
  }
  /// Inverse of the nonlinear Lab function
  static float labValue(float v) {
    return v >= 6.0f / 29 ? v * v * v : 108.0f / 841 * (v - 4.0f / 29);
  }
  /// Converts a linear value to sRGB
  static uint8_t gamma(float v) {
    if (v <= 0) return 0;
    return toByte(v <= 0.0031308f ? 12.92f * v : 1.055f * powf(v, 1 / 2.4f) - 0.055f);
  }
};

using PDFColorSpacePtr = std::shared_ptr<PDFColorSpace>;
