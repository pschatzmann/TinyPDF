/**
 * Web server for the ESP32 which sends a PDF document to the browser. We
 * do not know the length in advance, so the document ends when we close the
 * connection.
 */
#include <TinyPDF.h>
#include <WiFi.h>

const char* ssid = "SSID";
const char* password = "PASSWORD";

WiFiServer server(80);

void setup() {
  Serial.begin(115200);
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) delay(500);
  Serial.println(WiFi.localIP());
  server.begin();
}

void loop() {
  WiFiClient client = server.accept();
  if (!client) return;

  // ignore the request: it ends with an empty line
  while (client.connected()) {
    String line = client.readStringUntil('\n');
    if (line.length() <= 1) break;
  }

  client.print(
      "HTTP/1.1 200 OK\r\n"
      "Content-Type: application/pdf\r\n"
      "Connection: close\r\n\r\n");

  PDFCreator pdf(client);
  pdf.begin();
  pdf.setFont(PDFFont::HelveticaBold, 20);
  pdf.println("Status");
  pdf.setFont(PDFFont::Helvetica, 12);
  pdf.print("Uptime: ");
  pdf.print(millis() / 1000);
  pdf.println(" seconds");
  pdf.end();
  client.stop();
}
