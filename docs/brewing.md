# ☕ Brewing

[← Documentation](README.md)

- [How it works](#how-it-works)
- [A brew, step by step](#a-brew-step-by-step)
- [Automatic stops](#automatic-stops)
- [Safety](#safety)
- [Recipes: preheat or not?](#recipes-preheat-or-not)

---

## How it works

MokaBot combines two appliances: a **traditional moka pot** and a
**temperature-controlled kettle**, plus some maths.

- **The moka pot is the heart of it.** It brews exactly the way a moka pot always has.
- **The kettle part** is a temperature probe and a PID-controlled heater that hold a
  target temperature.
- **The maths** is the Clausius–Clapeyron equation. Knowing the boiling point at a
  given air pressure, the vapour pressure at any temperature follows, and with it the
  pressure inside the boiler.

So holding a temperature means holding a pressure. The coffee bed's resistance is the
third leg of the stool: grind finer or coarser to match the pressure you brew at.
James Hoffmann shows that trade-off
[in his MokaBot video](https://youtu.be/UGf7mtfhOFM?si=DkclQYDJ4awHg2Jr&t=669): with a
lower pressure he ground coarser to keep the same flow.

> [!NOTE]
> The boiling point drops with altitude and moves with the weather. MokaBot reads the
> ambient pressure (BMP280) and recalculates it continuously, so the same target
> temperature means the same thing every day. [Profiles](profiles.md) go one step
> further and store *pressure over ambient* rather than temperature.

---

## A brew, step by step

```mermaid
stateDiagram-v2
    direction LR
    [*] --> OFF
    OFF --> PREHEATING: PREHEAT
    PREHEATING --> READY: preheat target reached
    READY --> HEATING: EXTRACT
    OFF --> HEATING: EXTRACT (from cold)
    HEATING --> BLOOM: bloom temperature reached
    BLOOM --> EXTRACTING: bloom time over (or SKIP BLOOM)
    HEATING --> EXTRACTING: no bloom
    EXTRACTING --> OFF: OFF, or an automatic stop
```

### 1. Preheat

Heats the water to the **Preheat** target and holds it.

- **Preheat limit:** the target can't go above the boiling point plus an offset
  (**−2 °C** by default, settings page → Brew), so the water never boils before you
  extract.
- When the target is reached, the state line shows **READY** and EXTRACT becomes the
  filled button.

### 2. Bloom (optional)

The bloom builds just enough pressure to wet the coffee bed without pushing water
through.

- **Temperature:** the boiling point plus the bloom offset (settings page → Brew).
- **Time:** the bloom time (settings page → Brew). 0 means no bloom.
- **SKIP BLOOM:** tap EXTRACT during the bloom to go straight to the extraction.
- **Manual bloom:** long-press EXTRACT to start a bloom that lasts until you tap again
  (at most 5 minutes).

### 3. Extraction

Heats to the **Extract** target and holds it until you switch off or an automatic stop
ends the brew.

- **+ / −** change the target live, by 1 °C.
- **Pressure over ambient:** shown beside the Extract target on the screen, e.g.
  `+0.23 bar`.
- **Heater power:** the settings page (Brew tab) can limit the heater to 10–100 % of
  its power during preheat and extraction, as if it were weaker. Gentler heating,
  slower changes.

The PID itself is described in [Tuning & calibration](tuning.md#pid).

### When it's done

When an extraction ends, a box offers to **save it as a profile** in slot A, B or C.
See [Profiles](profiles.md#saving-a-brew).

---

## Automatic stops

An extraction (normal or replayed) ends by itself when the boiler is running out of
water. The state line then reads **ENDED: overshoot** or **ENDED: low water**. Preheats
and extractions also have a [time limit](#time-limits-on-by-default).

### Overshoot (on by default)

When the boiler runs dry, the temperature climbs past the target even though the PID
has cut the heater. MokaBot ends the brew when the temperature is **more than 0.7 °C
above the target for more than half of the last 10 seconds, and still climbing fast**
(over 0.02 °C/s). Both numbers are set on the settings page (Brew tab); the margin
can't go below 0.7 °C, since a normal arrival at the target can pass it by a few tenths.

What it ignores, so a normal brew isn't stopped:

| Situation | Why it's ignored |
|---|---|
| **Short spikes** that come straight back | They don't fill half the window. |
| **The climb to a new, higher target** | The stop arms only once the temperature crosses the new target from below. |
| **Lowering the target** | The stop re-arms only after the temperature has stayed within the margin of the new target for 20 s: the PID swings while it settles, and that isn't a dry boiler. |
| **Coasting past a target, or resting above it** | Unless the temperature is still climbing fast, the stop waits (it fits a curve to the last 20 s). |

### Time limits (on by default)

A preheat or an extraction that has run for **5 minutes** (counted from PREHEAT /
EXTRACT) switches the moka off; the state line then reads **PREHEAT: time limit** or
**ENDED: time limit**. Each limit is set on the settings page (Brew → Time limits),
from 1 to 60 minutes, or 0 for none. Profile replays end at their saved length instead,
and the boiling point calibration has its own 5-minute limit.

### Low water (experimental, off by default)

Low water means the boiler **can't hold its pressure** any more. Setting a *low water
ratio* (settings page → Brew, 1.2–5) turns these stops on:

- **Pressure gone:** the temperature falls faster than 0.08 °C/s (and speeds up) for
  5 s below the target: the steam escapes through the empty funnel.
- **Heating with nothing to heat:** the boiler keeps heating fast with the heater
  almost off.

And the main one, **can't hold the target**: a boiler that has run out of water can't build
pressure, so it can't stay hot. While coffee flows, MokaBot learns how much power holds
the target; the brew ends when, for 10 s, the temperature is at least **1 °C** below the
target and not coming back while the heater works **1.8 times** that hard. If the target
was never reached at all (a boiler started without enough water), it ends the brew when
the temperature stays more than 1 °C below the target, not rising, with the heater at
twice the power expected to hold it, once the hold time below has passed since the
extraction started. Both work for targets a couple of degrees or more above boiling
(102 °C and up at sea level).

None of these low water stops can end the brew until **30 s** after the temperature crossed
the target (or started above it): the arrival and the first seconds of coffee flow can look
like a boiler running dry. Water out also needs the temperature at least 0.3 °C above the
target. Both numbers are on the settings page (Brew → *Low water stops only after reaching
the target by* and *… below it by*); raise the first for slow pucks. Changing the target
starts the wait over. The heating speed estimate itself only shows in the serial log
(`Brew would end (log only): low water (gain …)`): it drifts during long holds.

---

## Safety

Independently of the brew, the firmware switches the heater off:

- **Over-temperature:** above 135 °C, in every mode.
- **Probe disconnected:** no valid reading (the screen shows *DISC.*). Power mode stops
  for good rather than resuming when the reading comes back.
- **Power mode cut-off:** at the boiling point plus the cut-off (3 °C by default).
- **Time limits:** a preheat or an extraction stops after 5 minutes by default (see
  [above](#time-limits-on-by-default)).
- **At boot:** the heater pin is switched off as the very first thing, before anything
  else starts.
- **A stuck control loop:** the loop that drives the heater is watched; if it ever
  stops for 5 seconds, the board restarts with the heater off.

> [!WARNING]
> This is a heating appliance on mains power. The firmware checks are a second line of
> defence, not the first. Build the hardware carefully: see the warnings in
> [Hardware](hardware.md).

---

## Recipes: preheat or not?

There are two popular, opposite approaches to the moka pot: call them James
Hoffmann's (preheated water) and Lance Hedrick's (cold water, no preheat).

In my tests neither is clearly better, but the cold-start recipe has an inherent
problem for MokaBot (thanks to Lance, who pointed me to the corresponding paper):

> It has been already stressed out the absence of thermodynamic equilibrium between
> liquid and vapour phases of water, which results in a temperature difference sensed
> by probes whether immersed or not. Vapour conditions are driven by both evaporation
> from liquid-vapour separation surface and convective heat transfer with each
> surrounding surface.

Starting cold, the water inside the boiler isn't uniform: it starts boiling around the
heater while the water around the sensor is still relatively cold, because still
water conducts heat poorly. A sensor closer to the heater would read the pressure more
accurately, but would be further from the real water temperature.

James's recipe isn't better in the cup, but it is far more **predictable**: the water
chamber is more stable and the readings far more credible.

> [!TIP]
> **An idea to explore:** a second sensor and a switch on the base to choose between
> two modes: pure pressure, or a stable pressure chamber.

---

**Next:** [Profiles](profiles.md), saving and replaying a brew.
