/**
 * @file PDFConfig.h
 * @brief Sizes of the buffers: define your own values before you include
 * TinyPDF.h
 */
#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

/// Bytes which are collected before they are written to the output
#ifndef TINYPDF_OUTPUT_BUFFER
#if defined(__AVR__)
#define TINYPDF_OUTPUT_BUFFER 32
#else
#define TINYPDF_OUTPUT_BUFFER 128
#endif
#endif

/// Max number of characters which are held back by print() to wrap the words
#ifndef TINYPDF_LINE_BUFFER
#if defined(__AVR__)
#define TINYPDF_LINE_BUFFER 40
#else
#define TINYPDF_LINE_BUFFER 128
#endif
#endif

/// Buffer of the image compression: 2 to 128 bytes
#ifndef TINYPDF_RLE_BUFFER
#if defined(__AVR__)
#define TINYPDF_RLE_BUFFER 32
#else
#define TINYPDF_RLE_BUFFER 128
#endif
#endif

/// Chunk (on the stack) which is used to read image data
#ifndef TINYPDF_READ_BUFFER
#if defined(__AVR__)
#define TINYPDF_READ_BUFFER 32
#else
#define TINYPDF_READ_BUFFER 128
#endif
#endif

/// The object table grows by this number of entries (of 4 bytes)
#ifndef TINYPDF_TABLE_INCREMENT
#define TINYPDF_TABLE_INCREMENT 16
#endif

static_assert(TINYPDF_OUTPUT_BUFFER >= 1 && TINYPDF_OUTPUT_BUFFER <= 65535,
              "TINYPDF_OUTPUT_BUFFER must be 1 to 65535");
static_assert(TINYPDF_LINE_BUFFER >= 2 && TINYPDF_LINE_BUFFER <= 1024,
              "TINYPDF_LINE_BUFFER must be 2 to 1024");
static_assert(TINYPDF_RLE_BUFFER >= 2 && TINYPDF_RLE_BUFFER <= 128,
              "TINYPDF_RLE_BUFFER must be 2 to 128");
static_assert(TINYPDF_READ_BUFFER >= 16 && TINYPDF_READ_BUFFER <= 65535,
              "TINYPDF_READ_BUFFER must be 16 to 65535");
static_assert(TINYPDF_TABLE_INCREMENT >= 1 && TINYPDF_TABLE_INCREMENT <= 65000,
              "TINYPDF_TABLE_INCREMENT must be 1 to 65000");

/// Copies data from the flash memory (PROGMEM)
inline void pdfReadFlash(void* to, const void* from, size_t len) {
#if defined(__AVR__) || defined(ESP8266)
  memcpy_P(to, from, len);
#else
  memcpy(to, from, len);
#endif
}
