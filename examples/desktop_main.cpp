// The emulator calls loop() forever: here we end after setup(), so that the
// output can be redirected to a file
#include <Arduino.h>

int main() {
  setup();
  Serial.flush();
  return 0;
}
