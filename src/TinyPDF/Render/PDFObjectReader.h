/**
 * @file PDFObjectReader.h
 * @brief Access to the objects of a PDF file
 */
#pragma once

#include "PDFValue.h"
#include "PDFWarningLog.h"

/**
 * @brief Result of PDFRenderer::error()
 */
enum class PDFReadError : uint8_t {
  None,
  NotPDF,     ///< no PDF or too damaged
  Encrypted,  ///< encrypted documents are not supported
  NoPage      ///< the page does not exist
};

/**
 * @brief Finds and reads the objects of a PDF file. The table with the positions
 * stays in the file if possible. Only the compressed tables, which were
 * introduced with PDF 1.5, need 8 bytes of RAM per object.
 */
class PDFObjectReader {
 public:
  /// Problems of the current page
  PDFWarningLog warnings;

  /// Reads the object table: the input must stay valid
  bool open(PDFInput& in) {
    close();
    _in = &in;
    _size = in.size();
    if (!findHeader()) return fail(PDFReadError::NotPDF);
    uint32_t start = findStart();
    if (start == 0 || !loadTables(start) || !hasPages()) {
      if (!rebuild()) return fail(PDFReadError::NotPDF);
    }
    if (!_trailer.get("Encrypt").isNull()) return fail(PDFReadError::Encrypted);
    return true;
  }

  /// Releases all memory
  void close() {
    _in = nullptr;
    _sections.clear();
    _entries.clear();
    _entries.shrink_to_fit();
    _trailer = PDFValue();
    _rebuilt = false;
    _error = PDFReadError::None;
  }

  /// True if a document is open
  bool isOpen() const { return _in != nullptr; }
  /// Reason why the document or page could not be opened
  PDFReadError error() const { return _error; }
  /// The file of the document
  PDFInput& input() { return *_in; }

  /// Reads the object with the indicated id
  PDFValue load(uint32_t id) {
    PDFValue result;
    if (_in == nullptr) return result;
    if (_level > 8) {
      warnings.add(PDFWarningContent, F("too many nested objects"));
      return result;
    }
    Entry entry;
    if (!find(id, entry)) return result;
    ++_level;
    if (entry.type == kCompressed) {
      result = loadCompressed(entry.pos, id);
    } else if (!readObject(entry.pos, id, result)) {
      // the table is wrong
      if (_rebuilt || !rebuild() || !find(id, entry) || entry.type != kNormal ||
          !readObject(entry.pos, id, result)) {
        warnings.add(PDFWarningContent, F("object not found"));
      }
    }
    --_level;
    return result;
  }

  /// Follows the reference
  PDFValue resolve(const PDFValue& value) {
    if (!value.isRef()) return value;
    PDFValue result = load(value.integer);
    for (uint8_t j = 0; j < 8 && result.isRef(); ++j) result = load(result.integer);
    return result;
  }
  /// Entry of a dictionary
  PDFValue get(const PDFValue& dict, const char* name) {
    return resolve(dict.get(name));
  }
  /// Entry with an alternative short name: for inline images
  PDFValue get(const PDFValue& dict, const char* name, const char* shortName) {
    const PDFValue& value = dict.get(name);
    return resolve(value.isNull() ? dict.get(shortName) : value);
  }
  /// Entry of an array
  PDFValue at(const PDFValue& array, size_t index) { return resolve(array.at(index)); }

  /// Decoded data of a stream. If the last filter is an image format, like
  /// DCTDecode, we stop there and provide its name.
  PDFByteSourcePtr openStream(const PDFValue& stream, std::string* format = nullptr,
                          PDFValue* formatParameters = nullptr) {
    if (!stream.isStream()) return PDFByteSourcePtr();
    return addFilters(PDFByteSourcePtr(new PDFInputByteSource(*_in, stream.streamPos,
                                                      streamLength(stream))),
                      stream, format, formatParameters);
  }

