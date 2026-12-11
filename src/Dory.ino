/*
 * Dory - M5Stack Core2 WiFi / BLE analysis tool
 * -----------------------------------------------
 * Inspired by m5stick-nemo (n0xa), rewritten for the Core2.
 *
 * INPUT MODEL: direct touch on the glass (M5.Touch), NOT the three bezel
 * dots. Tap list rows and the big on-screen buttons. This is the Core2-
 * native way and is what "take advantage of the screen" should mean.
 *
 * Milestone 1+2: touch UI skeleton + WiFi AP scan list.
 * BLE comes next -- see STATE_ enum and the menu table.
 *
 * Board:   M5Core2        Library: M5Unified (pulls in M5GFX)
 */

#include <M5Unified.h>
#include <WiFi.h>
#include <NimBLEDevice.h>   // install "NimBLE-Arduino" (h2zero) v2.x

// ----------------------------- UI theme -----------------------------
static const uint16_t C_BG     = 0x0000;
static const uint16_t C_FG     = 0xFFFF;
static const uint16_t C_ACCENT = 0x07FF;
static const uint16_t C_SEL_BG = 0x0010;
static const uint16_t C_BTN_BG = 0x2104; // dark grey button fill
static const uint16_t C_DIM    = 0x8410;
static const uint16_t C_GOOD   = 0x07E0;
static const uint16_t C_WARN   = 0xFFE0;
static const uint16_t C_BAD    = 0xF800;

// Layout is derived from the ACTUAL panel size at runtime (set in setup()),
// never hardcoded -- a wrong width is what clips text on the right.
int SCR_W = 320;
int SCR_H = 240;
const int HDR_H = 32;                       // taller header, size-3 title
const int BAR_H = 46;                       // on-screen button bar height
int BAR_Y = 192;                            // computed: SCR_H - BAR_H - 2
const int LIST_Y = HDR_H + 6;
const int ROW_H  = 30;                       // big, readable rows
int LIST_ROWS = 5;                          // computed from SCR_H

// Defined before the first function so Arduino's auto-generated prototypes
// (inserted at the top of the sketch) can see the type.
struct Rect { int x, y, w, h; };

void computeLayout() {
  SCR_W = M5.Display.width();
  SCR_H = M5.Display.height();
  BAR_Y = SCR_H - BAR_H - 2;
  LIST_ROWS = (BAR_Y - LIST_Y - 4) / ROW_H;
}

// ----------------------------- Touch helpers ------------------------
bool inRect(const Rect& r, int x, int y) {
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}
void drawBtn(const Rect& r, const char* label, uint16_t fg) {
  M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, C_BTN_BG);
  M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 6, fg);
  M5.Display.setTextDatum(middle_center);
  M5.Display.setTextColor(fg, C_BTN_BG);
  M5.Display.setTextSize(2);
  M5.Display.drawString(label, r.x + r.w / 2, r.y + r.h / 2);
}

// Single source of truth for button / row geometry, so draw and tap agree.
Rect barRect(int i)  { int bw = SCR_W / 4; return { i * bw + 2, BAR_Y, bw - 4, BAR_H }; }
Rect menuRect(int i) { return { 6, LIST_Y + i * 50, SCR_W - 12, 44 }; }
Rect backRect()      { return { SCR_W / 2 - 50, BAR_Y, 100, BAR_H }; }

// ----------------------------- App state ----------------------------
enum AppState {
  STATE_MENU, STATE_WIFI_SCAN, STATE_WIFI_DETAIL, STATE_WIFI_CHANS,
  STATE_BLE_SCAN, STATE_ABOUT
};
AppState state = STATE_MENU;
bool needRedraw = true;

const char* menuItems[] = { "WiFi Scan", "Channels", "Bluetooth", "About" };
const int   menuCount   = sizeof(menuItems) / sizeof(menuItems[0]);
const int   MENU_BT     = -1;  // no disabled rows now that BLE is implemented

