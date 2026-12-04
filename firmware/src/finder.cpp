// Wi-Fi camera finder on the M5Stack CoreS3 / CoreS3 SE: finds Wi-Fi cameras nearby by how
// they use the network, then helps you walk to one. It only listens: it joins no network and
// sends nothing.
//
// Wi-Fi encrypts what is inside each frame, but not the header: who sent it, which way it is
// going (to the router: upload; from it: download) and how big it is. The CoreS3 listens to
// channels 1 to 13 in turn and adds up, for each device, the bytes it uploads and downloads.
// A camera streaming to the cloud uploads steadily, minute after minute, and downloads
// little. Phones, laptops, speakers and TVs mostly download, or upload only for a while.
//   - Likely camera: steady upload, far more up than down, from a camera maker (Hikvision,
//     Wyze...) or an unknown or gadget maker.
//   - Possible: a weaker or less steady version of that, or a camera maker that is quiet.
//   - Uploading: a phone or computer (random address, or Apple, Intel...) uploading
//     steadily, like a video call or a backup. Shown, but not called a camera, unless it
//     uploads as hard and as steadily as a camera does: then it is a possible camera, as an
//     old phone can be used as one.
// Tap a device to follow it: the CoreS3 stays on its channel and shows its signal strength,
// so you can walk towards it.
//
// What it can't see: cameras that record to a card or use a cable, 5 GHz, and Wi-Fi 6
// frames (the ESP32-S3 can't decode them). Some cameras only upload when they see
// movement: wave at the spot.
//
// Privacy: addresses are scrambled with a random number picked at each start and kept only
// in memory; nothing inside the frames is read.
//
// Serial: "log" prints the devices every 5 s; "shot" saves the screen; "tap X Y" touches it.
#include <M5Unified.h>
#include <WiFi.h>
#include "esp_wifi.h"
#include "esp_random.h"
#include <utility>
#include "makers.h"

static const uint32_t DWELL_MS = 150;             // on each channel
static const uint32_t FORGET_MS = 120000;         // not heard for 2 minutes: gone
static const int MIN_WINDOWS = 10;                // listens before judging (about 20 s)

// ---- listening ---------------------------------------------------------------------------
struct Frame { uint32_t key, oui; uint16_t len; int8_t rssi; uint8_t channel; bool up, random; };
static QueueHandle_t frames;
static uint32_t salt;
static volatile uint32_t dropped;
static volatile uint32_t heardOn[14], keptOn[14];     // data frames per channel: all, counted

static uint32_t fnv(uint32_t h, const uint8_t *p, int n) {
  for (int i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
  return h;
}

static void onFrame(void *buf, wifi_promiscuous_pkt_type_t type) {
  if (type != WIFI_PKT_DATA) return;
  auto *pkt = (wifi_promiscuous_pkt_t *)buf;
  const uint8_t *f = pkt->payload;
  int len = pkt->rx_ctrl.sig_len - 4;             // without the checksum
  int ch = pkt->rx_ctrl.channel;
  if (ch < 14) heardOn[ch] = heardOn[ch] + 1;
  if (len < 24) return;
  if ((f[0] >> 4) & 4) return;                    // "null" frames carry no data
  int ds = f[1] & 3;                              // 1: to the router, 2: from it
  if (ds != 1 && ds != 2) return;                 // 0: not via a router, 3: router to router
  const uint8_t *dev = ds == 1 ? f + 10 : f + 4;  // the device: sender up, receiver down
  if (dev[0] & 1) return;                         // broadcast
  Frame x;
  x.key = fnv(2166136261u ^ salt, dev, 6);
  x.random = dev[0] & 2;
  x.oui = x.random ? 0 : dev[0] << 16 | dev[1] << 8 | dev[2];
  x.len = len;
  x.rssi = pkt->rx_ctrl.rssi;
  x.channel = pkt->rx_ctrl.channel;
  x.up = ds == 1;
  if (ch < 14) keptOn[ch] = keptOn[ch] + 1;
  if (xQueueSend(frames, &x, 0) != pdTRUE) dropped = dropped + 1;
}

// ---- devices -----------------------------------------------------------------------------
enum Verdict { QUIET, UPLOADING, POSSIBLE, LIKELY };
static const char *VERDICT[] = {"quiet", "uploading", "possible camera", "likely camera"};

struct Device {
  uint32_t key, oui, last, id;
  int8_t maker, rssi;                             // rssi: smoothed, on its own channel
  uint8_t channel;                                // where it is heard most often
  uint16_t heardOn[14];                           // frames heard on each channel, halved every 5 s
  bool random, upNow;                             // upNow: sent up this dwell, for tracking
  uint32_t upBytes, downBytes;                    // this dwell on its channel
  float upRate, downRate, steady;                 // bytes a second, and share of listens with upload
  int windows;                                    // listens on its channel
  Verdict verdict;
};
enum { MAXDEV = 300 };
static Device dev[MAXDEV];
static int nDev;
static uint32_t nextId = 1;

static int makerOf(uint32_t oui) {
  int lo = 0, hi = NOUIS - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    uint32_t o = OUIS[mid] >> 8;
    if (o == oui) return OUIS[mid] & 0xFF;
    if (o < oui) lo = mid + 1; else hi = mid - 1;
  }
  return -1;
}

