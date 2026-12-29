# 🌐 Web pages & apps

[← Documentation](README.md)

The MokaBot serves its own pages over Wi-Fi. The Android and iOS apps show the same
pages, over Wi-Fi or Bluetooth.

The pages are dark like the device's screen, and light when the phone or computer is
in light mode. Their accent colour is the screen's theme colour (Settings → Display).
A top bar links the Brew, Settings and Debug pages; the apps use their own menu instead.

- [Brew page](#brew-page)
- [Settings page](#settings-page)
- [Debug page](#debug-page)
- [Addresses and HTTPS](#addresses-and-https)
- [Apps](#apps)

---

## Brew page

`http://mokabot.local/`

![The brew page during an extraction](images/brew-page.png)

- **Live readouts:** the same state line as the screen (e.g. *EXTRACTING 3:01*, in its
  colour), the temperature, the target (with the preheat and extraction targets), the
  pressure over ambient (with the extraction target's) and the ambient pressure.
  Temperatures in °C or °F and with or without decimals, as set for the screen.
- **Live chart** (Chart.js) of the temperature, the pressure and the target. The line
  colours (under *Line colours*) can be changed and are remembered by the browser.
- **The whole brew:** the history is recorded on the device, so the full curve shows
  even when the page is opened halfway through.
- **Replayed profiles:** the profile's recorded curves are drawn underneath, as dotted,
  half-transparent lines of the same colours.
- **Saving:** once the moka is OFF, tapping slot *A*, *B* or *C* saves the finished
  brew there, with an optional name. Each slot shows what it holds. See
  [Profiles](profiles.md).
- **Download readings (CSV):** the brew on the chart (the one running, or the last one),
  one row per second: time, temperature, pressure, target, heater %, gain ratio and the
  target's pressure over ambient (°C and bar, whatever the screen's unit). Every board.
- **Saved brews** (boards with an SD card slot): every brew saved on the card, newest
  first, marked *flagged* (an automatic stop that was followed by another extraction)
  or *recording* (the brew being written). **Download** saves that brew's full log, the
  same file as `/mokabot/brew-NNNN.log` on the card. In the apps, a download opens the
  phone's save / share dialog. Over Bluetooth a long log takes a few seconds; logs over
  1 MB are refused there and can be copied from the Files page instead.

## Settings page

`http://mokabot.local/settings`. Fields load from the device; **Save settings** (at the
bottom of the window) sends every tab back.

<img src="images/settings-page.png" alt="The settings page, Display tab" width="550">

| Tab | Sections | What you set |
|---|---|---|
| **Brew** | Brew | Bloom time and offset, the boiling point (measured by the [calibration](tuning.md#boiling-point), or typed in), preheat limit, overshoot stop (margin and window), low water stop (with its hold time and distance below the target), heater power for preheat and extraction. |
| | Time limits | Maximum preheat and extraction time (5 minutes by default, 0 = none). |
| | Manual power | The cut-off above the boiling point. |
| | Saved brews | Download, import, delete, rename and adjust the profiles (A, B, C). |
| **Heating** | PID controller | P, I, D; *Reset PID to defaults*; the PID calibration. See [Tuning](tuning.md#pid). |
| | Thermistor | NTC type (50K, 100K B3950, 1K B3950), the divider resistor, the Steinhart–Hart coefficients. See [Tuning](tuning.md#thermistor). |
| **Display** | Units | °C / °F, decimals. |
| | Screen, Sound, Modes | Backlight; volume, beep tone and which sounds play; default brewing mode and the modes shown (the same as the [settings panel](screen.md#settings-panel)). |
| | Screen theme colour | The button colour (colour picker, hex or RGB), also the pages' and app's accent. |
| **Network** | Network | Device name (its `.local` address), Wi-Fi network and password. |
| | MQTT | Broker URL. Not used by the firmware yet. |
| **Firmware** | Firmware update | The folder OTA updates come from (the check itself is a long press on the gear on the screen). |
| | Upload firmware | Install a `.bin` from your computer. |

## Debug page

`http://mokabot.local/debug`

For tuning the PID: the error, the P and I parts, and the heater activation per second,
drawn as a line and as shading behind the chart. See [Tuning](tuning.md).

## Addresses and HTTPS

- **`http://mokabot.local`:** `mokabot` is the device name; change it on the settings
  page (Network tab).
- **The IP address:** shown on the network button. Use it when a browser can't open
  `.local` names (Chrome on Linux, Android before 12).
- **`https://mokabot.local`:** for browsers that insist on HTTPS. The certificate is
  created on the device and self-signed (a `.local` name can't get a trusted one), so
  the browser warns once; accept it. One HTTPS connection is served at a time, so pages
  load a little slower than over HTTP.

---

## Apps

<img src="images/app-brew.png" alt="The brew page in the app" width="260" align="right">

The apps bundle the same brew and settings pages and connect over **Wi-Fi** or
**Bluetooth LE**. A MokaBot runs one of the two at a time: the network button on its
screen switches between them.

### Android

- **Finding MokaBots:** the app lists the MokaBots in Bluetooth range by device name
  and signal strength, and remembers the last one. *Search the WiFi network* finds them
  on Wi-Fi without typing an address.
- **Pairing:** the first time a phone connects over Bluetooth, the MokaBot shows a
  6-digit PIN and the phone asks for it. Paired phones reconnect without it. A phone
  that fails or cancels pairing is disconnected and can't send anything.
- **Which MokaBot:** when a phone connects, the blue dot on the MokaBot's screen
  flashes (and boards with a speaker beep).
- **`.mokabot` files:** open or share a brew file to MokaBot to import it; downloads
  can be saved or shared. See [Profiles](profiles.md#sharing-mokabot-files).
- **Get it:** [mokabot.apk](https://github.com/Javitel/MokaBot-v1/releases/latest/download/mokabot.apk)
  from the latest release (built by the *Android app* workflow).

### iPhone / iPad

- **Native app** (`ios/`): the same pages over Bluetooth and Wi-Fi, and it opens
  `.mokabot` files. GitHub Actions builds it unsigned
  ([MokaBot-unsigned.ipa](https://github.com/Javitel/MokaBot-v1/releases/latest/download/MokaBot-unsigned.ipa));
  it has to be signed to install (Xcode with an Apple ID, AltStore / Sideloadly, or
  TestFlight).
- **No app:** open `http://mokabot.local` in Safari and use *Add to Home Screen* for an
  app-like icon (Wi-Fi only).

---

**Next:** [Troubleshooting](troubleshooting.md), if something isn't working.
