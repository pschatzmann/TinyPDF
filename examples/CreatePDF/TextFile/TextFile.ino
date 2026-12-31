/**
 * Converts a text file on a SD card to PDF: long lines are wrapped and new
 * pages are added when they are needed. The file can have any size.
 */
#include <SD.h>
#include <SPI.h>
#include <TinyPDF.h>

const int chipSelect = 10;  // change this to the pin of your board

void setup() {
  Serial.begin(115200);
  if (!SD.begin(chipSelect)) {
    Serial.println("SD card failed");
    return;
  }

  SD.remove("/log.pdf");
  File out = SD.open("/log.pdf", FILE_WRITE);
  File text = SD.open("/log.txt");
  if (!out || !text) {
    Serial.println("Could not open the files");
    return;
  }

  PDFCreator pdf(out);
  pdf.begin();
  pdf.setFont(PDFFont::Courier, 9);
  pdf.printStream(text, text.size());
  bool ok = pdf.end();

  text.close();
  out.close();
  Serial.println(ok ? "Done" : "Failed");
}

void loop() {}
