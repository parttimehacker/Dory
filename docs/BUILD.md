# Dory — Build & Flash

## Hardware

- **M5Stack Core2** (ESP32-D0WDQ6-V3, 16 MB flash, 8 MB PSRAM, 2.4 GHz only)

## Toolchain

Dory is built with **PlatformIO**, not the Arduino IDE. The Arduino IDE ships
the ESP32 WiFi/BLE libraries precompiled with WiFi code pinned into IRAM;
WiFi + BLE together overflow IRAM and the Arduino IDE gives no way to change
it. PlatformIO (via the **pioarduino** platform) ships its libraries with WiFi
IRAM optimization already off, so it links cleanly.

1. Install **VS Code** and the **pioarduino IDE** extension.
   - If you also have the official **PlatformIO IDE** extension, **disable it** —
     having both active causes conflicts.
2. `File → Open Folder →` the repo root (the folder with `platformio.ini`).
3. Build / Upload from the pioarduino toolbar, or from its terminal:

```
pio run                 # build
pio run -t upload       # build + flash
pio device monitor -b 115200   # serial monitor
```

If `pio` is "not recognized", you're in a plain shell — use the terminal the
pioarduino extension opens, or call it by full path, e.g.
`C:\Users\<you>\.platformio\penv\Scripts\platformio.exe run`.

## Project layout

```
Dory/
├── platformio.ini     # build config (board, libs, flash size, partitions)
├── partitions.csv     # 16 MB table, dual-OTA, large app + SPIFFS
└── src/
    └── Dory.ino       # all firmware source (single sketch)
```

The sketch **must** live in `src/`; PlatformIO compiles that folder. A sketch
left in the project root links but produces `undefined reference to setup()`.

## Libraries

Resolved automatically from `platformio.ini`:

- **M5Unified** (pulls in M5GFX) — display, touch, power
- **NimBLE-Arduino** (h2zero, v2.x) — BLE scanning (far lighter than the stock
  ESP32 BLE stack)

## Troubleshooting

- **`.iram0.text will not fit` / IRAM overflow** — you're building in the
  Arduino IDE, or `platformio.ini`'s WiFi-IRAM handling is missing. Build with
  PlatformIO/pioarduino. A commented fallback block in `platformio.ini`
  force-disables WiFi IRAM optimization if ever needed.
- **`Flash size mismatch: found 4MB`** — `platformio.ini` sets
  `board_build.flash_size = 16MB` / `board_upload.flash_size = 16MB`. Keep them.
- **`Missing partition table huge_app.csv`** — we ship our own `partitions.csv`
  and reference it, avoiding built-in partition name resolution issues.
- **RainMaker/Insights `https_server.crt` error** — only occurs with the
  `custom_sdkconfig` framework rebuild; the commented fallback block also lists
  `custom_component_remove` entries that strip those unused components.
- **Binary too large** — the 16 MB dual-OTA partition table gives ~6.5 MB per
  app slot; WiFi+BLE is well under that.
