# 📖 Glossary

[← Documentation](README.md)

The words these pages use, in plain terms.

## Brewing

| Term | Meaning |
|---|---|
| **Ambient pressure** | The air pressure around the pot. It drops with altitude and moves with the weather; the BMP280 sensor measures it. |
| **Boiling point** | The water temperature at which it boils at today's ambient pressure (100 °C at sea level, lower higher up). MokaBot measures it once with the [calibration](tuning.md#boiling-point), then follows the weather. |
| **Preheat** | Heating the water to a set temperature below the boiling point and holding it there, before brewing. |
| **Bloom** | An optional short pause at a low pressure that wets the coffee before the extraction. |
| **Extraction** | The brew itself: the pressure pushes water up through the coffee. |
| **Target** | The temperature MokaBot is heating to right now (preheat, bloom or extraction). |
| **Pressure over ambient** | How much the pressure in the boiler is above the air outside, e.g. `+0.42 bar`. This is what pushes the water through the coffee. |
| **Overshoot** | The temperature climbing past the target even with the heater cut, usually because the boiler is running dry. MokaBot uses it to [end the brew](brewing.md#overshoot-on-by-default). |
| **Profile** | A saved brew that MokaBot can replay. There are three **slots**: A, B and C. See [Profiles](profiles.md). |
| **`.mokabot` file** | A profile saved as a file, to keep or share. |
| **State line** | The line under the temperature that says what MokaBot is doing, e.g. `EXTRACTING 2:30`. See [Using the screen](screen.md#the-state-line). |

## Hardware and software

| Term | Meaning |
|---|---|
| **PID** | The control loop that decides how much to run the heater to hold the target. See [Tuning](tuning.md#pid). |
| **NTC / thermistor** | The temperature probe in the boiler: a resistor whose value changes with temperature. |
| **ADS1115** | The small converter board that reads the thermistor precisely. |
| **BMP280** | The sensor board for the ambient pressure (and room temperature). |
| **SSR** | Solid-state relay: the electronic switch the board uses to turn the mains heater on and off. |
| **OTA** | Over-the-air: updating the firmware over Wi-Fi, without a USB cable. |
| **Firmware** | The program that runs on the MokaBot's board. |
| **`.local` address** | A name like `mokabot.local` that finds the MokaBot on your home network without knowing its IP address. |