// BLE scan results (copied out of NimBLE so we don't hold its pointers)
struct BleDev { String name; String addr; int rssi; bool rnd; };
#define MAX_BLE 64
BleDev bleList[MAX_BLE];
int  bleCount = 0, bleSel = 0, bleTop = 0;
bool bleInited = false;

int chanCount[15];             // accumulated unique APs per 2.4GHz channel (1..14)
int chan5Count = 0;            // accumulated unique APs on 5GHz (channel > 14)

// Channel view accumulates results across scans, keyed by BSSID, so weak APs
// that flicker in and out of a single sweep still count. An entry "ages out"
// if it hasn't been seen within the last CHAN_WINDOW scans.
#define MAX_TRACK   160
#define CHAN_WINDOW 6
struct TrackedAp { uint8_t bssid[6]; uint8_t channel; uint16_t lastSeen; };
TrackedAp track[MAX_TRACK];
int           trackN       = 0;
uint16_t      scanCounter  = 0;   // increments once per completed scan
int           chanUnique   = 0;   // unique APs currently in the window
bool          chanScanning = false;
unsigned long chanLastScan = 0;

int netCount = 0, wifiSel = 0, wifiTop = 0;

// --- Detail view: a snapshot of the chosen AP, plus a live-updating RSSI ---
struct ApInfo {
  String   ssid;
  uint8_t  bssid[6];
  int      channel;
  wifi_auth_mode_t enc;
  int      rssi;       // at time of snapshot
};
ApInfo detAp;
int           detRssiLive  = 0;
bool          detScanning  = false;
unsigned long detLastScan  = 0;

// Starter OUI -> vendor table. Full assignments are huge; this is just the
// common ones (incl. Espressif, so other ESP32/M5 gear shows up). Later we
// can load the full oui.txt from the SD card and binary-search it.
struct Oui { uint8_t p[3]; const char* name; };
const Oui OUIS[] = {
  {{0x24,0x0A,0xC4}, "Espressif"}, {{0x30,0xAE,0xA4}, "Espressif"},
  {{0x7C,0x9E,0xBD}, "Espressif"}, {{0x84,0xCC,0xA8}, "Espressif"},
  {{0x3C,0x22,0xFB}, "Apple"},     {{0xA4,0x83,0xE7}, "Apple"},
  {{0xF0,0x9F,0xC2}, "Ubiquiti"},  {{0x74,0xAC,0xB9}, "Ubiquiti"},
  {{0x50,0xC7,0xBF}, "TP-Link"},   {{0xC4,0x6E,0x1F}, "TP-Link"},
  {{0x9C,0x3D,0xCF}, "Netgear"},   {{0xA0,0x40,0xA0}, "Netgear"},
  {{0x00,0x1A,0x11}, "Google"},    {{0x3C,0x5A,0xB4}, "Google"},
  {{0xFC,0xA1,0x83}, "Amazon"},    {{0x00,0x0C,0x29}, "VMware"},
  {{0xB8,0x27,0xEB}, "RaspberryPi"},{{0xDC,0xA6,0x32},"RaspberryPi"},
};
const int OUI_COUNT = sizeof(OUIS) / sizeof(OUIS[0]);

const char* vendorOf(const uint8_t* mac) {
  for (int i = 0; i < OUI_COUNT; i++)
    if (mac[0] == OUIS[i].p[0] && mac[1] == OUIS[i].p[1] && mac[2] == OUIS[i].p[2])
      return OUIS[i].name;
  return nullptr;
}

// ----------------------------- Helpers ------------------------------
const char* encStr(wifi_auth_mode_t e) {
  switch (e) {
    case WIFI_AUTH_OPEN:            return "OPEN";
    case WIFI_AUTH_WEP:             return "WEP";
    case WIFI_AUTH_WPA_PSK:         return "WPA";
    case WIFI_AUTH_WPA2_PSK:        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA/2";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-E";
    case WIFI_AUTH_WPA3_PSK:        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2/3";
    default:                        return "?";
  }
}
int rssiBars(int r) { return r >= -55 ? 4 : r >= -65 ? 3 : r >= -75 ? 2 : r >= -85 ? 1 : 0; }
uint16_t rssiColor(int r) { int b = rssiBars(r); return b >= 3 ? C_GOOD : b == 2 ? C_WARN : C_BAD; }

