# 🔧 Hardware

[← Documentation](README.md)

- [Overview](#overview)
- [Parts](#parts)
- [Boards and pins](#boards-and-pins)
- [The temperature probe](#the-temperature-probe)
- [Safety notes](#safety-notes)
- [The moka pot](#the-moka-pot)
- [Printed parts](#printed-parts)

---

## Overview

```mermaid
flowchart LR
    PSU["5 V 2 A<br/>power supply"] --> BOARD
    subgraph BOARD["Display board (ESP32 / ESP32-S3)"]
    end
    BOARD -- "heater pin" --> SSR["SSR<br/>(on = HIGH)"]
    SSR --> HEATER["Moka pot heater<br/>(mains)"]
    BOARD -- "I²C" --> ADS["ADS1115<br/>ADC"]
    BOARD -- "I²C" --> BMP["BMP280<br/>ambient pressure"]
    ADS -- "A0: divider midpoint<br/>A3: divider supply" --> NTC["NTC + 2 kΩ<br/>voltage divider"]
```

- **The board** runs the touchscreen, Wi-Fi / Bluetooth and the PID. It switches the
  heater through a solid-state relay.
- **The ADS1115** reads the thermistor divider: A0 is its midpoint, A3 its supply (the
  reference).
- **The BMP280** gives the ambient pressure (for the boiling point) and the room
  temperature (for the PID).

---

## Parts

| Part | Notes | Example |
|---|---|---|
| Display board | One of the [supported boards](#boards-and-pins). | |
| ADS1115 | 16-bit ADC for the thermistor. Don't go cheap: see below. | |
| BMP280 | Ambient pressure and temperature (a BME280 works too). Don't go cheap. | |
| NTC thermistor | 50K B3950, M6 thread (an M6 nut to fit it). 100K and 1K types are supported too. | [NTC 50k](https://www.aliexpress.com/item/1005006189248088.html) |
| Resistor | 2 kΩ, 1 % or better, for the divider. Measure it and enter the real value in the settings page. | |
| SSR | Solid-state relay, switches on HIGH. Mind its current rating: see the warning below. | [Relay](https://www.aliexpress.com/item/1005004651776233.html) |
| Power supply | 5 V, 2 A. | [Power supply](https://www.aliexpress.com/item/1005004434305525.html) |
| C13 socket | Female, for the mains cable. | [C13 connector](https://www.aliexpress.com/item/1005009947629857.html) |
| Round switch | 2D2P, black. | [Switch](https://a.aliexpress.com/_EHTsjj0) |
| Kettle connector | Between base and pot. | [Connector](https://www.aliexpress.com/item/1005012049626600.html) |

> [!IMPORTANT]
> **Sensors:** BMP280 modules are notoriously unreliable: close to a dozen went in the
> bin while building MokaBot. Buy the ADS1115 and BMP280 from a trusted source, make
> sure they're the 5 V versions (or check the wiring for 3.3 V), and expect to spend
> €5–10 per sensor. Cheap ones cost far more in time spent wondering why the pressure
> won't read or reads wrong.

I can't recommend a single shop for the electronics: it depends on where you are and
when you build.

---

## Boards and pins

| | WT32-SC01 | Guition JC3248W535 | Waveshare 3.5B | Waveshare 3.5 |
|---|---|---|---|---|
| **Chip** | ESP32 | ESP32-S3 | ESP32-S3 | ESP32-S3 |
| **Display** | ST7796, SPI | AXS15231B, QSPI | AXS15231B, QSPI | ST7796, SPI |
| **Touch** | FT6336 | built into the display | built into the display | FT6336 |
| **Heater (SSR)** | GPIO 32 **and** GPIO 2 (both driven) | GPIO 14 (connector P2) | GPIO 17 | GPIO 17 (header pin 14) |
| **Sensors I²C** | SDA 18, SCL 19 (shared with touch) | SDA 17, SCL 18 (connector P3 or P4) | SDA 8, SCL 7 (board bus) | SDA 8, SCL 7 (header pins 26 / 24) |
| **Beeps** | optional passive buzzer on GPIO 26 | speaker connector | built-in speaker | built-in speaker |
| **Firmware** | `WT32-SC01-MOKA` | `JC3248W535-MOKA` | `WAVESHARE-S3-TOUCH-LCD-3_5B-MOKA` | `WAVESHARE-S3-TOUCH-LCD-3_5-MOKA` |

<details>
<summary><b>WT32-SC01 notes</b></summary>

- **Not** the WT32-SC01 *Plus*.
- **Heater:** the moka pots built so far use GPIO 32, the WT32 adapter board GPIO 2.
  The firmware switches both together, so either wiring works.
- **Buzzer:** a passive buzzer between GPIO 26 and GND. A small piezo can be wired
  directly; a magnetic buzzer (20–40 mA) needs an NPN transistor (1 kΩ to its base) and
  a diode across the buzzer. GPIO 25 and 27 work too.
- **Flash:** this board's flash is almost full; new features may arrive on the
  ESP32-S3 boards first.

</details>

<details>
<summary><b>Guition JC3248W535 notes</b></summary>

- **Heater:** GPIO 14, on connector P2. Fit a **10 kΩ pull-down** to GND so the relay
  stays off during reset and flashing.
- **Sensors:** on connector P3 or P4 (QWIIC), with 3V3 and GND from the same
  connector. The touch controller has its own internal bus.

</details>

<details>
<summary><b>Waveshare ESP32-S3-Touch-LCD-3.5 and 3.5B notes</b></summary>

- **Heater:** GPIO 17 is the camera connector's VSYNC line, free when no camera is
  fitted. On the 3.5 it's on the 2×16 header as `IO17` (pin 14).
- **Sensors:** they share the board's I²C bus with the touch controller, audio codec,
  power chip, RTC and IMU. On the 3.5's header: `ESP_SDA` (pin 26), `ESP_SCL`
  (pin 24), 3.3 V (pins 29–30), GND (pins 27, 28, 31, 32). Check the labels printed on
  your board.
- **Revisions:** V1 and V2 of the 3.5 run the same firmware.

</details>

---

## The temperature probe

The thermistor and the fixed resistor form a voltage divider. The ADS1115 measures
its supply (A3) and its midpoint (A0), so the temperature doesn't depend on the exact
supply voltage.

- **Range:** at boot MokaBot measures the supply. Under 4 V (a 3.3 V supply) it
  switches the ADS1115 to the ±4.096 V range for 1.5× finer steps. With a 5 V supply it
  stays at ±6.144 V.
- **Resistor:** 2 kΩ suits the 50K and 100K NTCs at brewing temperatures; a 1K NTC
  wants about 100 Ω.
- **NTC type and coefficients:** set on the settings page. See
  [Tuning & calibration](tuning.md#thermistor).

---

## Safety notes

> [!WARNING]
> **Mains voltage.** The heater runs on mains power. If you aren't comfortable
> wiring mains, get help from someone who is.

> [!WARNING]
> **SSR rating.** The SSR listed above is rated for 2 A (about 440–480 W), but the moka
> pot can draw up to 550 W. I bridged the pot's safety fuse, which is **not
> recommended**: a small enough SSR rated for more doesn't come in a form that can be
> wired this way, and the alternatives are oversized. Choose an SSR rated for your
> heater, with margin, and keep its thermal fuse if you can.

> [!CAUTION]
> **Heater pin at reset.** Until the firmware starts, the heater pin floats, and a
> floating SSR input can switch the heater on. Fit a **pull-down resistor** (10 kΩ to
> GND) on the SSR input. On the WT32-SC01, **GPIO 2** is also a boot-mode pin: it must
> not be pulled high while the board resets, or the ESP32 won't start.

---

## The moka pot

I use a **De'Longhi Alicia**:

- it has screw mounting points;
- its heater is powerful for the volume;
- the heater is built into the aluminium, like a kettle's.

Other electric moka pots should work, though the experience may be less smooth. Feel
free to request others, or share ideas and STLs: I'll gladly add them.

## Printed parts

The printed parts are on Cults3D:
[MokaBot v1](https://cults3d.com/es/modelo-3d/variado/mokabot-v1).

> [!NOTE]
> **To do:** wiring diagrams for each board, and assembly instructions (moka pot,
> WT32-SC01 base, Waveshare base).
