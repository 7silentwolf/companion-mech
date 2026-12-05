// MechaKin COMMS controller (ESP32-S3): Wi-Fi + app WebSocket, storage (LittleFS),
// modes, 1.8" ST7735 display (eyes + status), and the UART link to the movement ESP32.
// Stage B in kb/docs/wiring-pins.md. Speaker (MAX98357A, I2S) plays sounds with matching faces;
// the microSD code is kept but off (USE_SD 0): moves are saved on the phone.
// Protocol: kb/docs/app-robot-protocol.md
//
// Libraries: WebSockets (Markus Sattler), ArduinoJson (7.x),
//            Adafruit ST7735 and ST7789 Library (+ Adafruit GFX Library).
// Board: "ESP32S3 Dev Module". If you use the board's native USB port for the
// serial monitor, set Tools > USB CDC On Boot > Enabled.
//
// Wi-Fi: no need to re-upload for a new network. The robot remembers the Wi-Fi in flash.
//   - No saved network / can't join: it opens hotspot "MechaKin-001" (pw mechakin123).
//     Join it with your phone; a setup page opens (or browse to 192.168.4.1).
//   - From the app: Setup tab > Robot Wi-Fi.
//   - Hold the S3's BOOT button for 3 s to forget the saved Wi-Fi.
// wifi_config.h (optional, git-ignored) only sets a starting default.

#include <WiFi.h>
#include <Preferences.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <SPI.h>
#include <WebSocketsServer.h>
#include <ArduinoJson.h>
#include <vector>
#if CONFIG_IDF_TARGET_ESP32S3
#include <SD.h>
#include "sd_diskio.h"
#include <ESP_I2S.h>
#include "driver/gpio.h"
// In the core's SD library (sd_diskio.cpp), not in its header: low-level card init.
uint8_t ff_sd_initialize(uint8_t pdrv);
#endif
#include <Adafruit_GFX.h>
#include <Adafruit_ST7735.h>
#include "setup_qr.h"  // QR codes for the setup hotspot (made by tools/qr-gen)

#if __has_include("wifi_config.h")
#include "wifi_config.h"
#endif
#ifndef WIFI_SSID
#define WIFI_SSID ""
#define WIFI_PASS ""
#endif

// ---------------- Settings ----------------
#define FW_VERSION "comms-0.7.1"
#define PROTO_VERSION 1
#define AP_SSID "MechaKin-001"
#define AP_PASS "mechakin123"
#define WS_PORT 81
#define PIN_WIFI_RESET 0         // the board's BOOT button
#define WIFI_RESET_HOLD_MS 3000
#define WIFI_JOIN_TIMEOUT_MS 15000
#define BOOT_SETUP_MS 60000      // after every power-on/restart: show the setup QR + hotspot this long
#define SETUP_RETRY_MS 30000     // in setup mode, retry the saved network this often (if nobody is on the hotspot)

#if CONFIG_IDF_TARGET_ESP32S3
// Pins from kb/docs/wiring-pins.md (ESP32-S3)
#define TFT_SCK 12
#define TFT_MOSI 11
#define TFT_CS 10
#define TFT_DC 9
#define TFT_RST 8
#define LINK_RX 18  // <- movement TX2 (GPIO17)
#define LINK_TX 17  // -> movement RX2 (GPIO16)
#define HAS_SOUND_SD 1
#define I2S_BCLK 5  // MAX98357A BCLK
#define I2S_LRC 6   // MAX98357A LRC
#define I2S_DIN 7   // MAX98357A DIN
#define USE_SD 0    // SD card dropped 2026-12-05 (moves are saved on the phone); 1 = use it again
#define SD_SCK 15   // microSD, own SPI bus (not shared with the display)
#define SD_MOSI 4
#define SD_MISO 14
#define SD_CS 13
#else
#define HAS_SOUND_SD 0
// Fallback if the comms board is a regular ESP32 (GPIO6-11 are flash pins there!)
#define TFT_SCK 18
#define TFT_MOSI 23
#define TFT_CS 5
#define TFT_DC 2
#define TFT_RST 4
#define LINK_RX 16
#define LINK_TX 17
#endif

// If the picture is shifted, has a noisy border, or red/blue are swapped,
// try INITR_GREENTAB or INITR_REDTAB (depends on the display's tab colour).
#define TFT_TAB INITR_BLACKTAB
#define USE_DISPLAY 1  // set to 0 to run without the display

#define LINK_BAUD 115200
#define MAX_LINE 8192
#define MAX_ALLOWED 24
#define MAX_FILE_BYTES 16384
#define MAX_PENDING 16
#define LINK_TIMEOUT_MS 2000
#define LINK_PING_MS 500
#define MOVEMENT_LOST_MS 2000
#define APP_SILENCE_MS 3000

// "Alive" behaviour (idle life, reactions, mood/energy)
#define IDLE_START_MS 10000        // quiet this long -> idle life starts
#define SLEEP_AFTER_MS 120000      // idle this long -> yawn and sleep
#define SLEEP_AFTER_TIRED_MS 45000 // ...sooner when energy is low
#define IDLE_GLANCE_DPS 35         // gentle head speed for idle glances
#define IDLE_GLANCE_RANGE 25       // max degrees from home for idle glances
#define MOOD_FLOOR 30              // mood never drops below this (no "dying pet")
#define SOUND_RATE 16000

// ---------------- State ----------------
WebSocketsServer ws(WS_PORT);
HardwareSerial &Link = Serial1;  // UART1, pins set in setup()
#if USE_DISPLAY
Adafruit_ST7735 tft(&SPI, TFT_CS, TFT_DC, TFT_RST);
#endif

char robotId[33] = "robot-001";
char modeId[24] = "friendly";
float modeSpeedPct = 60;
char allowed[MAX_ALLOWED][33];
int allowedCount = -1;  // -1 = no list, everything allowed
char modeEyes[16] = "happy";
char modeIdleSkill[33] = "";  // the mode's idle_skill, played now and then by idle life
uint16_t modeColor = 0x07FF;  // RGB565 colour of irises and mouth (from the mode's display.color)
char eyesOverride[16] = "";
String ipText = "";

// Alive state
char reactEyes[12] = "";       // timed expression from a reaction
uint32_t reactUntil = 0;
char reactNextEyes[12] = "";   // optional follow-up expression
uint32_t reactNextMs = 0;
char bannerText[20] = "";      // e.g. "LEVEL UP!" in the top line
uint32_t bannerUntil = 0;
bool asleep = false;
bool idleLife = true;          // can be switched off from the app
bool idlePlaying = false;      // the current skill was started by idle life
bool headMovedByIdle = false;
int mood = 70, energy = 80;    // 0-100, saved in flash
uint32_t lastActivity = 0;
// Sound and SD card (types here so Arduino's auto-prototypes can see them)
struct Tone {
  uint16_t f0, f1;  // start / end frequency in Hz (0 = silence), glides from f0 to f1
  uint16_t ms;
};
struct SoundDef {
  const char *name;
  const Tone *tones;
  uint8_t count;
  const char *face;  // face shown while the app plays this sound (nullptr = keep the face)
};
volatile uint8_t mouthOpen = 0;  // 0 = no sound; 1-10 = how far the mouth opens right now
bool soundFx = true;             // reactions make sounds (Preferences "sound" / "fx")
volatile uint8_t volume = 60;  // 0-100, saved in Preferences "sound"
enum SdState : uint8_t { SD_NONE, SD_OK, SD_UNREADABLE, SD_BUSY };
volatile SdState sdState = SD_NONE;
volatile bool statusDirty = false;  // set by background tasks: broadcast status from loop()
const char *sdStateText() {
  switch (sdState) {
    case SD_OK: return "ok";
    case SD_UNREADABLE: return "unreadable";
    case SD_BUSY: return "busy";
    default: return "none";
  }
}
bool aliveDirty = false;       // mood/energy changed: tell the app, save later
bool moodBarsDirty = false;    // mood/energy bars need redrawing
bool gazeNudged = false;       // idle life moved the eyes

// Latest status from the movement board.
char mvState[12] = "idle";
char mvSkill[33] = "";
bool mvButton = false;
JsonDocument mvAngles;  // {joint: angle}
char mvFw[24] = "?";
JsonDocument mvJoints;  // ["head", ...]
uint32_t mvLastHeard = 0;
bool mvEverHeard = false;

int clientCount = 0;
uint32_t appLastHeard = 0, lastLinkPing = 0, lastHelloTry = 0;

struct Pending {
  bool used;
  uint32_t linkId;
  uint8_t client;
  int32_t appId;
  uint32_t sentAt;
};
Pending pending[MAX_PENDING];
uint32_t nextLinkId = 1;

char linkBuf[MAX_LINE];
size_t linkLen = 0;
bool linkOverflow = false;

bool displayDirty = true;

// ---------------- Helpers ----------------
static float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
bool movementOk() { return mvEverHeard && millis() - mvLastHeard < MOVEMENT_LOST_MS; }
// Which face to show. Priority: reaction > sleep > display test > playing > mode.
const char *currentEyes() {
  if (reactEyes[0] && (int32_t)(millis() - reactUntil) < 0) return reactEyes;
  if (asleep) return "sleepy";
  if (eyesOverride[0]) return eyesOverride;
  if (strcmp(mvState, "playing") == 0 && !idlePlaying) return "focused";
  return modeEyes;
}

void sendJson(uint8_t num, JsonDocument &doc) {
  String out;
  serializeJson(doc, out);
  ws.sendTXT(num, out);
}

void broadcastJson(JsonDocument &doc) {
  if (clientCount == 0) return;
  String out;
  serializeJson(doc, out);
  ws.broadcastTXT(out);
}

void sendLink(JsonDocument &doc) {
  serializeJson(doc, Link);
  Link.print('\n');
}

void sendLinkType(const char *type) {
  JsonDocument d;
  d["type"] = type;
  sendLink(d);
}

void ackApp(uint8_t num, int32_t appId, const char *error) {
  JsonDocument doc;
  doc["type"] = "ack";
  doc["id"] = appId;
  doc["ok"] = (error == nullptr);
  if (error) doc["error"] = error;
  sendJson(num, doc);
}

void fillStatus(JsonDocument &doc) {
  doc["type"] = "status";
  doc["state"] = mvState;
  doc["mode"] = modeId;
  if (mvSkill[0]) doc["skill"] = mvSkill;
  else doc["skill"] = nullptr;
  doc["angles"] = mvAngles.as<JsonObjectConst>();
  doc["estop_button"] = mvButton;
  doc["movement_ok"] = movementOk();
  doc["eyes"] = currentEyes();
  doc["mood"] = mood;
  doc["energy"] = energy;
  doc["asleep"] = asleep;
  doc["idle_life"] = idleLife;
  doc["volume"] = volume;
  doc["sound_fx"] = soundFx;
  doc["sd"] = HAS_SOUND_SD ? sdStateText() : "none";
}

void sendStatus(uint8_t num) {
  JsonDocument doc;
  fillStatus(doc);
  sendJson(num, doc);
}

void broadcastStatus() {
  JsonDocument doc;
  fillStatus(doc);
  broadcastJson(doc);
}

