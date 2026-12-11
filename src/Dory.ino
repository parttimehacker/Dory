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

#define DORY_VERSION "1.0"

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
struct Help { const char* term; const char* desc; };   // About info-page entry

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
Rect thirdRect(int i){ int bw = SCR_W / 3; return { i * bw + 2, BAR_Y, bw - 4, BAR_H }; }

// ----------------------------- App state ----------------------------
enum AppState {
  STATE_MENU, STATE_WIFI_SCAN, STATE_WIFI_DETAIL, STATE_WIFI_CHANS,
  STATE_BLE_SCAN, STATE_BLE_DETAIL, STATE_ABOUT,
  STATE_ABOUT_WIFI, STATE_ABOUT_BLE
};
int aboutScroll = 0;   // scroll offset for the About help screens
AppState state = STATE_MENU;
bool needRedraw = true;

const char* menuItems[] = { "WiFi Scan", "Channels", "Bluetooth", "About" };
const int   menuCount   = sizeof(menuItems) / sizeof(menuItems[0]);
const int   MENU_BT     = -1;  // no disabled rows now that BLE is implemented

// BLE scan results (copied out of NimBLE so we don't hold its pointers)
struct BleDev {
  String   name;
  String   addr;
  int      rssi;
  bool     rnd;         // random (private) address?
  uint16_t company;     // manufacturer company id, 0 = none
  uint16_t appearance;  // 0 = none
  uint8_t  svcCount;    // advertised service UUIDs
  String   svc0;        // first service UUID (string), "" if none
  int8_t   txPower;     // -128 = not advertised
};

// A few common BLE company IDs (little-endian in manufacturer data).
const char* companyName(uint16_t id) {
  switch (id) {
    case 0x004C: return "Apple";
    case 0x0006: return "Microsoft";
    case 0x00E0: return "Google";
    case 0x0075: return "Samsung";
    case 0x0087: return "Garmin";
    case 0x009E: return "Bose";
    case 0x00DE: return "Logitech";
    case 0x0171: return "Fitbit";
    case 0x0059: return "Nordic";
    case 0x02E5: return "Espressif";
    default:     return nullptr;
  }
}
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
int           detCoChan    = 0;   // other APs on the same channel
int           detOverlap   = 0;   // APs on overlapping 2.4GHz channels
int           detScroll    = 0;   // WiFi detail: first visible field (pair)
int           bleScroll    = 0;   // BLE detail: first visible field (pair)

// WiFi detail scroll-list geometry
const int DET_BODY_Y = HDR_H + 8;   // top of the field list
const int DET_PAIR_H = 46;          // height of one title+value pair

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