void drawHeader(const char* title) {
  M5.Display.fillRect(0, 0, SCR_W, HDR_H, C_SEL_BG);
  M5.Display.setTextDatum(middle_left);
  M5.Display.setTextColor(C_ACCENT, C_SEL_BG);
  M5.Display.setTextSize(3);
  M5.Display.drawString(title, 8, HDR_H / 2);
  char b[8];
  snprintf(b, sizeof(b), "%d%%", M5.Power.getBatteryLevel());
  M5.Display.setTextDatum(middle_right);
  M5.Display.setTextColor(C_FG, C_SEL_BG);
  M5.Display.setTextSize(2);
  M5.Display.drawString(b, SCR_W - 8, HDR_H / 2);
}

// ----------------------------- Screens ------------------------------
void drawMenu() {
  M5.Display.fillScreen(C_BG);
  drawHeader("Dory");
  M5.Display.setTextSize(3);
  M5.Display.setTextDatum(middle_left);
  for (int i = 0; i < menuCount; i++) {
    Rect r = menuRect(i);
    bool disabled = (i == MENU_BT);   // Bluetooth not implemented yet
    M5.Display.fillRoundRect(r.x, r.y, r.w, r.h, 6, C_BTN_BG);
    M5.Display.drawRoundRect(r.x, r.y, r.w, r.h, 6, disabled ? C_DIM : C_ACCENT);

    // label, clipped inside the button so it can never overflow the border
    M5.Display.setClipRect(r.x + 4, r.y, r.w - 8, r.h);
    M5.Display.setTextSize(3);
    M5.Display.setTextDatum(middle_left);
    M5.Display.setTextColor(disabled ? C_DIM : C_FG, C_BTN_BG);
    M5.Display.drawString(menuItems[i], r.x + 14, r.y + r.h / 2);
    M5.Display.clearClipRect();

    if (disabled) {   // small "soon" tag on the right
      M5.Display.setTextSize(1);
      M5.Display.setTextDatum(middle_right);
      M5.Display.setTextColor(C_DIM, C_BTN_BG);
      M5.Display.drawString("soon", r.x + r.w - 10, r.y + r.h / 2);
    }
  }
}

void drawAbout() {
  M5.Display.fillScreen(C_BG);
  drawHeader("About");
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(C_FG, C_BG);
  M5.Display.setTextSize(3);
  M5.Display.drawString("Dory", 12, LIST_Y + 6);
  M5.Display.setTextSize(2);
  M5.Display.drawString("Core2 WiFi/BLE", 12, LIST_Y + 44);
  M5.Display.drawString("analyzer", 12, LIST_Y + 68);
  drawBtn(backRect(), "Back", C_ACCENT);
}

