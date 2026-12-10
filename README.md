# Dory

A WiFi / BLE analysis tool for the **M5Stack Core2**, developed in the Arduino IDE.

Inspired by [m5stick-nemo](https://github.com/n0xa/m5stick-nemo), but rewritten for the
Core2's capacitive touch "buttons" and larger 320×240 landscape display.

## Status

- [x] M1 — UI skeleton: touch-driven menu + status/footer bars
- [x] M2 — WiFi AP scan list (SSID, channel, encryption, RSSI bars)
- [x] M3 — AP detail view (BSSID, vendor OUI, band, live RSSI meter)
- [ ] M4 — Channel-usage bar chart (uses the wide screen)
- [ ] M5 — BLE scan list (NimBLE)
- [ ] M6 — BLE device detail / analysis

## Hardware

- M5Stack Core2 (ESP32-D0WDQ6-V3, 16MB flash, 8MB PSRAM)

## Build (Arduino IDE 2.x)

1. **Boards manager URL** — Preferences → Additional Boards Manager URLs:
   `https://static-cdn.m5stack.com/resource/arduino/package_m5stack_index.json`
2. **Install board package** — Boards Manager → search "M5Stack" → install.
3. **Select board** — Tools → Board → M5Stack → **M5Core2**.
4. **Install library** — Library Manager → install **M5Unified** (it pulls in M5GFX).
5. Open `Dory/Dory.ino`, select the port, and Upload.

## Controls (touch zones below the screen)

| Zone | In menu | In WiFi list |
|------|---------|--------------|
| Left (A)   | Up     | Up |
| Middle (B) | Select | short = rescan, **hold = back** |
| Right (C)  | Down   | Down |

## License

m5stick-nemo is GPL-licensed. If any Nemo code is copied into Dory, this project
must carry a GPL-compatible license. Check Nemo's `LICENSE` before porting code,
and add a matching `LICENSE` file here before the repo goes public.
