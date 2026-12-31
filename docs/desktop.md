# Desktop Build and Tests

The CMake build uses the [Arduino-Emulator](https://github.com/pschatzmann/Arduino-Emulator), which is downloaded automatically:

```bash
cmake -S . -B build
cmake --build build -j4
ctest --test-dir build -j4 --output-on-failure
```

The example sketches write their result to the standard output:

```bash
./build/examples/Report > report.pdf
./build/examples/ExtractText
```

## Options

| Option | Default | Description |
|---|---|---|
| `TINYPDF_BUILD_TESTS` | ON | Build the tests |
| `TINYPDF_BUILD_EXAMPLES` | ON | Build the example sketches |
| `TINYPDF_TEST_INTEGRATIONS` | ON | Test the renderer with TinyGPU, TinyJPEG and TinyFonts, which are downloaded automatically |
| `TINYPDF_SANITIZE` | OFF | Use the address and undefined behavior sanitizers |
| `FETCHCONTENT_SOURCE_DIR_ARDUINO_EMULATOR` | | Path to a local copy of the emulator. The same works for `TINYGPU`, `TINYJPEG` and `TINYFONTS` |

The tests and examples are not built by default if TinyPDF is part of another project.

## Tests

The tests check the structure of the generated documents and the image conversions. If `poppler-utils` is installed, the documents are checked with these tools as well, and with Ghostscript if it is available.

The tests of the renderer compare the pixels, extract the text of documents from different programs and make sure that damaged documents do not crash. Use the environment variables `SEED` and `PDF_FILE` to run `test_render_fuzz` with other changes.

## Class Documentation

Call `doxygen` in the project directory to generate the documentation of all classes, and open `docs/html/index.html`.

## Use in other Projects

TinyPDF needs an implementation of the Arduino API, e.g. the emulator:

```cmake
add_subdirectory(TinyPDF)
target_link_libraries(my_program PRIVATE TinyPDF::TinyPDF arduino_emulator)
```