// ---------------- Storage ----------------
bool validPath(const char *p) {
  if (!p) return false;
  size_t n = strlen(p);
  if (n < 8 || n > 63) return false;
  const char *prefixes[] = {"/modes/", "/skills/", "/training/", "/config/"};
  const char *rest = nullptr;
  for (const char *pre : prefixes)
    if (strncmp(p, pre, strlen(pre)) == 0) rest = p + strlen(pre);
  if (!rest) return false;
  size_t rn = strlen(rest);
  if (rn < 6 || strcmp(rest + rn - 5, ".json") != 0) return false;
  for (size_t i = 0; i < rn - 5; i++) {
    char c = rest[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  }
  return true;
}

bool readJsonFile(const char *path, JsonDocument &doc) {
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  DeserializationError err = deserializeJson(doc, f);
  f.close();
  return !err;
}

void listDir(const char *dir, JsonArray out) {
  File d = LittleFS.open(dir);
  if (!d || !d.isDirectory()) return;
  File f = d.openNextFile();
  while (f) {
    if (!f.isDirectory()) {
      JsonObject o = out.add<JsonObject>();
      o["path"] = String(dir) + "/" + f.name();
      o["size"] = f.size();
    }
    f = d.openNextFile();
  }
}

void sendSpeedToMovement() {
  JsonDocument d;
  d["type"] = "set_speed";
  d["pct"] = modeSpeedPct;
  sendLink(d);
}

// "#RRGGBB" -> RGB565. Without a colour, friendly = cyan, gaming = orange, others = white.
uint16_t parseColor(const char *hex, const char *id) {
  if (hex && hex[0] == '#' && strlen(hex) == 7) {
    uint32_t v = strtoul(hex + 1, nullptr, 16);
    uint8_t r = v >> 16, g = (v >> 8) & 0xFF, b = v & 0xFF;
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
  }
  if (strcmp(id, "friendly") == 0) return 0x07FF;  // cyan
  if (strcmp(id, "gaming") == 0) return 0xFC00;    // orange
  return 0xFFFF;
}

bool loadMode(const char *id) {
  char path[64];
  snprintf(path, sizeof(path), "/modes/%s.json", id);
  JsonDocument doc;
  if (!validPath(path) || !readJsonFile(path, doc)) return false;
  strlcpy(modeId, id, sizeof(modeId));
  modeSpeedPct = clampf(doc["limits"]["max_speed_pct"] | 60.0f, 1, 100);
  strlcpy(modeEyes, doc["display"]["eyes"] | "happy", sizeof(modeEyes));
  strlcpy(modeIdleSkill, doc["idle_skill"] | "", sizeof(modeIdleSkill));
  modeColor = parseColor(doc["display"]["color"] | "", id);
  eyesOverride[0] = 0;
  JsonArrayConst list = doc["allowed_skills"].as<JsonArrayConst>();
  if (list.isNull()) allowedCount = -1;
  else {
    allowedCount = 0;
    for (JsonVariantConst v : list) {
      const char *s = v.as<const char *>();
      if (s && allowedCount < MAX_ALLOWED) strlcpy(allowed[allowedCount++], s, 33);
    }
  }
  sendSpeedToMovement();
  displayDirty = true;
  return true;
}

bool skillAllowed(const char *id) {
  if (allowedCount < 0) return true;
  for (int i = 0; i < allowedCount; i++)
    if (strcmp(allowed[i], id) == 0) return true;
  return false;
}

// Send the stored profile to the movement board. Returns the link id (0 = none).
uint32_t pushProfile(bool withId) {
  JsonDocument prof;
  if (!readJsonFile("/config/mech_profile.json", prof)) return 0;
  JsonDocument d;
  d["type"] = "set_profile";
  d["profile"] = prof.as<JsonVariantConst>();
  uint32_t lid = 0;
  if (withId) {
    lid = nextLinkId++;
    d["id"] = lid;
  }
  sendLink(d);
  return lid;
}

// ---------------- Forwarding to the movement board ----------------
bool addPending(uint32_t linkId, uint8_t client, int32_t appId) {
  for (auto &p : pending) {
    if (!p.used) {
      p = Pending{true, linkId, client, appId, millis()};
      return true;
    }
  }
  return false;
}

// Forward an app message. Replies to the app when the movement board acks.
void forward(uint8_t num, JsonDocument &msg) {
  JsonVariantConst appIdV = msg["id"];
  bool hasId = !appIdV.isNull();
  int32_t appId = appIdV | 0;
  if (!movementOk() && hasId) {
    // Still send it (the board may be booting), but tell the app straight away.
    msg.remove("id");
    sendLink(msg);
    ackApp(num, appId, "movement board not answering (check UART wires TX->RX, GND)");
    return;
  }
  if (hasId) {
    uint32_t lid = nextLinkId++;
    msg["id"] = lid;
    if (!addPending(lid, num, appId)) {
      ackApp(num, appId, "busy, try again");
      return;
    }
  }
  sendLink(msg);
}

void checkPendingTimeouts() {
  for (auto &p : pending) {
    if (p.used && millis() - p.sentAt > LINK_TIMEOUT_MS) {
      p.used = false;
      ackApp(p.client, p.appId, "movement board did not answer");
    }
  }
}


// ---------------- Wi-Fi (saved in flash, changeable without re-uploading) ----------------
Preferences prefs;
WebServer portal(80);
DNSServer dns;
bool setupMode = false;  // hotspot + setup page are running
uint32_t restartAt = 0;  // when > 0: restart at this millis()
uint32_t bootDownSince = 0;
uint32_t lastSetupRetry = 0;
uint32_t bootSetupUntil = 0;
// Wi-Fi scan for the app (runs in the background; the ack goes out when it finishes)
int scanClient = -1;
int32_t scanAppId = 0;
uint32_t scanStarted = 0;  // > 0 during the boot setup window (QR shown, saved Wi-Fi joining in the background)
char wifiSsid[33] = "";
char wifiPass[65] = "";

void loadWifiCreds() {
  prefs.begin("wifi", false);
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  prefs.end();
  if (ssid.length() == 0) {  // nothing saved yet: use wifi_config.h if present
    ssid = WIFI_SSID;
    pass = WIFI_PASS;
  }
  strlcpy(wifiSsid, ssid.c_str(), sizeof(wifiSsid));
  strlcpy(wifiPass, pass.c_str(), sizeof(wifiPass));
}

// Returns nullptr on success, or what is wrong.
const char *saveWifiCreds(const char *ssid, const char *pass) {
  if (!ssid || !ssid[0] || strlen(ssid) > 32) return "Wi-Fi name must be 1-32 characters";
  if (!pass) pass = "";
  size_t pl = strlen(pass);
  if (pl > 63 || (pl > 0 && pl < 8)) return "password must be 8-63 characters (or empty for an open network)";
  prefs.begin("wifi", false);
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.end();
  strlcpy(wifiSsid, ssid, sizeof(wifiSsid));
  strlcpy(wifiPass, pass, sizeof(wifiPass));
  Serial.printf("Saved Wi-Fi \"%s\"\n", ssid);
  return nullptr;
}

void clearWifiCreds() {
  prefs.begin("wifi", false);
  prefs.clear();
  prefs.end();
  Serial.println("Forgot saved Wi-Fi");
}

void saveAlive();
void scheduleRestart(uint32_t inMs) {
  saveAlive();
  sendLinkType("stop");  // never restart in the middle of a move
  restartAt = millis() + inMs;
}

String htmlEscape(const String &in) {
  String out;
  for (size_t i = 0; i < in.length(); i++) {
    char c = in[i];
    if (c == '<') out += "&lt;";
    else if (c == '>') out += "&gt;";
    else if (c == '&') out += "&amp;";
    else if (c == '"') out += "&quot;";
    else if (c == '\'') out += "&#39;";
    else out += c;
  }
  return out;
}

const char *PAGE_HEAD =
    "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>MechaKin Wi-Fi</title><style>body{font-family:sans-serif;max-width:420px;margin:20px auto;padding:0 16px;color:#1b2233}"
    "h1{font-size:22px}button,input{font-size:17px;padding:10px;width:100%;box-sizing:border-box;margin:4px 0;border-radius:8px;"
    "border:1px solid #ccd}select{font-size:17px;padding:10px;width:100%;box-sizing:border-box;margin:4px 0 10px;border-radius:8px;border:1px solid #ccd;background:#fff}label{display:block;margin-top:6px}label small{font-weight:bold}.net{background:#eef2fb;text-align:left}.go{background:#3b5bdb;color:#fff;border:0;font-weight:bold}"
    "small{color:#667}</style></head><body><h1>MechaKin Wi-Fi setup</h1>";

void portalRoot() {
  String page = PAGE_HEAD;
  page += "<p>Choose your Wi-Fi and enter its password. The robot saves it and restarts.</p>";
  int n = WiFi.scanNetworks();  // results come strongest first
  page += "<form method='POST' action='/save'><label><small>Wi-Fi network (2.4 GHz)</small></label>"
          "<select id='sel' name='ssid' onchange='pick()'>";
  int shown = 0;
  for (int i = 0; i < n; i++) {
    String name = WiFi.SSID(i);
    if (name.length() == 0) continue;
    bool dup = false;
    for (int k = 0; k < i; k++)
      if (WiFi.SSID(k) == name) dup = true;
    if (dup) continue;
    int rssi = WiFi.RSSI(i);
    const char *bars = rssi >= -55 ? "▂▄▆█" : rssi >= -67 ? "▂▄▆" : rssi >= -75 ? "▂▄" : "▂";
    bool open = WiFi.encryptionType(i) == WIFI_AUTH_OPEN;
    String esc = htmlEscape(name);
    page += "<option value=\"" + esc + "\" data-open='" + (open ? "1" : "0") + "'" + (name == wifiSsid ? " selected" : "") + ">" + esc + "  " +
            bars + (open ? "  (open)" : "  \U0001F512") + "</option>";
    shown++;
  }
  WiFi.scanDelete();
  page += String("<option value=''") + (shown == 0 ? " selected" : "") + ">Other / hidden network…</option></select>";
  page += "<input id='s' name='ssid_other' placeholder='Wi-Fi name' maxlength='32' style='display:none'>"
          "<label><small>Password</small></label>"
          "<input id='p' name='pass' type='password' placeholder='Password' maxlength='63' autofocus>"
          "<label style='display:block;margin:2px 0 8px'><input type='checkbox' style='width:auto' "
          "onclick=\"document.getElementById('p').type=this.checked?'text':'password'\"> Show password</label>"
          "<p id='op' style='display:none'><small>Open network: no password needed.</small></p>"
          "<button class='go' type='submit'>Save and restart</button></form>"
          "<p><a href='/'>Scan again</a> &middot; <small>Network missing? It may be 5 GHz only or too far away.</small></p>"
          "<script>function pick(){var s=document.getElementById('sel'),o=s.options[s.selectedIndex],"
          "other=s.value==='',open=o.dataset.open==='1';"
          "document.getElementById('s').style.display=other?'block':'none';"
          "document.getElementById('s').required=other;"
          "document.getElementById('p').style.display=open?'none':'block';"
          "document.getElementById('op').style.display=open?'block':'none';"
          "if(open)document.getElementById('p').value='';}pick();</script>"
          "</body></html>";
  portal.send(200, "text/html", page);
}

void portalSave() {
  String ssid = portal.arg("ssid");
  if (ssid.length() == 0) ssid = portal.arg("ssid_other");  // "Other / hidden network"
  ssid.trim();
  String pass = portal.arg("pass");
  const char *err = saveWifiCreds(ssid.c_str(), pass.c_str());
  String page = PAGE_HEAD;
  if (err) {
    page += "<p style='color:#c00'>" + htmlEscape(err) + "</p><p><a href='/'>Back</a></p></body></html>";
    portal.send(400, "text/html", page);
    return;
  }
  page += "<p>Saved <b>" + htmlEscape(ssid) + "</b>. The robot is restarting and joining it.</p>"
          "<p>Now connect your phone back to that Wi-Fi. The robot's new IP appears on its display; type it in the app.</p>"
          "<p><small>If the robot can't join (wrong password?), this hotspot comes back in about 15 seconds.</small></p></body></html>";
  portal.send(200, "text/html", page);
  scheduleRestart(2000);
}

void portalRedirect() {  // captive portal: send every unknown URL to the setup page
  portal.sendHeader("Location", "http://192.168.4.1/", true);
  portal.send(302, "text/plain", "");
}

void startSetupMode() {
  setupMode = true;
  WiFi.mode(WIFI_AP_STA);  // AP for the setup page, STA so we can scan and retry
  WiFi.softAP(AP_SSID, AP_PASS);
  dns.start(53, "*", WiFi.softAPIP());
  portal.on("/", HTTP_GET, portalRoot);
  portal.on("/save", HTTP_POST, portalSave);
  portal.onNotFound(portalRedirect);
  portal.begin();
  lastSetupRetry = millis();
  ipText = "Wi-Fi setup";
  Serial.printf("Wi-Fi setup mode: join hotspot %s (password %s), open http://192.168.4.1\n", AP_SSID, AP_PASS);
  Serial.printf("The app also works on the hotspot: IP 192.168.4.1 port %d\n", WS_PORT);
}

bool joinWifi(uint32_t timeoutMs) {
  if (!wifiSsid[0]) return false;
  WiFi.begin(wifiSsid, wifiPass);
  Serial.printf("Joining Wi-Fi \"%s\"", wifiSsid);
  uint32_t t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) {
    delay(300);
    Serial.print('.');
  }
  Serial.println();
  return WiFi.status() == WL_CONNECTED;
}

