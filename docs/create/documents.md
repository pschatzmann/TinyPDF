# Creating PDF Documents

```cpp
#include <TinyPDF.h>

PDFCreator pdf(Serial);  // or any other Print

void setup() {
  Serial.begin(115200);
  pdf.begin();
  pdf.println("Hello World");
  pdf.end();
}

void loop() {}
```

`end()` completes the document. It returns false if there was a problem, e.g. if the output did not accept all the data; `error()` provides the reason. Files and network clients must be closed by the sketch. The same object can then be used for the next document.

## Pages and Coordinates

```cpp
pdf.begin(PDFPageSize::a4().landscape());
pdf.addPage();                       // same size
pdf.addPage(PDFPageSize::mm(80, 200));
```

The first page is created automatically. The default size is A4.

All positions and sizes are in points (1/72 inch). 0,0 is the top left corner and y grows downwards. Use `pdfMM()` or `pdfInch()` to convert other units.

## Text

`print()` and `println()` write at the cursor, wrap the words at the right margin and add pages when they are needed:

```cpp
pdf.setMargins(50, 50, 50, 50);      // left, top, right, bottom
pdf.setFont(PDFFont::HelveticaBold, 20);
pdf.println("Title");
pdf.setFont(PDFFont::Times, 12);
pdf.setTextColor(PDFColor(200, 0, 0));
pdf.print("Temperature: ");
pdf.println(21.5);
```

`\n` starts a new line and `\f` a new page. `setCursor(x, y)` moves the cursor.

`printStream()` does the same with the text of a `Stream` of any size:

```cpp
pdf.printStream(file, file.size());
```

`drawText()` writes at a fixed position and does not wrap the text. `textWidth()` provides the width with the current font:

```cpp
pdf.drawText(300, 100, "Center", PDFAlign::Center);
```

- The y position of a text is its baseline.
- The fonts are Helvetica, Times and Courier, each with bold and italic variants.
- Texts are UTF-8. The fonts support the characters of the Windows-1252 code page (Western Europe); others are printed as `?`.

## Graphics

```cpp
pdf.setStrokeColor(PDFColor(0, 0, 200));     // lines
pdf.setFillColor(PDFColor(255, 200, 0));     // filled shapes
pdf.setLineWidth(2);

pdf.drawLine(50, 50, 200, 50);
pdf.fillRect(50, 60, 100, 40);
pdf.drawCircle(200, 100, 30);

pdf.moveTo(50, 200);                         // any other shape
pdf.lineTo(100, 150);
pdf.curveTo(120, 150, 150, 180, 150, 200);
pdf.closePath();
pdf.fillAndStroke();
```

Define the colors and the line width before you start a path with `moveTo()`.

## Document Information

```cpp
pdf.setTitle("Report");
pdf.setAuthor("Me");
pdf.setSubject("Temperatures");
```

The texts are not copied: they must stay valid until `end()`.

## Errors

`error()` returns the first error of the document. Activate the logger to see the reason of all problems, e.g. why an image is not supported. Do not use the output of the document:

```cpp
PDFLogger.begin(Serial);
```

## See also

- [Images](images.md)
- [Memory Usage](memory.md)
- [Examples](https://github.com/pschatzmann/TinyPDF/tree/main/examples/CreatePDF)
