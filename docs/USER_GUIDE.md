# Dory — User Guide

Dory is a WiFi / BLE analysis tool for the **M5Stack Core2**. It scans the
2.4 GHz WiFi and Bluetooth Low Energy around you and presents it on the Core2's
touchscreen.

## Controls

Dory is driven entirely by **touching the screen** (not the three dots in the
bottom bezel). Every screen has on-screen buttons along the bottom:

- **List screens** (WiFi, BLE): `Up` · `Down` · `Scan` · `Back`
- **Detail / info screens**: `Up` · `Down` · `Back`
- **About**: `WiFi` · `BLE` · `Back`

On list screens you can also **tap a row** to open its detail.

## Main menu

- **WiFi Scan** — scan and list nearby access points
- **Channels** — 2.4 GHz channel-usage chart
- **Bluetooth** — scan and list nearby BLE devices
- **About** — version, credits, and field reference

## WiFi

**List** — one row per access point: signal **bars**, the **SSID**, and the
**security** type on the right (`WPA2`, `WPA3`, `OPEN`, …). Open and WEP
networks are shown in **red** as an insecurity flag. Tap a row for detail.

**Detail** (scrollable) — SSID, BSSID (full MAC), RSSI (with live bars),
Channel, Security, and **Channel use** — a graph of how crowded the channel is:
one solid segment per access point on the *same* channel, dimmer segments for
*overlapping* channels, colored green → yellow → red as congestion rises.

**Channels** — a bar chart of how many APs occupy each 2.4 GHz channel (1–14).
Channels **1, 6, and 11** are highlighted because they are the only
non-overlapping ones — pick the least-crowded of those for your own network.

## Bluetooth

**List** — nearby BLE devices, strongest signal first: bars, name (or
`(no name)`), and RSSI. A `~` before the name marks a **random address**. Tap a
row for detail.

**Detail** (scrollable) — Name, Address, **Type** (public = fixed, random =
rotates for privacy), RSSI (with bars), **Vendor** (decoded from the
advertising data — often reveals Apple/Google/etc. even for random addresses),
Services, and, when advertised, Appearance and TX Power.

## About

Shows the version, build date, developers, and what inspired the project. The
**WiFi** and **BLE** buttons open info pages explaining every field.

## Good to know

- **2.4 GHz only.** The Core2's ESP32 is a 2.4 GHz radio, so Dory cannot see
  5 GHz networks — only your 5 GHz AP's 2.4 GHz radio (if it has one) appears.
- **Random BLE addresses rotate** (~every 15 min) for privacy, so a device's
  address is not a stable identity. The Vendor field is often the best clue.
- **RSSI** is signal strength in dBm (closer to 0 = stronger); the bars are a
  0–4 bucketed view of the same number. Readings jitter a few dB constantly.
