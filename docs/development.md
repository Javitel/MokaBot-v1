# 🛠️ Development

[← Documentation](README.md)

- [Building](#building)
- [Environments](#environments)
- [What a build produces](#what-a-build-produces)
- [Releases](#releases)
- [Repository layout](#repository-layout)
- [The games build](#the-games-build)

---

## Building

MokaBot is built with [PlatformIO](https://platformio.org/).

```sh
pio run                                   # every release board
pio run -e JC3248W535-MOKA                # one board
pio run -e JC3248W535-MOKA -t upload      # build and flash over USB
```

The web pages (`data/*.html`) are gzipped and compiled into the firmware, so there's
no filesystem image to upload.

## Environments

| Environment | Board | In releases |
|---|---|---|
| `WT32-SC01-MOKA` | WT32-SC01 (ESP32) | ✅ |
| `JC3248W535-MOKA` | Guition JC3248W535 (ESP32-S3) | ✅ |
| `WAVESHARE-S3-TOUCH-LCD-3_5B-MOKA` | Waveshare ESP32-S3-Touch-LCD-3.5B | ✅ |
| `WAVESHARE-S3-TOUCH-LCD-3_5-MOKA` | Waveshare ESP32-S3-Touch-LCD-3.5 | ✅ |
| `JC3248W535-GAMES-MOKA` | JC3248W535 with the [easter eggs](#the-games-build) | ❌ |

Each environment sets a `BOARD_*` flag that selects the board's driver in
`src/devices/` and its pins in `src/devices/boardPins.hpp`.

### Libraries and flash

- **Pinned versions:** every library in `platformio.ini` has an exact version. CI
  installs fresh copies, so an unpinned library can change between two builds of the
  same code (a LovyanGFX and NimBLE update once overflowed the WT32's flash). Update
  them on purpose, for every board at once, and build all boards before a release.
- **The WT32-SC01 is the tight one:** its app partition is 1,966,080 bytes. Check the
  `Flash:` line of its build.
- **The 48 px font** is `src/ui/ui_font_montserrat_48.c`: LVGL's Montserrat 48 with
  only the icons the screen shows at that size (the ▲ / ▼ arrows), 55 KB smaller than
  the built-in one. To show another icon at 48 px, add it to `KEEP_ICONS` in
  `tools/subset-font-48.py` and run the script (see its header).

## What a build produces

`pio run` copies into `build/`:

| File | Used by |
|---|---|
| `<board>.bin`, `<board>.version` | OTA updates (the release assets). |
| `<board>/` (bootloader, partitions, boot_app0) | The web installer. |
| `manifest-<board>.json` | The web installer, one per board, with the flash offsets. |
| `boards.json` | The list of boards the web installer offers. |

The firmware version is `custom_firmware_version` in `platformio.ini`.

## Releases

1. Bump `custom_firmware_version` in `platformio.ini` and commit.
2. Run the VS Code task **Sync repositories** (`sync-repos.sh`). It merges and pushes
   `main` to both remotes, then creates and pushes the tag `v<version>`.
3. The tag starts the GitHub *release* workflow: firmware for every board, the Android
   APK and the iOS build, attached to a new GitHub release. The web installer is
   updated from the same build.

The apps are rebuilt only when their code, or the pages they bundle, changed since the
previous release (`.github/app-changes.sh`).

| Workflow | |
|---|---|
| `build.yml` | Builds every board on each push. |
| `release.yml` | A tag `v*`: release assets and the web installer. |
| `android.yml` / `ios.yml` | The apps. |
| `testflight.yml` | Uploads the iOS app to TestFlight. |

## Repository layout

| Path | |
|---|---|
| `src/main.cpp` | Setup, the screen-update task, serial commands. |
| `src/logic/` | Brewing (`moka.cpp`: PID, stops, profiles' playback), brew history and saved brews, sensors, web server and API, OTA, Bluetooth link. |
| `src/devices/` | One driver per board, plus shared display, touch, beep and codec code. `boardPins.hpp` has every board's pins. |
| `src/ui/` | The LVGL screen (`ui_Screen1.c`: pages, settings panel, profile list…), `ui_images.c` (generated). |
| `data/` | The web pages: `brew.html` (`/`), `settings.html` (`/settings`), `index.html` (`/debug`), and their shared `style.css`. |
| `android/`, `ios/`, `mobile/` | The apps and the bridge they share. |
| `lib/` | Bundled libraries (ES8311 codec, Peanut-GB, doomgeneric, Wi-Fi provisioner). |
| `tools/` | Generators, e.g. `make-boot-logo.py` for the boot logo. |
| `flash.html` | The web installer. |

## The games build

`JC3248W535-GAMES-MOKA` is the JC3248W535 with two easter eggs on the main screen:

- **Swipe down:** a Game Boy emulator ([Peanut-GB](https://github.com/deltabeard/Peanut-GB),
  MIT) for original Game Boy `.gb` files in the root of the SD card. Two boards can link
  over ESP-NOW with a 4-digit PIN.
- **Swipe up:** DOOM ([doomgeneric](https://github.com/ozkl/doomgeneric), GPL-2, in
  `lib/doomgeneric/`). It needs your own `DOOM1.WAD` or `DOOM.WAD` on the SD card.

Controls are on the touchscreen; swipe up on the picture to leave. It isn't part of the
releases or the web installer:

```sh
pio run -e JC3248W535-GAMES-MOKA -t upload
```

> [!NOTE]
> No ROMs or WADs are included in this repository; `.gitignore` keeps them out.

## Contributing

See [CONTRIBUTING.md](../CONTRIBUTING.md).
