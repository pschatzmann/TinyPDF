/**
 * A report with a title, some text, a table and a chart: the document is
 * written to Serial.
 *
 * On the desktop: ./Report > report.pdf
 */
#include <TinyPDF.h>

PDFCreator pdf(Serial);

float temperature(int hour) { return 15.0f + 6.0f * sin((hour - 9) * PI / 12); }

void setup() {
  Serial.begin(115200);

  pdf.setTitle("Temperature Report");
  pdf.begin(PDFPageSize::a4());

  // Text at the cursor: long lines are wrapped
  pdf.setFont(PDFFont::HelveticaBold, 24);
  pdf.println("Temperature Report");
  pdf.setFont(PDFFont::Times, 12);
  pdf.println(
      "This document has been streamed by a microcontroller. It never existed "
      "in memory: the text, the lines and the table have been written directly "
      "to the output.");

  // Table: text at fixed positions
  pdf.setFont(PDFFont::HelveticaBold, 10);
  pdf.drawText(70, 140, "Hour");
  pdf.drawText(160, 140, "°C", PDFAlign::Right);
  pdf.drawLine(70, 144, 160, 144);
  pdf.setFont(PDFFont::Helvetica, 10);
  for (int hour = 0; hour < 24; hour += 2) {
    float y = 158 + hour * 7;
    pdf.drawText(70, y, String(hour) + ":00");
    pdf.drawText(160, y, String(temperature(hour), 1), PDFAlign::Right);
  }

  // Chart
  pdf.setStrokeColor(PDFColor(160));
  pdf.drawRect(220, 140, 330, 180);
  pdf.setStrokeColor(PDFColor(200, 40, 40));
  pdf.setLineWidth(2);
  for (int hour = 0; hour < 24; hour++) {
    float x = 225 + hour * 14, y = 320 - temperature(hour) * 7;
    if (hour == 0) {
      pdf.moveTo(x, y);
    } else {
      pdf.lineTo(x, y);
    }
  }
  pdf.stroke();

  pdf.end();
}

void loop() {}