  /// Adds the decoders which are defined in the dictionary
  PDFByteSourcePtr addFilters(PDFByteSourcePtr source, const PDFValue& dict,
                          std::string* format, PDFValue* formatParameters) {
    PDFValue filters = get(dict, "Filter", "F");
    PDFValue parameters = get(dict, "DecodeParms", "DP");
    size_t count = filters.isArray() ? filters.size() : filters.isName() ? 1 : 0;
    for (size_t j = 0; j < count; ++j) {
      PDFValue name = filters.isArray() ? at(filters, j) : filters;
      PDFValue parameter = parameters.isArray() ? at(parameters, j) : parameters;
      const std::string& text = name.text;
      if (text == "FlateDecode" || text == "Fl") {
        source.reset(new PDFInflateDecoder(std::move(source)));
        source = addPredictor(std::move(source), parameter);
      } else if (text == "LZWDecode" || text == "LZW") {
        bool early = get(parameter, "EarlyChange").asInt(1) != 0;
        source.reset(new PDFLzwDecoder(std::move(source), early));
        source = addPredictor(std::move(source), parameter);
      } else if (text == "RunLengthDecode" || text == "RL") {
        source.reset(new PDFRunLengthDecoder(std::move(source)));
      } else if (text == "ASCIIHexDecode" || text == "AHx") {
        source.reset(new PDFHexDecoder(std::move(source)));
      } else if (text == "ASCII85Decode" || text == "A85") {
        source.reset(new PDFAscii85Decoder(std::move(source)));
      } else if (text != "Crypt") {
        if (format == nullptr) {
          warnings.add(PDFWarningContent, F("filter not supported"));
          return PDFByteSourcePtr();
        }
        *format = text;
        if (formatParameters != nullptr) *formatParameters = parameter;
        break;
      }
    }
    return source;
  }

  /// Loads all data of a stream: returns false if it is too big
  bool loadStream(const PDFValue& stream, PDFBuffer& data, size_t maxSize) {
    PDFByteSourcePtr source = openStream(stream);
    if (!source) return false;
    // the size of fonts is usually known
    int32_t expected = get(stream, "Length1").asInt();
    size_t capacity = expected > 0 ? expected + 1 : 1024, used = 0;
    if (capacity > maxSize) capacity = maxSize;
    if (!data.allocate(capacity)) return outOfMemory();
    while (true) {
      used += source->read(data.data() + used, capacity - used);
      if (used < capacity) break;
      if (capacity >= maxSize) {
        if (source->read() < 0) break;  // the size is exactly the limit
        return false;
      }
      capacity = capacity + capacity / 2;
      if (capacity > maxSize) capacity = maxSize;
      if (!data.resize(capacity)) return outOfMemory();
    }
    // a small rest is not worth to be copied
    if (used + 256 > capacity) {
      data.truncate(used);
      return true;
    }
    return data.resize(used);
  }

  // ---- pages

  /// Number of pages
  uint32_t pageCount() {
    PDFValue pages = get(get(_trailer, "Root"), "Pages");
    int32_t count = get(pages, "Count").asInt(-1);
    if (count >= 0) return count;
    uint32_t left = maxNodes();
    return pages.get("Kids").isNull() ? 1 : countPages(pages, 0, left);
  }

  /// Page with the inherited attributes: index starts with 0
  bool loadPage(uint32_t index, PDFValue& page) {
    page = PDFValue();
    PDFValue pages = get(get(_trailer, "Root"), "Pages");
    PDFValue inherited(PDFValue::Type::Dict);
    uint32_t left = maxNodes();
    if (!findPage(pages, index, inherited, page, 0, left)) {
      _error = PDFReadError::NoPage;
      PDFLogger.error(F("page does not exist"));
      return false;
    }
    _error = PDFReadError::None;
    return true;
  }

 protected:
  static constexpr uint8_t kFree = 0, kNormal = 1, kCompressed = 2;

  /**
   * @brief Part of the table: in the file or in _entries
   */
  struct Section {
    uint32_t first;
    uint32_t count;
    uint32_t pos;
    uint8_t entrySize;  // 0: in _entries
  };
  /**
   * @brief Object of a compressed cross-reference table
   */
  struct Entry {
    uint32_t pos;  // position or the id of the object stream
    uint8_t type;
  };