void drawWifiList() {
  M5.Display.fillScreen(C_BG);
  char title[20];
  snprintf(title, sizeof(title), "WiFi %d", netCount);
  drawHeader(title);

  if (netCount > 0) {
    if (wifiSel < wifiTop)              wifiTop = wifiSel;
    if (wifiSel >= wifiTop + LIST_ROWS) wifiTop = wifiSel - LIST_ROWS + 1;

    for (int row = 0; row < LIST_ROWS; row++) {
      int i = wifiTop + row;
      if (i >= netCount) break;
      int y = LIST_Y + row * ROW_H;
      bool sel = (i == wifiSel);
      if (sel) M5.Display.fillRect(0, y, SCR_W, ROW_H, C_SEL_BG);
      uint16_t bg = sel ? C_SEL_BG : C_BG;

      int rssi = WiFi.RSSI(i), bars = rssiBars(rssi);
      uint16_t sc = rssiColor(rssi);
      for (int b = 0; b < 4; b++)
        M5.Display.fillRect(8 + b * 6, y + ROW_H - (5 + b * 4) - 4, 4, 5 + b * 4,
                            b < bars ? sc : C_DIM);

      // RSSI value on the right first, so we know where to clip the SSID.
      M5.Display.setTextSize(2);
      M5.Display.setTextDatum(middle_right);
      M5.Display.setTextColor(sc, bg);
      char rr[8]; snprintf(rr, sizeof(rr), "%d", rssi);
      M5.Display.drawString(rr, SCR_W - 6, y + ROW_H / 2);

      // SSID line, clipped so a long name can't run under the RSSI number.
      int txtX = 40, txtR = SCR_W - 54;
      M5.Display.setClipRect(txtX, y, txtR - txtX, ROW_H);
      M5.Display.setTextDatum(middle_left);
      M5.Display.setTextColor(C_FG, bg);
      String ssid = WiFi.SSID(i);
      if (!ssid.length()) ssid = "<hidden>";
      char line[48];
      snprintf(line, sizeof(line), "%2d %-5s %s",
               WiFi.channel(i), encStr(WiFi.encryptionType(i)), ssid.c_str());
      M5.Display.drawString(line, txtX, y + ROW_H / 2);
      M5.Display.clearClipRect();
    }
  } else {
    M5.Display.setTextSize(2);
    M5.Display.setTextColor(C_DIM, C_BG);
    M5.Display.setTextDatum(middle_center);
    M5.Display.drawString("No networks", SCR_W / 2, (LIST_Y + BAR_Y) / 2);
  }

  drawBtn(barRect(0), "Up",   C_FG);
  drawBtn(barRect(1), "Down", C_FG);
  drawBtn(barRect(2), "Scan", C_GOOD);
  drawBtn(barRect(3), "Back", C_ACCENT);
}

void runWifiScan() {
  M5.Display.fillScreen(C_BG);
  drawHeader("WiFi");
  M5.Display.setTextSize(3);
  M5.Display.setTextColor(C_ACCENT, C_BG);
  M5.Display.setTextDatum(middle_center);
  M5.Display.drawString("Scanning...", SCR_W / 2, SCR_H / 2);
  netCount = WiFi.scanNetworks();
  if (netCount < 0) netCount = 0;
  wifiSel = wifiTop = 0;
  needRedraw = true;
}

// ----------------------------- WiFi detail --------------------------
void startDetailScan() {
  WiFi.scanNetworks(true, true);   // async, include hidden
  detScanning = true;
}

void enterWifiDetail(int i) {
  detAp.ssid = WiFi.SSID(i);
  if (!detAp.ssid.length()) detAp.ssid = "<hidden>";
  memcpy(detAp.bssid, WiFi.BSSID(i), 6);
  detAp.channel = WiFi.channel(i);
  detAp.enc     = WiFi.encryptionType(i);
  detAp.rssi    = WiFi.RSSI(i);
  detRssiLive   = detAp.rssi;
  state = STATE_WIFI_DETAIL;
  startDetailScan();
  needRedraw = true;
}

// Poll the async scan; when it finishes, update this AP's live RSSI and
// kick off the next scan after a short pause. Called from loop().
void serviceDetailScan() {
  int n = WiFi.scanComplete();
  if (n >= 0) {
    for (int j = 0; j < n; j++) {
      if (memcmp(WiFi.BSSID(j), detAp.bssid, 6) == 0) {
        if (WiFi.RSSI(j) != detRssiLive) needRedraw = true;
        detRssiLive   = WiFi.RSSI(j);
        detAp.channel = WiFi.channel(j);
        break;
      }
    }
    WiFi.scanDelete();
    detScanning = false;
    detLastScan = millis();
  }
  if (!detScanning && millis() - detLastScan > 1500) startDetailScan();
}

