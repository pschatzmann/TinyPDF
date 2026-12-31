# Memory Usage when Rendering

The renderer does not need any memory for the pixels. The heap depends on the document. These are peak values of a 64 bit desktop for a page with a width of 320 pixels:

| Document | Heap |
|---|---|
| Created with TinyPDF: text and tables | 12 KB |
| Created with TinyPDF: with images | 39 KB |
| Office document or graphics with small embedded fonts | 60 - 120 KB |
| Form with big embedded fonts | 210 KB |

On an ESP32 the bigger buffers use the PSRAM if there is any. The ESP8266 has only enough memory for simple documents.

If there is no memory for the pixels of the complete display, render the page in strips: see "Size and Position" in [Rendering Documents](documents.md).

## Settings

Define your own values before you include `TinyPDFRenderer.h`:

| Define | Default | Description |
|---|---|---|
| `TINYPDF_MAX_EDGES` | 2048 | Smaller values need less memory, but complex shapes take longer |
| `TINYPDF_FONT_MEMORY` | 100000 | Max size of an embedded font: bigger ones are replaced by a built-in font. 8 MB on other processors than ESP32, ESP8266 and RP2040 |
| `TINYPDF_BUILTIN_FONTS` | 2 | 2 all (110 KB flash), 1 only sans-serif (22 KB), 0 none |
| `TINYPDF_READ_BUFFER` | 128 | Buffer for each open stream |
