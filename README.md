<div align="center">

# ☕ MokaBot

**A moka pot with a brain: PID temperature control, pressure-aware brewing, profiles and a touchscreen.**

[![Latest release](https://img.shields.io/github/v/release/Javitel/MokaBot-v1?label=release)](https://github.com/Javitel/MokaBot-v1/releases/latest)
[![Build](https://github.com/Javitel/MokaBot-v1/actions/workflows/build.yml/badge.svg?branch=main)](https://github.com/Javitel/MokaBot-v1/actions/workflows/build.yml)
[![License: CC BY-NC-SA 4.0](https://img.shields.io/badge/license-CC%20BY--NC--SA%204.0-lightgrey.svg)](https://creativecommons.org/licenses/by-nc-sa/4.0/)

[**Web installer**](https://javitel.github.io/MokaBot-v1/flash.html) ·
[**Downloads**](https://github.com/Javitel/MokaBot-v1/releases/latest) ·
[**Getting started**](docs/getting-started.md) ·
[**Documentation**](docs/README.md)

</div>

---

MokaBot turns an electric moka pot into a temperature-controlled brewer. A thermistor
and a PID loop drive the heater like a smart kettle, and the Clausius–Clapeyron
equation turns the boiling point at your altitude into an estimate of the pressure
inside the pot. Hold a temperature and you hold a pressure. It's still a moka pot,
brewing the way a moka pot always has, just with control over the variables.

<p align="center">
  <img src="docs/images/brew-page.png" alt="MokaBot's brew page: live temperature, pressure and a chart of the brew" width="720">
</p>

## 🚀 Quick start

1. **Build it:** parts, wiring and safety notes in [Hardware](docs/hardware.md).
2. **Flash it** from Chrome or Edge with the [web installer](https://javitel.github.io/MokaBot-v1/flash.html).
3. **Connect** the [Android or iOS app](docs/web-and-apps.md#apps) over Bluetooth, or
   join your Wi-Fi and open `http://mokabot.local`.
4. **Brew:** tap PREHEAT, then EXTRACT. Step by step in
   [Getting started](docs/getting-started.md#5-your-first-brew).

> [!NOTE]
> MokaBot is a community project by a hobbyist, shared under a non-commercial
> licence. Read [About the project](docs/about.md) for the background, the goals and
> a few words on how it was built.

## ✨ Highlights

| | |
|---|---|
| 🌡️ **PID control** | Preheat, bloom and extraction targets, with the integral preset for each target so brews don't depend on the last one. |
| 🏔️ **Pressure-aware** | The boiling point follows the ambient pressure; profiles replay the same *pressure over ambient*, so a brew is the same at any altitude or weather. |
| 📈 **Profiles** | Save a brew, name it, adjust it (±°C, heater power) and replay it. Share it as a `.mokabot` file. |
| 🛑 **Safety stops** | Ends a brew when the boiler runs dry (overshoot detection), switches off after a time limit, on over-temperature, a disconnected probe, or a stuck control loop. |
| 📱 **Web page & apps** | Live brew chart, settings and debug pages over Wi-Fi; Android and iOS apps over Wi-Fi or Bluetooth LE. |
| 🔄 **OTA updates** | One long press updates the firmware from the latest GitHub release. |

## 🧩 Supported boards

| Board | Chip | Display | Sound |
|---|---|---|---|
| **WT32-SC01** (not the *Plus*) | ESP32 | 3.5" ST7796, capacitive touch | optional passive buzzer |
| **Guition JC3248W535** | ESP32-S3 | 3.5" AXS15231B (QSPI) | speaker connector |
| **Waveshare ESP32-S3-Touch-LCD-3.5B** | ESP32-S3 | 3.5" AXS15231B (QSPI) | built-in speaker |
| **Waveshare ESP32-S3-Touch-LCD-3.5** | ESP32-S3 | 3.5" ST7796, capacitive touch | built-in speaker |

Pins, parts and wiring are in [Hardware](docs/hardware.md).

## 📚 Documentation

| Page | What's in it |
|---|---|
| 🚀 [Getting started](docs/getting-started.md) | Flash the firmware, connect to Wi-Fi or Bluetooth, calibrate, your first brew. |
| 🖐️ [Using the screen](docs/screen.md) | The three modes, every button, the settings panel. |
| ☕ [Brewing](docs/brewing.md) | How preheat, bloom and extraction work, the automatic stops, recipes. |
| 📈 [Profiles](docs/profiles.md) | Saving, naming, adjusting, replaying and sharing brews. |
| 🌐 [Web pages & apps](docs/web-and-apps.md) | Brew chart, settings, debug, Android and iOS apps. |
| 🩺 [Troubleshooting](docs/troubleshooting.md) | Flashing, connecting, sensors, brews that stop by themselves, updates. |
| 📖 [Glossary](docs/glossary.md) | The terms these pages use, in plain words. |
| 🔧 [Hardware](docs/hardware.md) | Parts list, board pins, wiring and safety notes. |
| 🎛️ [Tuning & calibration](docs/tuning.md) | PID, thermistor, boiling point, serial log and commands. |
| 🛠️ [Development](docs/development.md) | Building with PlatformIO, releases, repository layout. |
| 💬 [About the project](docs/about.md) | Background, goals, open questions and the licence. |

## 🤝 Contributing

Ideas, fixes, STLs and support for other moka pots are welcome. Read
[CONTRIBUTING.md](CONTRIBUTING.md) first.

If you'd like to support the project: [☕ Buy Me a Coffee](https://buymeacoffee.com/javitel)

## 📄 License

[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/): free to build,
modify and share for non-commercial use, under the same licence.
See [About the project](docs/about.md#licence-and-intellectual-property) for why.
