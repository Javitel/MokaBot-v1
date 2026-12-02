# MokaBot-v1
Hello everyone, after a long time, some unexpected paperwork, many refactors and some support from many friends I've found during the last months I decided to publish the code and documents to build your own MokaBot. But first I need to address some points:

 - I am not a microcontroller expert by any means and I do not pretend to be one, I know basic Arduino enough to do some tricks but this is a whole different level, consider this whenever you comment about the code.

- I know some basic object-oriented languages (Java) and C, but never worked seriously with C++, as said earlier, I would avoid any criticism that does not have any value for me as a coder or anyone willing to participate.

- Questions about AI, I ended up using Claude in order to implement functionalities that are out of my proficiency area (html, program OTA updates, advanced C++ libraries, ESP32 specific functions...). I can not say I am against AI, but avoid any kind of slop with no purpose or criteria about what is being sent. I tried to prompt specific pieces of code, review it and test it on a real device before pushing. Can not guarantee the code is bulletproof, but it is still somehow understandable and approachable.

The goal of this repo, is to share and improve a concept that has been in my mind and life for more than 3 years now. I know my limits and I believe the community can bring this concept much further than myself alone with limited resources, knowledge, time... And maybe some of you can make improvements on top of it.
## How it works
This brewer is based on the combination of two existing appliances: a traditional moka pot and a temperature-controlled kettle with extra fancy math.

- The moka pot is the "cuore", nonetheless, is still a moka pot after all, but it means it brews the same way a moka pot always did.
- Takes the concept of a sensor and a PID controlled resistor in order to achieve a target temperature of a smart kettle.
- Using Clausius-Clapeyron equation, knowing boiling point at a certain atmospheric pressure, you can estimate internal pressure