// Every power-on/restart: show the setup QR and hotspot for BOOT_SETUP_MS, so the Wi-Fi can
// always be changed, while the saved Wi-Fi is joined in the background. When the window ends
// with nobody on the hotspot: carry on with the saved Wi-Fi if it joined, else stay in setup.
void startWifi() {
  loadWifiCreds();
  WiFi.setAutoReconnect(true);  // ride out short router outages
  startSetupMode();
  bootSetupUntil = millis() + BOOT_SETUP_MS;
  if (wifiSsid[0]) {
    WiFi.begin(wifiSsid, wifiPass);
    Serial.printf("Joining Wi-Fi \"%s\" in the background, setup QR shown for %d s\n", wifiSsid, BOOT_SETUP_MS / 1000);
  } else {
    Serial.println("No Wi-Fi saved yet");
  }
}

void endSetupMode() {
  dns.stop();
  portal.stop();
  WiFi.softAPdisconnect(true);  // hotspot off, stays connected to the home Wi-Fi
  setupMode = false;
  ipText = WiFi.localIP().toString();
  displayDirty = true;
  Serial.printf("Connected. Robot IP: %s  port %d\n", ipText.c_str(), WS_PORT);
}

// Answer a pending app Wi-Fi scan when it finishes: networks sorted by signal, no duplicates.
void scanLoop() {
  if (scanClient < 0) return;
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING && millis() - scanStarted < 15000) return;
  JsonDocument ack;
  ack["type"] = "ack";
  ack["id"] = scanAppId;
  ack["ok"] = n >= 0;
  if (n < 0) ack["error"] = "Wi-Fi scan failed, try again";
  JsonArray nets = ack["networks"].to<JsonArray>();
  for (int i = 0; i < n; i++) {
    String name = WiFi.SSID(i);
    if (name.length() == 0) continue;
    bool seen = false;
    for (JsonObject o : nets)
      if (name == (const char *)o["ssid"]) seen = true;
    if (seen) continue;  // results come strongest first
    JsonObject o = nets.add<JsonObject>();
    o["ssid"] = name;
    o["rssi"] = WiFi.RSSI(i);
    o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
    o["channel"] = WiFi.channel(i);
  }
  WiFi.scanDelete();
  sendJson((uint8_t)scanClient, ack);
  scanClient = -1;
}

void wifiLoop() {
  uint32_t now = millis();
  scanLoop();
  if (setupMode) {
    dns.processNextRequest();
    portal.handleClient();
    // The first join after power-on often fails at once (the router ignores the first try):
    // during the window, start it again every 12 s until it works.
    static uint32_t lastBegin = 0;
    if (bootSetupUntil && wifiSsid[0] && WiFi.status() != WL_CONNECTED && now - lastBegin > 12000) {
      if (lastBegin) {
        Serial.println("Saved Wi-Fi not joined yet, trying again");
        WiFi.disconnect();
        WiFi.begin(wifiSsid, wifiPass);
      }
      lastBegin = now;
    }
    static bool reported = false;
    if (bootSetupUntil && !reported && WiFi.status() == WL_CONNECTED) {
      reported = true;
      Serial.printf("Saved Wi-Fi joined (IP %s), hotspot stays on until the setup window ends\n", WiFi.localIP().toString().c_str());
    }
    if (bootSetupUntil && (int32_t)(now - bootSetupUntil) >= 0) {
      // Someone is on the hotspot (setting up): keep the window open a little longer.
      if (WiFi.softAPgetStationNum() > 0 || restartAt) bootSetupUntil = now + 5000;
      else {
        bootSetupUntil = 0;
        lastSetupRetry = now;
        if (WiFi.status() == WL_CONNECTED) endSetupMode();
        else Serial.println(wifiSsid[0] ? "Could not join the saved Wi-Fi, staying in setup mode" : "Staying in setup mode");
      }
    }
    // The router may just have been slow to start: retry the saved network now and then,
    // but only while nobody is using the hotspot (retrying disturbs the hotspot briefly).
    if (!bootSetupUntil && wifiSsid[0] && !restartAt && WiFi.softAPgetStationNum() == 0 && now - lastSetupRetry > SETUP_RETRY_MS) {
      lastSetupRetry = now;
      Serial.println("Retrying saved Wi-Fi");
      if (joinWifi(8000)) endSetupMode();  // no restart: that would show the boot setup window again
      lastSetupRetry = millis();
    }
  }
  // Hold BOOT for 3 s: forget the saved Wi-Fi and restart into setup mode.
  if (digitalRead(PIN_WIFI_RESET) == LOW) {
    if (!bootDownSince) bootDownSince = now ? now : 1;
    else if (now - bootDownSince > WIFI_RESET_HOLD_MS && !restartAt) {
      clearWifiCreds();
      wifiSsid[0] = 0;
      ipText = "Wi-Fi forgotten";
      displayDirty = true;
      scheduleRestart(1000);
    }
  } else {
    bootDownSince = 0;
  }
  if (restartAt && (int32_t)(now - restartAt) >= 0) {
    Serial.println("Restarting");
    Serial.flush();
    ESP.restart();
  }
}

// ---------------- Display ----------------
#if USE_DISPLAY
// Landscape 160x128: top line y 0-9, face y 10-101, status bar y 104-127.
#define EYE_L_X 50
#define EYE_R_X 110
#define EYE_Y 42
#define SCLERA_R 19
#define MOUTH_X 80
#define MOUTH_Y 82

int gazeX = 0, gazeY = 0;  // where the pupils look
bool blinkClosed = false;
uint32_t nextBlinkAt = 0, nextGazeAt = 0;
bool lastWasEstop = false;
bool lastWasSetup = false;
uint8_t setupPage = 0;
uint32_t nextSetupPageAt = 0;

bool hasPupils(const char *style) {
  return strcmp(style, "happy") != 0 && strcmp(style, "sleepy") != 0 && strcmp(style, "yawn") != 0;
}

// Thick curve through the mouth: depth > 0 smiles, depth < 0 frowns.
void drawCurve(int cx, int cy, int halfW, int depth, uint16_t c) {
  for (int x = -halfW; x <= halfW; x++) {
    float t = (float)x / halfW;
    int y = cy + (int)roundf(depth * (1.0f - t * t)) - depth / 2;
    tft.fillCircle(cx + x, y, 2, c);
  }
}

void drawEye(int cx, int cy, const char *style, bool closed, bool left) {
  uint16_t c = modeColor;
  tft.fillRect(cx - 25, cy - 25, 50, 50, ST77XX_BLACK);
  if (closed || strcmp(style, "sleepy") == 0 || strcmp(style, "yawn") == 0) {
    tft.fillRoundRect(cx - 18, cy - 2, 36, 5, 2, c);
    return;
  }
  if (strcmp(style, "surprised") == 0) {  // wide eyes, tiny pupils
    tft.fillCircle(cx, cy, SCLERA_R + 2, ST77XX_WHITE);
    tft.fillCircle(cx + gazeX / 2, cy + gazeY / 2, 6, c);
    tft.fillCircle(cx + gazeX / 2, cy + gazeY / 2, 3, ST77XX_BLACK);
    return;
  }
  if (strcmp(style, "happy") == 0) {  // ^ ^ crescents
    tft.fillCircle(cx, cy + 8, 20, c);
    tft.fillCircle(cx, cy + 18, 21, ST77XX_BLACK);
    return;
  }
  int gx = gazeX, gy = gazeY;
  if (strcmp(style, "focused") == 0) {
    gy = constrain(gy, -1, 3);
    tft.fillRoundRect(cx - 21, cy - 10, 42, 22, 10, ST77XX_WHITE);
    tft.fillCircle(cx + gx, cy + 1 + gy, 8, c);
    tft.fillCircle(cx + gx, cy + 1 + gy, 4, ST77XX_BLACK);
    tft.fillCircle(cx + gx - 3, cy - 2 + gy, 2, ST77XX_WHITE);
    // angry-ish brow: cut the inner top corner, then draw the brow line
    if (left) tft.fillTriangle(cx - 24, cy - 13, cx + 24, cy - 13, cx + 24, cy + 1, ST77XX_BLACK);
    else tft.fillTriangle(cx - 24, cy - 13, cx + 24, cy - 13, cx - 24, cy + 1, ST77XX_BLACK);
    for (int k = 0; k < 3; k++) {
      if (left) tft.drawLine(cx - 22, cy - 14 + k, cx + 22, cy + 1 + k, c);
      else tft.drawLine(cx - 22, cy + 1 + k, cx + 22, cy - 14 + k, c);
    }
    return;
  }
  // normal and sad: round white eye with iris, pupil and a shine
  if (strcmp(style, "sad") == 0) gy = 6;
  tft.fillCircle(cx, cy, SCLERA_R, ST77XX_WHITE);
  tft.fillCircle(cx + gx, cy + gy, 9, c);
  tft.fillCircle(cx + gx, cy + gy, 4, ST77XX_BLACK);
  tft.fillCircle(cx + gx - 3, cy + gy - 3, 2, ST77XX_WHITE);
  if (strcmp(style, "sad") == 0) {  // droopy outer lids
    if (left) tft.fillTriangle(cx - 22, cy - 22, cx + 22, cy - 22, cx - 22, cy - 2, ST77XX_BLACK);
    else tft.fillTriangle(cx - 22, cy - 22, cx + 22, cy - 22, cx + 22, cy - 2, ST77XX_BLACK);
  }
}

