// Minimal test support: CHECK macros, outputs, and a small PDF reader
#pragma once

#include <Arduino.h>
#include <TinyPDF.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

static int failures = 0;
static int checks = 0;

#define CHECK(condition)                                             \
  do {                                                               \
    ++checks;                                                        \
    if (!(condition)) {                                              \
      ++failures;                                                    \
      printf("%s:%d: failed: %s\n", __FILE__, __LINE__, #condition); \
    }                                                                \
  } while (0)

inline int testResult() {
  printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}

/**
 * @brief Collects the output. Can simulate slow and full outputs.
 */
class StringPrint : public Print {
 public:
  std::string text;
  size_t maxWrite = SIZE_MAX;  // bytes which are accepted by a single write
  size_t capacity = SIZE_MAX;

  using Print::write;
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* data, size_t len) override {
    if (len > maxWrite) len = maxWrite;
    if (len > capacity - text.size()) len = capacity - text.size();
    text.append(reinterpret_cast<const char*>(data), len);
    return len;
  }
};

/**
 * @brief Provides the data like a file
 */
class StringStream : public Stream {
 public:
  explicit StringStream(const std::string& data) : _data(data) { setTimeout(1); }
  int available() override { return _data.size() - _pos; }
  int read() override {
    return _pos < _data.size() ? static_cast<uint8_t>(_data[_pos++]) : -1;
  }
  int peek() override {
    return _pos < _data.size() ? static_cast<uint8_t>(_data[_pos]) : -1;
  }
  size_t write(uint8_t) override { return 0; }

 private:
  std::string _data;
  size_t _pos = 0;
};

inline std::string readFile(const std::string& name) {
  std::ifstream in(name, std::ios::binary);
  if (!in) {
    printf("Could not read %s\n", name.c_str());
    exit(1);
  }
  return std::string(std::istreambuf_iterator<char>(in),
                     std::istreambuf_iterator<char>());
}

inline std::string testFile(const char* name) {
  return readFile(std::string(TEST_DATA_DIR "/") + name);
}

inline size_t count(const std::string& text, const std::string& part) {
  size_t result = 0;
  for (size_t p = text.find(part); p != std::string::npos;
       p = text.find(part, p + 1)) {
    ++result;
  }
  return result;
}

inline std::string runLengthDecode(const std::string& in) {
  std::string out;
  for (size_t j = 0; j < in.size();) {
    uint8_t len = in[j++];
    if (len == 128) {
      CHECK(j == in.size());
      return out;
    }
    if (len < 128) {
      CHECK(j + len + 1 <= in.size());
      out += in.substr(j, len + 1);
      j += len + 1;
    } else {
      out.append(257 - len, in[j++]);
    }
  }
  CHECK(!"end of data is missing");
  return out;
}

/**
 * @brief Reads the document with the help of the table at the end
 */
class PDFReader {
 public:
  std::vector<std::string> objects;  // by id

  explicit PDFReader(const std::string& pdf) {
    CHECK(pdf.compare(0, 8, "%PDF-1.5") == 0);
    CHECK(pdf.size() > 6 && pdf.substr(pdf.size() - 6) == "%%EOF\n");
    size_t p = pdf.rfind("startxref\n");
    CHECK(p != std::string::npos);
    if (p == std::string::npos) return;
    size_t table = atol(pdf.c_str() + p + 10);
    CHECK(pdf.compare(table, 7, "xref\n0 ") == 0);
    int size = atoi(pdf.c_str() + table + 7);
    p = pdf.find('\n', table + 7) + 1;
    CHECK(pdf.compare(p, 20, "0000000000 65535 f \n") == 0);
    CHECK(pdf.compare(p + 20 * size, 7, "trailer") == 0);
    CHECK(pdf.find("/Size " + std::to_string(size), p) != std::string::npos);
    objects.push_back("");
    std::vector<size_t> offsets{table};
    for (int id = 1; id < size; ++id) {
      offsets.push_back(atol(pdf.c_str() + p + 20 * id));
    }
    std::sort(offsets.begin(), offsets.end());
    for (int id = 1; id < size; ++id) {
      std::string entry = pdf.substr(p + 20 * id, 20);
      CHECK(entry.substr(10) == " 00000 n \n");
      size_t offset = atol(entry.c_str());
      std::string head = std::to_string(id) + " 0 obj\n";
      CHECK(pdf.compare(offset, head.size(), head) == 0);
      // the data up to the next object
      auto next = std::upper_bound(offsets.begin(), offsets.end(), offset);
      CHECK(next != offsets.end());
      if (next == offsets.end()) return;
      offset += head.size();
      objects.push_back(pdf.substr(offset, *next - offset));
    }
    for (int id = 1; id < size; ++id) {
      std::string& object = objects[id];
      size_t end = object.find("\nendobj\n");
      size_t start = object.find("stream\n");
      if (start != std::string::npos && start < end) {
        // the length must lead us exactly to the end
        size_t len = atol(objects[id + 1].c_str());
        CHECK(object.compare(start + 7 + len, 18, "\nendstream\nendobj\n") == 0);
        end = start + 7 + len + 10;
      }
      object.resize(end);
    }
  }

  std::string dictionary(int id) const {
    return objects[id].substr(0, objects[id].find("stream\n"));
  }

  std::string stream(int id) const {
    const std::string& object = objects[id];
    size_t start = object.find("stream\n") + 7;
    return object.substr(start, object.size() - 10 - start);
  }

  /// Decoded pixels
  std::string pixels(const PDFImage& image) const {
    std::string data = stream(image.id);
    return dictionary(image.id).find("RunLengthDecode") == std::string::npos
               ? data
               : runLengthDecode(data);
  }

  /// All page contents
  std::string content() const {
    std::string result;
    for (size_t id = 1; id < objects.size(); ++id) {
      if (objects[id].compare(0, 10, "<</Length ") == 0) result += stream(id);
    }
    return result;
  }
};