  PDFInput* _in = nullptr;
  uint32_t _size = 0;
  std::vector<Section> _sections;
  std::vector<Entry> _entries;
  PDFValue _trailer;
  uint8_t _level = 0;
  bool _rebuilt = false;
  PDFReadError _error = PDFReadError::None;

  /// Closes the document and records the error
  bool fail(PDFReadError error) {
    close();
    _error = error;
    PDFLogger.error(error == PDFReadError::Encrypted
                                    ? F("encrypted documents are not supported")
                                    : F("not a valid PDF document"));
    return false;
  }

  /// Reports that there is not enough memory
  bool outOfMemory() {
    warnings.add(PDFWarningMemory, F("not enough memory"));
    return false;
  }

  /// Checks if this is a PDF document
  bool findHeader() {
    PDFInputByteSource in(*_in, 0, 1024);
    const char* text = "%PDF-";
    uint8_t match = 0;
    for (int c = in.read(); c >= 0; c = in.read()) {
      match = c == text[match] ? match + 1 : c == '%' ? 1 : 0;
      if (match == 5) return true;
    }
    return false;
  }

  /// Position of the last table: 0 if there is none
  uint32_t findStart() {
    uint32_t from = _size > 1024 ? _size - 1024 : 0;
    PDFInputByteSource in(*_in, from);
    const char* text = "startxref";
    uint8_t match = 0;
    uint32_t result = 0;
    for (int c = in.read(); c >= 0; c = in.read()) {
      match = c == text[match] ? match + 1 : c == 's' ? 1 : 0;
      if (match == 9) {
        uint32_t value = 0;
        do {
          c = in.read();
        } while (PDFLexer::isSpace(c));
        for (; c >= '0' && c <= '9'; c = in.read()) value = value * 10 + (c - '0');
        result = value;
        match = 0;
      }
    }
    return result < _size ? result : 0;
  }

  /// Checks if the pages can be found
  bool hasPages() {
    return get(get(_trailer, "Root"), "Pages").isDict() ||
           !_trailer.get("Encrypt").isNull();
  }

  /// Reads all object tables: false if they are damaged
  bool loadTables(uint32_t pos) {
    std::vector<uint32_t> visited;
    while (pos != 0) {
      for (uint32_t other : visited) {
        if (other == pos) return true;
      }
      visited.push_back(pos);
      PDFInputByteSource in(*_in, pos);
      PDFLexer lexer(in);
      PDFValue value = lexer.next();
      PDFValue trailer;
      if (value.isKeyword("xref")) {
        if (!loadTable(in, lexer, trailer)) return false;
        const PDFValue& extra = trailer.get("XRefStm");
        if (extra.isInt()) {
          PDFValue ignore;
          readTableStream(extra.integer, ignore);
        }
      } else if (value.isInt()) {
        if (!readTableStream(pos, trailer)) return false;
      } else {
        return false;
      }
      if (_trailer.isNull()) _trailer = trailer;
      const PDFValue& previous = trailer.get("Prev");
      pos = previous.isNumber() && previous.asInt() > 0 ? previous.asInt() : 0;
      if (pos >= _size) pos = 0;
    }
    return _trailer.isDict();
  }

  /// Reads a table in text format
  bool loadTable(PDFInputByteSource& in, PDFLexer& lexer, PDFValue& trailer) {
    uint32_t pos = 0;
    PDFLexer* current = &lexer;
    PDFInputByteSource* source = &in;
    std::unique_ptr<PDFInputByteSource> nextSource;
    std::unique_ptr<PDFLexer> nextLexer;
    while (true) {
      PDFValue first = current->next();
      if (first.isKeyword("trailer")) {
        trailer = current->next();
        return trailer.isDict();
      }
      PDFValue count = current->next();
      if (!first.isInt() || !count.isInt() || first.integer < 0 ||
          count.integer < 0) {
        return false;
      }
      while (PDFLexer::isSpace(current->peek())) current->get();
      pos = source->position() - current->pending();
      uint8_t size = 20;
      if (count.integer > 0) {
        size = entrySize(pos, count.integer);
        if (size == 0) return false;
        _sections.push_back({static_cast<uint32_t>(first.integer),
                             static_cast<uint32_t>(count.integer), pos, size});
      }
      pos += static_cast<uint32_t>(count.integer) * size;
      nextLexer.reset();
      nextSource.reset(new PDFInputByteSource(*_in, pos));
      nextLexer.reset(new PDFLexer(*nextSource));
      source = nextSource.get();
      current = nextLexer.get();
    }
  }