void kvLine(int y, const char* key, const char* val, uint16_t vc) {
  M5.Display.setTextSize(2);
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.drawString(key, 10, y);
  M5.Display.setTextColor(vc, C_BG);
  M5.Display.drawString(val, 108, y);
}

void drawWifiDetail() {
  M5.Display.fillScreen(C_BG);
  drawHeader("AP");

  // SSID (clipped)
  M5.Display.setClipRect(10, LIST_Y, SCR_W - 20, 26);
  M5.Display.setTextSize(3);
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(C_ACCENT, C_BG);
  M5.Display.drawString(detAp.ssid, 10, LIST_Y);
  M5.Display.clearClipRect();

  int y = LIST_Y + 32;
  char buf[32];

  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           detAp.bssid[0], detAp.bssid[1], detAp.bssid[2],
           detAp.bssid[3], detAp.bssid[4], detAp.bssid[5]);
  kvLine(y, "BSSID", buf, C_FG); y += 22;

  const char* v = vendorOf(detAp.bssid);
  if (v) snprintf(buf, sizeof(buf), "%s", v);
  else   snprintf(buf, sizeof(buf), "? %02X:%02X:%02X",
                  detAp.bssid[0], detAp.bssid[1], detAp.bssid[2]);
  kvLine(y, "Vendor", buf, C_FG); y += 22;

  snprintf(buf, sizeof(buf), "%d  (%s)", detAp.channel,
           detAp.channel > 14 ? "5GHz" : "2.4GHz");
  kvLine(y, "Channel", buf, C_FG); y += 22;

  kvLine(y, "Security", encStr(detAp.enc), C_FG); y += 28;

  // live RSSI meter: map -90..-30 dBm to bar width
  int barX = 10, barW = SCR_W - 20, barH = 20;
  int pct = constrain(map(detRssiLive, -90, -30, 0, 100), 0, 100);
  uint16_t rc = rssiColor(detRssiLive);
  M5.Display.drawRect(barX, y, barW, barH, C_DIM);
  M5.Display.fillRect(barX + 1, y + 1, (barW - 2) * pct / 100, barH - 2, rc);
  snprintf(buf, sizeof(buf), "%d dBm", detRssiLive);
  M5.Display.setTextSize(2);
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(C_FG, C_BG);
  M5.Display.drawString(buf, barX, y + barH + 4);

  drawBtn(backRect(), "Back", C_ACCENT);
}

// ----------------------------- Channel chart ------------------------
Rect chanScanBtn() { return { 4,            BAR_Y, SCR_W / 2 - 6, BAR_H }; }
Rect chanBackBtn() { return { SCR_W / 2 + 2, BAR_Y, SCR_W / 2 - 6, BAR_H }; }

int findTrack(const uint8_t* mac) {
  for (int k = 0; k < trackN; k++)
    if (memcmp(track[k].bssid, mac, 6) == 0) return k;
  return -1;
}

// Fold one finished scan's results into the tracked set.
void ingestScan(int n) {
  scanCounter++;
  for (int j = 0; j < n; j++) {
    const uint8_t* mac = WiFi.BSSID(j);
    int k = findTrack(mac);
    if (k < 0) {
      if (trackN < MAX_TRACK) k = trackN++;
      else {                                  // full: evict the stalest entry
        k = 0;
        for (int m = 1; m < trackN; m++)
          if (track[m].lastSeen < track[k].lastSeen) k = m;
      }
      memcpy(track[k].bssid, mac, 6);
    }
    track[k].channel  = WiFi.channel(j);
    track[k].lastSeen = scanCounter;
  }
}

// Rebuild the histogram from tracked APs still inside the window.
void recomputeChannels() {
  for (int c = 0; c < 15; c++) chanCount[c] = 0;
  chan5Count = 0;
  chanUnique = 0;
  for (int k = 0; k < trackN; k++) {
    if ((uint16_t)(scanCounter - track[k].lastSeen) >= CHAN_WINDOW) continue;
    int c = track[k].channel;
    if (c >= 1 && c <= 14) { chanCount[c]++; chanUnique++; }
    else if (c > 14)       { chan5Count++;  chanUnique++; }
  }
}

