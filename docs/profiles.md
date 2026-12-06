# 📈 Profiles

[← Documentation](README.md)

A profile is a saved brew that MokaBot can replay: its preheat, its target curve
second by second, and its heater power. Three slots: **A**, **B** and **C**.

- [What gets saved](#what-gets-saved)
- [Saving a brew](#saving-a-brew)
- [Choosing and replaying](#choosing-and-replaying)
- [Adjusting a profile](#adjusting-a-profile)
- [Names](#names)
- [Sharing: .mokabot files](#sharing-mokabot-files)

---

## What gets saved

A profile doesn't store raw temperatures. It stores what the brew did **relative to
the conditions**, so it brews the same at any altitude or in any weather:

| Part | Stored as | Replayed as |
|---|---|---|
| **Preheat** | How far below the boiling point the brew started. A 96 °C preheat on a 100 °C day is *4 °C below*. | Today's boiling point minus that distance. |
| **Each second's target** | The pressure that target produced **over the ambient pressure**. | The temperature that gives the same pressure over today's ambient pressure. |
| **Heater power** | The power the brew was made with. | The same power (unless [adjusted](#adjusting-a-profile)). |
| **Manual power runs** | The percentage and duration. | The same percentage for the same time. |

For example, a brew at 106 °C at sea level replays at about **103.2 °C** where the air
pressure is 0.90 bar: about 6.6 °C above that day's boiling point instead of 6 °C,
because the pressure difference is what's kept.

> [!NOTE]
> Brews saved by older firmware (before relative saving) replay exactly as before,
> from their absolute temperatures.

The recorded temperatures are kept as well, so the brew page and the profile graph can
show how the original brew actually went.

---

## Saving a brew

After an extraction ends (at least 30 s long, not itself a replay), a box asks:

> **Save this brew (106°C 4:30) as a profile?**   [ A ] [ B ] [ C ]   [ Not now ]

- Each slot button shows what it holds now. Choosing a full slot asks before
  replacing it.
- The brew gets an automatic name: its highest target and its duration, in your units.
  Rename it on the brew or settings page.

Other ways to save:
- **On the screen:** the profile list's 💾 button on a slot saves the last finished
  brew there.
- **On the brew page:** tap slot *A*, *B* or *C* under *Save as profile*, with an
  optional name.

---

## Choosing and replaying

Go to the **Profile** mode (top-bar tab).

- **▲ / ▼** step through the saved profiles.
- **Tap the letter or name** to open the **profile list**: one card per slot with its
  name, duration and the temperatures it would use today (preheat ▶ highest target).
  Tap a card to select it; each card also has ✎ adjust, 💾 save the last brew here and
  🗑 delete (asks first).

To replay:

1. The right-hand button reads **PREHEAT** while the water is below the profile's
   preheat temperature. Tap it to preheat.
2. Once the preheat is reached it reads **EXTRACT**. Tap it to replay the brew.
3. The graph shows the profile's curve with a marker at the elapsed time, today's
   temperature drawn over it, and a progress bar. The state line shows
   `EXTRACTING 1:20 / 4:30`.

A replay ends at the saved duration, or earlier by an
[automatic stop](brewing.md#automatic-stops) or OFF.

---

## Adjusting a profile

Long-press the profile's name on the Profile screen, or use ✎ in the list.

| Setting | Range | Effect |
|---|---|---|
| **Temperature** | −5 to +5 °C, 0.5 °C steps | Shifts every target and the preheat. |
| **Heater power** | 50–100 %, 5 % steps | The heater power for the replay. Starts at the power it was brewed with. |

| Button | |
|---|---|
| **This brew** | Applies to the next replay only. |
| **Save to profile** | Saved with the profile, used by every replay. |
| **Reset** | Back to no change. |

The Profile screen shows the adjustment under the details, e.g. `+1.0°  90%`, with
*once* when it's for the next brew only. The settings page (Brew → Saved brews) can set
the saved adjustment too.

---

## Names

- **Giving a name:** on the brew page (the *Name* field above the slots) or the
  settings page (Brew → Saved brews → *Rename*). Up to 23 bytes.
- **On the screen:** accented letters show without their accent (the screen font has
  plain ASCII), so *Café* shows as *Cafe*. The web pages and apps show the full name.

---

## Sharing: .mokabot files

The settings page (Brew → Saved brews) can **download**, **import** and **delete**
slots.

- **Download:** saves the slot as `mokabot-A-Name.mokabot` (JSON inside). It carries
  the name, the relative preheat and targets, and the saved adjustment.
- **Import:** choose a `.mokabot` file (older `.json` downloads work too) and the slot
  to put it in.
- **Android app:** *Download* offers *Save to a file* or *Share…* (WhatsApp, Drive,
  mail…). Opening or sharing a `.mokabot` file *to* MokaBot opens the settings page
  with it ready to import; if no MokaBot is connected yet, it waits until you connect.
- **iOS app:** downloads open the share sheet (Save to Files, AirDrop…), and
  `.mokabot` files from Files, Mail, AirDrop or Messages open in MokaBot, ready to
  import.

---

**Next:** [Web pages & apps](web-and-apps.md), the same controls from a phone or computer.
