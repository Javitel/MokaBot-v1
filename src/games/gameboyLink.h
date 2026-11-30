#pragma once

// Game Boy link cable over ESP-NOW, between two MokaBots running the Game Boy
// easter egg (gameboyLink.cpp). Stage 1: pairing only (no game bytes yet).
//
// Pairing: both players type the same 4-digit PIN. The board first listens
// for a linked pair announcing that PIN (then it is in use), then announces
// itself and links with the first other board pairing with the same PIN. A
// linked pair announces its PIN about once a second, so a third board gets
// "PIN in use". All boards use the same radio channel; the PIN only decides
// who links with whom (it is sent openly: matching, not security).

#include <stdint.h>

enum LinkState {
  LINK_IDLE,         // not linked, not pairing
  LINK_CHECKING,     // listening: is the PIN already used by a linked pair?
  LINK_SEARCHING,    // announcing, waiting for a board with the same PIN
  LINK_PIN_IN_USE,   // another pair is linked with this PIN
  LINK_NOT_FOUND,    // no board with this PIN in time
  LINK_LINKED,
  LINK_LOST,         // was linked; the partner stopped answering
  LINK_RADIO_ERROR,  // ESP-NOW could not start
};

// Starts pairing with a 4-digit PIN (starts the radio the first time).
void linkStartPairing(const char *pin);
// Stops pairing, or ends the link.
void linkCancel();
// Runs the pairing and keeps the link alive: call often (every frame / 20 ms).
void linkPoll();
LinkState linkState();
// The PIN of the current / last pairing.
const char *linkPin();
// "name #ID" of the partner (empty when there is none) and of this board.
const char *linkPartnerLabel();
const char *linkOwnLabel();
// Seconds left while searching (for the screen).
int linkSecondsLeft();
