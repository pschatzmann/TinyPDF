# Rendering PDF Documents

The renderer displays the pages of a PDF document. It needs a 32 bit processor (ESP32, RP2040, ESP8266, STM32...), but not the part of the library which creates documents:

```cpp
#include <TinyPDFRenderer.h>
```

## Input

A PDF file is not sequential, so the renderer needs random access to it. The document is never loaded completely.

```cpp
PDFMemoryInput input(data, size);     // RAM; flash as well on ESP32 and RP2040

File file = SD.open("/document.pdf"); // SD, LittleFS, SPIFFS...
PDFFileInput<File> input(file);
```

For any other source, implement the 2 methods of `PDFInput`. The input must stay valid while the renderer is used.

```cpp
PDFRenderer pdf;
if (!pdf.begin(input)) Serial.println((int)pdf.error());
```

The first page has the number 1.

## Output with Callbacks

You receive horizontal lines of pixels which you can send to any display or graphics library:

```cpp
PDFCallbackTarget target(320, 240);
target.onSpan([](int x, int y, int w, PDFColor color, uint8_t alpha) {
  // paint w pixels: alpha is 255 for solid colors, smaller at the borders of
  // shapes and characters
});
pdf.renderPage(1, target);
```

If you can not read the pixels of your display, treat an `alpha` of 128 or more as solid. The optional `onPixels` receives rows of images, and `onChar` each character with its position, size and color: return `true` if you have painted it yourself.

Instead of using callbacks you can implement a subclass of `PDFRenderTarget`.

## Output to TinyGPU

[TinyGPU](https://github.com/pschatzmann/TinyGPU) supports many displays. `PDFTinyGPUTarget` paints to any of its surfaces:

```cpp
#include <TinyGPU.h>
#include <TinyPDFGPU.h>

Surface<RGB565> surface(320, 240, FontRGB565);
PDFTinyGPUTarget<RGB565> target(surface);
surface.begin();
pdf.renderPage(1, target);
```

## Text Extraction

```cpp
PDFTextExtractor text(Serial);
pdf.renderPage(1, text);
text.endPage();
```

## Size and Position

By default, the page fills the target. To zoom, or to render only a part of the page:

```cpp
pdf.setScale(2);           // pixels per point (1/72 inch), 0 = fit
pdf.setOffset(-100, -50);  // position of the page in the target
```

If there is no memory for the complete display, render the page in strips. This takes more time, because the page is processed for each strip:

```cpp
Surface<RGB565> strip(320, 40, FontRGB565);
PDFTinyGPUTarget<RGB565> target(strip);
pdf.setScale(pdf.fitScale(1, 320, 240));
for (int y = 0; y < 240; y += 40) {
  pdf.setOffset(0, -y);
  pdf.renderPage(1, target);
  display.writeData(strip, 0, y);
}
```

The page is painted on a white background: change it with `setBackground()` or use `clearBackground()` to keep the content of the target.

## Fonts

Fonts which are embedded in the document are always used. For all others there are built-in fonts, which look like Helvetica, Times and Courier. They are subsets of the [Liberation fonts](https://github.com/liberationfonts/liberation-fonts), which have their own [license](../../src/TinyPDF/Fonts/OFL.txt).

The built-in fonts can be replaced by the bitmap fonts of [TinyFonts](https://github.com/pschatzmann/TinyFonts). They are easier to read in small sizes and need less flash:

```cpp
#include <TinyPDFFonts.h>
#include <TinyFonts/Fonts/Arial10.h>
#include <TinyFonts/Fonts/Arial16.h>

PDFTinyFontsRenderer fonts;
fonts.add(tinyfonts::Arial10, 10);
fonts.add(tinyfonts::Arial16, 16);
pdf.setTextRenderer(fonts);
```

## JPEG Images

JPEG images need [TinyJPEG](https://github.com/pschatzmann/TinyJPEG), all other images work without it:

```cpp
#include <TinyPDFJPEG.h>

PDFTinyJPEGDecoder jpeg;  // needs 5 KB: do not define it on the stack
pdf.setJpegDecoder(jpeg);
```

## Errors and Warnings

If `begin()` or `renderPage()` returns false, `error()` provides the reason. After `renderPage()` the method `warnings()` returns which features (`PDFWarning`) of the page could not be displayed: 0 means that everything is supported.

Activate the logger to see why a document can not be opened (`PDF E:`) or what could not be displayed (`PDF W:`). Each reason is reported only once per page:

```cpp
PDFLogger.begin(Serial);
```

## See also

- [Supported Features](features.md)
- [Memory Usage](memory.md)
- [Examples](https://github.com/pschatzmann/TinyPDF/tree/main/examples/RenderPDF)
