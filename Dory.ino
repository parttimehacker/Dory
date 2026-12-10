/*
 * Dory - M5Stack Core2 WiFi / BLE analysis tool
 * -----------------------------------------------
 * Inspired by m5stick-nemo (n0xa), rewritten for the Core2:
 *   - touch "buttons" instead of GPIO buttons
 *   - 320x240 landscape layout instead of the Sticks' 135x240
 *
 * Milestone 1 (this file): UI skeleton + touch navigation + WiFi AP scan list.
 * BLE comes next -- see the STATE_ enum and the menu table for where it plugs in.
 *
 * Board:   M5Core2 (M5Stack board package)
 * Library: M5Unified (pulls in M5GFX)
 */

#include <M5Unified.h>
#include <WiFi.h>

// ----------------------------- UI theme -----------------------------
// 16-bit RGB565 literals so we don't depend on any color macro names.
static const uint16_t C_BG     = 0x0000; // black
static const uint16_t C_FG     = 0xFFFF; // white
static const uint16_t C_ACCENT = 0x07FF; // cyan
static const uint16_t C_SEL_BG = 0x0010; // dark blue selection bar
static const uint16_t C_DIM    = 0x8410; // grey
static const uint16_t C_GOOD   = 0x07E0; // green
static const uint16_t C_WARN   = 0xFFE0; // yellow
static const uint16_t C_BAD    = 0xF800; // red

// Screen is 320x240 in rotation 1.
static const int SCR_W   = 320;
static const int SCR_H   = 240;
static const int HDR_H   = 24;   // top status bar
static const int FTR_H   = 22;   // bottom hint bar
static const int ROW_H   = 18;   // list row height
static const int LIST_Y  = HDR_H + 2;
static const int LIST_ROWS = (SCR_H - HDR_H - FTR_H - 4) / ROW_H; // visible rows

// ----------------------------- App state ----------------------------
enum AppState { STATE_MENU, STATE_WIFI_SCAN };
AppState state = STATE_MENU;
bool needRedraw = true;

// Main menu. Add "Bluetooth" here when BLE lands -> new STATE_BLE_SCAN.
const char* menuItems[] = { "WiFi Scan", "Bluetooth  (soon)", "About" };
const int   menuCount   = sizeof(menuItems) / sizeof(menuItems[0]);
int menuSel = 0;

// WiFi scan results
int  netCount = 0;
int  wifiSel  = 0;
int  wifiTop  = 0;   // first visible row (scroll offset)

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

// RSSI (dBm) -> 0..4 signal bars, and a color.
int rssiBars(int rssi) {
  if (rssi >= -55) return 4;
  if (rssi >= -65) return 3;
  if (rssi >= -75) return 2;
  if (rssi >= -85) return 1;
  return 0;
}
uint16_t rssiColor(int rssi) {
  int b = rssiBars(rssi);
  if (b >= 3) return C_GOOD;
  if (b == 2) return C_WARN;
  return C_BAD;
}

void drawHeader(const char* title) {
  M5.Display.fillRect(0, 0, SCR_W, HDR_H, C_SEL_BG);
  M5.Display.setTextDatum(middle_left);
  M5.Display.setTextColor(C_ACCENT, C_SEL_BG);
  M5.Display.setTextSize(2);
  M5.Display.drawString(title, 6, HDR_H / 2);

  // battery % on the right
  int bat = M5.Power.getBatteryLevel();
  char b[8];
  snprintf(b, sizeof(b), "%d%%", bat);
  M5.Display.setTextDatum(middle_right);
  M5.Display.setTextColor(C_FG, C_SEL_BG);
  M5.Display.drawString(b, SCR_W - 6, HDR_H / 2);
}

void drawFooter(const char* a, const char* b, const char* c) {
  int y = SCR_H - FTR_H;
  M5.Display.fillRect(0, y, SCR_W, FTR_H, C_SEL_BG);
  M5.Display.setTextSize(1);
  M5.Display.setTextColor(C_FG, C_SEL_BG);
  M5.Display.setTextDatum(middle_center);
  // Three touch zones sit under the screen, left/middle/right.
  M5.Display.drawString(a, SCR_W * 1 / 6, y + FTR_H / 2);
  M5.Display.drawString(b, SCR_W * 3 / 6, y + FTR_H / 2);
  M5.Display.drawString(c, SCR_W * 5 / 6, y + FTR_H / 2);
}

// ----------------------------- Screens ------------------------------
void drawMenu() {
  M5.Display.fillScreen(C_BG);
  drawHeader("Dory");
  M5.Display.setTextSize(2);
  M5.Display.setTextDatum(middle_left);
  for (int i = 0; i < menuCount; i++) {
    int y = LIST_Y + i * (ROW_H + 8);
    bool sel = (i == menuSel);
    if (sel) M5.Display.fillRect(0, y - 2, SCR_W, ROW_H + 6, C_SEL_BG);
    M5.Display.setTextColor(sel ? C_ACCENT : C_FG, sel ? C_SEL_BG : C_BG);
    M5.Display.drawString(menuItems[i], 12, y + ROW_H / 2);
  }
  drawFooter("Up", "Select", "Down");
}

void drawAbout() {
  M5.Display.fillScreen(C_BG);
  drawHeader("About");
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(C_FG, C_BG);
  M5.Display.setTextDatum(top_left);
  M5.Display.drawString("Dory", 12, LIST_Y + 4);
  M5.Display.setTextSize(1);
  M5.Display.drawString("Core2 WiFi/BLE analyzer", 12, LIST_Y + 28);
  M5.Display.drawString("Inspired by m5stick-nemo", 12, LIST_Y + 44);
  drawFooter("", "Back", "");
}

