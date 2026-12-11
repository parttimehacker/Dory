# Dory — Development Notes

## Structure

All firmware is in `src/Dory.ino` (one sketch). It's organized as:

- **Theme / layout** — color constants, screen geometry read at runtime from
  `M5.Display.width()/height()` in `computeLayout()` (never hardcode width).
- **Shared types** — `Rect`, `Help` declared at the top (see gotcha below).
- **State machine** — an `AppState` enum; `state` holds the current screen.
  `loop()` reads touch, dispatches to the active screen's tap handler
  (`onTap`), services any background scan, and redraws when `needRedraw` is set.
- **Screens** — one `draw<Screen>()` per state, plus `onTap` branches.
- **Helpers** — `drawHeader`/`drawHeaderBat`, `drawBtn`, `kvLine`/`kvWide`,
  `drawField` (scrollable title/value row), `thirdRect`/`barRect` (button rows).

## The Arduino `.ino` prototype gotcha

PlatformIO/Arduino concatenates the sketch and **auto-generates function
prototypes at the top**. Any `struct`/`enum`/`class` used in a function
signature must be declared **before the first function**, or the hoisted
prototype references an unknown type. That's why `Rect` and `Help` sit at the
very top. Symptom: an error like `'TypeName' does not name a type` pointing at
an unrelated line. Moving the type up fixes it. (A future cleanup: move shared
types into a header — headers are not auto-prototyped.)

## Common extension points

- **Add a detail field** — append to the `ft[]/fv[]/fc[]` arrays in the detail
  builder; the scroll window adjusts automatically.
- **Add a screen** — add a `STATE_*`, a `draw*()`, an `onTap` branch, and a
  `case` in `loop()`'s draw switch.
- **Vendor lookups** — `vendorOf()` (WiFi OUI) and `companyName()` (BLE company
  ID) are small starter tables. Both are marked for loading a full table from
  SD later (binary-searched `oui.txt` / Bluetooth SIG company IDs).
- **Scanning** — the WiFi list uses a blocking scan; the detail view and the
  Channels view use **async** scans (`scanNetworks(true, …)`) polled from
  `loop()` so the UI stays responsive. Draining a running scan before starting
  a new one matters (see `runWifiScan`), or the next scan returns empty.

## Known limits & ideas

- **2.4 GHz only** — hardware limit of the Core2's ESP32. 5 GHz would need an
  ESP32-C5 (the only dual-band ESP32) or an external radio. The `5G`/`2.4GHz`
  code paths are harmless and portable if moved to a C5 board.
- **Channel "use" is congestion, not airtime** — it counts co-channel +
  overlapping APs, not actual channel busy-time. True airtime utilization is
  measurable via **promiscuous mode** (timestamp every frame on a channel over
  a window), as a dedicated "measure this channel" action — the radio can't
  scan and sniff at once.
- **OTA** — the 16 MB partition table already has two app slots, so OTA update
  support is a natural future add.
- **Refactor** — at ~1000 lines the single sketch is getting large; splitting
  into a header plus `wifi` / `ble` / `ui` translation units is the next
  structural step.

## Credits

Dory is original code, inspired by **m5stick-nemo** (n0xa). Nemo is
GPL-licensed; Dory borrows ideas, not code. If Nemo code is ever incorporated,
add a GPL-compatible `LICENSE`.
