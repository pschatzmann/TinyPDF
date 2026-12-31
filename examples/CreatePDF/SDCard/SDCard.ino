/**
 * Creates a PDF file on a SD card which contains a JPEG, PNG or BMP image from
 * the card. The image is copied in small chunks, so its size does not matter.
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

  SD.remove("/photo.pdf");
  File out = SD.open("/photo.pdf", FILE_WRITE);
  File photo = SD.open("/photo.jpg");
  if (!out || !photo) {
    Serial.println("Could not open the files");
    return;
  }

  PDFCreator pdf(out);
  pdf.begin();
  pdf.println("My Photo");
  PDFImage image = pdf.addImageFile(photo, photo.size());
  if (!image) Serial.println("Image not supported");
  pdf.drawImage(image, 36, 60, pdf.pageWidth() - 72);
  bool ok = pdf.end();

  photo.close();
  out.close();
  Serial.println(ok ? "Done" : "Failed");
}

void loop() {}