  /// The entries should have 20 bytes, but there are also files with 19 or 21
  uint8_t entrySize(uint32_t pos, uint32_t count) {
    for (uint8_t size : {20, 19, 21}) {
      uint8_t type = 0;
      _in->read(pos + (count - 1) * size + 17, &type, 1);
      if (type == 'n' || type == 'f') return size;
    }
    return 0;
  }

  /// Reads a compressed table
  bool readTableStream(uint32_t pos, PDFValue& trailer) {
    if (!readObject(pos, 0, trailer) || !trailer.isStream()) return false;
    const PDFValue& widths = trailer.get("W");
    if (!widths.isArray() || widths.size() < 3) return false;
    uint8_t width[3];
    for (uint8_t j = 0; j < 3; ++j) {
      int32_t value = widths.at(j).asInt(-1);
      if (value < 0 || value > 8) return false;
      width[j] = value;
    }
    PDFValue index = trailer.get("Index");
    if (!index.isArray()) {
      index = PDFValue(PDFValue::Type::Array);
      index.items.push_back(PDFValue::ofInt(0));
      index.items.push_back(trailer.get("Size"));
    }
    PDFByteSourcePtr in = openStream(trailer);
    if (!in) return false;
    for (size_t j = 0; j + 1 < index.size(); j += 2) {
      int32_t first = index.at(j).asInt(-1), count = index.at(j + 1).asInt(-1);
      if (first < 0 || count < 0) return false;
      Section section{static_cast<uint32_t>(first), 0,
                      static_cast<uint32_t>(_entries.size()), 0};
      for (; count > 0; --count) {
        uint32_t fields[3] = {width[0] == 0 ? 1U : 0U, 0, 0};
        bool isEnd = false;
        for (uint8_t k = 0; k < 3; ++k) {
          for (uint8_t b = 0; b < width[k]; ++b) {
            int c = in->read();
            if (c < 0) isEnd = true;
            fields[k] = (fields[k] << 8) | (c & 0xFF);
          }
        }
        if (isEnd) break;
        uint8_t type = fields[0] <= 2 ? fields[0] : 0;
        _entries.push_back({fields[1], type});
        ++section.count;
      }
      _sections.push_back(section);
    }
    return true;
  }

  /// Finds the position of an object
  bool find(uint32_t id, Entry& entry) {
    for (const Section& section : _sections) {
      if (id < section.first || id - section.first >= section.count) continue;
      const uint32_t index = id - section.first;
      if (section.entrySize == 0) {
        entry = _entries[section.pos + index];
      } else {
        uint8_t data[18];
        if (_in->read(section.pos + index * section.entrySize, data, 18) != 18) {
          continue;
        }
        entry.pos = 0;
        for (uint8_t j = 0; j < 10; ++j) {
          if (data[j] >= '0' && data[j] <= '9') {
            entry.pos = entry.pos * 10 + (data[j] - '0');
          }
        }
        entry.type = data[17] == 'n' ? kNormal : kFree;
      }
      if (entry.type != kFree) return true;
    }
    return false;
  }

