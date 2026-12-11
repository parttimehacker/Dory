# Dory

A WiFi / BLE analysis tool for the **M5Stack Core2**, developed in the Arduino IDE.

Inspired by [m5stick-nemo](https://github.com/n0xa/m5stick-nemo), but rewritten for the
Core2's capacitive touch "buttons" and larger 320×240 landscape display.

## Status

- [x] M1 — UI skeleton: touch-driven menu + status/footer bars
- [x] M2 — WiFi AP scan list (SSID, channel, encryption, RSSI bars)
- [x] M3 — AP detail view (BSSID, vendor OUI, band, live RSSI meter)
- [x] M4 — Channel-usage bar chart (2.4GHz, 1/6/11 highlighted)
- [x] M5 — BLE scan list (NimBLE, strongest-first, ~ = random addr)
- [ ] M6 — BLE device detail / analysis

## Hardware

- M5Stack Core2 (ESP32-D0WDQ6-V3, 16MB flash, 8MB PSRAM)

## Build (PlatformIO)

WiFi + BLE together overflow IRAM in the Arduino IDE, which has no fix for it,
so this project builds with **PlatformIO** (it disables WiFi's IRAM optimization).

Layout:
```
Dory/                 (project root + git repo)
├── platformio.ini
├── partitions.csv
└── src/
    └── Dory.ino
```

1. Install the **PlatformIO IDE** extension in VS Code.
2. File → Open Folder → the project root.
3. Build/Upload from the PlatformIO toolbar. The first build recompiles the
   framework (slow, one time) because of the `custom_sdkconfig` override.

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
