#include <Arduino.h>
#include <TFT_eSPI.h>
TFT_eSPI tft;
void setup() {
  Serial.begin(115200);
  pinMode(21, OUTPUT);
  digitalWrite(21, LOW);
  tft.begin();
  tft.setSwapBytes(true);
  tft.setRotation(0);
  tft.fillScreen(TFT_YELLOW);
  tft.fillRect(0, 0, 240, 50, TFT_BLUE);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawCentreString("NM-TV-154 TEST", 120, 120, 2);
  Serial.printf("BL pin19=%d pin21=%d\n", digitalRead(19), digitalRead(21));
}
void loop() {
  // toggle the backlight every 5 s in case its polarity is inverted
  static bool on = true;
  delay(5000);
  on = !on;
  digitalWrite(19, on ? LOW : HIGH);
  Serial.printf("BL %s (pin19=%s)\n", on ? "on" : "off", on ? "LOW" : "HIGH");
}
