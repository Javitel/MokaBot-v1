# 🌐 Web pages & apps

[← Documentation](README.md)

The MokaBot serves its own pages over Wi-Fi. The Android and iOS apps show the same
pages, over Wi-Fi or Bluetooth.

- [Brew page](#brew-page)
- [Settings page](#settings-page)
- [Debug page](#debug-page)
- [Addresses and HTTPS](#addresses-and-https)
- [Apps](#apps)

---

## Brew page

`http://mokabot.local/`

- **Live chart** (Chart.js) of the temperature, the pressure and the target. The line
  colours can be changed and are remembered by the browser.
- **The whole brew:** the history is recorded on the device, so the full curve shows
  even when the page is opened halfway through.
- **Replayed profiles:** the profile's recorded curves are drawn underneath, as dotted,
  half-transparent lines of the same colours.
- **Saving:** once the moka is OFF, *Save to A / B / C* saves the finished brew, with
  an optional name. See [Profiles](profiles.md).

## Settings page

`http://mokabot.local/settings`. Fields load from the device; **Save settings** sends
them back.

| Tab | Sections | What you set |
|---|---|---|
| **Brew** | Brew | Bloom time and offset, preheat limit, overshoot stop (margin and window), low water stop, heater power for preheat and extraction. |
| | Manual power | The cut-off above the boiling point. |
| | Saved brews | Download, import, delete, rename and adjust the profiles (A, B, C). |
| **Heating** | PID controller | P, I, D; *Reset PID to defaults*; the PID calibration. See [Tuning](tuning.md#pid). |
| | Thermistor | NTC type (50K, 100K B3950, 1K B3950), the divider resistor, the Steinhart–Hart coefficients. See [Tuning](tuning.md#thermistor). |
| **Display** | Display | °C / °F, decimals. |
| | Screen, Sound, Modes | Backlight; volume and beep tone; default brewing mode and the modes shown (the same as the [settings panel](screen.md#settings-panel)). |
| | Screen Theme Color | The button colour (colour picker, hex or RGB). |
| **Network** | Network | Device name (its `.local` address), Wi-Fi network and password. |
| | MQTT | Broker URL. |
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
