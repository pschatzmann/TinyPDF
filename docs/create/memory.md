# Memory Usage when Creating Documents

The output is written strictly sequentially: neither the pages nor the images are kept in RAM.

- The `PDFCreator` object needs 261 bytes on AVR. Other processors use bigger buffers: it is 640 bytes on a 64 bit desktop.
- The positions of all PDF objects are needed at the end of the document: this is a table on the heap with 4 bytes per object.

| Content | Objects |
|---|---|
| Page with text and graphics | 3 |
| Image: raw pixels, PNG, BMP | 2 |
| Image: `RGBA8888` | 4 |
| Image: JPEG | 6 |

If you add an image after you have started to write to a page, the page needs 2 additional objects. So add your images first, if you have many pages and little memory.

A document can have up to 65000 objects and 1 GB.

## Buffers

Define your own values before you include `TinyPDF.h`:

| Define | AVR | Others | Description |
|---|---|---|---|
| `TINYPDF_OUTPUT_BUFFER` | 32 | 128 | Bytes which are collected for a write to the output |
| `TINYPDF_LINE_BUFFER` | 40 | 128 | Characters which are held back to wrap the words |
| `TINYPDF_RLE_BUFFER` | 32 | 128 | Image compression (max 128) |
| `TINYPDF_READ_BUFFER` | 32 | 128 | On the stack: to read images and text streams |
| `TINYPDF_TABLE_INCREMENT` | 16 | 16 | The object table grows by this number of entries |

A bigger output buffer can make files and network clients faster.