void drawHeaderBat(const char* title, bool bat) {
  M5.Display.fillRect(0, 0, SCR_W, HDR_H, C_SEL_BG);
  M5.Display.setTextDatum(middle_left);
  M5.Display.setTextColor(C_ACCENT, C_SEL_BG);
  M5.Display.setTextSize(3);
  M5.Display.drawString(title, 8, HDR_H / 2);
  if (!bat) return;

  // battery: icon + percentage, right-aligned
  int lvl = M5.Power.getBatteryLevel();
  if (lvl < 0) lvl = 0; if (lvl > 100) lvl = 100;
  char b[8];
  snprintf(b, sizeof(b), "%d%%", lvl);
  M5.Display.setTextSize(2);
  int tw = M5.Display.textWidth(b);
  int bw = 22, bh = 12, nub = 2;
  int startX = SCR_W - 8 - tw - 6 - (bw + nub);
  int iy = (HDR_H - bh) / 2;
  uint16_t bc = lvl > 50 ? C_GOOD : lvl > 20 ? C_WARN : C_BAD;
  M5.Display.drawRect(startX, iy, bw, bh, C_FG);                       // body
  M5.Display.fillRect(startX + bw, iy + 3, nub, bh - 6, C_FG);         // terminal
  M5.Display.fillRect(startX + 1, iy + 1, (bw - 2) * lvl / 100, bh - 2, bc);  // level
  M5.Display.setTextDatum(middle_right);
  M5.Display.setTextColor(C_FG, C_SEL_BG);
  M5.Display.drawString(b, SCR_W - 8, HDR_H / 2);
}
void drawHeader(const char* title) { drawHeaderBat(title, true); }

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
  drawHeader("Dory");
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextSize(2);
  int x = 12, y = 38;
  const int LH = 22;        // roomy, even line spacing

  // "Version " (dim) + "v1.0" (bold white) on one line
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.drawString("Version ", x, y);
  int vx = x + M5.Display.textWidth("Version ");
  M5.Display.setTextColor(C_FG, C_BG);
  M5.Display.drawString("v" DORY_VERSION, vx, y);
  M5.Display.drawString("v" DORY_VERSION, vx + 1, y);        // faux-bold
  y += LH;

  // "Built " (dim) + date (white) on one line
  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.drawString("Built ", x, y);
  int bx = x + M5.Display.textWidth("Built ");
  M5.Display.setTextColor(C_FG, C_BG); M5.Display.drawString(__DATE__, bx, y);
  y += LH;

  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.drawString("Developers", x, y);   y += LH;
  M5.Display.setTextColor(C_FG,  C_BG); M5.Display.drawString("Dave Wilson", x, y);   y += LH;
  M5.Display.drawString("Claude (Anthropic)", x, y);                                  y += LH;

  M5.Display.setTextColor(C_DIM, C_BG); M5.Display.drawString("Inspired by", x, y);   y += LH;
  M5.Display.setTextColor(C_FG,  C_BG); M5.Display.drawString("m5stick-nemo", x, y);

  drawBtn(thirdRect(0), "WiFi", C_GOOD);
  drawBtn(thirdRect(1), "BLE",  C_GOOD);
  drawBtn(thirdRect(2), "Back", C_ACCENT);
}

// Help glossary for the About -> WiFi / BLE info screens:
// a term and a short description, shown in two colors. (struct Help is
// declared up top so the auto-generated prototypes can see it.)
const Help wifiHelp[] = {
  {"SSID",      "network name"},
  {"BSSID",     "AP MAC"},
  {"RSSI",      "signal dBm"},
  {"bars",      "0-4 strength"},
  {"Channel",   "2.4GHz 1-14"},
  {"Security",  "WPA2/3, OPEN"},
  {"OPEN/WEP",  "red = open"},
  {"Ch use",    "co-ch+overlap"},
  {"color",     "red = busy"},
};
const Help bleHelp[] = {
  {"Name",       "adv. name"},
  {"Address",    "device MAC"},
  {"Type",       "public/random"},
  {"random",     "rotates-privacy"},
  {"RSSI",       "signal dBm"},
  {"bars",       "0-4 strength"},
  {"Vendor",     "from co. ID"},
  {"Services",   "# of UUIDs"},
  {"Appearance", "category code"},
  {"TX Power",   "tx dBm if sent"},
};
const int wifiHelpN = sizeof(wifiHelp) / sizeof(wifiHelp[0]);
const int bleHelpN  = sizeof(bleHelp)  / sizeof(bleHelp[0]);

