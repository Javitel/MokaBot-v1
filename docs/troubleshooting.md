# 🩺 Troubleshooting

[← Documentation](README.md)

Find what you see in the list below. When nothing here helps, the **serial log** usually
says why: connect the board over USB at **115200 baud** (PlatformIO's monitor, the
Arduino serial monitor…), and include the log when you
[report an issue](../CONTRIBUTING.md#reporting-issues).

- [Flashing](#flashing)
- [Connecting](#connecting)
- [Sensors](#sensors)
- [Brewing](#brewing)
- [Updates](#updates)

---

## Flashing

**The web installer shows no serial port.**
- Use Chrome or Edge on a computer: other browsers and phones can't flash over USB.
- Try another cable: some USB cables only charge.
- **WT32-SC01 on Windows:** install the USB serial driver for its chip (CP210x or CH340,
  depending on the board).
- Close anything else using the port (PlatformIO or Arduino serial monitor).

**It connects but flashing fails or stops halfway.** Put the board in download mode:
hold **BOOT**, press and release **RESET**, release **BOOT**, then try again.

**I'm not sure which board I have.** Three boards use the same ESP32-S3 chip, so the
installer can't tell them apart. Compare yours with the
[board table](hardware.md#boards-and-pins). The WT32-SC01 *Plus* is not supported.

## Connecting

**The phone app doesn't find the MokaBot over Bluetooth.**
- The MokaBot is on Wi-Fi: its network button shows an IP address or *WiFi setup*. Tap
  the button to switch back to Bluetooth, or connect the app over Wi-Fi.
- It's already connected to another phone: the blue dot in the bottom-left corner of
  the screen is on.

**The phone asks for a PIN.** It's on the MokaBot's screen, only the first time a phone
pairs.

**It won't join my Wi-Fi.**
- MokaBot works only with **2.4 GHz** networks. Many routers have separate 2.4 and
  5 GHz names; pick the 2.4 GHz one.
- The box on the screen says why (*wrong password?*, *network not found*). The
  *MokaBot-Setup* network then opens so you can enter it again: see
  [Getting started](getting-started.md#2-connect-to-wi-fi-or-bluetooth).

**`http://mokabot.local` doesn't open.**
- Some browsers can't resolve `.local` names (Chrome on Linux, Android before 12). Type
  the IP address shown on the network button instead.
- You renamed the device: the address is then `http://<name>.local`.
- The computer or phone must be on the same Wi-Fi network as the MokaBot.

**The browser warns about the certificate on `https://`.** Expected: a `.local` address
can't get a trusted certificate. Accept it once, or use `http://`.

## Sensors

**The temperature shows *DISC.*** The probe reading is invalid, and the heater stays
off. Check the thermistor and its 2 kΩ resistor, and the ADS1115's wiring and power.
At boot the serial log prints an `ADS1115: reference …` line; if it's missing, the
board can't see the ADS1115.

**The ambient pressure shows 0 or never changes.** The BMP280 wasn't found at boot. The
serial log says `BMP280 not found at 0x76/0x77` and lists what it did find on the
I²C bus. Check the wiring and the module's supply voltage. Cheap BMP280 modules fail
often: see the note in [Hardware](hardware.md#parts).

**The temperature reads a few degrees off.** Check the NTC type and the divider
resistor's measured value on the settings page, then run the
[boiling point calibration](tuning.md#boiling-point).

## Brewing

**The brew stopped by itself.** The state line says why:

| State line | Why | What to do |
|---|---|---|
| `ENDED: overshoot` | The temperature climbed past the target with the heater cut: usually the boiler running dry. | Normal at the end of a brew. If it stops too early, raise the margin or the window: [Automatic stops](brewing.md#overshoot-on-by-default). |
| `ENDED: low water` | The low-water stop (only when it is switched on): the boiler could not hold its pressure. | [Low water](brewing.md#low-water). If it stopped with water left, switch it off and send the brew log. |
| `PREHEAT: time limit` / `ENDED: time limit` | The preheat or the extraction ran longer than its limit (5 minutes by default). | Raise it, or set 0 for none: [Time limits](brewing.md#time-limits-on-by-default). |

**PREHEAT and EXTRACT are grey.** There's no probe reading (*DISC.*), or the step isn't
possible right now: see the [button table](screen.md#extract-mode).

**The preheat target won't go higher.** It's capped just below the boiling point
(**−2 °C** by default) so the water doesn't boil before you extract. Change the
*Preheat limit* on the settings page (Brew tab).

**The coffee comes out too fast or too slow.** Grind coarser or finer, or change the
Extract target: a higher target means more pressure. See
[How it works](brewing.md#how-it-works).

**The heater comes on for a moment when the board powers up or resets.** The SSR input
needs a **10 kΩ pull-down** to GND: see the [safety notes](hardware.md#safety-notes).

## Updates

**The gear's long press shows `OTA: no WiFi`.** Updates download over Wi-Fi: switch
the MokaBot to Wi-Fi first, or upload the `.bin` from the settings page (Firmware tab).

**I'm on the latest version but the update doesn't show.** A new release takes a few
minutes to appear after it's published. See all versions on the
[releases page](https://github.com/Javitel/MokaBot-v1/releases).
