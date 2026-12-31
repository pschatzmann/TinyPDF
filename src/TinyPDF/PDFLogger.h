/**
 * @file PDFLogger.h
 * @brief Optional logging of the errors: used to create and to render documents
 */
#pragma once

#include <Arduino.h>

/**
 * @brief Writes errors and warnings to a Print. Nothing is logged before begin().
 * Do not use the output of the document.
 *
 * @code
 * PDFLogger.begin(Serial);
 * @endcode
 */
class PDFLoggerClass {
 public:
  /// Starts the logging
  void begin(Print& out) { output() = &out; }
  /// Stops the logging
  void end() { output() = nullptr; }

  /// Logs an error: the requested operation has failed
  void error(const __FlashStringHelper* message) { log(F("PDF E: "), message); }
  /// Logs a warning: the result is not complete
  void warning(const __FlashStringHelper* message) { log(F("PDF W: "), message); }

 protected:
  /// The output is shared by all source files which include the library
  static Print*& output() {
    static Print* out = nullptr;
    return out;
  }

  /// Writes a line
  void log(const __FlashStringHelper* prefix, const __FlashStringHelper* message) {
    Print* out = output();
    if (out == nullptr) return;
    out->print(prefix);
    out->println(message);
  }
};

/// Global object to access the logger
static PDFLoggerClass PDFLogger;
