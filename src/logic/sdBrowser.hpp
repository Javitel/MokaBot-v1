#pragma once

// SD card file browser for the web page data/files.html (boards with a card
// slot): list, view, download, upload, delete, make folders, download a
// folder as a .zip, and delete every saved brew. The card is shared with the
// brew log (brewLogCardBegin()), which waits while a request uses it.
//
//   GET  /files                       the page
//   GET  /sd/list?path=/dir           {"path","total","free","current","entries":[{"name","dir","size"}]}
//   GET  /sd/file?path=/f[&view=1]    the file (view: shown in the browser)
//   GET  /sd/zip?path=/dir            the folder's files (not its subfolders) as a .zip
//   POST /sd/upload?dir=/dir          multipart upload, one or more files
//   POST /sd/delete?path=/f           a file, or an empty folder
//   POST /sd/mkdir?path=/dir
//   POST /sd/purge                    deletes the brew logs (/mokabot), except
//                                     the one being written
// Errors: 503 without a card, 400 for a bad path, 404, 409 (the brew file
// being written), 500 when the card fails; the body says why.

#include <Arduino.h>

class WebServer;

// Registers the routes (nothing on boards without a card slot).
void sdBrowserRegister(WebServer *server);

// Serial (USB) access to the card, for copying the brews without WiFi
// (args: what follows "sd" on the line):
//   sd ls [/dir]   SDLS,<path>,<d|f>,<size>,<name> per entry, then SDLS,END,<count>
//   sd get <file>  SDGET,BEGIN,<path>,<size>; SDGET,<offset>,<hex> lines of
//                  up to 96 bytes; SDGET,END,<size>,<crc32 hex>
// Each line is printed in one call, so other tasks' output can't split it
// (it may run into the end of another line: search for "SDLS," / "SDGET,").
// Errors: SDERR,<reason>.
void sdSerialCommand(const char *args);

// The saved brews for the brew page (apiHandle: web and Bluetooth alike).
// Each returns the HTTP status and sets out to the body:
//   sdBrewLogList: {"current":"brew-0006.log"|"","logs":[{"name","size"}...]}
//                  newest first (200), or 503 without a card / slot.
//   sdBrewLogRead: the text of /mokabot/<name> (brew-NNNN[-flagged].log
//                  only), 400 for another name, 404, 413 above
//                  BREW_LOG_READ_MAX, 503 without a card.
#define BREW_LOG_READ_MAX (1024 * 1024)
int sdBrewLogList(String &out);
int sdBrewLogRead(const String &name, String &out);