void drawWifiList() {
  M5.Display.fillScreen(C_BG);
  char title[24];
  snprintf(title, sizeof(title), "WiFi  (%d APs)", netCount);
  drawHeader(title);

  if (netCount == 0) {
    M5.Display.setTextSize(2);
    M5.Display.setTextColor(C_DIM, C_BG);
    M5.Display.setTextDatum(middle_center);
    M5.Display.drawString("No networks", SCR_W / 2, SCR_H / 2);
    drawFooter("Up", "Rescan", "Down");
    return;
  }

  // keep selection on screen
  if (wifiSel < wifiTop)                 wifiTop = wifiSel;
  if (wifiSel >= wifiTop + LIST_ROWS)    wifiTop = wifiSel - LIST_ROWS + 1;

  M5.Display.setTextSize(1);
  for (int row = 0; row < LIST_ROWS; row++) {
    int i = wifiTop + row;
    if (i >= netCount) break;
    int y = LIST_Y + row * ROW_H;
    bool sel = (i == wifiSel);
    if (sel) M5.Display.fillRect(0, y, SCR_W, ROW_H, C_SEL_BG);
    uint16_t bg = sel ? C_SEL_BG : C_BG;

    // signal bars
    int rssi = WiFi.RSSI(i);
    int bars = rssiBars(rssi);
    uint16_t sc = rssiColor(rssi);
    for (int b = 0; b < 4; b++) {
      int bx = 6 + b * 5;
      int bh = 3 + b * 3;
      M5.Display.fillRect(bx, y + ROW_H - bh - 3, 3, bh, b < bars ? sc : C_DIM);
    }

    // channel + encryption + ssid
    M5.Display.setTextDatum(middle_left);
    M5.Display.setTextColor(C_FG, bg);
    char line[48];
    String ssid = WiFi.SSID(i);
    if (ssid.length() == 0) ssid = "<hidden>";
    snprintf(line, sizeof(line), "%2d %-6s %s",
             WiFi.channel(i), encStr(WiFi.encryptionType(i)), ssid.c_str());
    M5.Display.drawString(line, 32, y + ROW_H / 2);

    // rssi value on the right
    M5.Display.setTextDatum(middle_right);
    M5.Display.setTextColor(sc, bg);
    char r[8];
    snprintf(r, sizeof(r), "%ddBm", rssi);
    M5.Display.drawString(r, SCR_W - 4, y + ROW_H / 2);
  }
  drawFooter("Up", "Rescan", "Down / hold B: back");
}

void runWifiScan() {
  M5.Display.fillScreen(C_BG);
  drawHeader("WiFi");
  M5.Display.setTextSize(2);
  M5.Display.setTextColor(C_ACCENT, C_BG);
  M5.Display.setTextDatum(middle_center);
  M5.Display.drawString("Scanning...", SCR_W / 2, SCR_H / 2);

  netCount = WiFi.scanNetworks();   // blocking, ~2-3s
  if (netCount < 0) netCount = 0;
  wifiSel = 0;
  wifiTop = 0;
  needRedraw = true;
}

// ----------------------------- Input --------------------------------
void handleMenuInput() {
  if (M5.BtnA.wasClicked()) { menuSel = (menuSel - 1 + menuCount) % menuCount; needRedraw = true; }
  if (M5.BtnC.wasClicked()) { menuSel = (menuSel + 1) % menuCount;             needRedraw = true; }
  if (M5.BtnB.wasClicked()) {
    if (menuSel == 0) {            // WiFi Scan
      runWifiScan();
      state = STATE_WIFI_SCAN;
    } else if (menuSel == 2) {     // About
      drawAbout();
      // simple: stay until any press
      while (true) {
        M5.update();
        if (M5.BtnA.wasClicked() || M5.BtnB.wasClicked() || M5.BtnC.wasClicked()) break;
        delay(10);
      }
      needRedraw = true;
    }
    // menuSel == 1 (Bluetooth) is a no-op until BLE milestone
  }
}

void handleWifiInput() {
  if (M5.BtnA.wasClicked() && wifiSel > 0)            { wifiSel--; needRedraw = true; }
  if (M5.BtnC.wasClicked() && wifiSel < netCount - 1) { wifiSel++; needRedraw = true; }
  if (M5.BtnB.wasHold())    { state = STATE_MENU; needRedraw = true; }   // long press = back
  else if (M5.BtnB.wasClicked()) { runWifiScan(); }                      // short press = rescan
}

// ----------------------------- Arduino ------------------------------
void setup() {
  auto cfg = M5.config();
  M5.begin(cfg);
  M5.Display.setRotation(1);
  M5.Display.setBrightness(120);

  WiFi.mode(WIFI_STA);
  WiFi.disconnect();
  delay(100);
}

void loop() {
  M5.update();   // refreshes touch zones -> BtnA/BtnB/BtnC

  switch (state) {
    case STATE_MENU:      handleMenuInput(); break;
    case STATE_WIFI_SCAN: handleWifiInput(); break;
  }

  if (needRedraw) {
    switch (state) {
      case STATE_MENU:      drawMenu();     break;
      case STATE_WIFI_SCAN: drawWifiList(); break;
    }
    needRedraw = false;
  }
  delay(10);
}
