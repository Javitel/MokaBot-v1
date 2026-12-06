# 🚀 Getting started

[← Documentation](README.md)

This page takes a finished MokaBot (see [Hardware](hardware.md) to build one) from
a blank board to brewing.

- [1. Flash the firmware](#1-flash-the-firmware)
- [2. Connect to Wi-Fi or Bluetooth](#2-connect-to-wi-fi-or-bluetooth)
- [3. Open the pages](#3-open-the-pages)
- [4. Calibrate](#4-calibrate)
- [Updating the firmware](#updating-the-firmware)
- [Downloads](#downloads)

---

## 1. Flash the firmware

### Easiest: the web installer

1. Open the [**web installer**](https://javitel.github.io/MokaBot-v1/flash.html) in
   Chrome or Edge on a computer.
2. **Choose your board.** Three boards share the ESP32-S3 chip, so it can't be
   detected.
3. Connect the board over USB and follow the steps.

### With PlatformIO

```sh
pio run -e WT32-SC01-MOKA -t upload
```

| Board | Environment |
|---|---|
| WT32-SC01 | `WT32-SC01-MOKA` |
| Guition JC3248W535 | `JC3248W535-MOKA` |
| Waveshare ESP32-S3-Touch-LCD-3.5B | `WAVESHARE-S3-TOUCH-LCD-3_5B-MOKA` |
| Waveshare ESP32-S3-Touch-LCD-3.5 | `WAVESHARE-S3-TOUCH-LCD-3_5-MOKA` |

The web pages are compiled into the firmware: there is no filesystem image to upload.
More in [Development](development.md).

## 2. Connect to Wi-Fi or Bluetooth

MokaBot uses **either** Bluetooth **or** Wi-Fi, never both. It starts on Bluetooth;
the network button in the top bar shows which one is on.

**Bluetooth** works straight away with the [Android and iOS apps](web-and-apps.md#apps).
The first time a phone connects, the screen shows a 6-digit PIN for the phone to ask
for. Paired phones reconnect without it.

**Wi-Fi:**

1. Tap the network button (it reads *Bluetooth*). It shows *Connecting...* and tries
   for up to 15 seconds, twice.
2. Without a saved network, or when it can't join it, a box says why (for example
   *wrong password?* or *network not found*), the button reads *WiFi setup*, and the
   MokaBot opens a setup network called **MokaBot-Setup**.
3. Join *MokaBot-Setup* with a phone, pick your home Wi-Fi (**2.4 GHz only**) and type
   its password.
4. Once connected, the button shows the MokaBot's IP address.

> [!TIP]
> The Wi-Fi network and password can also be set from the settings page (Network
> tab), even over Bluetooth from the apps. Tapping the setup box cancels the setup
> and goes back to Bluetooth. A long press on the network button forgets the saved
> network (it asks first).

## 3. Open the pages

| Page | Address |
|---|---|
| Brew chart | `http://mokabot.local/` |
| Settings | `http://mokabot.local/settings` |
| Debug (PID) | `http://mokabot.local/debug` |

- **The name:** `mokabot` is the default device name. Change it in the settings page,
  for example to `kitchen`, and the address becomes `kitchen.local`.
- **If `.local` doesn't open:** some browsers can't resolve `.local` names (Chrome on
  Linux, Android before 12). Use the IP address shown on the network button.
- **HTTPS:** for browsers that insist on it, `https://mokabot.local` works too. The
  certificate is self-signed, so the browser warns once; accept it to continue.
- **iPhone / iPad:** open the address in Safari and use *Add to Home Screen* for an
  app-like icon.

See [Web pages & apps](web-and-apps.md) for what each page does.

## 4. Calibrate

Two things make the numbers right for your pot and your sensor:

1. **The boiling point.** Fill the boiler, preheat, then long-press **PREHEAT** and
   confirm. MokaBot heats until the water boils and saves that temperature. See
   [Tuning & calibration](tuning.md#boiling-point).
2. **The thermistor.** If yours isn't the default 50K NTC, pick its type in the
   settings page (Heating → Thermistor). See
   [Tuning & calibration](tuning.md#thermistor).

You're ready: see [Using the screen](screen.md) and [Brewing](brewing.md).

---

## Updating the firmware

| How | Steps |
|---|---|
| **From the screen** | Long-press the gear button. MokaBot checks for a newer release, asks, then downloads and installs it. |
| **From your own server** | Set *Firmware folder URL* in the settings page (Firmware tab) and publish there the `.bin` and `.version` files that `pio run` leaves in `build/`. |
| **Upload a file** | Settings page → Firmware → *Upload firmware*, choose the board's `.bin`. |

By default updates come from the latest GitHub release
(`https://github.com/Javitel/MokaBot-v1/releases/latest/download/`).

## Downloads

| What | Link |
|---|---|
| Web installer (Chrome / Edge, over USB) | [flash.html](https://javitel.github.io/MokaBot-v1/flash.html) |
| Latest release (all files, release notes) | [releases/latest](https://github.com/Javitel/MokaBot-v1/releases/latest) |
| All releases | [releases](https://github.com/Javitel/MokaBot-v1/releases) |
| Android app | [mokabot.apk](https://github.com/Javitel/MokaBot-v1/releases/latest/download/mokabot.apk) |
| iPhone / iPad app (unsigned, must be signed to install) | [MokaBot-unsigned.ipa](https://github.com/Javitel/MokaBot-v1/releases/latest/download/MokaBot-unsigned.ipa) |
| WT32-SC01 firmware | [wt32-sc01.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/wt32-sc01.bin) |
| Guition JC3248W535 firmware | [jc3248w535.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/jc3248w535.bin) |
| Waveshare 3.5B firmware | [waveshare-s3-touch-lcd-3.5b.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/waveshare-s3-touch-lcd-3.5b.bin) |
| Waveshare 3.5 firmware | [waveshare-s3-touch-lcd-3.5.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/waveshare-s3-touch-lcd-3.5.bin) |
| Build status | [Actions](https://github.com/Javitel/MokaBot-v1/actions) |
