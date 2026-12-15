# 🎛️ Tuning & calibration

[← Documentation](README.md)

- [Boiling point](#boiling-point)
- [Thermistor](#thermistor)
- [PID](#pid)
- [Serial log and commands](#serial-log-and-commands)

---

## Boiling point

Everything pressure-related is computed from the boiling point measured at a known
air pressure, so calibrate it once per pot and probe.

**On the screen:** fill the boiler, then long-press **PREHEAT** and confirm.

1. It starts from OFF or preheat, once the water is within **5 °C** of the theoretical
   boiling point at your altitude.
2. It heats until the temperature stops rising (less than **0.3 °C** in **20 s**), and
   saves the highest reading with the current air pressure.
3. A box shows the progress and the result. Tapping it (or OFF) cancels.

Results above **105 °C** are rejected as implausible, and it gives up after 5 minutes.
The boiling point can also be typed in on the settings page.

---

## Thermistor

Settings page → **Heating → Thermistor**.

| NTC type | Steinhart–Hart A | B | C | Divider resistor |
|---|---|---|---|---|
| **50K** (default) | 9.032071364e-4 | 2.086434938e-4 | 1.597510723e-7 | 2 kΩ |
| **100K B3950** | 4.3935176e-4 | 2.53164557e-4 | 0 | 2 kΩ |
| **1K B3950** | 1.60521763e-3 | 2.53164557e-4 | 0 | about 100 Ω |

- **Choosing a type** fills in A, B and C; **Save settings** applies them. *Custom*
  shows when they've been edited by hand.
- **The resistor:** enter the divider resistor's measured value, not just its nominal
  one.
- **The 100K and 1K values** come from the B-value equation (B 3950 at 25 °C). Any
  remaining offset is corrected by the [boiling point calibration](#boiling-point).

---

## PID

The heater is switched in **250 ms windows**: the PID decides how much of each window
it's on.

### Defaults

| | Default | Notes |
|---|---|---|
| **P** | 21.5 | ms of the window per °C of error. |
| **I** | 0.0028 | Per degree of (target − room temperature): heat loss grows with that difference, so the integral gain does too. |
| **D** | 0 | |

They were tuned from recorded brews on the WT32-SC01 moka. *Reset PID to defaults* on
the settings page goes back to them.

### What happens around a target change

- **The integral is preset:** whenever heating starts from OFF, or the target changes
  by 1 °C or more (preheat → bloom → extraction, + / −), the PID is reset and its
  integral set to the power that holds the new target, per degree of (target − room):
  0.65 ms of the window while preheating, 0.33 ms while extracting (the water leaving
  the boiler needs less power to hold its temperature).
- **No wind-up:** during the climb the integral stays at that value, and only adjusts
  within 1.5 °C of the target, so it can't build up on the way and overshoot.
- **It eases in below the target:** the probe reads the boiler about 12 s late, so
  while preheating or extracting the PID acts on where the temperature is heading
  (now + 5 s × its speed, up to 4 °C ahead) whenever it is rising. It backs off
  early and reaches the target more slowly, without passing it.
- **Brews are independent:** one brew doesn't affect the next, and every extraction
  target (102–110 °C) gets its own starting point.

### Heater power

Settings page → Brew: limit the heater to **10–100 %** during preheat and extraction,
as if it were weaker. A saved brew remembers the power it was made with.

### PID calibration

Settings page → Heating → PID controller → *PID calibration*. It measures your pot and
calculates the gains:

1. Start with **cool water** (at most 10 °C above room temperature) and the pot closed.
2. The heater runs at full power while it measures how fast the water heats and how
   long the probe takes to react.
3. From that it calculates P, I and D, and brings the water to 4.5 °C below the target
   (the boiling point plus the calibration offset, −5 °C by default).
4. **Refinement:** three steps of 1.5 °C up to the target, adjusting the gains after
   each one (gentler after an overshoot, faster if slow, D off if it oscillated).
5. The gains of the fastest step without overshoot are saved once the temperature
   holds within ±0.4 °C for 60 s.

It takes about 20–40 minutes. OFF on the screen, or Cancel on the page, stops it and
keeps the old values.

### Debug page

`http://mokabot.local/debug` shows the PID error, the P and I parts, and the heater
activation per second, as a line and as shading behind the chart.

---

## Serial log and commands

Connect the board over USB at **115200 baud**.

### PIDLOG

While it heats, the board prints a line per second:

```
PIDLOG,<ms>,<mode>,<temp>,<target>,<output>,<P ms>,<I ms>,<room>,<P>,<I>,<D>,<paused>,<°C/s>,<°C/s²>,<lead>
```

| Field | |
|---|---|
| `ms` | Time since boot. |
| `mode` | 1 preheat, 2 extraction, 4 PID calibration. |
| `temp`, `target` | °C. |
| `output` | Heater share of the window (0–1). |
| `P ms`, `I ms` | The P and I parts of the output, in ms of the window. |
| `room` | Room temperature (°C). |
| `P`, `I`, `D` | The gains in use. |
| `paused` | 1 while the integral is held at its preset. |
| `°C/s`, `°C/s²` | The temperature's speed and acceleration (used by the overshoot stop). |
| `lead` | °C added to the temperature the PID sees while it rises (5 s × speed). |

Other useful lines: `Brew ended: …` (why a brew stopped), `Brew would end (log only): heat
drop, …` (an end-of-brew check under test: the heat carried away by the water, estimated from the heater and the
temperature's speed, falling to about a third of its level while coffee flowed),
`Overshoot stop held: …`,
`ADS1115: reference …` (the range chosen at boot).

### Commands

| Command | |
|---|---|
| `pid <P> <I> <D>` | Set and save the PID gains (like the settings page). |
| `pid?` | Print the gains in use. |
| `mem` | Print the free memory: internal RAM (free, largest block, lowest since boot) and PSRAM. |