void drawMouth(const char *style) {
  uint16_t c = modeColor;
  tft.fillRect(MOUTH_X - 30, MOUTH_Y - 14, 60, 30, ST77XX_BLACK);
  if (strcmp(style, "happy") == 0) {  // open grin
    tft.fillCircle(MOUTH_X, MOUTH_Y - 4, 14, c);
    tft.fillRect(MOUTH_X - 15, MOUTH_Y - 19, 30, 15, ST77XX_BLACK);
    tft.fillCircle(MOUTH_X, MOUTH_Y + 6, 5, ST77XX_RED);  // tongue
  } else if (strcmp(style, "focused") == 0) {
    tft.fillRoundRect(MOUTH_X - 13, MOUTH_Y, 26, 4, 2, c);
  } else if (strcmp(style, "sad") == 0) {
    drawCurve(MOUTH_X, MOUTH_Y, 13, -7, c);
  } else if (strcmp(style, "sleepy") == 0) {
    tft.fillCircle(MOUTH_X, MOUTH_Y, 6, c);
    tft.fillCircle(MOUTH_X, MOUTH_Y, 3, ST77XX_BLACK);
  } else if (strcmp(style, "yawn") == 0) {  // big open yawn
    tft.fillRoundRect(MOUTH_X - 10, MOUTH_Y - 12, 20, 26, 10, c);
    tft.fillRoundRect(MOUTH_X - 6, MOUTH_Y - 8, 12, 18, 6, ST77XX_BLACK);
  } else if (strcmp(style, "surprised") == 0) {
    tft.fillCircle(MOUTH_X, MOUTH_Y, 7, c);
    tft.fillCircle(MOUTH_X, MOUTH_Y, 4, ST77XX_BLACK);
  } else {  // normal: gentle smile
    drawCurve(MOUTH_X, MOUTH_Y, 15, 7, c);
  }
}

// Mouth while a sound plays: an open oval that follows the sound (bigger = higher note).
void drawTalkMouth(uint8_t level) {
  uint16_t c = modeColor;
  tft.fillRect(MOUTH_X - 30, MOUTH_Y - 14, 60, 30, ST77XX_BLACK);
  int h = 4 + level * 2, w = 18 + level;
  tft.fillRoundRect(MOUTH_X - w / 2, MOUTH_Y - h / 2, w, h, min(h / 2, 9), c);
  if (h > 9) tft.fillRoundRect(MOUTH_X - w / 2 + 3, MOUTH_Y - h / 2 + 3, w - 6, h - 6, min((h - 6) / 2, 7), ST77XX_BLACK);
}

void drawMouthNow() {
  if (mouthOpen) drawTalkMouth(mouthOpen);
  else drawMouth(currentEyes());
}

void drawEyes(bool closed) {
  drawEye(EYE_L_X, EYE_Y, currentEyes(), closed, true);
  drawEye(EYE_R_X, EYE_Y, currentEyes(), closed, false);
}

void drawFace() {
  tft.fillRect(0, 10, 160, 92, ST77XX_BLACK);
  drawEyes(blinkClosed);
  drawMouthNow();
  if (asleep && strcmp(currentEyes(), "sleepy") == 0) {  // z Z
    tft.setTextColor(modeColor);
    tft.setTextSize(1);
    tft.setCursor(138, 22);
    tft.print("z");
    tft.setTextSize(2);
    tft.setCursor(144, 8 + 4);
    tft.print("Z");
    tft.setTextSize(1);
  }
}

// Small heart + bar (mood) and lightning + bar (energy) in the top line.
void drawMoodBars() {
  int x = 92;
  tft.fillRect(x, 0, 160 - x, 10, ST77XX_BLACK);
  // heart
  tft.fillCircle(x + 3, 3, 2, ST77XX_RED);
  tft.fillCircle(x + 7, 3, 2, ST77XX_RED);
  tft.fillTriangle(x + 1, 4, x + 9, 4, x + 5, 8, ST77XX_RED);
  tft.drawRect(x + 12, 2, 22, 6, 0x7BEF);
  tft.fillRect(x + 13, 3, (20 * mood) / 100, 4, ST77XX_RED);
  // lightning
  int bx = x + 38;
  tft.fillTriangle(bx + 4, 0, bx + 1, 5, bx + 4, 5, ST77XX_YELLOW);
  tft.fillTriangle(bx + 3, 4, bx + 6, 4, bx + 2, 9, ST77XX_YELLOW);
  tft.drawRect(bx + 8, 2, 22, 6, 0x7BEF);
  tft.fillRect(bx + 9, 3, (20 * energy) / 100, 4, ST77XX_YELLOW);
}

void drawStatusBar() {
  tft.fillRect(0, 0, 160, 10, ST77XX_BLACK);
  tft.fillRect(0, 104, 160, 24, ST77XX_BLACK);
  tft.setTextSize(1);
  if (bannerText[0] && (int32_t)(millis() - bannerUntil) < 0) {
    tft.setTextColor(ST77XX_YELLOW);
    tft.setCursor(2, 1);
    tft.print(bannerText);
  } else if (strcmp(mvState, "playing") == 0 && mvSkill[0] && !idlePlaying) {
    tft.setTextColor(ST77XX_GREEN);
    tft.setCursor(2, 1);
    tft.print("> ");
    tft.print(mvSkill);
  }
  drawMoodBars();
  tft.setTextColor(ST77XX_WHITE);
  tft.setCursor(2, 106);
  if (restartAt) {
    tft.setTextColor(ST77XX_YELLOW);
    tft.print(ipText);
    tft.setCursor(2, 117);
    tft.print("restarting...");
    return;
  }
  tft.print(ipText);
  tft.setCursor(2, 117);
  if (!movementOk()) {
    tft.setTextColor(ST77XX_YELLOW);
    tft.print("no movement link");
  } else {
    tft.setTextColor(modeColor);
    tft.print(modeId);
    tft.setTextColor(ST77XX_WHITE);
    tft.print(" | ");
    tft.print(asleep ? "asleep" : mvState);
    tft.print(clientCount > 0 ? " | app" : "");
  }
}

// One QR code on a white box (with the 2-module quiet zone phones need).
void drawQR(const uint8_t *data, uint8_t n, int x, int y, int scale) {
  int box = (n + 4) * scale;
  tft.fillRect(x, y, box, box, ST77XX_WHITE);
  int rowBytes = (n + 7) / 8;
  for (int r = 0; r < n; r++)
    for (int col = 0; col < n; col++)
      if (data[r * rowBytes + col / 8] & (0x80 >> (col % 8)))
        tft.fillRect(x + (col + 2) * scale, y + (r + 2) * scale, scale, scale, ST77XX_BLACK);
}

void printLines(int x, int y, const char *const *lines, int count) {
  for (int i = 0; i < count; i++) {
    tft.setCursor(x, y + i * 11);
    tft.print(lines[i]);
  }
}

// Setup mode: two pages, switching every 7 s. 1 = join the hotspot, 2 = open the setup page.
void drawSetupScreen() {
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextWrap(false);
  tft.setTextSize(1);
  tft.setCursor(2, 1);
  if (setupPage == 0) {
    tft.setTextColor(ST77XX_YELLOW);
    tft.print("1/2 Join robot Wi-Fi");
    drawQR(QR_WIFI, QR_WIFI_SIZE, 1, 12, 3);  // 99 px
    static const char *const right[] = {"Open the", "phone", "camera", "and scan", "this code"};
    tft.setTextColor(ST77XX_WHITE);
    printLines(104, 26, right, 5);
    tft.setCursor(2, 117);
    tft.setTextColor(ST77XX_CYAN);
    tft.print(AP_SSID " / " AP_PASS);
  } else {
    tft.setTextColor(ST77XX_YELLOW);
    tft.print("2/2 Open setup page");
    drawQR(QR_URL, QR_URL_SIZE, 1, 12, 3);  // 87 px
    static const char *const right[] = {"Then scan", "this to", "pick your", "home", "Wi-Fi"};
    tft.setTextColor(ST77XX_WHITE);
    printLines(96, 26, right, 5);
    tft.setCursor(2, 117);
    tft.setTextColor(ST77XX_CYAN);
    tft.print("or open 192.168.4.1");
  }
}

// Idle life turns the head: make the eyes look the same way for a while.
void lookTowards(int gx, uint32_t holdMs) {
  gazeX = constrain(gx, -6, 6);
  gazeY = 0;
  nextGazeAt = millis() + holdMs;
  gazeNudged = true;
}

void displayInit() {
  SPI.begin(TFT_SCK, -1, TFT_MOSI, TFT_CS);
  tft.initR(TFT_TAB);
  tft.setRotation(1);  // landscape 160x128
  tft.setTextWrap(false);
  tft.fillScreen(ST77XX_BLACK);
  tft.setTextColor(ST77XX_WHITE);
  tft.setTextSize(2);
  tft.setCursor(32, 56);
  tft.print("MechaKin");
  nextBlinkAt = millis() + 3000;
}

