/**
 * Displays a PDF file from a SD card with TinyGPU on an ESP32 board with a touch
 * screen: swipe to the left for the next page and to the right for the previous
 * one.
 *
 * Dependencies:
 *
 * - https://github.com/pschatzmann/TinyGPU
 * - https://github.com/pschatzmann/TinyJPEG
 *
 * With PSRAM (activate it in the Tools menu) we render the complete page at once.
 * Otherwise there is not enough memory for the complete display and we use strips:
 * this is slower, because the page is processed for each strip.
 */
#include <SD.h>
#include <SPI.h>
#include <Wire.h>
#include <TinyGPU.h>
#include <TinyGPU/Boards/LCDBoards.h>
#include <TinyGPU/Input/GestureDetector.h>
#include <TinyPDFGPU.h>
#include <TinyPDFJPEG.h>

// SD card: change this to the pins of your board
const int sdSck = 18, sdMiso = 19, sdMosi = 23, sdCs = 5;

LCDBoardGuitionESP32_LVGL_2_4Display board;  // change this to your board
Surface<RGB565> strip(board.width(), 40, FontRGB565);
SPIClass sdSPI(HSPI);  // the display uses the default SPI
File file;
PDFRenderer pdf;
PDFTinyJPEGDecoder jpeg;
GestureDetector gestures;
uint32_t page = 1;

void displayPage() {
  PDFTinyGPUTarget<RGB565> target(strip);
  pdf.setScale(pdf.fitScale(page, board.width(), board.height()));
  for (int y = 0; y < (int)board.height(); y += strip.height()) {
    strip.clear(RGB565(0, 0, 0));
    pdf.setOffset(0, -y);
    pdf.renderPage(page, target);
    board.display().writeData(strip, 0, y);
  }
}

/// Changes the page: ignored at the start and end of the document
void onGesture(GestureEvent& event) {
  if (event.type == GestureType::kSwipeLeft && page < pdf.pageCount()) {
    page++;
    displayPage();
  } else if (event.type == GestureType::kSwipeRight && page > 1) {
    page--;
    displayPage();
  }
}

void setup() {
  Serial.begin(115200);
  if (!board.begin()) Serial.println("Display or touch screen failed");
  // the big buffer is automatically allocated in the PSRAM
  if (psramFound()) strip.resize(board.width(), board.height());
  if (!strip.begin()) Serial.println("Not enough memory");

  sdSPI.begin(sdSck, sdMiso, sdMosi, sdCs);
  if (!SD.begin(sdCs, sdSPI)) {
    Serial.println("SD card failed");
    return;
  }

  file = SD.open("/document.pdf");
  static PDFFileInput<File> input(file);
  pdf.setJpegDecoder(jpeg);
  if (!file || !pdf.begin(input)) {
    Serial.println("Could not open the document");
    return;
  }

  gestures.onGesture = onGesture;
  displayPage();
}

void loop() {
  if (board.touch() != nullptr) gestures.update(*board.touch());
  delay(5);
}