void startChanScan() { WiFi.scanNetworks(true, true); chanScanning = true; }

// Poll the async scan; accumulate, redraw, and queue the next one.
void serviceChanScan() {
  int n = WiFi.scanComplete();
  if (n >= 0) {
    ingestScan(n);
    WiFi.scanDelete();
    recomputeChannels();
    chanScanning = false;
    chanLastScan = millis();
    needRedraw = true;
  }
  if (!chanScanning && millis() - chanLastScan > 1200) startChanScan();
}

void enterChannels() {
  trackN = 0;
  scanCounter = 0;
  for (int c = 0; c < 15; c++) chanCount[c] = 0;
  chan5Count = chanUnique = 0;
  state = STATE_WIFI_CHANS;
  startChanScan();
  needRedraw = true;
}

void drawWifiChannels() {
  M5.Display.fillScreen(C_BG);
  drawHeader("Channels");

  // accumulation status line
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(C_DIM, C_BG);
  char st[32];
  snprintf(st, sizeof(st), "%d scans  %d APs (last %d)",
           (int)scanCounter, chanUnique, CHAN_WINDOW);
  M5.Display.drawString(st, 8, HDR_H + 2);

  int top = LIST_Y + 14;          // leave room for count labels above bars
  int bot = BAR_Y - 18;           // leave room for channel labels below
  int maxH = bot - top;

  int maxC = 1;
  for (int c = 1; c <= 14; c++) if (chanCount[c] > maxC) maxC = chanCount[c];

  int bw = (SCR_W - 16) / 14;     // bar slot width for channels 1..14
  for (int c = 1; c <= 14; c++) {
    int x = 8 + (c - 1) * bw;
    int h = chanCount[c] * maxH / maxC;
    // 1/6/11 are the non-overlapping channels -> highlight them
    bool key = (c == 1 || c == 6 || c == 11);
    uint16_t col = chanCount[c] == 0 ? C_DIM : (key ? C_GOOD : C_ACCENT);

    if (h > 0) M5.Display.fillRect(x + 1, bot - h, bw - 2, h, col);
    M5.Display.drawRect(x + 1, top, bw - 2, maxH, 0x18E3);  // faint track

    // count above the bar
    if (chanCount[c] > 0) {
      M5.Display.setTextSize(1);
      M5.Display.setTextDatum(bottom_center);
      M5.Display.setTextColor(C_FG, C_BG);
      char n[4]; snprintf(n, sizeof(n), "%d", chanCount[c]);
      M5.Display.drawString(n, x + bw / 2, bot - h - 1);
    }
    // channel number below
    M5.Display.setTextSize(1);
    M5.Display.setTextDatum(top_center);
    M5.Display.setTextColor(key ? C_GOOD : C_DIM, C_BG);
    char cn[4]; snprintf(cn, sizeof(cn), "%d", c);
    M5.Display.drawString(cn, x + bw / 2, bot + 3);
  }

  if (chan5Count > 0) {
    M5.Display.setTextSize(1);
    M5.Display.setTextDatum(top_right);
    M5.Display.setTextColor(C_WARN, C_BG);
    char b[16]; snprintf(b, sizeof(b), "+%d on 5GHz", chan5Count);
    M5.Display.drawString(b, SCR_W - 6, HDR_H + 2);
  }

  drawBtn(chanScanBtn(), "Reset", C_GOOD);
  drawBtn(chanBackBtn(), "Back",  C_ACCENT);
}

// ----------------------------- BLE scan -----------------------------
void bleInit() {
  if (!bleInited) { NimBLEDevice::init("Dory"); bleInited = true; }
}