void displayLoop() {
  uint32_t now = millis();
  bool estop = strcmp(mvState, "estop") == 0;
  if (estop) {
    if (!lastWasEstop || displayDirty) {
      tft.fillScreen(ST77XX_RED);
      tft.setTextColor(ST77XX_WHITE);
      tft.setTextSize(4);
      tft.setCursor(32, 36);
      tft.print("STOP");
      tft.setTextSize(1);
      tft.setCursor(12, 90);
      tft.print(mvButton ? "release the button" : "release it in the app");
    }
    lastWasEstop = true;
    displayDirty = false;
    return;
  }
  if (lastWasEstop) {
    lastWasEstop = false;
    lastWasSetup = false;
    tft.fillScreen(ST77XX_BLACK);
    displayDirty = true;
  }

  if (setupMode && !restartAt) {
    if (!lastWasSetup || now >= nextSetupPageAt) {
      if (lastWasSetup) setupPage ^= 1;
      lastWasSetup = true;
      nextSetupPageAt = now + 7000;
      drawSetupScreen();
    }
    // Boot setup window: seconds left in the top-right corner, then the face comes back.
    static uint32_t lastSecs = 0;
    uint32_t secs = bootSetupUntil ? (bootSetupUntil - now + 999) / 1000 : 0;
    if (secs != lastSecs) {
      lastSecs = secs;
      tft.fillRect(134, 0, 26, 10, ST77XX_BLACK);
      if (secs) {
        tft.setTextSize(1);
        tft.setTextColor(WiFi.status() == WL_CONNECTED ? ST77XX_GREEN : ST77XX_WHITE);
        tft.setCursor(136, 1);
        tft.printf("%lus", (unsigned long)secs);
      }
    }
    displayDirty = false;
    return;
  }
  if (lastWasSetup) {
    lastWasSetup = false;
    tft.fillScreen(ST77XX_BLACK);
    displayDirty = true;
  }

  bool eyesChanged = false;
  static char drawnEyes[16] = "";
  if (strcmp(drawnEyes, currentEyes()) != 0) {  // reaction started/ended, fell asleep, ...
    strlcpy(drawnEyes, currentEyes(), sizeof(drawnEyes));
    displayDirty = true;
  }
  static bool bannerShown = false;
  bool bannerNow = bannerText[0] && (int32_t)(now - bannerUntil) < 0;
  if (bannerNow != bannerShown) {
    bannerShown = bannerNow;
    displayDirty = true;
  }
  if (moodBarsDirty && !displayDirty) drawMoodBars();
  moodBarsDirty = false;
  if (gazeNudged) {
    gazeNudged = false;
    if (!blinkClosed && hasPupils(currentEyes())) eyesChanged = true;
  }

  if (asleep) nextBlinkAt = now + 1000;  // eyes stay closed while asleep
  if (now >= nextBlinkAt) {
    blinkClosed = !blinkClosed;
    nextBlinkAt = now + (blinkClosed ? 150 : 2500 + (esp_random() % 3000));
    eyesChanged = true;
  }
  if (now >= nextGazeAt && !blinkClosed && hasPupils(currentEyes())) {
    // Look somewhere new now and then; often straight ahead.
    bool centre = esp_random() % 3 == 0;
    gazeX = centre ? 0 : (int)(esp_random() % 13) - 6;
    gazeY = centre ? 0 : (int)(esp_random() % 9) - 4;
    nextGazeAt = now + 1500 + (esp_random() % 2500);
    eyesChanged = true;
  }
  static uint8_t drawnMouth = 0;
  bool mouthChanged = mouthOpen != drawnMouth;
  drawnMouth = mouthOpen;
  if (displayDirty) {
    drawFace();
    drawStatusBar();
  } else if (eyesChanged) {
    drawEyes(blinkClosed);
    drawMouthNow();  // happy eyes overlap the grin's corners
  } else if (mouthChanged) {
    drawMouthNow();
  }
  displayDirty = false;
}
#else
void displayInit() {}
void displayLoop() {}
void lookTowards(int gx, uint32_t holdMs) {}
#endif

// ---------------- Alive: idle life, reactions, mood & energy ----------------
// With no app connected the robot glances around (head + eyes) and plays its
// mode's idle skill now and then; with the app connected only the eyes move, so
// it never disturbs a pose being taught. Quiet for long enough: yawn, then sleep.
float headMin = 60, headMax = 120, headHome = 90;
bool headRev = false, headOk = false;
uint32_t nextGlanceAt = 0, nextIdleSkillAt = 0, yawnAt = 0, lastAliveSave = 0, lastGreet = 0;
bool aliveUnsaved = false;
int setJointCount = 0;

void loadHeadLimits() {
  headOk = false;
  JsonDocument prof;
  if (!readJsonFile("/config/mech_profile.json", prof)) {
    // No profile yet: same as the movement board's default head (30-150), kept narrow.
    headMin = 60, headMax = 120, headHome = 90, headRev = false, headOk = true;
    return;
  }
  for (JsonObjectConst j : prof["joints"].as<JsonArrayConst>()) {
    if (strcmp(j["name"] | "", "head") != 0) continue;
    if (!(j["enabled"] | true)) return;
    headMin = j["min_angle"] | 60.0f;
    headMax = j["max_angle"] | 120.0f;
    headHome = j["home_angle"] | 90.0f;
    headRev = j["reverse"] | false;
    headOk = true;
  }
}

void loadAlive() {
  prefs.begin("alive", false);
  mood = prefs.getInt("mood", 70);
  energy = prefs.getInt("energy", 80);
  idleLife = prefs.getBool("idle", true);
  prefs.end();
}

void saveAlive() {
  prefs.begin("alive", false);
  prefs.putInt("mood", mood);
  prefs.putInt("energy", energy);
  prefs.putBool("idle", idleLife);
  prefs.end();
  lastAliveSave = millis();
  aliveUnsaved = false;
}

void setMood(int m) {
  m = constrain(m, MOOD_FLOOR, 100);
  if (m != mood) mood = m, aliveDirty = true;
}

void setEnergy(int e) {
  e = constrain(e, 5, 100);
  if (e != energy) energy = e, aliveDirty = true;
}

void react(const char *eyes, uint32_t ms) {
  strlcpy(reactEyes, eyes, sizeof(reactEyes));
  reactUntil = millis() + ms;
  reactNextEyes[0] = 0;
}

void reactThen(const char *eyes, uint32_t ms, const char *next, uint32_t nextMs) {
  react(eyes, ms);
  strlcpy(reactNextEyes, next, sizeof(reactNextEyes));
  reactNextMs = nextMs;
}

void banner(const char *text, uint32_t ms) {
  strlcpy(bannerText, text, sizeof(bannerText));
  bannerUntil = millis() + ms;
}

void sendHead(float angle, float dps) {
  JsonDocument d;
  d["type"] = "set_joint";
  d["joint"] = "head";
  d["angle"] = (int)roundf(angle);
  d["dps"] = dps;
  sendLink(d);
}

void returnHeadHome() {
  if (headMovedByIdle && headOk) sendHead(headHome, IDLE_GLANCE_DPS);
  headMovedByIdle = false;
  lookTowards(0, 1500);
}

void wakeUp() {
  yawnAt = 0;
  if (!asleep) return;
  asleep = false;
  aliveDirty = true;
  reactThen("surprised", 700, "happy", 1500);
  reactSound("wake");
  Serial.println("Woke up");
}

// Something real happened (an app command, the button...): not idle any more.
void noteActivity() {
  lastActivity = millis();
  wakeUp();
}

void playIdleSkill() {
  if (!modeIdleSkill[0] || !skillAllowed(modeIdleSkill)) return;
  char path[64];
  snprintf(path, sizeof(path), "/skills/%s.json", modeIdleSkill);
  JsonDocument skill;
  if (!validPath(path) || !readJsonFile(path, skill)) return;
  JsonDocument fwd;
  fwd["type"] = "play";
  fwd["skill"] = skill.as<JsonVariantConst>();
  idlePlaying = true;
  headMovedByIdle = true;
  sendLink(fwd);
}

// The app reports what happened (training, teaching...) so the robot can react.
const char *handleReact(JsonDocument &msg) {
  const char *ev = msg["event"] | "";
  if (strcmp(ev, "trained") == 0) {
    int score = msg["score"] | 0;
    if (msg["level_up"] | false) {
      reactThen("surprised", 600, "happy", 3000);
      banner("LEVEL UP!", 3500);
      reactSound("levelup");
      setMood(mood + 8);
    } else if (score >= 60) {
      react("happy", 2500);
      reactSound("happy");
      setMood(mood + 4);
    } else {
      react("sad", 2000);
      reactSound("sad");
      setMood(mood + 1);  // practising still counts
    }
  } else if (strcmp(ev, "taught") == 0) {
    react("happy", 2500);
    banner("New move!", 2500);
    reactSound("happy");
    setMood(mood + 5);
  } else if (strcmp(ev, "confused") == 0) {
    react("surprised", 1000);
    reactSound("confused");
  } else if (msg["eyes"].is<const char *>()) {
    react(msg["eyes"] | "happy", constrain(msg["ms"] | 1500, 200, 10000));
  } else {
    return "unknown event";
  }
  displayDirty = true;
  return nullptr;
}

// Movement board status changed (called before mvState is updated).
void aliveOnMovementState(const char *newState, bool newButton) {
  if (newButton && !mvButton) noteActivity();
  bool wasPlaying = strcmp(mvState, "playing") == 0;
  bool nowPlaying = strcmp(newState, "playing") == 0;
  if (!wasPlaying && nowPlaying && !idlePlaying) setEnergy(energy - 2);
  if (wasPlaying && !nowPlaying) {
    if (idlePlaying) idlePlaying = false;
    else if (strcmp(newState, "idle") == 0) react("happy", 1500);
  }
  if (strcmp(mvState, "estop") == 0 && strcmp(newState, "idle") == 0) {
    react("surprised", 1200);
    reactSound("beep");
  }
}

void aliveLoop() {
  uint32_t now = millis();

  // follow-up expression (e.g. surprised -> happy)
  if (reactNextEyes[0] && (int32_t)(now - reactUntil) >= 0) {
    strlcpy(reactEyes, reactNextEyes, sizeof(reactEyes));
    reactUntil = now + reactNextMs;
    reactNextEyes[0] = 0;
  }

  // slow changes, every 10 s
  static uint32_t lastTick = 0;
  static uint32_t ticks = 0;
  if (now - lastTick >= 10000) {
    lastTick = now;
    ticks++;
    bool quiet = now - lastActivity > IDLE_START_MS;
    if (asleep) {
      if (ticks % 2 == 0) setEnergy(energy + 1);  // +1 per 20 s asleep
    } else if (quiet && ticks % 6 == 0) {
      setEnergy(energy + 1);  // +1 per minute resting
    }
    if (!asleep && now - lastActivity > 600000 && ticks % 60 == 0) setMood(mood - 1);  // ignored: -1 per 10 min
  }
  if (aliveDirty) {
    aliveDirty = false;
    aliveUnsaved = true;
    moodBarsDirty = true;
    broadcastStatus();
  }
  if (aliveUnsaved && now - lastAliveSave > 60000) saveAlive();

  bool canIdle = idleLife && movementOk() && !setupMode && !restartAt && strcmp(mvState, "idle") == 0 && !mvButton;
  if (!canIdle || asleep) return;
  uint32_t quietFor = now - lastActivity;

  uint32_t sleepAfter = energy < 25 ? SLEEP_AFTER_TIRED_MS : SLEEP_AFTER_MS;
  if (quietFor > sleepAfter) {
    if (!yawnAt) {
      yawnAt = now;
      react("yawn", 2500);
      reactSound("yawn");
      returnHeadHome();
    } else if (now - yawnAt > 2600) {
      yawnAt = 0;
      asleep = true;
      aliveDirty = true;
      Serial.println("Fell asleep");
    }
    return;
  }
  if (quietFor < IDLE_START_MS || clientCount > 0) return;  // app connected: only the eyes are alive

  if (headOk && now >= nextGlanceAt) {
    float range = min((float)IDLE_GLANCE_RANGE, min(headMax - headHome, headHome - headMin) - 3);
    if (range > 3) {
      bool centre = esp_random() % 3 == 0;
      float target = centre ? headHome : headHome + (float)((int)(esp_random() % (2 * (int)range + 1)) - (int)range);
      sendHead(target, IDLE_GLANCE_DPS);
      headMovedByIdle = true;
      // Head turns robot-left (bigger angle) = the face turns to the viewer's right: pupils move right.
      int sign = headRev ? -1 : 1;
      lookTowards((int)((target - headHome) * sign * 6 / range), 3000);
    }
    nextGlanceAt = now + (energy < 25 ? 8000 : 3000) + esp_random() % 5000;
  }
  if (now >= nextIdleSkillAt) {
    if (nextIdleSkillAt != 0) playIdleSkill();
    nextIdleSkillAt = now + 60000 + esp_random() % 60000;
  }
}