static char kindOf(const Device &d) {
  if (d.random) return 'p';                       // phones and laptops use made-up addresses
  return d.maker >= 0 ? MAKER_KIND[d.maker] : 'o';
}

static void add(const Frame &x, uint32_t now) {
  Device *d = nullptr;
  for (int i = 0; i < nDev; i++)
    if (dev[i].key == x.key) { d = &dev[i]; break; }
  if (!d) {
    int i = nDev;
    if (nDev == MAXDEV) {                         // full: the one heard longest ago goes
      i = 0;
      for (int j = 1; j < nDev; j++) if (dev[j].last < dev[i].last) i = j;
    } else nDev++;
    d = &dev[i];
    *d = {};
    d->key = x.key;
    d->oui = x.oui;
    d->id = nextId++;
    d->random = x.random;
    d->maker = x.random ? -1 : makerOf(x.oui);
    d->channel = x.channel;
    d->rssi = x.rssi;
  }
  d->last = now;
  // Frames leak into the channels either side, and close up they are as strong there. A
  // device belongs to the channel it is heard on most (each channel gets the same listening
  // time), and only frames heard there count.
  if (x.channel < 14 && d->heardOn[x.channel] < 60000) d->heardOn[x.channel]++;
  if (x.channel != d->channel) {
    if (d->heardOn[x.channel] > d->heardOn[d->channel] * 3 / 2 + 5) {
      d->channel = x.channel;
      d->rssi = x.rssi;
      d->upBytes = d->downBytes = 0;
    }
    return;
  }
  d->rssi = (3 * d->rssi + x.rssi) / 4;
  if (x.up) { d->upBytes += x.len; d->upNow = true; } else d->downBytes += x.len;
}

// The end of a listen on a channel: rates for the devices on it, then the verdict.
static void endDwell(uint8_t channel, uint32_t ms) {
  for (int i = 0; i < nDev; i++) {
    Device &d = dev[i];
    if (d.channel != channel) continue;
    float up = d.upBytes * 1000.0f / ms, down = d.downBytes * 1000.0f / ms;
    float a = d.windows < 10 ? 1.0f / (d.windows + 1) : 0.1f;   // average of the last ~10
    d.upRate += a * (up - d.upRate);
    d.downRate += a * (down - d.downRate);
    d.steady += a * ((d.upBytes > 300 ? 1.0f : 0.0f) - d.steady);
    d.windows++;
    d.upBytes = d.downBytes = 0;
    char kind = kindOf(d);
    bool judged = d.windows >= MIN_WINDOWS;
    bool upMostly = d.upRate > 2 * d.downRate;
    bool strong = judged && d.steady >= 0.6f && d.upRate >= 10000 && upMostly;
    bool some = judged && d.steady >= 0.4f && d.upRate >= 3000 && upMostly;
    if (kind == 'p') d.verdict = strong ? POSSIBLE : some ? UPLOADING : QUIET;   // a phone can be a camera
    else if (kind == 'c') d.verdict = some ? LIKELY : POSSIBLE;
    else d.verdict = strong ? LIKELY : some ? POSSIBLE : QUIET;
  }
}

static void forget(uint32_t now) {
  for (int i = 0; i < nDev; i++)
    for (int c = 0; c < 14; c++) dev[i].heardOn[c] /= 2;
  int j = 0;
  for (int i = 0; i < nDev; i++)
    if (now - dev[i].last <= FORGET_MS) dev[j++] = dev[i];
  nDev = j;
}

