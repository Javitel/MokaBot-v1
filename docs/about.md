# 💬 About the project

[← Documentation](README.md)

## A note from the author

Hello everyone! After a long time, some unexpected paperwork, many refactors and the
support of many friends I've met over the last months, I decided to publish the code
and documents to build your own MokaBot. But first, a few points:

- **I'm not a microcontroller expert** by any means, and I don't pretend to be one. I
  know enough basic Arduino to do some tricks, but this is a whole different level.
  Please keep that in mind when you comment on the code.
- **I know some basic object-oriented languages (Java) and C,** but never worked
  seriously with C++. As I said, I'd rather avoid criticism that brings no value to me
  as a coder or to anyone willing to take part.
- **About AI:** I ended up using Claude to implement things outside my area (HTML, OTA
  updates, advanced C++ libraries, ESP32-specific functions…). I'm not against AI, but
  please avoid slop sent without purpose or judgement. I tried to prompt specific
  pieces of code, review them and test them on a real device before pushing. I can't
  guarantee the code is bulletproof, but it is still understandable and approachable.

The goal of this repository is to share and improve a concept that has been in my mind
and life for more than three years. I know my limits, and I believe the community can
take this concept much further than I can alone, with limited resources, knowledge
and time. Maybe some of you can build improvements on top of it.

---

## Points of improvement

- **Code refactor.** I'm not really familiar with C++ object management, UI libraries,
  or PlatformIO / ESP32 development in general.
- **PID tuning.** I have basic PID knowledge. The integral compensation based on the
  difference between room and target temperature is a simple scalar; I suspect reality
  isn't that simple. See [Tuning](tuning.md#pid).
- **More screens and boards.** Four boards are supported; configuration from an SD
  card is still pending.
- **Boiling point calibration.** Still room for improvement.
- **Two-sensor base.** See the idea at the end of
  [Recipes: preheat or not?](brewing.md#recipes-preheat-or-not).
- **Documentation.** Wiring diagrams for each board, and assembly instructions.

Ideas, STLs and support for other moka pots are welcome: see
[CONTRIBUTING.md](../CONTRIBUTING.md).

---

## Licence and intellectual property

To be open about any concern regarding intellectual property: to this day I am the
full owner of the patent around this concept. It was a fortunate accident I never
expected, like finding a winning lottery ticket.

I was afraid that having both the source code public and the patent could cause
problems with ownership if anyone adds value to the project. That's why MokaBot uses a
**non-commercial licence**, which keeps everything out of any intellectual property
dispute. If you'd like to discuss this or ask anything about it, please let me know.

This work is licensed under
[CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/): you can build,
modify and share it for non-commercial use, crediting the project and sharing under the
same licence.

---

## Support

The project is free for anyone willing to build it themselves. If you'd like to
support it: [☕ Buy Me a Coffee](https://buymeacoffee.com/javitel)