// ---------------- Sound (MAX98357A I2S amp) and SD card ----------------
// Sounds are made from simple tones in a background task, so the WebSocket and the
// movement link never wait for a sound to finish. The SD card has its own SPI bus
// (HSPI), separate from the display's. Long SD jobs (erase / format) also run in a task;
// while one runs, status.sd is "busy" and other SD commands are refused.
#if HAS_SOUND_SD
const Tone SND_BEEP[] = {{1000, 1000, 150}};
const Tone SND_CHIRP[] = {{800, 2000, 160}, {2000, 2600, 70}};
const Tone SND_HAPPY[] = {{1047, 1047, 110}, {1319, 1319, 110}, {1568, 1568, 110}, {2093, 2093, 220}};
const Tone SND_SAD[] = {{784, 740, 220}, {659, 622, 220}, {523, 440, 420}};
const Tone SND_ALERT[] = {{880, 880, 150}, {660, 660, 150}, {880, 880, 150}, {660, 660, 150}};
const Tone SND_SCALE[] = {{523, 523, 170}, {587, 587, 170}, {659, 659, 170}, {698, 698, 170},
                          {784, 784, 170}, {880, 880, 170}, {988, 988, 170}, {1047, 1047, 300}};
const Tone SND_TONE[] = {{440, 440, 1000}};
const Tone SND_CONFUSED[] = {{520, 720, 120}, {0, 0, 40}, {720, 430, 220}};
const Tone SND_WAKE[] = {{400, 900, 150}, {900, 1400, 120}};
const Tone SND_YAWN[] = {{700, 520, 500}, {520, 330, 700}};
const Tone SND_LEVELUP[] = {{784, 784, 100}, {988, 988, 100}, {1175, 1175, 100}, {1568, 1568, 140}, {0, 0, 60}, {1568, 1568, 320}};
// Name, tones, count, face while it plays (from the app; reactions set their own face).
const SoundDef SOUNDS[] = {
    {"beep", SND_BEEP, 1, "normal"},          {"chirp", SND_CHIRP, 2, "happy"},     {"happy", SND_HAPPY, 4, "happy"},
    {"sad", SND_SAD, 3, "sad"},               {"alert", SND_ALERT, 4, "surprised"}, {"confused", SND_CONFUSED, 3, "surprised"},
    {"wake", SND_WAKE, 2, "surprised"},       {"yawn", SND_YAWN, 2, "yawn"},        {"levelup", SND_LEVELUP, 6, "happy"},
    {"scale", SND_SCALE, 8, "normal"},        {"tone", SND_TONE, 1, "normal"},
};
const int SOUND_COUNT = sizeof(SOUNDS) / sizeof(SOUNDS[0]);

I2SClass i2s;
QueueHandle_t soundQueue = nullptr;
volatile bool soundAbort = false;
bool audioOk = false;

const SoundDef *findSound(const char *name) {
  for (int i = 0; i < SOUND_COUNT; i++)
    if (strcmp(SOUNDS[i].name, name) == 0) return &SOUNDS[i];
  return nullptr;
}

void writeSilence(int frames) {
  int16_t buf[2 * 64] = {0};
  while (frames > 0) {
    int n = frames > 64 ? 64 : frames;
    i2s.write((uint8_t *)buf, n * 4);
    frames -= n;
  }
}

void playToneBlocking(const Tone &t, float amp) {
  const int total = (int)((uint32_t)SOUND_RATE * t.ms / 1000);
  const int fade = SOUND_RATE / 200;  // 5 ms fade in/out: no clicks
  int16_t buf[2 * 128];
  float phase = 0;
  int i = 0;
  while (i < total && !soundAbort) {
    int n = 0;
    for (; n < 128 && i < total; n++, i++) {
      float f = t.f0 + (float)(t.f1 - t.f0) * i / total;
      float env = 1.0f;
      if (i < fade) env = (float)i / fade;
      else if (total - i < fade) env = (float)(total - i) / fade;
      float s = (t.f0 == 0) ? 0 : sinf(phase) * amp * env;
      if (n == 0) {  // once per block (~8 ms): how wide the mouth opens, higher notes open wider
        int lvl = (t.f0 == 0 || env < 0.4f) ? 1 : 3 + constrain((int)((f - 400) / 250), 0, 6);
        if (t.ms > 400 && (i / (SOUND_RATE / 8)) % 2) lvl -= 2;  // long notes: a little wobble
        mouthOpen = constrain(lvl, 1, 10);
      }
      phase += 2.0f * PI * f / SOUND_RATE;
      if (phase > 2.0f * PI) phase -= 2.0f * PI;
      int16_t v = (int16_t)(s * 32767);
      buf[2 * n] = v;
      buf[2 * n + 1] = v;
    }
    i2s.write((uint8_t *)buf, n * 4);
  }
}

void soundTask(void *) {
  const SoundDef *snd;
  for (;;) {
    if (xQueueReceive(soundQueue, &snd, portMAX_DELAY) != pdTRUE || !snd) continue;
    soundAbort = false;
    // Volume 0-100 -> amplitude. 100% = 70% of full scale: loud on a 3 W speaker
    // without clipping.
    float amp = 0.7f * (volume / 100.0f);
    mouthOpen = 1;
    for (int k = 0; k < snd->count && !soundAbort; k++) playToneBlocking(snd->tones[k], amp);
    if (uxQueueMessagesWaiting(soundQueue) == 0) mouthOpen = 0;  // back to the face's own mouth
    writeSilence(SOUND_RATE / 20);  // flush the DMA buffers with silence
  }
}