static void name(const Device &d, char *out, int size) {
  if (d.random) snprintf(out, size, "phone/laptop %lu", (unsigned long)d.id);
  else snprintf(out, size, "%s %lu", d.maker >= 0 ? MAKER_NAME[d.maker] : "unknown", (unsigned long)d.id);
}

// The devices worth showing, best guess first: likely, possible, uploading; then fastest up.
static int shown[MAXDEV], nShown;
static void pickShown() {
  nShown = 0;
  for (int i = 0; i < nDev; i++)
    if (dev[i].verdict != QUIET) shown[nShown++] = i;
  for (int a = 1; a < nShown; a++)
    for (int b = a; b > 0; b--) {
      const Device &x = dev[shown[b]], &y = dev[shown[b - 1]];
      if (x.verdict < y.verdict || (x.verdict == y.verdict && x.upRate <= y.upRate)) break;
      std::swap(shown[b], shown[b - 1]);
    }
}

// ---- screen ------------------------------------------------------------------------------
static int W, H;
static const int TOP_H = 44, AREA_Y = 48, AREA_H = 218, BTN_Y = 272, BTN_H = 42;
static const int LIST_Y = 50, ROW_H = 26, ROWS = 6;  // list rows: y in the area
static M5Canvas canvas(&M5.Display);
static uint32_t tracking;                          // device id followed, 0: none
static uint8_t channelNow = 1;

static void drawTop(const char *l1, const char *l2) {
  M5.Display.fillRect(0, 0, W, TOP_H, TFT_NAVY);
  M5.Display.setTextColor(TFT_WHITE, TFT_NAVY);
  M5.Display.setTextDatum(top_left);
  M5.Display.setFont(&fonts::FreeSansBold9pt7b);
  M5.Display.drawString(l1, 8, 4);
  M5.Display.setFont(&fonts::Font2);
  M5.Display.drawString(l2, 8, 25);
}

static void drawButton(int x, int w, const char *label, uint16_t bg) {
  M5.Display.fillRoundRect(x, BTN_Y, w, BTN_H, 8, bg);
  M5.Display.setTextColor(TFT_WHITE, bg);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setFont(&fonts::FreeSansBold9pt7b);
  M5.Display.drawString(label, x + w / 2, BTN_Y + BTN_H / 2);
}

static uint16_t colourOf(Verdict v) {
  return v == LIKELY ? TFT_RED : v == POSSIBLE ? TFT_ORANGE : TFT_DARKGREY;
}

static void rate(float bps, char *out, int size) {
  if (bps >= 1000) snprintf(out, size, "%.0f KB/s", bps / 1000);
  else snprintf(out, size, "%.1f KB/s", bps / 1000);
}

static void drawList(uint32_t now) {
  char s[64], r[16];
  canvas.fillSprite(TFT_BLACK);
  int likely = 0, possible = 0;
  for (int i = 0; i < nDev; i++) likely += dev[i].verdict == LIKELY, possible += dev[i].verdict == POSSIBLE;
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  if (likely) {
    canvas.setTextColor(TFT_RED);
    snprintf(s, sizeof s, likely == 1 ? "1 likely camera" : "%d likely cameras", likely);
  } else if (possible) {
    canvas.setTextColor(TFT_ORANGE);
    snprintf(s, sizeof s, possible == 1 ? "1 possible camera" : "%d possible cameras", possible);
  } else {
    canvas.setTextColor(now < 20000 ? TFT_LIGHTGREY : TFT_GREEN);
    strcpy(s, now < 20000 ? "Listening..." : "No cameras found");
  }
  canvas.drawString(s, W / 2, 16);
  canvas.setFont(&fonts::Font2);
  canvas.setTextColor(TFT_DARKGREY);
  snprintf(s, sizeof s, "%d devices heard. Tap to follow.", nDev);
  canvas.drawString(s, W / 2, 38);
  pickShown();
  canvas.setTextDatum(middle_left);
  for (int k = 0; k < ROWS && k < nShown; k++) {
    const Device &d = dev[shown[k]];
    int y = LIST_Y + k * ROW_H;
    canvas.fillRoundRect(2, y, W - 4, ROW_H - 3, 5, 0x18E3);
    canvas.fillCircle(12, y + (ROW_H - 3) / 2, 5, colourOf(d.verdict));
    canvas.setTextColor(TFT_WHITE);
    name(d, s, sizeof s);
    canvas.drawString(s, 22, y + (ROW_H - 3) / 2);
    rate(d.upRate, r, sizeof r);
    snprintf(s, sizeof s, "%s up", r);
    canvas.setTextDatum(middle_right);
    canvas.setTextColor(TFT_LIGHTGREY);
    canvas.drawString(s, W - 8, y + (ROW_H - 3) / 2);
    canvas.setTextDatum(middle_left);
  }
  if (!nShown && now >= 20000) {
    canvas.setTextDatum(middle_center);
    canvas.setTextColor(TFT_DARKGREY);
    canvas.drawString("Nothing is uploading steadily.", W / 2, 110);
    canvas.drawString("Motion cameras: wave at the spot.", W / 2, 128);
  }
  canvas.pushSprite(0, AREA_Y);
}