void drawHelp(const char* title, const Help* items, int n) {
  M5.Display.fillScreen(C_BG);
  drawHeaderBat(title, false);
  int bodyY = HDR_H + 10, lh = 28;
  int visible = (BAR_Y - bodyY) / lh;
  if (aboutScroll > n - visible) aboutScroll = n - visible;
  if (aboutScroll < 0) aboutScroll = 0;

  M5.Display.setTextSize(2);
  M5.Display.setTextDatum(top_left);
  for (int p = 0; p < visible; p++) {
    int i = aboutScroll + p;
    if (i >= n) break;
    int y = bodyY + p * lh;
    M5.Display.setTextColor(C_ACCENT, C_BG);        // term: accent
    M5.Display.drawString(items[i].term, 8, y);
    int dx = 8 + M5.Display.textWidth(items[i].term) + 8;
    M5.Display.setClipRect(dx, y, SCR_W - dx - 4, 18);
    M5.Display.setTextColor(C_FG, C_BG);            // description: white
    M5.Display.drawString(items[i].desc, dx, y);
    M5.Display.clearClipRect();
  }

  bool up = aboutScroll > 0, dn = aboutScroll < n - visible;
  drawBtn(thirdRect(0), "Up",   up ? C_FG : C_DIM);
  drawBtn(thirdRect(1), "Down", dn ? C_FG : C_DIM);
  drawBtn(thirdRect(2), "Back", C_ACCENT);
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

      // security tag on the right (open/WEP flagged red)
      wifi_auth_mode_t enc = WiFi.encryptionType(i);
      bool insecure = (enc == WIFI_AUTH_OPEN || enc == WIFI_AUTH_WEP);
      M5.Display.setTextSize(2);
      M5.Display.setTextDatum(middle_right);
      M5.Display.setTextColor(insecure ? C_BAD : C_DIM, bg);
      M5.Display.drawString(encStr(enc), SCR_W - 6, y + ROW_H / 2);

      // SSID gets the rest of the row (clipped before the security tag)
      int txtX = 36, txtR = SCR_W - 86;
      M5.Display.setClipRect(txtX, y, txtR - txtX, ROW_H);
      M5.Display.setTextDatum(middle_left);
      M5.Display.setTextColor(C_FG, bg);
      String ssid = WiFi.SSID(i);
      if (!ssid.length()) ssid = "<hidden>";
      M5.Display.drawString(ssid, txtX, y + ROW_H / 2);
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

  // Let any scan already running (e.g. left over from the detail view) finish,
  // then clear it -- aborting a running scan leaves the driver wedged and a
  // fresh scan returns a negative code ("No networks" / Scan button no-op).
  unsigned long t0 = millis();
  while (WiFi.scanComplete() == WIFI_SCAN_RUNNING && millis() - t0 < 5000) delay(25);
  WiFi.scanDelete();

  // The driver can still be busy briefly; retry the blocking scan before giving up.
  int n = -1;
  for (int attempt = 0; attempt < 5 && n < 0; attempt++) {
    n = WiFi.scanNetworks(false, true);   // blocking, include hidden
    if (n < 0) delay(400);
  }
  netCount = (n < 0) ? 0 : n;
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

  // channel congestion from the current scan results (before we start our
  // own async scans, which delete the list's results)
  detCoChan = detOverlap = 0;
  for (int k = 0; k < netCount; k++) {
    if (k == i) continue;
    int c = WiFi.channel(k);
    if (c == detAp.channel) detCoChan++;
    else if (detAp.channel <= 14 && c <= 14) {
      int d = abs(c - detAp.channel);
      if (d > 0 && d <= 4) detOverlap++;   // 2.4GHz 20MHz overlap span
    }
  }

  detScroll = 0;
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

// title stays small (size 1); value is larger (size 2). For short values.
void kvLine(int y, const char* key, const char* val, uint16_t vc) {
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.drawString(key, 6, y + 4);        // nudge to sit beside size-2 value
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(vc, C_BG);
  M5.Display.drawString(val, 56, y);
}

// For a long value (BSSID / MAC): small title, value size 2 on its own
// full-width line so all 6 octets fit even on a narrow panel.
void kvWide(int y, const char* key, const char* val, uint16_t vc) {
  M5.Display.setTextSize(1);
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.drawString(key, 6, y);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(vc, C_BG);
  M5.Display.setClipRect(6, y + 9, SCR_W - 12, 17);
  M5.Display.drawString(val, 6, y + 9);
  M5.Display.clearClipRect();
}

// One scrollable field: a size-2 dim title, and its size-2 value (indented)
// below it. If barRssi is a real RSSI (not the -1000 sentinel), draw signal
// bars right after the value text.
void drawField(int slot, const char* title, const String& val, uint16_t vc,
               int barRssi = -1000) {
  int y  = DET_BODY_Y + slot * DET_PAIR_H;
  int vx = 20;                      // value indent
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.drawString(title, 8, y);

  M5.Display.setClipRect(vx, y + 22, SCR_W - vx - 8, 18);
  M5.Display.setTextColor(vc, C_BG);
  M5.Display.drawString(val, vx, y + 22);
  M5.Display.clearClipRect();

  if (barRssi > -1000) {
    int tw = M5.Display.textWidth(val);     // size 2 is still set
    int bx = vx + tw + 10;
    int baseY = y + 22 + 16;                // bottom of the value line
    int bars = rssiBars(barRssi);
    uint16_t sc = rssiColor(barRssi);
    for (int b = 0; b < 4; b++) {
      int h = 4 + b * 3;
      M5.Display.fillRect(bx + b * 6, baseY - h, 4, h, b < bars ? sc : C_DIM);
    }
  }
}

// Channel-use field drawn as a graph: title + a segmented congestion bar.
// Each AP sharing the channel lights a segment (co-channel = full color,
// overlapping = dim), colored green/yellow/red by a weighted score.
void drawChanUseField(int slot) {
  int y = DET_BODY_Y + slot * DET_PAIR_H;
  M5.Display.setTextDatum(top_left);
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(C_DIM, C_BG);
  M5.Display.drawString("Channel use", 8, y);

  int score = detCoChan * 2 + detOverlap;
  uint16_t lc = score >= 6 ? C_BAD : score >= 3 ? C_WARN : C_GOOD;

  // segmented bar: up to 10 segments across the width
  const int SEG = 10;
  int bx = 20, by = y + 24, segW = (SCR_W - bx - 8) / SEG, segH = 14;
  for (int s = 0; s < SEG; s++) {
    int gx = bx + s * segW;
    uint16_t col;
    if (s < detCoChan)                  col = lc;        // co-channel: solid
    else if (s < detCoChan + detOverlap) col = C_DIM;    // overlap: dim
    else                                 col = C_BTN_BG; // empty slot
    M5.Display.fillRect(gx, by, segW - 2, segH, col);
  }
}

void drawWifiDetail() {
  M5.Display.fillScreen(C_BG);
  drawHeaderBat("AP 2.4G", false);

  // Build the field list (title, value, value-color).
  const char* ft[8];
  String      fv[8];
  uint16_t    fc[8];
  int nf = 0;
  char buf[32];

  ft[nf] = "SSID";     fv[nf] = detAp.ssid;                         fc[nf] = C_ACCENT; nf++;
  snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X",
           detAp.bssid[0], detAp.bssid[1], detAp.bssid[2],
           detAp.bssid[3], detAp.bssid[4], detAp.bssid[5]);
  ft[nf] = "BSSID";    fv[nf] = buf;                                fc[nf] = C_FG; nf++;
  snprintf(buf, sizeof(buf), "%d dBm", detRssiLive);
  ft[nf] = "RSSI";     fv[nf] = buf;                                fc[nf] = rssiColor(detRssiLive); nf++;
  snprintf(buf, sizeof(buf), "%d", detAp.channel);
  ft[nf] = "Channel";  fv[nf] = buf;                                fc[nf] = C_FG; nf++;
  ft[nf] = "Security"; fv[nf] = encStr(detAp.enc);                  fc[nf] = C_FG; nf++;

  // Channel use colored by congestion: co-channel (duplicate) weighted double.
  int score = detCoChan * 2 + detOverlap;
  uint16_t useC = score >= 6 ? C_BAD : score >= 3 ? C_WARN : C_GOOD;
  snprintf(buf, sizeof(buf), "%d co-ch, %d overlap", detCoChan, detOverlap);
  ft[nf] = "Channel use"; fv[nf] = buf;                             fc[nf] = useC; nf++;

  // Clamp scroll and draw the visible window.
  int visible = (BAR_Y - DET_BODY_Y) / DET_PAIR_H;
  if (detScroll > nf - visible) detScroll = nf - visible;
  if (detScroll < 0) detScroll = 0;
  for (int p = 0; p < visible; p++) {
    int i = detScroll + p;
    if (i >= nf) break;
    if (strcmp(ft[i], "Channel use") == 0) { drawChanUseField(p); continue; }
    int barRssi = (strcmp(ft[i], "RSSI") == 0) ? detRssiLive : -1000;
    drawField(p, ft[i], fv[i], fc[i], barRssi);
  }

  bool canUp = detScroll > 0, canDn = detScroll < nf - visible;
  drawBtn(thirdRect(0), "Up",   canUp ? C_FG : C_DIM);
  drawBtn(thirdRect(1), "Down", canDn ? C_FG : C_DIM);
  drawBtn(thirdRect(2), "Back", C_ACCENT);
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

    b.appearance = d->getAppearance();
    b.svcCount   = d->getServiceUUIDCount();
    b.svc0       = b.svcCount ? String(d->getServiceUUID(0).toString().c_str()) : String("");
    b.company    = 0;
    if (d->haveManufacturerData()) {
      std::string md = d->getManufacturerData();
      if (md.size() >= 2) b.company = (uint8_t)md[0] | ((uint16_t)(uint8_t)md[1] << 8);
    }
    int8_t tx = d->getTXPower();
    b.txPower = (tx > -100 && tx < 50) ? tx : -128;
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

void drawBleDetail() {
  M5.Display.fillScreen(C_BG);
  drawHeaderBat("BLE Device", false);
  BleDev& b = bleList[bleSel];

  // Build the field list (title, value, value-color).
  const char* ft[10];
  String      fv[10];
  uint16_t    fc[10];
  int nf = 0;
  char buf[32];

  ft[nf] = "Name";    fv[nf] = b.name;                              fc[nf] = C_ACCENT; nf++;
  ft[nf] = "Address"; fv[nf] = b.addr;                              fc[nf] = C_FG; nf++;
  ft[nf] = "Type";    fv[nf] = b.rnd ? "random" : "public";         fc[nf] = b.rnd ? C_WARN : C_GOOD; nf++;
  snprintf(buf, sizeof(buf), "%d dBm", b.rssi);
  ft[nf] = "RSSI";    fv[nf] = buf;                                 fc[nf] = rssiColor(b.rssi); nf++;

  const char* v = companyName(b.company);
  if (v)              fv[nf] = v;
  else if (b.company) { snprintf(buf, sizeof(buf), "0x%04X", b.company); fv[nf] = buf; }
  else                fv[nf] = "-";
  ft[nf] = "Vendor";  fc[nf] = C_FG; nf++;

  snprintf(buf, sizeof(buf), "%d", b.svcCount);
  ft[nf] = "Services"; fv[nf] = buf;                                fc[nf] = C_FG; nf++;
  if (b.svcCount) { ft[nf] = "Svc UUID"; fv[nf] = b.svc0;           fc[nf] = C_FG; nf++; }
  if (b.appearance) { snprintf(buf, sizeof(buf), "0x%04X", b.appearance);
                      ft[nf] = "Appearance"; fv[nf] = buf;          fc[nf] = C_FG; nf++; }
  if (b.txPower != -128) { snprintf(buf, sizeof(buf), "%d dBm", b.txPower);
                           ft[nf] = "TX Power"; fv[nf] = buf;       fc[nf] = C_FG; nf++; }

  // Clamp scroll and draw the visible window.
  int visible = (BAR_Y - DET_BODY_Y) / DET_PAIR_H;
  if (bleScroll > nf - visible) bleScroll = nf - visible;
  if (bleScroll < 0) bleScroll = 0;
  for (int p = 0; p < visible; p++) {
    int i = bleScroll + p;
    if (i >= nf) break;
    int barRssi = (strcmp(ft[i], "RSSI") == 0) ? b.rssi : -1000;
    drawField(p, ft[i], fv[i], fc[i], barRssi);
  }

  bool canUp = bleScroll > 0, canDn = bleScroll < nf - visible;
  drawBtn(thirdRect(0), "Up",   canUp ? C_FG : C_DIM);
  drawBtn(thirdRect(1), "Down", canDn ? C_FG : C_DIM);
  drawBtn(thirdRect(2), "Back", C_ACCENT);
}

// ----------------------------- Touch routing ------------------------
void onTap(int x, int y) {
  if (state == STATE_MENU) {
    for (int i = 0; i < menuCount; i++) {
      if (inRect(menuRect(i), x, y)) {
        if (i == 0)      { runWifiScan(); state = STATE_WIFI_SCAN; }
        else if (i == 1) { enterChannels(); }
        else if (i == 2) { runBleScan(); state = STATE_BLE_SCAN; }
        else if (i == 3) { aboutScroll = 0; state = STATE_ABOUT; needRedraw = true; }
        return;
      }
    }
  } else if (state == STATE_ABOUT) {
    if (inRect(thirdRect(0), x, y)) { aboutScroll = 0; state = STATE_ABOUT_WIFI; needRedraw = true; return; }
    if (inRect(thirdRect(1), x, y)) { aboutScroll = 0; state = STATE_ABOUT_BLE;  needRedraw = true; return; }
    if (inRect(thirdRect(2), x, y)) { state = STATE_MENU; needRedraw = true; return; }
  } else if (state == STATE_ABOUT_WIFI || state == STATE_ABOUT_BLE) {
    if (inRect(thirdRect(0), x, y)) { if (aboutScroll > 0) { aboutScroll--; needRedraw = true; } return; }
    if (inRect(thirdRect(1), x, y)) { aboutScroll++; needRedraw = true; return; }   // clamped in draw
    if (inRect(thirdRect(2), x, y)) { aboutScroll = 0; state = STATE_ABOUT; needRedraw = true; return; }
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
    if (inRect(thirdRect(0), x, y)) { if (detScroll > 0) { detScroll--; needRedraw = true; } return; }
    if (inRect(thirdRect(1), x, y)) { detScroll++; needRedraw = true; return; }   // clamped in draw
    if (inRect(thirdRect(2), x, y)) {
      detScanning = false;           // stop servicing; runWifiScan drains the radio
      runWifiScan();                 // refresh the list on the way back
      state = STATE_WIFI_SCAN;
      return;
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
    for (int row = 0; row < LIST_ROWS; row++) {       // tap a row to open detail
      int ry = LIST_Y + row * ROW_H;
      if (y >= ry && y < ry + ROW_H && bleTop + row < bleCount) {
        bleSel = bleTop + row;
        bleScroll = 0;
        state = STATE_BLE_DETAIL;
        needRedraw = true;
        return;
      }
    }
  } else if (state == STATE_BLE_DETAIL) {
    if (inRect(thirdRect(0), x, y)) { if (bleScroll > 0) { bleScroll--; needRedraw = true; } return; }
    if (inRect(thirdRect(1), x, y)) { bleScroll++; needRedraw = true; return; }   // clamped in draw
    if (inRect(thirdRect(2), x, y)) { state = STATE_BLE_SCAN; needRedraw = true; return; }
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
      case STATE_BLE_DETAIL:  drawBleDetail();  break;
      case STATE_ABOUT:       drawAbout();      break;
      case STATE_ABOUT_WIFI:  drawHelp("WiFi Info", wifiHelp, wifiHelpN); break;
      case STATE_ABOUT_BLE:   drawHelp("BLE Info",  bleHelp,  bleHelpN);  break;
    }
    needRedraw = false;
  }
  delay(10);
}