  /// Reads the object at the position: id 0 accepts any object
  bool readObject(uint32_t pos, uint32_t id, PDFValue& result) {
    PDFInputByteSource in(*_in, pos);
    PDFLexer lexer(in);
    PDFValue number = lexer.next();
    if (!number.isInt() || (id != 0 && number.integer != static_cast<int32_t>(id)) ||
        !lexer.next().isInt() || !lexer.next().isKeyword("obj")) {
      return false;
    }
    result = lexer.next();
    if (result.isInt()) {
      // could be a reference
      PDFValue generation = lexer.next();
      if (generation.isInt() && lexer.next().isKeyword("R")) {
        result.type = PDFValue::Type::Ref;
      }
    } else if (result.isDict() && lexer.next().isKeyword("stream")) {
      if (lexer.peek() == '\r') lexer.get();
      if (lexer.peek() == '\n') lexer.get();
      result.streamPos = in.position() - lexer.pending();
    } else if (result.type == PDFValue::Type::Keyword) {
      result = PDFValue();  // empty object
    }
    return true;
  }

  /// Reads an object which is stored in another object
  PDFValue loadCompressed(uint32_t streamId, uint32_t id) {
    Entry entry;
    PDFValue stream;
    if (!find(streamId, entry) || entry.type != kNormal ||
        !readObject(entry.pos, streamId, stream)) {
      return damagedObject();
    }
    PDFByteSourcePtr in = openStream(stream);
    int32_t count = get(stream, "N").asInt(), first = get(stream, "First").asInt();
    if (!in || count <= 0 || first <= 0) return damagedObject();
    int32_t offset = -1;
    {
      // the header is a list of ids and offsets
      Counter counter(*in);
      PDFLexer lexer(counter);
      for (int32_t j = 0; j < count; ++j) {
        PDFValue number = lexer.next(), value = lexer.next();
        if (!number.isInt() || !value.isInt()) return damagedObject();
        if (number.integer == static_cast<int32_t>(id)) {
          offset = value.integer;
          break;
        }
      }
      if (offset < 0) return damagedObject();
      int64_t skip = static_cast<int64_t>(first) + offset - counter.count;
      if (skip < 0) {  // the lexer has read the first character of the object
        return skip == -1 && lexer.pending() ? lexer.next() : damagedObject();
      }
      for (; skip > 0; --skip) {
        if (in->read() < 0) return damagedObject();
      }
    }
    PDFLexer lexer(*in);
    PDFValue result = lexer.next();
    return result.type == PDFValue::Type::Keyword ? damagedObject() : result;
  }

  /// Reports that an object can not be used
  PDFValue damagedObject() {
    warnings.add(PDFWarningContent, F("damaged object"));
    return PDFValue();
  }

  /**
   * @brief Counts the bytes which have been read
   */
  struct Counter : public PDFByteSource {
    /// Counts the bytes of the indicated source
    explicit Counter(PDFByteSource& source) : in(source) {}
    /// Provides the next byte: -1 at the end
    int read() override {
      int c = in.read();
      if (c >= 0) ++count;
      return c;
    }
    PDFByteSource& in;
    uint32_t count = 0;
  };

  /// Length of the stream data in the file
  uint32_t streamLength(const PDFValue& stream) {
    int32_t length = get(stream, "Length").asInt(-1);
    if (length >= 0 && stream.streamPos + static_cast<uint32_t>(length) <= _size) {
      PDFInputByteSource in(*_in, stream.streamPos + length, 40);
      PDFLexer lexer(in);
      PDFValue end = lexer.next();
      if (end.type == PDFValue::Type::Keyword &&
          end.text.compare(0, 9, "endstream") == 0) {
        return length;
      }
    }
    // the length is wrong: search the end
    PDFInputByteSource in(*_in, stream.streamPos);
    const char* text = "endstream";
    uint8_t match = 0;
    uint32_t count = 0;
    for (int c = in.read(); c >= 0; c = in.read()) {
      ++count;
      match = c == text[match] ? match + 1 : c == 'e' ? 1 : 0;
      if (match == 9) return count - 9;
    }
    return count;
  }