Doing the proper math is possible to keep the pot at a certain pressure. Since pressure and temperature are related you have to manage resistance of the coffee as your third chair leg in order to increase or decrease the temperature you need to brew ([James MokaBot ](https://youtu.be/UGf7mtfhOFM?si=DkclQYDJ4awHg2Jr&t=669): that's why James took this decision here, to compensate the lower pressure he had to grind coarser to keep the same equivalent output flow rate).

## Features
List of features
- Bloom. Based on boiling point (with an offset) is supposed to create enough pressure to soak the coffee bed but not enough to make it flow through the siphon completely.
- Boiling point calibration (long press PREHEAT: heats until the temperature stops rising, at most 0.3 °C in 20 seconds, and saves the highest reading), or set it from the settings page.
- Preheat is limited to the boiling point plus a negative offset (-2 °C by default, set from the settings page), so the water does not boil before extracting.
- Save preheat and target temperature (long press OFF).
- Three modes, selected by swiping the main screen:
  - Extraction: PID controlled preheat, bloom and brew.
  - Manual power: the heater runs at a fixed 50-100% of the time window, and switches off automatically at the boiling point plus a configurable margin.
  - Profiles: select one of the saved brews (A, B, C) and replay it: preheat to the same distance below the boiling point its recorded brew started at, then follow its saved target curve for its duration, each target as the temperature that gives the same pressure over the ambient pressure as when it was recorded (so a profile brews the same at any altitude or weather; a manual power run replays its percentage). Brews have names (given on the brew or settings page) and are shared as .mokabot files, which the apps open and import. A replayed extraction also ends early if, after reaching its target, the temperature overshoots it by more than a margin (0.5 °C by default, set from the settings page): the boiler is running low on water.
  - On the screen, tapping the profile's letter or name opens the list of saved brews: each shows its name, duration and the temperatures it would use today; tap one to select it, or save the last brew into its slot / delete it. When an extraction ends, a box offers to save it into a slot (named after its highest target and duration, e.g. "106°C 4:30").
- Brew page (Chart.js) with temperature, pressure and target temperature, with customizable line colours. The brew history is recorded on the device, so the whole curve is shown even if the page is opened late. When a saved profile is replayed, its recorded curves are drawn underneath as dotted, half-transparent lines of the same colours.
- Save finished brews in three slots (A, B, C), and download (JSON), import or delete them from the settings page.
- Settings page to adjust details: PID values, fixed resistor and Steinhart-Hart coefficients of the thermistor, bloom time and offset, boiling temperature, manual power cut-off, °C/°F and decimals, screen colour, backlight, beep volume and tone, default brewing mode and the modes shown.
- Firmware updates over the air: from a URL (version check, confirmation, reinstall) or uploading the .bin from the settings page.
- Reachable at http://mokabot.local once connected to WiFi (the name can be changed in the settings page, e.g. kitchen.local).
- Also at https://mokabot.local, for browsers that insist on HTTPS. The certificate is self-signed (created on the device, a `.local` name cannot get a trusted one): the browser warns once, accept it to continue. One HTTPS connection is served at a time, so pages load a little slower than over HTTP.
- iPhone / iPad: open http://mokabot.local in Safari and use "Add to Home Screen" for an app-like icon (WiFi). The native app (`ios/`, same pages, Bluetooth and WiFi) is built unsigned by GitHub Actions ("iOS app" workflow, artifact `mokabot-ios-unsigned`); it has to be signed (Xcode with an Apple ID, AltStore/Sideloadly, or TestFlight) to be installed.
- Android app (`android/`): the brew page and settings page in an app, connected over WiFi (every board) or Bluetooth LE (every board, while WiFi is off: the network button on the screen shows "Bluetooth" and a tap toggles between WiFi and Bluetooth, which never run together; the WiFi network and password can be set in the settings page, also over Bluetooth; a blue 5x5 px square near the top left corner of the screen shows the Bluetooth connection). With several MokaBots in reach, the app lists them by device name (the name set in the settings page) and signal strength, and remembers the last one; "Search the WiFi network" finds them on WiFi without typing an address. When a phone connects over Bluetooth the blue square flashes (and the boards with a speaker beep), so you know which MokaBot it joined. The first time a phone connects it has to pair: the MokaBot shows a 6-digit PIN on its screen and the phone asks for it; paired phones reconnect without it. A phone that fails or cancels pairing is disconnected and cannot send anything. GitHub Actions builds the APK ("Android app" workflow, artifact `mokabot-app`).

Printed parts:

[https://cults3d.com/es/modelo-3d/variado/mokabot-v1
](https://cults3d.com/:5146229)

Components used:

 - WT32-SC01 (**NO WT32-SC01 Plus**; optional: a passive buzzer between GPIO 26 and GND for button beeps, directly for a small piezo or through an NPN transistor for a magnetic buzzer), or Waveshare ESP32-S3-Touch-LCD-3.5B or ESP32-S3-Touch-LCD-3.5 (both add a speaker for button beeps; heater relay on GPIO 17, sensors on the board's I2C bus, GPIO 8 SDA and GPIO 7 SCL), or Guition JC3248W535 (also beeps, through a speaker on its speaker connector). On the JC3248W535 the heater relay goes to GPIO 14 (connector P2; fit a 10 kΩ pull-down to GND so the relay stays off during reset) and the sensors' I2C bus to GPIO 17 (SDA) and GPIO 18 (SCL) on connector P3 or P4, with 3V3 and GND from the same connector.
 - ADS1115.
 - NTC50k 3950 M6. [NTC 50k](https://es.aliexpress.com/item/1005006189248088.html) You will need a M6 nut to attatch it.
 - 2Kohm resistor, 1% or better precision. You can measure the value once the circuit is connected and override the value in settings.
 - BMP280.
 - 5V2A power supply. [Power supply](https://es.aliexpress.com/item/1005004434305525.html)
 - C13 female connector. [C13 connector](https://es.aliexpress.com/item/1005009947629857.html)
 - Round switch. [Switch](https://a.aliexpress.com/_EHTsjj0) 2D2P-Negro
 - Kettle Connector [Connector](https://es.aliexpress.com/item/1005012049626600.html?)
 - SSR (Relay) [Relay](https://es.aliexpress.com/item/1005004651776233.html) Activate on HIGH, The dilema with this SSR is about its amperaje, is rated for 2A (440-480w) but the moka pot can use up to 550W, I bridged the security fuse, not recomendable but a small enough ssr does not come mounted to be wired this way and other options are oversized.

   I can not provide a reliable source for electronics since it may depend on where you are located or at which point in time you try make your own, just keep in mind BMP280 sensors are not reliable at all, I had to throw away maybe close to a dozen already, dont go cheap on the ADS1115 and BMP280, make sure its for 5V (or be concerned wiring might change) and expect to spend 5-10€ a sensor to make sure the electronics are not dodgy and spend too much time figuring out why pressure is not able to read or the value is off.

   For moka pots, rigt now I use a Delonghi Alicia: It has screw mounting points, heater power is quite good for the volume, heater is built-in the aluminium (like a kettle).
Other moka pots should work but the experience might be a bit less smooth. Feel free to request new ones, post ideas, STLs... and I will gladly add them.

TO DO add wiring diagrams for both screens

TO DO instrucctions (Moka pot, WT32-SC01 base and Waveshare 3.5B base)

## Points to discuss

 - **Coffee recipe**
	 - There are currently two big opposite trends around "how to brew" moka pots. Let's call James Hoffmann's and Lance Hedrick's recipes, with or without preheating respectively.
	 - As far as I have tested, none of them is exceptionally better, but there is an inherent issue with the second recipe that I found (Thanks to Lance who handed me the corresponding paper).
		>It has been already stressed out the absence of thermodynamic equilibrium between liquid and vapour phases of water, which results in a temperature difference sensed by probes whether immersed or not. Vapour conditions are driven by both evaporation from liquid-vapour separation surface and convective heat transfer with each surrounding surface.

		The problem I need to arrange with the second recipe is the non-stable water situation inside the boiler, being able to see water starting to boil around the heater but the water around the sensor is still relatively cold, caused by the energy transmission limitation of water that remains steady.

		 Placing the sensor closer to the heating element should give a more accurate reading of the pressure, but much further from the real water temperature

	 - James recipe, not being better, is far more predictable since the water chamber status is more stable and the readings are far more credible.
		 **Option**: Add a second sensor and add a switch to the base to switch between two modes, pure pressure or a stable pressure chamber.

 - **Points of improvement**
	
	-	Code Refactor: I am not really familiar with C++ object management, UI libraries and basically platformIO/ESP32 development.
	-	PID Tuning: I have basic PID knowledge and added a basic Integral compensation based on delta temperature between ambient and target (the I setting is per degree of target − room; the defaults P 21.5, I 0.0028, D 0 were tuned from recorded brews on the WT32-SC01 moka, and "Reset PID to defaults" in the settings page goes back to them), it is a basic scalar value but I suppose it is not as easy as that. When heating starts from OFF and every time the target changes by 1 °C or more (preheat to bloom to extraction, + / - on the screen), the PID is reset and its integral is preset to the power that holds the new target, 0.45 ms of the 250 ms heater window per degree of (target − room); during the climb it stays at that value and only adjusts within 1.5 °C of the target, so it cannot build up on the way and overshoot. One brew does not affect the next, and each extraction target (102 to 110 °C) gets its own starting value. The settings page (Brew tab) also sets the heater power for preheat and extraction, 10–100 % (as if the heater were weaker); a saved brew keeps the power it was made with and replays with it. An extraction ends by itself when the temperature is more than 0.5 °C above its target for more than half of the last 10 seconds (both settable on the Brew tab): the boiler running out of water, as the temperature climbs while the heater is almost off; short spikes are ignored. The debug page (`/debug`) shows the PID error, the P and I parts, and the heater activation per second as a line and as shading behind the chart. For tuning, the board prints a `PIDLOG` line per second on USB serial while it heats (time, mode, temperature, target, output, P and I shares, room temperature, gains) and accepts `pid <P> <I> <D>` / `pid?` there.
	-	Adding support for other screens: the Waveshare ESP32-S3-Touch-LCD-3.5B is now supported (with button beeps); the SD card for configuration is still pending.
	-	Better boiling point calibration process. Still room for improvement
  

## Download

| What | Link |
|---|---|
| Web installer (flash a board over USB from Chrome/Edge) | https://javitel.github.io/MokaBot-v1/flash.html |
| Latest release (all files, release notes) | https://github.com/Javitel/MokaBot-v1/releases/latest |
| All releases | https://github.com/Javitel/MokaBot-v1/releases |
| Android app | [mokabot.apk](https://github.com/Javitel/MokaBot-v1/releases/latest/download/mokabot.apk) |
| iPhone / iPad app (unsigned, must be signed to install) | [MokaBot-unsigned.ipa](https://github.com/Javitel/MokaBot-v1/releases/latest/download/MokaBot-unsigned.ipa) |
| WT32-SC01 firmware (OTA / manual upload) | [wt32-sc01.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/wt32-sc01.bin) |
| Waveshare ESP32-S3-Touch-LCD-3.5B firmware | [waveshare-s3-touch-lcd-3.5b.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/waveshare-s3-touch-lcd-3.5b.bin) |
| Waveshare ESP32-S3-Touch-LCD-3.5 firmware | [waveshare-s3-touch-lcd-3.5.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/waveshare-s3-touch-lcd-3.5.bin) |
| Guition JC3248W535 firmware | [jc3248w535.bin](https://github.com/Javitel/MokaBot-v1/releases/latest/download/jc3248w535.bin) |
| Build status (firmware, Android, iOS, releases) | https://github.com/Javitel/MokaBot-v1/actions |

On the device, once connected to WiFi: `http://mokabot.local/` (brew chart), `http://mokabot.local/settings` and `http://mokabot.local/debug` (or the IP shown on the screen; `mokabot` is the default device name).

## Usage

**First setup**
1. Flash the firmware over USB: from the browser with the [web installer](https://javitel.github.io/MokaBot-v1/flash.html) (Chrome/Edge on a computer), or with PlatformIO: `pio run -e WT32-SC01-MOKA -t upload` (or `-e WAVESHARE-S3-TOUCH-LCD-3_5B-MOKA`, `-e WAVESHARE-S3-TOUCH-LCD-3_5-MOKA`, or `-e JC3248W535-MOKA`). In the web installer, choose your board first: it cannot be detected.
2. Tap the network button (top left, it reads "Bluetooth"). It shows "Connecting..." and tries for up to 15 seconds, twice. Without a saved network, or when it cannot join it, a box on the screen says why (e.g. "wrong password?" or "network not found") and the button reads "WiFi setup" and the device opens a setup WiFi called **"MokaBot-Setup"**: join it with a phone, pick your home WiFi (2.4 GHz only) and type its password. Tapping the box cancels the setup and goes back to Bluetooth. The WiFi network and password can also be set in the settings page (Network tab), also over Bluetooth.
3. Once connected, the network button shows "WiFi <address>". The web pages are at `http://<address>/` or `http://mokabot.local/` (brew chart), `/settings` and `/debug`. Some browsers (Chrome on Linux, Android before 12) cannot open `.local` names: use the address.

**Buttons** (tap / long press)
- **OFF**: switch off / save the current target temperature.
- **PREHEAT**: preheat / calibrate the boiling point (asks first; from 5 °C below the theoretical boiling point at your altitude, heats until the water boils). A box on the screen shows the calibration (boiling point, or the PID calibration started from the settings page) and then its result; tapping it cancels a running calibration, like OFF.
- **EXTRACT**: on the extraction page start brewing (tap again to skip the bloom) / brew with a manual bloom phase. On the manual power page start manual power / save the percentage. On the profile page the button reads PREHEAT while the water is below the profile's preheat temperature (tap to preheat to it) and EXTRACT once it is reached (tap to replay the saved brew).
- **+ / -**: target temperature or power percentage, depending on the page; on the profile page they are ▲ / ▼ and go through the saved profiles.
- **Network button**: switch between WiFi and Bluetooth / forget the saved WiFi network (asks first).
- **Settings (gear, top right)**: Screen (button colour, backlight), Sound (volume, beep tone), Brew (default brewing mode, shown at boot; which modes the swipe goes through; °C / °F and decimals) and Info (help, board and firmware); Save keeps the changes, a tap outside the panel cancels them / long press: check for a firmware update. The same settings are on the settings page (Display tab).
- Help on the screen is in the settings' Info tab: one page per topic (pages and modes, buttons, brewing, WiFi and Bluetooth, calibration, settings and updates); the arrows go through them.
- **Swipe left or right**: change page (extraction, manual power, profiles). Changing page switches the moka off.

**Firmware updates (OTA)**
- A long press on the settings (gear) button checks for a newer version and asks for confirmation before updating. By default it downloads the latest GitHub Release (`https://github.com/Javitel/MokaBot-v1/releases/latest/download/`).
- To use your own server, set the "Firmware folder URL" in the settings page and publish there the `.bin` and `.version` files that `pio run` leaves in `build/`.
- Or upload the `.bin` directly from the settings page.

## Building

Built with [PlatformIO](https://platformio.org/). `pio run` builds every board (`WT32-SC01-MOKA`, `WAVESHARE-S3-TOUCH-LCD-3_5B-MOKA`, `WAVESHARE-S3-TOUCH-LCD-3_5-MOKA` and `JC3248W535-MOKA`) and copies the firmware images for OTA updates to `build/`, together with a `.version` file per board. For the web installer (`flash.html`) it also copies each board's bootloader, partition table and boot_app0 to `build/<board>/` and writes a manifest per board (`build/manifest-<board>.json`) with their flash offsets, plus `build/boards.json`, the list of boards the installer offers (three boards share the ESP32-S3, so the board is chosen on the page, not detected). The version is set with `custom_firmware_version` in `platformio.ini`. `JC3248W535-GAMES-MOKA` is the JC3248W535 with two easter eggs on the main screen: swipe down for a Game Boy emulator (original Game Boy `.gb` files from the root of the SD card, [Peanut-GB](https://github.com/deltabeard/Peanut-GB), MIT; two boards can link over ESP-NOW with a 4-digit PIN) and swipe up for DOOM ([doomgeneric](https://github.com/ozkl/doomgeneric), GPL-2, in `lib/doomgeneric/`; it needs your own `DOOM1.WAD` or `DOOM.WAD` on the SD card). Controls are on the touchscreen; swipe up on the picture to leave. It is not part of the releases or the web installer: flash it with `pio run -e JC3248W535-GAMES-MOKA -t upload`. The web pages are compiled into the firmware, so there is no filesystem image to upload.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md).

## Extras
This project is free to anyone willing to do implement by themselves, but I leave a link for donations [Buy Me a Coffee](https://buymeacoffee.com/javitel)

Also to mention, to disclose any major comment or concern about intellectual property. To this day I am the full owner of the patent around this concept (was a fortunate accident I never considered, like finding a winning lottery ticket) and I was afraid having the source code public and the patent could cause an issue with the concept of ownership in case anyone adds any value to the project. That is why this is a non-commercial license, getting everything out of any dispute related with intellectual property (if anybody is willing to discuss or ask any question regarding that, please let me know)
## License

This work is licensed under CC BY-NC-SA 4.0. To view a copy of this license, visit https://creativecommons.org/licenses/by-nc-sa/4.0/
