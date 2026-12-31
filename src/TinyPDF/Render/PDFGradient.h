/**
 * @file PDFGradient.h
 * @brief Color gradients
 */
#pragma once

#include "PDFColorSpace.h"
#include "PDFPath.h"

/**
 * @brief Axial (type 2) and radial (type 3) gradients
 */
class PDFGradient {
 public:
  /// matrix: from the gradient to the page
  static std::shared_ptr<PDFGradient> load(PDFObjectReader& objects, const PDFValue& shading,
                                         const PDFValue& resources,
                                         const PDFMatrix& matrix, PDFWarningLog& warnings) {
    std::shared_ptr<PDFGradient> result = std::make_shared<PDFGradient>();
    int32_t type = objects.get(shading, "ShadingType").asInt();
    PDFValue coordinates = objects.get(shading, "Coords");
    const size_t count = type == 2 ? 4 : 6;
    if ((type != 2 && type != 3) || coordinates.size() < count || !matrix.isValid()) {
      warnings.add(PDFWarningPattern, F("shading type not supported"));
      return nullptr;
    }
    result->_isRadial = type == 3;
    for (size_t j = 0; j < count; ++j) {
      result->_c[j] = objects.at(coordinates, j).number();
    }
    PDFColorSpacePtr space = PDFColorSpace::load(
        objects, objects.get(shading, "ColorSpace"), resources, warnings);
    std::shared_ptr<PDFFunction> function =
        PDFFunction::load(objects, objects.get(shading, "Function"));
    if (!function || function->inputs() != 1 ||
        function->outputs() < space->components) {
      warnings.add(PDFWarningPattern, F("shading function not supported"));
      return nullptr;
    }
    PDFValue domain = objects.get(shading, "Domain");
    float t0 = objects.at(domain, 0).number(0), t1 = objects.at(domain, 1).number(1);
    PDFValue extend = objects.get(shading, "Extend");
    result->_extendStart = objects.at(extend, 0).asBool();
    result->_extendEnd = objects.at(extend, 1).asBool();
    for (int j = 0; j < kColors; ++j) {
      float t = t0 + (t1 - t0) * j / (kColors - 1);
      float values[PDFFunction::kMaxOutputs] = {};
      function->evaluate(&t, values);
      result->_colors.push_back(space->toRGB(values));
    }
    PDFValue box = objects.get(shading, "BBox");
    if (box.size() >= 4) {
      result->_hasBox = true;
      for (size_t j = 0; j < 4; ++j) result->_box[j] = objects.at(box, j).number();
      if (result->_box[0] > result->_box[2]) std::swap(result->_box[0], result->_box[2]);
      if (result->_box[1] > result->_box[3]) std::swap(result->_box[1], result->_box[3]);
    }
    result->_inverse = matrix.inverse();
    return result;
  }

  /// Color of the pixel: returns false if it is not painted
  bool color(int x, int y, PDFColor& result) const {
    PDFPoint p = _inverse.apply(x + 0.5f, y + 0.5f);
    if (_hasBox && (p.x < _box[0] || p.y < _box[1] || p.x >= _box[2] || p.y >= _box[3])) {
      return false;
    }
    float t = 0;
    if (!(_isRadial ? radial(p, t) : axial(p, t))) return false;
    if (t < 0) {
      if (!_extendStart) return false;
      t = 0;
    }
    if (t > 1) {
      if (!_extendEnd) return false;
      t = 1;
    }
    result = _colors[static_cast<int>(t * (kColors - 1) + 0.5f)];
    return true;
  }

 protected:
  static constexpr int kColors = 128;
  bool _isRadial = false, _extendStart = false, _extendEnd = false;
  float _c[6] = {};
  bool _hasBox = false;
  float _box[4] = {};  // visible area
  PDFMatrix _inverse;
  std::vector<PDFColor> _colors;

  /// Position in an axial gradient: false if there is none
  bool axial(PDFPoint p, float& t) const {
    float dx = _c[2] - _c[0], dy = _c[3] - _c[1], d = dx * dx + dy * dy;
    if (d == 0) return false;
    t = ((p.x - _c[0]) * dx + (p.y - _c[1]) * dy) / d;
    return true;
  }

  /// Finds the biggest circle which goes through the point
  bool radial(PDFPoint p, float& t) const {
    const float r0 = _c[2], dx = _c[3] - _c[0], dy = _c[4] - _c[1], dr = _c[5] - r0;
    const float px = p.x - _c[0], py = p.y - _c[1];
    const float a = dx * dx + dy * dy - dr * dr;
    const float b = px * dx + py * dy + r0 * dr;
    const float c = px * px + py * py - r0 * r0;
    float solutions[2];
    if (fabsf(a) < 1e-6f) {
      if (b == 0) return false;
      solutions[0] = solutions[1] = c / (2 * b);
    } else {
      float root = b * b - a * c;
      if (root < 0) return false;
      root = sqrtf(root);
      solutions[0] = (b + root) / a;
      solutions[1] = (b - root) / a;
      if (solutions[0] < solutions[1]) std::swap(solutions[0], solutions[1]);
    }
    for (float s : solutions) {
      if (r0 + s * dr < 0 || (s < 0 && !_extendStart) || (s > 1 && !_extendEnd)) continue;
      t = s;
      return true;
    }
    return false;
  }
};
