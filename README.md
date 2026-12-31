# TinyPDF

[![Arduino Library](https://img.shields.io/badge/Arduino-Library-blue.svg)](https://www.arduino.cc/reference/en/libraries/)
[![CMake](https://img.shields.io/badge/CMake-Supported-blue.svg)](https://github.com/pschatzmann/TinyPDF/blob/main/CMakeLists.txt)
[![License: Apache](https://img.shields.io/badge/License-Apache-yellow.svg)](https://opensource.org/licenses/Apache-2.0)

A header-only library to create and render PDF documents on microcontrollers:

- __Create__ documents with text, graphics and images, and stream them to Serial, a file, a network client or any other Arduino `Print`.
- __Render__ the pages of existing documents to a display, or extract their text.

## Why this library?

- __Little RAM__: documents are streamed while they are created, so this works even on an Arduino Uno. The renderer does not need a buffer for the page.
- __Images of any size__: add raw pixels, JPEG, PNG and BMP from memory or from a `Stream`
- __Easy to use__: `print()` and `println()` with word wrap and automatic page breaks
- __Any display__: render with [TinyGPU](https://github.com/pschatzmann/TinyGPU) or with your own callbacks
- __Text extraction__: get the text of a document as UTF-8, without a display
- __Real documents__: the renderer supports embedded fonts, gradients, transparency and damaged files
- __No dependencies__: other libraries are only needed for optional features
- __Desktop support__: develop and test your sketches with CMake

Documents can be created on any processor. Rendering needs a 32 bit processor, e.g. an ESP32 or RP2040.

## Documentation

Create PDF documents:

- [Creating Documents](docs/create/documents.md)
- [Adding Images](docs/create/images.md)
- [Memory Usage](docs/create/memory.md)
- [Examples](https://github.com/pschatzmann/TinyPDF/tree/main/examples/CreatePDF)

Render PDF documents:

- [Rendering Documents and Text Extraction](docs/render/documents.md)
- [Supported Features](docs/render/features.md)
- [Memory Usage](docs/render/memory.md)
- [Examples](https://github.com/pschatzmann/TinyPDF/tree/main/examples/RenderPDF)

Development:

- [Class Documentation](https://pschatzmann.github.io/TinyPDF/annotated.html)
- [Desktop Build and Tests](docs/desktop.md)

## Arduino Installation

Download the library as zip and use __Sketch -> Include Library -> Add .ZIP Library__, or clone it into your Arduino libraries folder:

```bash
cd ~/Documents/Arduino/libraries
git clone https://github.com/pschatzmann/TinyPDF.git
```

The renderer can use these optional libraries, which are installed in the same way:

- [TinyGPU](https://github.com/pschatzmann/TinyGPU): output to displays
- [TinyJPEG](https://github.com/pschatzmann/TinyJPEG): documents with JPEG images
- [TinyFonts](https://github.com/pschatzmann/TinyFonts): bitmap fonts which are easier to read in small sizes