void runBleScan() {
  bleInit();
  M5.Display.fillScreen(C_BG);
  drawHeader("BLE");
  M5.Display.setTextSize(3);
  M5.Display.setTextColor(C_ACCENT, C_BG);
  M5.Display.setTextDatum(middle_center);
  M5.Display.drawString("Scanning...", SCR_W / 2, SCR_H / 2);

  NimBLEScan* s = NimBLEDevice::getScan();
  s->setActiveScan(true);           // ask for names/scan-response data
  s->setInterval(100);
  s->setWindow(99);
  NimBLEScanResults res = s->getResults(4000, false);   // blocking 4s

  bleCount = 0;
  int n = res.getCount();
  for (int i = 0; i < n && bleCount < MAX_BLE; i++) {
    const NimBLEAdvertisedDevice* d = res.getDevice(i);
    BleDev& b = bleList[bleCount++];
    std::string nm = d->getName();
    b.name = nm.empty() ? String("(no name)") : String(nm.c_str());
    b.addr = String(d->getAddress().toString().c_str());
    b.rssi = d->getRSSI();
    b.rnd  = (d->getAddress().getType() != 0);   // 0 = public, else random
  }
  s->clearResults();

  // sort strongest-first (insertion sort; list is small)
  for (int i = 1; i < bleCount; i++) {
    BleDev key = bleList[i];
    int j = i - 1;
    while (j >= 0 && bleList[j].rssi < key.rssi) { bleList[j + 1] = bleList[j]; j--; }
    bleList[j + 1] = key;
  }
  bleSel = bleTop = 0;
  needRedraw = true;
}

void drawBleList() {
  M5.Display.fillScreen(C_BG);
  char title[16];
  snprintf(title, sizeof(title), "BLE %d", bleCount);
  drawHeader(title);

  if (bleCount == 0) {
    M5.Display.setTextSize(2);
    M5.Display.setTextColor(C_DIM, C_BG);
    M5.Display.setTextDatum(middle_center);
    M5.Display.drawString("No devices", SCR_W / 2, (LIST_Y + BAR_Y) / 2);
  } else {
    if (bleSel < bleTop)              bleTop = bleSel;
    if (bleSel >= bleTop + LIST_ROWS) bleTop = bleSel - LIST_ROWS + 1;

    for (int row = 0; row < LIST_ROWS; row++) {
      int i = bleTop + row;
      if (i >= bleCount) break;
      int y = LIST_Y + row * ROW_H;
      bool sel = (i == bleSel);
      if (sel) M5.Display.fillRect(0, y, SCR_W, ROW_H, C_SEL_BG);
      uint16_t bg = sel ? C_SEL_BG : C_BG;

      int rssi = bleList[i].rssi, bars = rssiBars(rssi);
      uint16_t sc = rssiColor(rssi);
      for (int b = 0; b < 4; b++)
        M5.Display.fillRect(8 + b * 6, y + ROW_H - (5 + b * 4) - 4, 4, 5 + b * 4,
                            b < bars ? sc : C_DIM);

      // RSSI on the right, then clipped name (with ~ prefix for random addr)
      M5.Display.setTextSize(2);
      M5.Display.setTextDatum(middle_right);
      M5.Display.setTextColor(sc, bg);
      char rr[8]; snprintf(rr, sizeof(rr), "%d", rssi);
      M5.Display.drawString(rr, SCR_W - 6, y + ROW_H / 2);

      int txtX = 40, txtR = SCR_W - 54;
      M5.Display.setClipRect(txtX, y, txtR - txtX, ROW_H);
      M5.Display.setTextDatum(middle_left);
      M5.Display.setTextColor(C_FG, bg);
      String label = (bleList[i].rnd ? "~" : "") + bleList[i].name;
      M5.Display.drawString(label, txtX, y + ROW_H / 2);
      M5.Display.clearClipRect();
    }
  }

  drawBtn(barRect(0), "Up",   C_FG);
  drawBtn(barRect(1), "Down", C_FG);
  drawBtn(barRect(2), "Scan", C_GOOD);
  drawBtn(barRect(3), "Back", C_ACCENT);
}