void audioInit() {
  prefs.begin("sound", true);
  volume = prefs.getUChar("volume", 60);
  soundFx = prefs.getBool("fx", true);
  prefs.end();
  i2s.setPins(I2S_BCLK, I2S_LRC, I2S_DIN);
  audioOk = i2s.begin(I2S_MODE_STD, SOUND_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  if (!audioOk) {
    Serial.println("Sound: I2S start failed");
    return;
  }
  soundQueue = xQueueCreate(4, sizeof(const SoundDef *));
  xTaskCreatePinnedToCore(soundTask, "sound", 4096, nullptr, 2, nullptr, 0);
  Serial.printf("Sound ready (volume %d)\n", volume);
}

uint32_t soundMs(const SoundDef *snd) {
  uint32_t ms = 0;
  for (int k = 0; k < snd->count; k++) ms += snd->tones[k].ms;
  return ms;
}

void startSound(const SoundDef *snd) {
  soundAbort = true;  // a new sound cuts the old one short
  xQueueReset(soundQueue);
  xQueueSend(soundQueue, &snd, 0);
}

// From the app: play it and show the matching face while it plays. Returns an error text, or nullptr.
const char *playSound(const char *name) {
  if (!audioOk) return "sound not available (I2S failed to start)";
  const SoundDef *snd = findSound(name);
  if (!snd) return "unknown sound (try beep, chirp, happy, sad, alert, confused, wake, yawn, levelup, scale, tone)";
  if (snd->face) {
    react(snd->face, soundMs(snd) + 400);
    displayDirty = true;
  }
  startSound(snd);
  return nullptr;
}

// A reaction's sound: the reaction already set the face. Silent when reaction sounds are off.
void reactSound(const char *name) {
  if (!audioOk || !soundFx) return;
  const SoundDef *snd = findSound(name);
  if (snd) startSound(snd);
}

void setSoundFx(bool on) {
  soundFx = on;
  prefs.begin("sound", false);
  prefs.putBool("fx", on);
  prefs.end();
}

void setVolume(int v) {
  volume = constrain(v, 0, 100);
  prefs.begin("sound", false);
  prefs.putUChar("volume", volume);
  prefs.end();
}

// Play a tone and watch the three I2S pins: if they toggle, the S3 is sending sound
// and any silence is on the amp side (power, GND, speaker, amp SD pin pulled low).
// A pin that never changes is stuck (not driven, or shorted to GND / 3V3).
void soundDiag(JsonObject o) {
  o["i2s_started"] = audioOk;
  o["volume"] = volume;
  if (!audioOk) return;
  playSound("tone");
  delay(80);  // let the tone start
  const int pins[3] = {I2S_BCLK, I2S_LRC, I2S_DIN};
  const char *names[3] = {"bclk", "lrc", "din"};
  for (int k = 0; k < 3; k++) gpio_input_enable((gpio_num_t)pins[k]);
  for (int k = 0; k < 3; k++) {
    int last = gpio_get_level((gpio_num_t)pins[k]), changes = 0, highs = 0;
    uint32_t t0 = micros();
    for (int i = 0; i < 20000 && micros() - t0 < 30000; i++) {
      int v = gpio_get_level((gpio_num_t)pins[k]);
      if (v != last) changes++;
      highs += v;
      last = v;
    }
    JsonObject p = o[names[k]].to<JsonObject>();
    p["changes"] = changes;
    p["stuck"] = changes == 0 ? (highs ? "high" : "low") : "no";
  }
}

// ---- SD card ----
SPIClass sdSPI(HSPI);
bool sdMounted = false;
char sdMsg[96] = "";  // result of the last erase / format

bool sdMount(bool formatIfUnreadable) {
  if (sdMounted) return true;
  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  // 10 MHz is safe on jumper wires; 4 MHz if that fails.
  sdMounted = SD.begin(SD_CS, sdSPI, 10000000, "/sd", 5, formatIfUnreadable) ||
              SD.begin(SD_CS, sdSPI, 4000000, "/sd", 5, formatIfUnreadable);
  sdState = sdMounted ? SD_OK : SD_UNREADABLE;
  return sdMounted;
}

// Is the mounted card still there? (It may have been pulled out.)
bool sdCheck() {
  if (sdMounted) {
    File r = SD.open("/");
    bool ok = r && r.isDirectory();
    if (r) r.close();
    if (ok) return true;
    SD.end();
    sdMounted = false;
  }
  return sdMount(false);
}

const char *sdTypeName() {
  switch (SD.cardType()) {
    case CARD_MMC: return "MMC";
    case CARD_SD: return "SD";
    case CARD_SDHC: return "SDHC";
    default: return "unknown";
  }
}

// When the card can't be mounted: does a card answer at all, how big is it, and what
// format is on it? (Only FAT/FAT32 can be used; exFAT/NTFS/Linux need formatting.)
const char *partName(uint8_t t) {
  switch (t) {
    case 0x00: return "none (blank)";
    case 0x01: case 0x04: case 0x06: case 0x0E: return "FAT16";
    case 0x0B: case 0x0C: return "FAT32";
    case 0x07: return "exFAT or NTFS";
    case 0x83: return "Linux (ext)";
    case 0xEE: return "GPT";
    default: return "other";
  }
}

void sdProbe(JsonObject o) {
  sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  uint8_t pdrv = sdcard_init(SD_CS, &sdSPI, 400000);
  if (pdrv == 0xFF) {
    o["card_found"] = false;
    return;
  }
  bool found = (ff_sd_initialize(pdrv) & 0x01) == 0;  // STA_NOINIT cleared = card answered
  o["card_found"] = found;
  if (found) {
    sdcard_type_t t = sdcard_type(pdrv);
    o["type"] = t == CARD_SDHC ? "SDHC/SDXC" : t == CARD_SD ? "SD" : t == CARD_MMC ? "MMC" : "unknown";
    o["card_mb"] = (uint32_t)((uint64_t)sdcard_num_sectors(pdrv) * 512 / (1024 * 1024));
    uint8_t *b = (uint8_t *)malloc(4096);
    if (b && sd_read_raw(pdrv, b, 0)) {
      const char *fmt = "unknown";
      if (b[510] != 0x55 || b[511] != 0xAA) fmt = "none (blank)";
      else if (memcmp(b + 3, "EXFAT", 5) == 0) fmt = "exFAT";
      else if (memcmp(b + 3, "NTFS", 4) == 0) fmt = "NTFS";
      else if (memcmp(b + 82, "FAT32", 5) == 0 || memcmp(b + 54, "FAT", 3) == 0) fmt = "FAT (no partition table)";
      else {
        uint8_t pt = b[450];
        fmt = partName(pt);
        uint32_t lba = b[454] | (b[455] << 8) | (b[456] << 16) | ((uint32_t)b[457] << 24);
        if (pt == 0x07 && lba && sd_read_raw(pdrv, b, lba)) fmt = memcmp(b + 3, "EXFAT", 5) == 0 ? "exFAT" : memcmp(b + 3, "NTFS", 4) == 0 ? "NTFS" : "exFAT or NTFS";
      }
      o["format"] = fmt;
    } else {
      o["format"] = "could not read (loose MISO / MOSI / SCK?)";
    }
    free(b);
  }
  sdcard_uninit(pdrv);
}

void fillSdInfo(JsonObject o) {
  o["state"] = sdStateText();
  if (sdMsg[0]) o["last_result"] = sdMsg;
  if (sdState == SD_BUSY) return;
  if (!sdMounted) {
    sdProbe(o["probe"].to<JsonObject>());
    return;
  }
  o["type"] = sdTypeName();
  o["total_mb"] = (uint32_t)(SD.totalBytes() / (1024 * 1024));
  o["used_mb"] = (uint32_t)(SD.usedBytes() / (1024 * 1024));
  o["card_mb"] = (uint32_t)(SD.cardSize() / (1024 * 1024));
  JsonArray list = o["entries"].to<JsonArray>();
  uint32_t count = 0;
  File root = SD.open("/");
  for (File f = root.openNextFile(); f; f = root.openNextFile()) {
    if (count < 20) {
      JsonObject e = list.add<JsonObject>();
      e["name"] = f.name();
      e["dir"] = f.isDirectory();
      if (!f.isDirectory()) e["size"] = (uint32_t)f.size();
    }
    count++;
    f.close();
  }
  root.close();
  o["count"] = count;  // items in the top folder
}

// Write, read back and delete a 64 KB test file. Returns an error text, or nullptr.
const char *sdTest(JsonObject out) {
  if (!sdCheck()) return "SD card not readable: check it's inserted and wired, or format it";
  const char *path = "/mechakin_test.bin";
  static uint8_t buf[1024];
  const int blocks = 64;
  uint32_t t0 = millis();
  File f = SD.open(path, FILE_WRITE);
  if (!f) return "could not create a file on the card (write-protected or full?)";
  for (int b = 0; b < blocks; b++) {
    for (int i = 0; i < 1024; i++) buf[i] = (uint8_t)(b * 31 + i);
    if (f.write(buf, 1024) != 1024) {
      f.close();
      SD.remove(path);
      return "write failed part way (card full or loose wire?)";
    }
  }
  f.close();
  uint32_t t1 = millis();
  f = SD.open(path, FILE_READ);
  bool same = (bool)f;
  for (int b = 0; same && b < blocks; b++) {
    if (f.read(buf, 1024) != 1024) same = false;
    for (int i = 0; same && i < 1024; i++)
      if (buf[i] != (uint8_t)(b * 31 + i)) same = false;
  }
  if (f) f.close();
  uint32_t t2 = millis();
  SD.remove(path);
  if (!same) return "data read back was wrong (loose MISO/MOSI/SCK wire, or a bad card)";
  out["bytes"] = blocks * 1024;
  out["write_ms"] = t1 - t0;
  out["read_ms"] = t2 - t1;
  return nullptr;
}

// Delete everything below a folder. Counts deleted items and failures.
void sdWipeDir(const char *path, uint32_t &deleted, uint32_t &failed) {
  File d = SD.open(path);
  if (!d || !d.isDirectory()) return;
  std::vector<String> files, dirs;
  for (File f = d.openNextFile(); f; f = d.openNextFile()) {
    String p = f.path();
    (f.isDirectory() ? dirs : files).push_back(p);
    f.close();
  }
  d.close();
  for (auto &p : files) SD.remove(p) ? deleted++ : failed++;
  for (auto &p : dirs) {
    sdWipeDir(p.c_str(), deleted, failed);
    SD.rmdir(p) ? deleted++ : failed++;
  }
}

void sdEraseTask(void *) {
  if (sdCheck()) {
    uint32_t deleted = 0, failed = 0;
    sdWipeDir("/", deleted, failed);
    if (failed) snprintf(sdMsg, sizeof(sdMsg), "Deleted %lu items, %lu could not be deleted", (unsigned long)deleted, (unsigned long)failed);
    else snprintf(sdMsg, sizeof(sdMsg), "Card cleared: %lu items deleted", (unsigned long)deleted);
  } else {
    // Not readable as FAT (new card, exFAT, Linux format...): make a fresh FAT file system.
    // The library formats only when the card answers but has no usable file system,
    // so a missing card is never "formatted".
    SD.end();
    sdMounted = false;
    sdSPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
    sdMounted = SD.begin(SD_CS, sdSPI, 4000000, "/sd", 5, true);
    if (sdMounted) strlcpy(sdMsg, "Card formatted (FAT), it is empty now", sizeof(sdMsg));
    else strlcpy(sdMsg, "No card answered: check it's pushed in and the wiring (CS 13, SCK 15, MOSI 4, MISO 14)", sizeof(sdMsg));
  }
  Serial.printf("SD: %s\n", sdMsg);
  sdState = sdMounted ? SD_OK : SD_UNREADABLE;
  statusDirty = true;
  vTaskDelete(nullptr);
}

void sdInit() {
  if (!USE_SD) return;  // pins 4/13/14/15 stay free
  if (sdMount(false)) Serial.printf("SD card %s, %lu MB\n", sdTypeName(), (unsigned long)(SD.cardSize() / (1024 * 1024)));
  else Serial.println("SD card not readable (none, wiring, or not FAT32)");
}
#else
void audioInit() {}
const char *playSound(const char *) { return "this board has no speaker"; }
void setVolume(int) {}
void reactSound(const char *) {}
void setSoundFx(bool) {}
void sdInit() {}
#endif

// ---------------- Movement link ----------------
void onMovementLine(const char *line, size_t len) {
  JsonDocument m;
  if (deserializeJson(m, line, len)) return;
  mvLastHeard = millis();
  bool wasOk = mvEverHeard;
  mvEverHeard = true;
  if (!wasOk) displayDirty = true;
  const char *type = m["type"] | "";

  if (strcmp(type, "status") == 0) {
    const char *st = m["state"] | "idle";
    const char *sk = m["skill"] | "";
    bool btn = m["estop_button"] | false;
    if (strcmp(st, mvState) || strcmp(sk, mvSkill) || btn != mvButton) displayDirty = true;
    aliveOnMovementState(st, btn);
    strlcpy(mvState, st, sizeof(mvState));
    strlcpy(mvSkill, sk, sizeof(mvSkill));
    mvButton = btn;
    mvAngles.clear();
    mvAngles.set(m["angles"]);
    broadcastStatus();
  } else if (strcmp(type, "hello") == 0) {
    // Movement board (re)started: give it our profile and the mode's speed limit.
    strlcpy(mvFw, m["fw"] | "?", sizeof(mvFw));
    mvJoints.clear();
    mvJoints.set(m["joints"]);
    Serial.printf("Movement board %s connected\n", mvFw);
    pushProfile(false);
    sendSpeedToMovement();
    displayDirty = true;
  } else if (strcmp(type, "ack") == 0) {
    uint32_t lid = m["id"] | 0;
    for (auto &p : pending) {
      if (p.used && p.linkId == lid) {
        p.used = false;
        ackApp(p.client, p.appId, (m["ok"] | false) ? nullptr : (m["error"] | "movement error"));
      }
    }
  } else if (strcmp(type, "done") == 0 || strcmp(type, "event") == 0 || strcmp(type, "error") == 0) {
    broadcastJson(m);  // same shape as the app protocol
  }
}

void pollLink() {
  while (Link.available()) {
    char c = (char)Link.read();
    if (c == '\r') continue;
    if (c == '\n') {
      if (!linkOverflow && linkLen > 0) onMovementLine(linkBuf, linkLen);
      linkLen = 0;
      linkOverflow = false;
    } else if (linkLen < MAX_LINE - 1) {
      linkBuf[linkLen++] = c;
    } else {
      linkOverflow = true;
    }
  }
}

// ---------------- App messages ----------------
const char *handlePutFile(uint8_t num, int32_t appId, bool hasId, const char *path, const char *content, bool &acked) {
  if (!validPath(path)) return "bad path";
  if (!content) return "missing content";
  size_t len = strlen(content);
  if (len > MAX_FILE_BYTES) return "file too large";
  JsonDocument parsed;
  if (deserializeJson(parsed, content)) return "content is not valid JSON";
  File f = LittleFS.open(path, "w", true);
  if (!f) return "cannot write file";
  size_t written = f.print(content);
  f.close();
  if (written != len) return "write failed (storage full?)";
  Serial.printf("saved %s (%u B)\n", path, (unsigned)len);

  if (strcmp(path, "/training/robot_profile.json") == 0) {
    const char *rid = parsed["robot_id"].as<const char *>();
    if (rid) strlcpy(robotId, rid, sizeof(robotId));
  }
  char modePath[64];
  snprintf(modePath, sizeof(modePath), "/modes/%s.json", modeId);
  if (strcmp(path, modePath) == 0) loadMode(modeId);

  if (strcmp(path, "/config/mech_profile.json") == 0) {
    loadHeadLimits();
    // The movement board must accept the new limits before we report success.
    if (!movementOk()) return "saved, but movement board not answering";
    uint32_t lid = pushProfile(hasId);
    if (hasId && lid) {
      if (addPending(lid, num, appId)) acked = true;
    }
  }
  return nullptr;
}

void handleAppMessage(uint8_t num, uint8_t *payload, size_t length) {
  appLastHeard = millis();
  JsonDocument msg;
  if (deserializeJson(msg, payload, length)) {
    JsonDocument err;
    err["type"] = "error";
    err["error"] = "bad json";
    sendJson(num, err);
    return;
  }
  const char *type = msg["type"] | "";
  bool hasId = !msg["id"].isNull();
  int32_t appId = msg["id"] | 0;
  const char *error = nullptr;
  bool acked = false;  // true when the reply comes later (from the movement board)
  bool isCommand = strcmp(type, "ping") != 0 && strcmp(type, "get_status") != 0 && strcmp(type, "hello") != 0 &&
                   strcmp(type, "react") != 0 && strcmp(type, "list_files") != 0 && strcmp(type, "get_wifi") != 0 &&
                   strcmp(type, "get_sd") != 0 && strcmp(type, "scan_wifi") != 0;
  if (isCommand) noteActivity();
  if (strcmp(type, "set_joint") == 0 && ++setJointCount % 30 == 0) setEnergy(energy - 1);
  if (strcmp(type, "play") == 0 || strcmp(type, "play_saved") == 0) {
    setMood(mood + 1);
    if (idlePlaying) {  // the app takes over from an idle skill
      idlePlaying = false;
      setEnergy(energy - 2);
    }
  }

  if (strcmp(type, "ping") == 0 || strcmp(type, "get_status") == 0) {
    sendStatus(num);
  } else if (strcmp(type, "hello") == 0) {
    JsonDocument h;
    h["type"] = "hello";
    h["robot_id"] = robotId;
    h["fw"] = FW_VERSION;
    h["movement_fw"] = mvFw;
    h["proto"] = PROTO_VERSION;
    h["wifi"] = setupMode ? "" : wifiSsid;
    h["joints"] = mvJoints.as<JsonArrayConst>();
    sendJson(num, h);
    // An app said hello: wake up, stop wandering, greet (mood bonus at most once a minute).
    noteActivity();
    returnHeadHome();
    if (millis() - lastGreet > 60000 || lastGreet == 0) {
      lastGreet = millis();
      react("happy", 2000);
      reactSound("chirp");
      setMood(mood + 2);
      displayDirty = true;
    }
    sendStatus(num);
  } else if (strcmp(type, "estop") == 0) {
    // Never wait on an e-stop: send it at once, twice for luck.
    sendLinkType("estop");
    sendLinkType("estop");
    reactSound("alert");
    strlcpy(mvState, "estop", sizeof(mvState));
    displayDirty = true;
    broadcastStatus();
  } else if (strcmp(type, "estop_release") == 0 || strcmp(type, "stop") == 0 || strcmp(type, "set_joint") == 0 ||
             strcmp(type, "play") == 0) {
    forward(num, msg);
    acked = true;
  } else if (strcmp(type, "play_saved") == 0) {
    const char *sid = msg["skill_id"] | "";
    char path[64];
    snprintf(path, sizeof(path), "/skills/%s.json", sid);
    JsonDocument skill;
    if (!validPath(path) || !readJsonFile(path, skill)) error = "skill not found on robot";
    else if (!skillAllowed(sid)) error = "skill not allowed in this mode";
    else {
      JsonDocument fwd;
      fwd["type"] = "play";
      fwd["skill"] = skill.as<JsonVariantConst>();
      if (hasId) fwd["id"] = appId;
      forward(num, fwd);
      acked = true;
    }
  } else if (strcmp(type, "put_file") == 0) {
    error = handlePutFile(num, appId, hasId, msg["path"] | "", msg["content"].as<const char *>(), acked);
  } else if (strcmp(type, "delete_file") == 0) {
    const char *path = msg["path"] | "";
    if (!validPath(path)) error = "bad path";
    else LittleFS.remove(path);
  } else if (strcmp(type, "list_files") == 0) {
    if (hasId) {
      JsonDocument ack;
      ack["type"] = "ack";
      ack["id"] = appId;
      ack["ok"] = true;
      JsonArray files = ack["files"].to<JsonArray>();
      listDir("/config", files);
      listDir("/modes", files);
      listDir("/skills", files);
      listDir("/training", files);
      sendJson(num, ack);
    }
    return;
  } else if (strcmp(type, "set_mode") == 0) {
    if (!loadMode(msg["mode_id"] | "")) error = "mode not on robot, upload it first";
    else {
      Serial.printf("mode %s\n", modeId);
      broadcastStatus();
    }
  } else if (strcmp(type, "get_wifi") == 0) {
    if (hasId) {
      JsonDocument ack;
      ack["type"] = "ack";
      ack["id"] = appId;
      ack["ok"] = true;
      ack["ssid"] = wifiSsid;
      ack["connected"] = WiFi.status() == WL_CONNECTED;
      ack["setup_mode"] = setupMode;
      ack["ip"] = setupMode ? WiFi.softAPIP().toString() : WiFi.localIP().toString();
      sendJson(num, ack);
    }
    return;
  } else if (strcmp(type, "scan_wifi") == 0) {
    // Networks the robot can hear (2.4 GHz only: the ESP32 can't use 5 GHz).
    if (scanClient >= 0) error = "a scan is already running";
    else if (!hasId) error = "scan_wifi needs an id";
    else if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) error = "Wi-Fi scan could not start, try again";
    else {
      scanClient = num;
      scanAppId = appId;
      scanStarted = millis();
      return;  // the ack comes from scanLoop()
    }
  } else if (strcmp(type, "set_wifi") == 0) {
    error = saveWifiCreds(msg["ssid"] | "", msg["pass"] | "");
    if (!error) {
      ipText = String("joining ") + wifiSsid;
      displayDirty = true;
      scheduleRestart(1500);  // after the ack has gone out
    }
  } else if (strcmp(type, "react") == 0) {
    error = handleReact(msg);
  } else if (strcmp(type, "set_alive") == 0) {
    if (msg["idle_life"].is<bool>()) {
      idleLife = msg["idle_life"].as<bool>();
      if (!idleLife) {
        wakeUp();
        returnHeadHome();
      }
      saveAlive();
      displayDirty = true;
      broadcastStatus();
    } else {
      error = "set_alive needs idle_life: true/false";
    }
  } else if (strcmp(type, "set_eyes") == 0) {
    strlcpy(eyesOverride, msg["eyes"] | "", sizeof(eyesOverride));
    displayDirty = true;
    broadcastStatus();
  } else if (strcmp(type, "play_sound") == 0) {
    if (msg["volume"].is<int>()) setVolume(msg["volume"].as<int>());
    error = playSound(msg["sound"] | "beep");
  } else if (strcmp(type, "set_sound_fx") == 0) {
    if (!msg["on"].is<bool>()) error = "set_sound_fx needs on: true/false";
    else {
      setSoundFx(msg["on"].as<bool>());
      broadcastStatus();
    }
  } else if (strcmp(type, "set_volume") == 0) {
    if (!msg["volume"].is<int>()) error = "set_volume needs volume 0-100";
    else {
      setVolume(msg["volume"].as<int>());
      broadcastStatus();
    }
#if HAS_SOUND_SD
  } else if (!USE_SD && (strcmp(type, "get_sd") == 0 || strcmp(type, "sd_test") == 0 || strcmp(type, "sd_erase") == 0)) {
    error = "SD card not used: moves are saved on the phone";
  } else if (strcmp(type, "get_sd") == 0 || strcmp(type, "sd_test") == 0) {
    if (sdState == SD_BUSY) error = "SD card is busy (erasing), try again soon";
    else if (hasId) {
      JsonDocument ack;
      ack["type"] = "ack";
      ack["id"] = appId;
      JsonObject sd = ack["sd"].to<JsonObject>();
      const char *err = nullptr;
      if (strcmp(type, "sd_test") == 0) err = sdTest(ack["test"].to<JsonObject>());
      else sdCheck();
      fillSdInfo(sd);
      ack["ok"] = err == nullptr;
      if (err) ack["error"] = err;
      sendJson(num, ack);
      return;
    }
  } else if (strcmp(type, "diag_sound") == 0) {
    if (hasId) {
      JsonDocument ack;
      ack["type"] = "ack";
      ack["id"] = appId;
      ack["ok"] = true;
      soundDiag(ack["sound"].to<JsonObject>());
      sendJson(num, ack);
      return;
    }
  } else if (strcmp(type, "sd_erase") == 0) {
    // Deletes EVERYTHING on the card (or formats an unreadable card). Needs confirm: "ERASE".
    if (strcmp(msg["confirm"] | "", "ERASE") != 0) error = "sd_erase needs confirm: \"ERASE\"";
    else if (sdState == SD_BUSY) error = "already erasing";
    else {
      sdState = SD_BUSY;
      sdMsg[0] = 0;
      broadcastStatus();
      xTaskCreatePinnedToCore(sdEraseTask, "sd_erase", 8192, nullptr, 1, nullptr, 0);
    }
#endif
  } else {
    error = "unknown message type";
  }

  if (acked) return;
  if (hasId) ackApp(num, appId, error);
  else if (error) {
    JsonDocument e;
    e["type"] = "error";
    e["error"] = error;
    sendJson(num, e);
  }
}

