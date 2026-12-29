#pragma once

// Brew log on the SD card (boards with a card slot: Waveshare 3.5 / 3.5B,
// JC3248W535). With a card inserted, every brew is saved as a text file,
// /mokabot/brew-NNNN.log: a header with the settings, then the same lines the
// serial port shows for tuning (PIDLOG, WATERLOG, every stop and "would end"
// line, status changes), to be read back and analysed later.
//
// A brew file starts when the moka leaves OFF (preheat, extraction or manual
// power) and ends once the pot is unplugged (the probe reads disconnected)
// or the moka has stayed OFF for BREW_LOG_IDLE_MINUTES. An extraction
// started again after an automatic stop (overshoot or low water) without
// unplugging the pot means the stop came too early: the file gets a FLAG line
// and is renamed brew-NNNN-flagged.log.
//
// Without a card (or on a board without a slot) the lines only go to the
// serial port.

#define BREW_LOG_IDLE_MINUTES 15

#ifdef __cplusplus
extern "C" {
#endif

// Starts the card writer task; once from setup(). Nothing on boards without
// a card slot.
void brewLogStart(void);
// printf to the serial port and, while a brew file is open, to the card.
// Safe from any task; never blocks on the card.
void brewLogf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
// Closes the brew file and frees the card for someone else (the games mount
// it themselves). Logging starts again with the next brew.
void brewLogReleaseCard(void);

// True on boards with a card slot (BOARD_SD_MMC / BOARD_SD_SPI).
bool brewLogHasSlot(void);

#ifdef __cplusplus
}

// The card for the web file browser (sdBrowser.cpp): mounted, with the brew
// log held off until brewLogCardEnd() (its lines wait in memory meanwhile).
// Null without a card or slot; then brewLogCardEnd() must not be called.
#include <FS.h>
fs::FS *brewLogCardBegin(void);
// Gives the card back; unmounted again unless a brew is being written, so
// the card can be taken out.
void brewLogCardEnd(void);
// Between brewLogCardBegin() and brewLogCardEnd(): the card's size and free
// space, and the brew file being written ("" when none; not to be deleted).
uint64_t brewLogCardTotal(void);
uint64_t brewLogCardFree(void);
const char *brewLogCurrentFile(void);
#endif
