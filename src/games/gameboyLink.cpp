#if defined(MOKA_GAMEBOY)

#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "gameboyLink.h"
#include "logic/bleLink.hpp"
#include "logic/webserver.hpp"

// All boards on one fixed channel (ESP-NOW needs both on the same one; WiFi is
// not used while the Game Boy runs).
#define LINK_CHANNEL        1
#define LINK_MAGIC          0x42474B4D   // "MKGB"
#define LINK_VERSION        1

#define CHECK_MS            2000    // listening for a pair using the PIN
#define SEARCH_MS           60000   // looking for the other board
#define PAIRING_EVERY_MS    250     // "pairing with PIN" announcement
#define IN_USE_EVERY_MS     1000    // "PIN in use" announcement, while linked
#define PING_EVERY_MS       500     // to the partner, while linked
#define LOST_AFTER_MS       3000    // partner silent this long: link lost
#define REQUEST_WAIT_MS     1000    // link request without an answer
#define REFUSED_FOR_MS      3000    // a board that refused us is skipped

enum PacketType : uint8_t {
  PKT_PAIRING = 1,   // broadcast: pairing with this PIN
  PKT_IN_USE  = 2,   // broadcast: linked with this PIN
  PKT_REQUEST = 3,   // unicast: link with me
  PKT_ACCEPT  = 4,   // unicast: linked
  PKT_BUSY    = 5,   // unicast: refused (already engaged)
  PKT_PING    = 6,   // unicast: still here (partner only)
};

typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint8_t  version;
  uint8_t  type;
  char     pin[5];
  char     name[24];
} LinkPacket;

typedef struct {
  LinkPacket packet;
  uint8_t mac[6];
} Received;

static const uint8_t BROADCAST[6] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };

static QueueHandle_t received = nullptr;
static bool radioReady = false;
static volatile LinkState state = LINK_IDLE;
static char pin[5] = "";
static uint8_t ownMac[6];
static char ownLabel[40] = "";
static uint8_t partner[6];
static char partnerLabel[40] = "";
static uint8_t pending[6];          // board we sent a request to
static bool hasPending = false;
static uint32_t pendingSince = 0;
static uint8_t refused[6];
static uint32_t refusedUntil = 0;
static uint32_t stateSince = 0;
static uint32_t lastPairing = 0, lastInUse = 0, lastPing = 0, lastHeard = 0;

static void label(char *out, size_t size, const char *name, const uint8_t *mac) {
  // The built-in font has no middle dot: "name #3F2A".
  snprintf(out, size, "%s #%02X%02X", name, mac[4], mac[5]);
}

static void onReceive(const esp_now_recv_info_t *info, const uint8_t *data, int length) {
  if (length != sizeof(LinkPacket) || !received) return;
  Received item;
  memcpy(&item.packet, data, sizeof(LinkPacket));
  if (item.packet.magic != LINK_MAGIC || item.packet.version != LINK_VERSION) return;
  item.packet.pin[4] = '\0';
  item.packet.name[sizeof(item.packet.name) - 1] = '\0';
  memcpy(item.mac, info->src_addr, 6);
  xQueueSend(received, &item, 0);
}

static bool addPeer(const uint8_t *mac) {
  if (esp_now_is_peer_exist(mac)) return true;
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, mac, 6);
  peer.channel = LINK_CHANNEL;
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  return esp_now_add_peer(&peer) == ESP_OK;
}

static bool startRadio() {
  if (radioReady) return true;
  // The radio is MokaBot's link now: no Bluetooth, no WiFi connection.
  bleStop();
  WiFi.setAutoReconnect(false);
  WiFi.disconnect(false);
  WiFi.mode(WIFI_STA);
  esp_wifi_set_promiscuous(true);
  esp_wifi_set_channel(LINK_CHANNEL, WIFI_SECOND_CHAN_NONE);
  esp_wifi_set_promiscuous(false);
  if (esp_now_init() != ESP_OK) return false;
  received = xQueueCreate(16, sizeof(Received));
  esp_now_register_recv_cb(onReceive);
  if (!addPeer(BROADCAST)) return false;
  WiFi.macAddress(ownMac);
  label(ownLabel, sizeof(ownLabel), getDeviceName(), ownMac);
  radioReady = true;
  Serial.printf("Game Boy link: radio ready on channel %d, this board %s\n", LINK_CHANNEL, ownLabel);
  return true;
}

static void send(const uint8_t *mac, PacketType type) {
  LinkPacket packet = {};
  packet.magic = LINK_MAGIC;
  packet.version = LINK_VERSION;
  packet.type = type;
  memcpy(packet.pin, pin, 5);
  strlcpy(packet.name, getDeviceName(), sizeof(packet.name));
  if (mac != BROADCAST) addPeer(mac);
  esp_now_send(mac, (const uint8_t *)&packet, sizeof(packet));
}