// Following one device: its signal strength, big, and whether it is getting stronger.
static void drawTrack(const Device &d, uint32_t now) {
  static int8_t before[30];                         // a reading a second, for "warmer"
  static int nBefore;
  static uint32_t lastSample, lastId;
  if (lastId != d.id) { nBefore = 0; lastId = d.id; }
  if (now - lastSample >= 1000) {
    lastSample = now;
    if (nBefore == 30) memmove(before, before + 1, 29), nBefore--;
    before[nBefore++] = d.rssi;
  }
  char s[64], r[16];
  canvas.fillSprite(TFT_BLACK);
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(colourOf(d.verdict));
  name(d, s, sizeof s);
  canvas.drawString(s, W / 2, 12);
  canvas.setFont(&fonts::Font2);
  canvas.setTextColor(TFT_LIGHTGREY);
  rate(d.upRate, r, sizeof r);
  snprintf(s, sizeof s, "%s, %s up, channel %d", VERDICT[d.verdict], r, d.channel);
  canvas.drawString(s, W / 2, 32);
  bool heard = now - d.last < 3000;
  canvas.setFont(&fonts::FreeSansBold24pt7b);
  canvas.setTextColor(heard ? TFT_WHITE : TFT_DARKGREY);
  snprintf(s, sizeof s, "%d", d.rssi);
  canvas.drawString(s, W / 2, 76);
  canvas.setFont(&fonts::Font2);
  canvas.drawString(heard ? "dBm: higher is closer" : "not heard in the last few seconds", W / 2, 106);
  // Strength bar: -90 dBm empty, -30 full.
  int fill = constrain((d.rssi + 90) * (W - 24) / 60, 0, W - 24);
  canvas.drawRoundRect(12, 120, W - 24, 22, 5, TFT_DARKGREY);
  canvas.fillRoundRect(12, 120, fill, 22, 5, d.rssi > -55 ? TFT_RED : d.rssi > -70 ? TFT_ORANGE : TFT_CYAN);
  // Warmer or colder: the last 3 s against the 3 s before.
  if (nBefore >= 6) {
    float a = 0, b = 0;
    for (int i = 0; i < 3; i++) a += before[nBefore - 1 - i], b += before[nBefore - 4 - i];
    float diff = (a - b) / 3;
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(diff > 3 ? TFT_RED : diff < -3 ? TFT_CYAN : TFT_LIGHTGREY);
    canvas.drawString(diff > 3 ? "Warmer" : diff < -3 ? "Colder" : "Same", W / 2, 162);
  }
  // The last 30 s of signal strength.
  int gy = 180, gh = 36;
  canvas.drawRect(0, gy, W, gh, 0x2104);
  for (int i = 1; i < nBefore; i++) {
    int x0 = (i - 1) * (W - 1) / 29, x1 = i * (W - 1) / 29;
    int y0 = gy + gh - 2 - constrain((before[i - 1] + 90) * (gh - 4) / 60, 0, gh - 4);
    int y1 = gy + gh - 2 - constrain((before[i] + 90) * (gh - 4) / 60, 0, gh - 4);
    canvas.drawLine(x0, y0, x1, y1, TFT_CYAN);
  }
  canvas.pushSprite(0, AREA_Y);
}

static void screenshot() {
  static uint16_t row[320];
  Serial.printf("SHOT %d %d\n", W, H);
  for (int y = 0; y < H; y++) {
    M5.Display.readRect(0, y, W, 1, row);
    Serial.write((const uint8_t *)row, W * 2);
  }
  Serial.flush();
}

