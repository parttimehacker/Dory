# Dory

A WiFi / BLE analysis tool for the **M5Stack Core2**, with a touch UI.

Dory scans the 2.4 GHz WiFi and Bluetooth Low Energy around you and shows it on
the Core2's screen — access points, signal strength, channel congestion, and
nearby BLE devices with vendor and advertising detail. Inspired by
[m5stick-nemo](https://github.com/n0xa/m5stick-nemo), rewritten for the Core2's
touchscreen and larger display.

## Features

- **WiFi scan** — list of APs with signal bars, SSID, and security (open/WEP
  flagged red)
- **AP detail** — scrollable view: BSSID, live RSSI with bars, channel,
  security, and a channel-congestion graph
- **Channel chart** — APs per 2.4 GHz channel, with 1/6/11 highlighted
- **BLE scan** — nearby devices, strongest first, with random-address marker
- **BLE detail** — address, public/random type, vendor (from company ID),
  services, appearance, and TX power
- **About + in-app help** — version info and a reference for every field

## Hardware

- **M5Stack Core2** (ESP32, 16 MB flash, 2.4 GHz WiFi + BLE)

> The Core2's ESP32 is a **2.4 GHz-only** radio — Dory cannot see 5 GHz
> networks.

## Build

Built with **PlatformIO** (pioarduino platform) — not the Arduino IDE (WiFi +
BLE overflow IRAM there). Open the repo folder in VS Code with the pioarduino
extension and build/upload:

```
pio run -t upload
```

Full setup, libraries, and troubleshooting: **[docs/BUILD.md](docs/BUILD.md)**.

## Usage

Tap the screen to navigate; each screen has on-screen buttons along the bottom.
Full walkthrough: **[docs/USER_GUIDE.md](docs/USER_GUIDE.md)**.

## Project layout

```
Dory/
├── platformio.ini     # build config
├── partitions.csv     # 16 MB partition table (dual-OTA)
├── src/Dory.ino       # firmware
└── docs/              # user guide, build guide, development notes
```

## Development

Architecture, extension points, and the Arduino `.ino` prototype gotcha:
**[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md)**.

## License

Dory is original code inspired by m5stick-nemo (GPL). No Nemo code is included.
Add a GPL-compatible `LICENSE` before distributing if that changes.

## Version

v1.0