static void setState(LinkState next) {
  if (state != next) Serial.printf("Game Boy link: state %d -> %d\n", (int)state, (int)next);
  state = next;
  stateSince = millis();
}

static void linkWith(const uint8_t *mac, const char *name) {
  memcpy(partner, mac, 6);
  label(partnerLabel, sizeof(partnerLabel), name, mac);
  hasPending = false;
  lastHeard = millis();
  lastPing = 0;
  lastInUse = 0;
  setState(LINK_LINKED);
  Serial.printf("Game Boy link: linked with %s (PIN %s)\n", partnerLabel, pin);
}

void linkStartPairing(const char *newPin) {
  strlcpy(pin, newPin, sizeof(pin));
  partnerLabel[0] = '\0';
  hasPending = false;
  refusedUntil = 0;
  if (!startRadio()) { setState(LINK_RADIO_ERROR); return; }
  // Leftovers from an earlier attempt.
  Received item;
  while (xQueueReceive(received, &item, 0) == pdTRUE) {}
  setState(LINK_CHECKING);
}

void linkCancel() {
  hasPending = false;
  partnerLabel[0] = '\0';
  setState(LINK_IDLE);
}

static void handle(const Received &item) {
  const LinkPacket &p = item.packet;
  bool samePin = strcmp(p.pin, pin) == 0;
  bool fromPartner = state == LINK_LINKED && memcmp(item.mac, partner, 6) == 0;
  switch (p.type) {
    case PKT_IN_USE:
      if (samePin && !fromPartner && (state == LINK_CHECKING || state == LINK_SEARCHING)) setState(LINK_PIN_IN_USE);
      break;
    case PKT_PAIRING:
      // The board with the lower address asks; the other one answers.
      if (state == LINK_SEARCHING && samePin && !hasPending && memcmp(ownMac, item.mac, 6) < 0 &&
          !(millis() < refusedUntil && memcmp(item.mac, refused, 6) == 0)) {
        memcpy(pending, item.mac, 6);
        hasPending = true;
        pendingSince = millis();
        send(item.mac, PKT_REQUEST);
      }
      break;
    case PKT_REQUEST:
      if (state == LINK_SEARCHING && samePin && !hasPending) {
        send(item.mac, PKT_ACCEPT);
        linkWith(item.mac, p.name);
      }
      else if (!fromPartner) send(item.mac, PKT_BUSY);
      else send(item.mac, PKT_ACCEPT);   // our accept was lost: repeat it
      break;
    case PKT_ACCEPT:
      if (state == LINK_SEARCHING && hasPending && memcmp(item.mac, pending, 6) == 0) linkWith(item.mac, p.name);
      else if (fromPartner) lastHeard = millis();
      break;
    case PKT_BUSY:
      if (hasPending && memcmp(item.mac, pending, 6) == 0) {
        hasPending = false;
        memcpy(refused, item.mac, 6);
        refusedUntil = millis() + REFUSED_FOR_MS;
      }
      break;
    case PKT_PING:
      if (fromPartner) lastHeard = millis();
      break;
  }
}

void linkPoll() {
  if (!radioReady) return;
  Received item;
  while (xQueueReceive(received, &item, 0) == pdTRUE) handle(item);

  uint32_t now = millis();
  switch (state) {
    case LINK_CHECKING:
      if (now - stateSince >= CHECK_MS) { lastPairing = 0; setState(LINK_SEARCHING); }
      break;
    case LINK_SEARCHING:
      if (hasPending && now - pendingSince >= REQUEST_WAIT_MS) hasPending = false;
      if (now - lastPairing >= PAIRING_EVERY_MS) { send(BROADCAST, PKT_PAIRING); lastPairing = now; }
      if (now - stateSince >= SEARCH_MS) setState(LINK_NOT_FOUND);
      break;
    case LINK_LINKED:
      if (now - lastInUse >= IN_USE_EVERY_MS) { send(BROADCAST, PKT_IN_USE); lastInUse = now; }
      if (now - lastPing >= PING_EVERY_MS) { send(partner, PKT_PING); lastPing = now; }
      if (now - lastHeard >= LOST_AFTER_MS) setState(LINK_LOST);
      break;
    default:
      break;
  }
}

LinkState linkState() { return state; }
const char *linkPin() { return pin; }
const char *linkPartnerLabel() { return partnerLabel; }
const char *linkOwnLabel() {
  if (!ownLabel[0]) {
    uint8_t mac[6];
    WiFi.macAddress(mac);
    label(ownLabel, sizeof(ownLabel), getDeviceName(), mac);
  }
  return ownLabel;
}
int linkSecondsLeft() {
  if (state != LINK_SEARCHING) return 0;
  int32_t left = (int32_t)SEARCH_MS - (int32_t)(millis() - stateSince);
  return left > 0 ? (left + 999) / 1000 : 0;
}

#endif // MOKA_GAMEBOY