  /// Adds the decoder for the prediction if it is used
  PDFByteSourcePtr addPredictor(PDFByteSourcePtr source, const PDFValue& parameter) {
    int32_t predictor = get(parameter, "Predictor").asInt(1);
    if (predictor < 2) return source;
    int32_t colors = get(parameter, "Colors").asInt(1);
    int32_t bits = get(parameter, "BitsPerComponent").asInt(8);
    int32_t columns = get(parameter, "Columns").asInt(1);
    if (colors < 1 || colors > 32 || bits < 1 || bits > 16 || columns < 1 ||
        columns > 100000) {
      return source;
    }
    source.reset(new PDFPredictorDecoder(std::move(source), predictor >= 10, colors, bits,
                                  columns));
    return source;
  }

  /// Creates the table of a damaged file: we search all objects
  bool rebuild() {
    PDFLogger.warning(F("damaged object table: searching the objects"));
    _rebuilt = true;
    _sections.clear();
    _entries.clear();
    PDFValue oldTrailer = _trailer;
    _trailer = PDFValue();
    PDFInputByteSource in(*_in, 0);
    // we look for: number number obj
    uint32_t id = 0, start = 0, value = 0, valueStart = 0, pos = 0;
    uint8_t numbers = 0;  // completed numbers
    bool inNumber = false;
    std::string word;
    for (int c = in.read(); c >= 0; c = in.read(), ++pos) {
      if (c >= '0' && c <= '9' && word.empty()) {
        if (!inNumber) {
          if (numbers >= 1) {
            id = value;
            start = valueStart;
          }
          inNumber = true;
          value = 0;
          valueStart = pos;
        }
        value = value < 100000000 ? value * 10 + (c - '0') : value;
      } else if (PDFLexer::isSpace(c)) {
        if (inNumber && numbers < 2) ++numbers;
        inNumber = false;
        if (word == "trailer") readTrailer(pos);
        word.clear();
      } else {
        inNumber = false;
        if (PDFLexer::isRegular(c)) {
          if (word.size() < 10) word += static_cast<char>(c);
        } else {
          if (word == "trailer") readTrailer(pos);
          word.clear();
        }
        if (word == "obj" && numbers == 2) {
          addEntry(id, {start, kNormal});
          word.clear();
          numbers = 0;
        } else if (word.empty() || word[0] != 'o') {
          numbers = 0;
        }
      }
    }
    if (_entries.empty()) return false;
    _sections.push_back({0, static_cast<uint32_t>(_entries.size()), 0, 0});
    findCompressed();
    if (_trailer.isNull() && oldTrailer.isDict() && hasRoot(oldTrailer)) {
      _trailer = oldTrailer;
    }
    return hasPages();
  }

  /// Checks if the trailer refers to a document
  bool hasRoot(const PDFValue& trailer) { return get(trailer, "Root").isDict(); }

  /// Defines the position of an object
  void addEntry(uint32_t id, Entry entry) {
    if (id == 0 || id > _size / 8 + 1000 || id > 1000000) return;
    if (id >= _entries.size()) _entries.resize(id + 1, Entry{0, kFree});
    _entries[id] = entry;
  }

  /// Reads a trailer while we search the objects
  void readTrailer(uint32_t pos) {
    PDFInputByteSource in(*_in, pos);
    PDFLexer lexer(in);
    PDFValue value = lexer.next();
    if (value.isDict() && !value.get("Root").isNull()) _trailer = value;
  }

  /// Adds the content of the object streams and searches the catalog
  void findCompressed() {
    const size_t count = _entries.size();
    uint32_t trailerPos = 0;
    for (uint32_t id = 1; id < count; ++id) {
      if (_entries[id].type != kNormal) continue;
      PDFValue value;
      if (!readObject(_entries[id].pos, id, value) || !value.isDict()) continue;
      const PDFValue& type = value.get("Type");
      const uint32_t pos = _entries[id].pos;
      if (type.isName("XRef") && !value.get("Root").isNull()) {
        // the last one in the file is the current one
        if (pos >= trailerPos) {
          _trailer = value;
          trailerPos = pos;
        }
      } else if (type.isName("ObjStm")) {
        PDFByteSourcePtr in = openStream(value);
        int32_t objects = get(value, "N").asInt();
        if (!in) continue;
        PDFLexer lexer(*in);
        for (int32_t j = 0; j < objects; ++j) {
          PDFValue number = lexer.next();
          if (!number.isInt() || !lexer.next().isInt()) break;
          uint32_t other = number.integer;
          // changed objects have been added at the end of the file
          if (other != id && (other >= _entries.size() || filePosition(other) < pos)) {
            addEntry(other, {id, kCompressed});
          }
        }
        _sections[0].count = _entries.size();
      } else if (type.isName("Catalog") && _trailer.isNull()) {
        setRoot(id);
      }
    }
    if (_trailer.isDict()) return;
    for (uint32_t id = 1; id < _entries.size(); ++id) {
      if (_entries[id].type == kCompressed && load(id).get("Type").isName("Catalog")) {
        setRoot(id);
        return;
      }
    }
  }

