# 🖐️ Using the screen

[← Documentation](README.md)

- [Top bar](#top-bar)
- [Extract mode](#extract-mode)
- [Power mode](#power-mode)
- [Profile mode](#profile-mode)
- [The state line](#the-state-line)
- [Settings panel](#settings-panel)
- [Boxes over the screen](#boxes-over-the-screen)

> [!TIP]
> Every button has a **tap** action, and some have a **long press** action as well
> (held about half a second, confirmed by a double beep). The on-screen help, in the
> settings panel's Info tab, lists them too.

---

## Top bar

```
┌───────────────────────────────────────────────────────┐
│ [Extract][Power][Profile]    [192.168.1.40]      [⚙]  │
```

| Element | Tap | Long press |
|---|---|---|
| **Mode tabs** | Switch mode (or swipe left / right). Switching mode switches the moka off. Modes hidden in the settings have no tab. | – |
| **Network button** | Switch between Bluetooth and Wi-Fi. It shows *Bluetooth*, *WiFi setup*, *Connecting...* or the IP address. | Forget the saved Wi-Fi network (asks first). |
| **Gear ⚙** | Open the [settings panel](#settings-panel). | Check for a firmware update. |

A **blue dot** in the bottom-left corner shows that a phone is connected over
Bluetooth. It flashes when a phone connects, so you can tell which MokaBot it joined.

**Swipe down** on the main screen for the Game Boy (the boards with an SD card slot:
JC3248W535, Waveshare 3.5B and 3.5). See [Game Boy](development.md#game-boy).

---

## Extract mode

The full PID brew: preheat, an optional bloom, then the extraction.

```
┌───────────────────────────────────────────────────────┐
│ [Extract][Power][Profile]    [192.168.1.40]      [⚙]  │
│ ┌──────────────────────┐        Preheat         [+]   │
│ │ live graph           │         96.0°                │
│ │ temperature + target │        Extract         [-]   │
│ └──────────────────────┘        106.0°                │
│         96.4°                  +0.23 bar              │
│ 1.013 bar  EXTRACTING 2:30     Bloom 30 s             │
│ ●  [ OFF ]      [ PREHEAT ]      [ EXTRACT ]          │
└───────────────────────────────────────────────────────┘
```

**Left: what's happening now**
- **Live graph:** the current brew's temperature (grey) and target (button colour),
  redrawn every 2 s. While OFF it shows the last brew.
- **Current temperature:** large. *DISC.* means the probe reads nothing.
- **Bottom row:** the ambient pressure, then the [state line](#the-state-line).

**Right: the targets**
- **Preheat** and **Extract**, each with its temperature. The selected one has its
  name in the button colour; **+ / −** change it, even while OFF.
  - Tap a name or temperature to select it.
  - Starting a preheat selects Preheat; starting the extraction selects Extract.
  - **Long press** a target to **save both** targets, so they're kept after a restart.
- **Pressure over ambient** (e.g. `+0.23 bar`): what the Extract target adds to the
  air pressure. Negative for a target below the boiling point.
- **Info line:** `Bloom 30 s` while OFF (empty without a bloom), `Boils at 100°` while
  preheating, a PID calibration result when there is one.

**Buttons.** Filled is the next step, outlined is possible, grey is not available now.

| | OFF | PREHEAT | EXTRACT |
|---|---|---|---|
| **Tap** | Switch off. Always works. | Preheat. | Start the extraction, from preheat or from cold. During the bloom it reads **SKIP BLOOM**. |
| **Long press** | – | Calibrate the boiling point (asks first). | Brew with a manual bloom: it lasts until you tap again (at most 5 minutes). |
| **Greyed** | never | while extracting, or without a probe reading | after the bloom, or without a probe reading |

---

## Power mode

The heater at a fixed share of its power, no PID: for manual brewing or descaling.

```
┌───────────────────────────────────────────────────────┐
│ [Extract][Power][Profile]    [192.168.1.40]      [⚙]  │
│                                   80%           [+]   │
│         96.4°                                   [-]   │
│                              HEATING 2:15             │
│                              Stops at 102°            │
│ ●   [              START / STOP              ]        │
└───────────────────────────────────────────────────────┘
```

- **The percentage:** + / − change it by 5 %, between 50 and 100 %. While running, the
  change applies at once.
- **Stops at:** the heater switches off by itself at the boiling point plus the
  cut-off from the settings page (3 °C by default). The state line then shows
  `DONE: reached 102°`.
- **START / STOP:** one wide button, greyed out without a probe reading. **Long
  press** saves the percentage.

---

## Profile mode

Replays a saved brew. The full story is in [Profiles](profiles.md).

```
┌───────────────────────────────────────────────────────┐
│ [Extract][Power][Profile]    [192.168.1.40]      [⚙]  │
│ ┌──────────────────────┐            A           [▲]   │
│ │ profile curve + live │        Ristretto             │
│ └──────────────────────┘                        [▼]   │
│ ▓▓▓▓▓▓▓░░░░░░░░░░░░░░░             4:30               │
│         96.4°                   Preheat 96°           │
│                             Extract up to 106°        │
│  EXTRACTING 1:20 / 4:30        +1.0°  90% once        │
│ ●  [ OFF ]                      [ PREHEAT ]           │
└───────────────────────────────────────────────────────┘
```

| Element | Tap | Long press |
|---|---|---|
| **▲ / ▼** | Go through the saved profiles (while OFF). | – |
| **Letter or name** | Open the profile list. | Adjust the profile (offset, heater power). |
| **Right button** | Reads **PREHEAT** below the profile's preheat temperature (tap to preheat), then **EXTRACT** (tap to replay). | – |

---

## The state line

| State | Colour | Meaning |
|---|---|---|
| `OFF` | grey | Nothing running. |
| `PREHEATING` | orange | Heating to the preheat target. |
| `READY` | green | Preheat target reached: time to extract. Stays while within 0.4 °C below the target. |
| `HEATING 0:40` | orange | Extracting, heating to the bloom temperature. |
| `BLOOM 1:05` | blue | Holding the bloom. |
| `EXTRACTING 2:30` | red | Extracting. A profile shows `elapsed / total`. |
| `HEATING 2:15` | red | Power mode running. |
| `DONE: reached 102°` | green | Power mode stopped at its cut-off. |
| `ENDED: overshoot` / `ENDED: low water` | orange | The brew stopped by itself: see [Brewing](brewing.md#automatic-stops). |
| `PREHEAT: time limit` / `ENDED: time limit` | orange | The preheat or the extraction reached its [time limit](brewing.md#time-limits-on-by-default) (5 minutes by default). |
| `CALIBRATING` / `PID CALIBRATION` | orange | A calibration is running. |

Times count from the moment EXTRACT (or START) was pressed.

---

## Settings panel

Tap the gear. Changes preview live; **Save** keeps them, a tap outside the panel
undoes them.

| Tab | Settings |
|---|---|
| **Screen** | Button colour (hue wheel and shade), backlight 5–100 %. |
| **Sound** | Volume 0–100 % (0 = no beeps), beep tone 500–4000 Hz. Release a slider to hear it. Which sounds play: **Tap**, **Hold** (long press, two beeps), **Preheat** (three beeps, when the preheat reaches its target) and **Brew end** (three beeps, twice, when a brew or preheat ends by itself: an automatic stop, a time limit, the end of a profile or of manual power). A switch turned on plays its sound. |
| **Brew** | Default brewing mode (the one shown at boot); which modes are shown; units °C / °F; numbers with or without decimals. |
| **Info** | The help pages (◀ ▶), then the board name and firmware version. The last page, **Advanced**: turn it on to switch the automatic stops of an extraction (*Stop on overshoot*, *Stop on low water*) on or off. |

The same settings are on the settings page (Display tab). See
[Web pages & apps](web-and-apps.md#settings-page).

## Boxes over the screen

- **Save this brew as a profile?** After an extraction, choose a slot (A, B, C) or
  *Not now*. See [Profiles](profiles.md#saving-a-brew).
- **Calibration progress:** a boiling-point or PID calibration, then its result. Tap
  it to cancel a running calibration (like OFF) or to close a result.
- **Bluetooth PIN:** while a phone pairs.
- **Wi-Fi setup:** while the *MokaBot-Setup* network is open. Tap to cancel.
- **Confirmations:** forgetting the Wi-Fi network, starting a calibration, deleting or
  replacing a profile.

---

**Next:** [Brewing](brewing.md), what happens during a brew.
