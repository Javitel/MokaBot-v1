#pragma once

// The SD card for the games (src/games/): SPI on the JC3248W535, SD_MMC
// (1 bit) on the Waveshare boards; the pins are in devices/boardPins.hpp.

#include <FS.h>

// Takes the card from the brew log and mounts it at mountPoint. Null when
// there is no card or it cannot be read.
fs::FS *gameSdBegin(const char *mountPoint);
// Unmounts it (before restarting into MokaBot).
void gameSdEnd();
