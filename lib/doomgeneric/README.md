doomgeneric by ozkl (https://github.com/ozkl/doomgeneric), GPL-2.0 (see
LICENSE): the DOOM engine for the unreleased MokaBot games build
(JC3248W535-GAMES-MOKA) only; every released build ignores this library
(lib_ignore in platformio.ini). No game data is included: the player puts
DOOM1.WAD on the SD card.

MokaBot changes (marked "MokaBot" in the sources):
- the largest arrays (visplanes, openings, drawsegs, vissprites, light
  tables, states, mobjinfo...) are pointers allocated in PSRAM by
  doom_psram_init() (doom_psram.c), as the ESP32-S3's internal RAM cannot
  hold them;
- I_FinishUpdate() hands the 8-bit frame straight to the platform layer
  (src/games/doom.cpp) instead of converting it to 32-bit colour;
- colors[] is not static; DG_ScreenBuffer is not allocated;
- the zone memory may be as small as 4 MB.
Platform layer and controls: src/games/doom.cpp.