// ----------------------------- Touch routing ------------------------
void onTap(int x, int y) {
  if (state == STATE_MENU) {
    for (int i = 0; i < menuCount; i++) {
      if (inRect(menuRect(i), x, y)) {
        if (i == 0)      { runWifiScan(); state = STATE_WIFI_SCAN; }
        else if (i == 1) { enterChannels(); }
        else if (i == 2) { runBleScan(); state = STATE_BLE_SCAN; }
        else if (i == 3) { state = STATE_ABOUT; needRedraw = true; }
        return;
      }
    }
  } else if (state == STATE_ABOUT) {
    if (inRect(backRect(), x, y)) { state = STATE_MENU; needRedraw = true; }
  } else if (state == STATE_WIFI_SCAN) {
    if (inRect(barRect(0), x, y)) { if (wifiSel > 0) { wifiSel--; needRedraw = true; } return; }
    if (inRect(barRect(1), x, y)) { if (wifiSel < netCount - 1) { wifiSel++; needRedraw = true; } return; }
    if (inRect(barRect(2), x, y)) { runWifiScan(); return; }
    if (inRect(barRect(3), x, y)) { state = STATE_MENU; needRedraw = true; return; }
    // tap a row to open its detail view
    for (int row = 0; row < LIST_ROWS; row++) {
      int ry = LIST_Y + row * ROW_H;
      if (y >= ry && y < ry + ROW_H && wifiTop + row < netCount) {
        wifiSel = wifiTop + row;
        enterWifiDetail(wifiSel);
        return;
      }
    }
  } else if (state == STATE_WIFI_DETAIL) {
    if (inRect(backRect(), x, y)) {
      if (detScanning) { WiFi.scanDelete(); detScanning = false; }
      runWifiScan();                 // refresh the list on the way back
      state = STATE_WIFI_SCAN;
    }
  } else if (state == STATE_WIFI_CHANS) {
    if (inRect(chanScanBtn(), x, y)) { enterChannels(); return; }   // reset & restart
    if (inRect(chanBackBtn(), x, y)) {
      if (chanScanning) { WiFi.scanDelete(); chanScanning = false; }
      state = STATE_MENU; needRedraw = true; return;
    }
  } else if (state == STATE_BLE_SCAN) {
    if (inRect(barRect(0), x, y)) { if (bleSel > 0) { bleSel--; needRedraw = true; } return; }
    if (inRect(barRect(1), x, y)) { if (bleSel < bleCount - 1) { bleSel++; needRedraw = true; } return; }
    if (inRect(barRect(2), x, y)) { runBleScan(); return; }
    if (inRect(barRect(3), x, y)) { state = STATE_MENU; needRedraw = true; return; }
    for (int row = 0; row < LIST_ROWS; row++) {       // tap a row to select
      int ry = LIST_Y + row * ROW_H;
      if (y >= ry && y < ry + ROW_H && bleTop + row < bleCount) {
        bleSel = bleTop + row; needRedraw = true; return;
      }
    }
  }
}

// ----------------------------- Arduino ------------------------------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(160);
  computeLayout();   // read the panel's real width/height for all layout
  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
}

void loop() {
  M5.update();                       // updates M5.Touch
  auto d = M5.Touch.getDetail();
  if (d.wasPressed()) onTap(d.x, d.y);

  if (state == STATE_WIFI_DETAIL) serviceDetailScan();   // live RSSI
  if (state == STATE_WIFI_CHANS)  serviceChanScan();     // rolling accumulation

  if (needRedraw) {
    switch (state) {
      case STATE_MENU:        drawMenu();       break;
      case STATE_WIFI_SCAN:   drawWifiList();   break;
      case STATE_WIFI_DETAIL: drawWifiDetail(); break;
      case STATE_WIFI_CHANS:  drawWifiChannels(); break;
      case STATE_BLE_SCAN:    drawBleList();    break;
      case STATE_ABOUT:       drawAbout();      break;
    }
    needRedraw = false;
  }
  delay(10);
}
