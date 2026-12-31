# Adding Images

This describes how to add images to the documents that you create.

First add an image to the document, then draw it as often as you like, on any page. The data is written only once.

```cpp
PDFImage image = pdf.addImageFile(file, file.size());
if (!image) Serial.println("Image not supported");
pdf.drawImage(image, 50, 50, 200);   // x, y, width
```

x, y is the top left corner. If you provide only the width or the height, the proportions are kept. Without both, a pixel is 1 point.

## Image Files

`addImageFile()` reads a file from memory or from a `Stream`; `addImageFile_P()` reads it from PROGMEM.

| Format | Supported | Not supported |
|---|---|---|
| JPEG | baseline and progressive; gray, color, CMYK | |
| PNG | gray, RGB, palette | alpha channel, interlaced |
| BMP | 1, 4, 8, 24 and 32 bits | compressed |

JPEG and PNG files are copied without decoding them. If a file is not supported, the returned image is invalid.

The transparent colors of PNG files without an alpha channel are ignored.

## Raw Pixels

```cpp
pdf.addImage(pixels, 320, 240, PDFPixelFormat::RGB565);      // memory
pdf.addImage_P(bitmap, 64, 64, PDFPixelFormat::Mask1);       // PROGMEM
pdf.addImage(stream, 320, 240, PDFPixelFormat::RGB888);      // Stream
```

The rows start at the top. With less than 8 bits per pixel, each row starts with a new byte.

| Format | Description |
|---|---|
| `Mask1` | 1 bit, like `drawBitmap()` in Adafruit GFX: set bits are painted with the fill color, the others are transparent |
| `Mask1LSB` | the same for XBM files |
| `Gray1`, `Gray2`, `Gray4`, `Gray8` | 0 is black |
| `Indexed8` | index into the colors defined with `setPalette()` |
| `RGB565` | `uint16_t` values in memory |
| `RGB565BE` | big endian, e.g. from the ESP32 camera |
| `RGB888`, `BGR888` | 3 bytes |
| `RGBA8888` | 4 bytes with transparency: only for images in memory or PROGMEM |

The size is limited to 16384 x 16384 pixels.

## Images in Parts

An image which is calculated or which does not fit into the memory can be provided in any number of steps:

```cpp
pdf.beginImage(width, height, PDFPixelFormat::RGB888);
for (int y = 0; y < height; y++) {
  // ... fill the row
  pdf.writeImage(row, width * 3);
}
PDFImage image = pdf.endImage();
```

Do not call any other methods between `beginImage()` and `endImage()`.

## Compression

Raw pixels and BMP files are compressed with run length encoding. This is efficient for drawings, but useless for photos: deactivate it with `setImageCompression(false)`.