void onWsEvent(uint8_t num, WStype_t type, uint8_t *payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      clientCount++;
      appLastHeard = millis();
      displayDirty = true;
      Serial.printf("app %u connected\n", num);
      break;
    case WStype_DISCONNECTED:
      if (clientCount > 0) clientCount--;
      displayDirty = true;
      Serial.printf("app %u disconnected\n", num);
      if (clientCount == 0 && strcmp(mvState, "playing") == 0) sendLinkType("stop");  // safe on connection loss
      break;
    case WStype_TEXT:
      handleAppMessage(num, payload, length);
      break;
    default:
      break;
  }
}

// ---------------- Setup / loop ----------------
void setup() {
  Serial.begin(115200);
  Link.setRxBufferSize(MAX_LINE);
  Link.begin(LINK_BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
  delay(300);
  Serial.println("\nMechaKin comms controller " FW_VERSION);
  pinMode(PIN_WIFI_RESET, INPUT_PULLUP);
  displayInit();
  audioInit();
  sdInit();

  if (!LittleFS.begin(true)) Serial.println("LittleFS mount failed");
  {
    JsonDocument doc;
    const char *rid = readJsonFile("/training/robot_profile.json", doc) ? doc["robot_id"].as<const char *>() : nullptr;
    if (rid) strlcpy(robotId, rid, sizeof(robotId));
  }
  if (!loadMode("friendly")) Serial.println("No /modes/friendly.json yet (sync from the app), using 60% speed");
  loadHeadLimits();
  loadAlive();
  lastActivity = millis();
  Serial.printf("Mood %d, energy %d, idle life %s\n", mood, energy, idleLife ? "on" : "off");
  mvAngles.to<JsonObject>();
  mvJoints.to<JsonArray>();

  startWifi();
  if (MDNS.begin("mechakin")) MDNS.addService("ws", "tcp", WS_PORT);
  ws.begin();
  ws.onEvent(onWsEvent);
  sendLinkType("hello");
  displayDirty = true;
  Serial.println("Ready");
}

void loop() {
  ws.loop();
  wifiLoop();
  pollLink();
  checkPendingTimeouts();
  aliveLoop();

  uint32_t now = millis();
  if (now - lastLinkPing >= LINK_PING_MS) {
    lastLinkPing = now;
    // Until the movement board has said hello, keep asking (it may boot later).
    if (!mvEverHeard && now - lastHelloTry > 1000) {
      lastHelloTry = now;
      sendLinkType("hello");
    } else {
      sendLinkType("ping");
    }
  }
  static bool wasOk = false;
  bool ok = movementOk();
  if (ok != wasOk) {
    wasOk = ok;
    displayDirty = true;
    broadcastStatus();
    Serial.println(ok ? "Movement link OK" : "Movement link LOST");
  }
  // App went quiet while a skill plays: stop the robot.
  if (clientCount > 0 && strcmp(mvState, "playing") == 0 && now - appLastHeard > APP_SILENCE_MS) {
    Serial.println("App went quiet, stopping");
    sendLinkType("stop");
    appLastHeard = now;
  }
  if (statusDirty) {
    statusDirty = false;
    broadcastStatus();
  }
  displayLoop();
}