// ---- input -------------------------------------------------------------------------------
static int fakeX = -1, fakeY = -1;                // "tap X Y" over serial: a touch there
static bool logging;
static bool clicked(int &x, int &y) {
  static char line[24];
  static int len;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      line[len] = 0;
      if (!strcmp(line, "shot")) screenshot();
      if (!strcmp(line, "log")) logging = !logging;
      if (!strncmp(line, "tap ", 4)) sscanf(line + 4, "%d %d", &fakeX, &fakeY);
      len = 0;
    } else if (len < 23) line[len++] = c;
  }
  M5.update();
  if (fakeX >= 0) { x = fakeX; y = fakeY; fakeX = -1; return true; }
  auto t = M5.Touch.getDetail();
  if (!t.wasClicked()) return false;
  x = t.x;
  y = t.y;
  return true;
}

static void printDevices(uint32_t now) {
  Serial.printf("--- %d devices, %u frames dropped. Data frames heard (counted) by channel:", nDev, (unsigned)dropped);
  for (int c = 1; c <= 13; c++) Serial.printf(" %d:%u(%u)", c, (unsigned)heardOn[c], (unsigned)keptOn[c]);
  Serial.println();
  pickShown();
  for (int k = 0; k < nShown; k++) {
    const Device &d = dev[shown[k]];
    char s[40];
    name(d, s, sizeof s);
    Serial.printf("  %-22s %-15s ch %2d %4d dBm  up %6.1f KB/s  down %6.1f KB/s  steady %3.0f%%  %lu s ago\n", s,
                  VERDICT[d.verdict], d.channel, d.rssi, d.upRate / 1000, d.downRate / 1000, 100 * d.steady,
                  (unsigned long)(now - d.last) / 1000);
  }
}

static Device *findId(uint32_t id) {
  for (int i = 0; i < nDev; i++)
    if (dev[i].id == id) return &dev[i];
  return nullptr;
}

static void showList() {
  tracking = 0;
  M5.Display.fillRect(0, BTN_Y, W, H - BTN_Y, TFT_BLACK);
  drawTop("Wi-Fi camera finder", "Listening only, channels 1 to 13.");
}

// ---- main ----------------------------------------------------------------------------------
void setup() {
  M5.begin();
  Serial.begin(115200);
  M5.Display.setRotation(1);                      // portrait on the CoreS3, as the other demos
  W = M5.Display.width();
  H = M5.Display.height();
  M5.Display.fillScreen(TFT_BLACK);
  canvas.setPsram(true);
  canvas.createSprite(W, AREA_H);
  salt = esp_random();
  frames = xQueueCreate(1024, sizeof(Frame));
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  wifi_promiscuous_filter_t f = {.filter_mask = WIFI_PROMIS_FILTER_MASK_DATA};
  esp_wifi_set_promiscuous_filter(&f);
  esp_wifi_set_promiscuous_rx_cb(onFrame);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(channelNow, WIFI_SECOND_CHAN_NONE);
  showList();
}

void loop() {
  uint32_t now = millis();
  static uint32_t dwellStart, lastDraw, lastLog, lastForget;
  Frame x;
  while (xQueueReceive(frames, &x, 0)) add(x, now);
  Device *t = tracking ? findId(tracking) : nullptr;
  if (tracking && !t) showList();                 // forgotten: back to the list
  if (now - dwellStart >= DWELL_MS) {
    endDwell(channelNow, now - dwellStart);
    dwellStart = now;
    uint8_t next = t ? t->channel : channelNow % 13 + 1;   // following: stay on its channel
    if (next != channelNow) {
      channelNow = next;
      esp_wifi_set_channel(channelNow, WIFI_SECOND_CHAN_NONE);
    }
  }
  if (now - lastForget >= 5000) { lastForget = now; forget(now); }
  int cx, cy;
  if (clicked(cx, cy)) {
    if (tracking && cy >= BTN_Y) showList();
    else if (!tracking) {
      int k = (cy - AREA_Y - LIST_Y) / ROW_H;
      if (cy >= AREA_Y + LIST_Y && k < ROWS && k < nShown) {
        tracking = dev[shown[k]].id;
        drawTop("Following", "Walk around: higher is closer.");
        drawButton(6, W - 12, "Back", TFT_DARKGREY);
      }
    }
    lastDraw = 0;
  }
  if (now - lastDraw >= 500) {
    lastDraw = now;
    t = tracking ? findId(tracking) : nullptr;
    if (t) drawTrack(*t, now); else drawList(now);
  }
  if (logging && now - lastLog >= 5000) { lastLog = now; printDevices(now); }
  delay(2);
}
