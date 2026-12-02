// Fake camera, to test the camera finder. Runs on an M5Stack Cardputer (or Cardputer ADV) or
// CoreS3.
//
// It picks the strongest 2.4 GHz network (your own router, if you are near it) and sends it
// a steady stream of data frames, about 50 KB a second, as a camera uploading video would.
// It never joins the network: the router acknowledges each frame and then drops it. To the
// finder it looks like an ESP32 camera (Espressif address) uploading.
//
// G0 (the button on top of the Cardputer) or a tap on the CoreS3's screen turns the upload
// off and on, like a camera that only uploads when it sees movement.
#include <M5Unified.h>
#include <WiFi.h>
#include "esp_wifi.h"

static const int FRAME_BYTES = 1000, PER_SECOND = 50;   // about 50 KB/s

static uint8_t router[6], me[6];
static int channel;
static char netName[33];
static bool sending = true;
static uint32_t sent;

static void draw() {
  auto &d = M5.Display;
  d.fillScreen(TFT_BLACK);
  d.setTextDatum(top_left);
  d.setFont(&fonts::FreeSansBold9pt7b);
  d.setTextColor(TFT_WHITE);
  d.drawString("Fake camera", 6, 4);
  d.setFont(&fonts::Font2);
  d.setTextColor(TFT_LIGHTGREY);
  char s[64];
  snprintf(s, sizeof s, "To %s, channel %d", netName, channel);
  d.drawString(s, 6, 30);
  d.setFont(&fonts::FreeSansBold12pt7b);
  d.setTextColor(sending ? TFT_RED : TFT_DARKGREY);
  snprintf(s, sizeof s, sending ? "Uploading %d KB/s" : "Quiet", FRAME_BYTES * PER_SECOND / 1000);
  d.drawString(s, 6, 56);
  d.setFont(&fonts::Font2);
  d.setTextColor(TFT_DARKGREY);
  d.drawString(M5.Touch.isEnabled() ? "Tap: upload off / on" : "G0: upload off / on", 6, 110);
}

void setup() {
  M5.begin();
  Serial.begin(115200);
  M5.Display.setRotation(1);
  M5.Display.fillScreen(TFT_BLACK);
  M5.Display.setFont(&fonts::Font2);
  M5.Display.drawString("Looking for the strongest network...", 6, 6);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  int n = WiFi.scanNetworks(false, true);
  int best = -1;
  for (int i = 0; i < n; i++)                   // strongest 2.4 GHz network
    if (WiFi.channel(i) <= 14 && (best < 0 || WiFi.RSSI(i) > WiFi.RSSI(best))) best = i;
  if (best < 0) {
    M5.Display.drawString("No 2.4 GHz network found.", 6, 30);
    for (;;) delay(1000);
  }
  memcpy(router, WiFi.BSSID(best), 6);
  channel = WiFi.channel(best);
  strlcpy(netName, WiFi.SSID(best).length() ? WiFi.SSID(best).c_str() : "(hidden)", sizeof netName);
  WiFi.scanDelete();
  esp_wifi_get_mac(WIFI_IF_STA, me);
  esp_wifi_set_promiscuous(true);               // lets it stay on one channel without joining
  esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
  Serial.printf("fake camera: %s, channel %d\n", netName, channel);
  draw();
}

void loop() {
  static uint8_t f[24 + FRAME_BYTES];
  static uint32_t next, lastReport;
  M5.update();
  if (M5.BtnA.wasClicked() || M5.Touch.getDetail().wasClicked()) { sending = !sending; draw(); }
  uint32_t now = millis();
  if (sending && (int32_t)(now - next) >= 0) {
    next += 1000 / PER_SECOND;
    if ((int32_t)(now - next) > 100) next = now;
    memset(f, 0, 24);
    f[0] = 0x08;                                // data
    f[1] = 0x01;                                // to the router (the ESP32 won't send frames marked encrypted)
    memcpy(f + 4, router, 6);                   // receiver: the router
    memcpy(f + 10, me, 6);                      // sender: this device
    memcpy(f + 16, router, 6);
    for (int i = 24; i < 24 + FRAME_BYTES; i++) f[i] = esp_random();
    if (esp_wifi_80211_tx(WIFI_IF_STA, f, sizeof f, true) == ESP_OK) sent++;
  }
  if (now - lastReport >= 5000) {
    lastReport = now;
    Serial.printf("sent %u frames\n", (unsigned)sent);
  }
  delay(1);
}