  /// Position of the object, or of its object stream: 0 if it does not exist
  uint32_t filePosition(uint32_t id) const {
    const Entry& entry = _entries[id];
    if (entry.type == kNormal) return entry.pos;
    if (entry.type == kFree || entry.pos >= _entries.size()) return 0;
    return _entries[entry.pos].type == kNormal ? _entries[entry.pos].pos : 0;
  }

  /// Defines the document if the trailer is missing
  void setRoot(uint32_t id) {
    PDFValue name(PDFValue::Type::Name), root(PDFValue::Type::Ref);
    name.text = "Root";
    root.integer = id;
    _trailer = PDFValue(PDFValue::Type::Dict);
    _trailer.items.push_back(name);
    _trailer.items.push_back(root);
  }

  // ---- pages

  /// Limit for the page tree: it contains each object only once. So we do not search
  /// forever if a node contains itself.
  uint32_t maxNodes() const {
    uint32_t result = 0;
    for (const Section& section : _sections) {
      if (section.count >= _size - result) return _size;  // damaged table
      result += section.count;
    }
    return result + 100;
  }

  /// Counts the pages of a node
  uint32_t countPages(const PDFValue& node, uint8_t depth, uint32_t& left) {
    if (depth > 30 || left == 0) return 0;
    --left;
    PDFValue kids = get(node, "Kids");
    if (!kids.isArray()) return 1;
    uint32_t result = 0;
    for (size_t j = 0; j < kids.size() && left > 0; ++j) {
      result += countPages(at(kids, j), depth + 1, left);
    }
    return result;
  }

  /// index is reduced by the number of pages which are not used
  bool findPage(const PDFValue& node, uint32_t& index, PDFValue inherited,
                PDFValue& page, uint8_t depth, uint32_t& left) {
    if (!node.isDict() || depth > 30 || left == 0) return false;
    --left;
    for (const char* name : {"Resources", "MediaBox", "CropBox", "Rotate"}) {
      const PDFValue& value = node.get(name);
      if (!value.isNull()) set(inherited, name, value);
    }
    PDFValue kids = get(node, "Kids");
    if (!kids.isArray()) {
      if (index > 0) {
        --index;
        return false;
      }
      page = node;
      for (size_t j = 0; j + 1 < inherited.size(); j += 2) {
        set(page, inherited.at(j).text.c_str(), inherited.at(j + 1));
      }
      return true;
    }
    for (size_t j = 0; j < kids.size() && left > 0; ++j) {
      PDFValue kid = at(kids, j);
      int32_t count = get(kid, "Count").asInt(-1);
      if (count >= 0 && !kid.get("Kids").isNull() &&
          index >= static_cast<uint32_t>(count)) {
        index -= count;
        continue;
      }
      if (findPage(kid, index, inherited, page, depth + 1, left)) return true;
    }
    return false;
  }

  /// Adds or replaces an entry of a dictionary
  static void set(PDFValue& dict, const char* name, const PDFValue& value) {
    for (size_t j = 0; j + 1 < dict.items.size(); j += 2) {
      if (dict.items[j].text == name) {
        dict.items[j + 1] = value;
        return;
      }
    }
    PDFValue key(PDFValue::Type::Name);
    key.text = name;
    dict.items.push_back(key);
    dict.items.push_back(value);
  }
};
