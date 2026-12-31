/**
 * Writes a PDF document to Serial.
 *
 * On the desktop: ./HelloWorld > hello.pdf
 */
#include <TinyPDF.h>

PDFCreator pdf(Serial);

void setup() {
  Serial.begin(115200);

  pdf.begin();
  pdf.println("Hello World");
  pdf.end();
}

void loop() {}
