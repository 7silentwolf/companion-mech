# Robot firmware: trial 1, two boards (v0.2)

Matches **Stage B** in `kb/docs/wiring-pins.md` (and `wiring-pins.html`).

| Sketch | Board | Job |
|---|---|---|
| `mechakin_movement/` | regular ESP32 | PCA9685 servos, joint/speed limits, stop button (GPIO27), runs moves. No Wi-Fi |
| `mechakin_comms/` | ESP32-S3 | Wi-Fi + app, file storage, modes, display eyes, sends moves to the movement board over UART |

**Speaker and SD card (comms-0.6):** optional. Test sounds and volume, and SD check / read-write test / erase, from the app's Robot tab → Sound & SD card. Without them everything else works as before.

> Not compiled yet: there was no ESP32 toolchain where this was written. If the Arduino IDE shows an error, copy the full error text and fix it from there.

## Libraries (Arduino Library Manager)
- Movement: **Adafruit PWM Servo Driver Library**, **ArduinoJson** (7.x)
- Comms: **WebSockets** (by Markus Sattler), **ArduinoJson** (7.x), **Adafruit ST7735 and ST7789 Library** (say yes to installing **Adafruit GFX** with it)
- Boards Manager: **esp32 by Espressif**

## Test order (one thing at a time)
### 1. Movement board alone
1. Board **ESP32 Dev Module**, open `mechakin_movement/mechakin_movement.ino`, upload.
2. Serial Monitor at **115200**, line ending **Newline**. You should see `Ready`. The servos go to 90° (home).
3. Type these and press Enter:
   ```
   {"type":"set_joint","joint":"head","angle":60}
   {"type":"play","skill":{"skill_id":"t","steps":[{"joint":"right_shoulder","target_angle":130,"duration_ms":800},{"joint":"right_shoulder","target_angle":90,"duration_ms":800}]}}
   {"type":"get_status"}
   ```
4. Press the stop button: servos go limp and `E-STOP (button)` prints. Let go, then type `{"type":"estop_release"}`.

### 2. Comms board alone
1. Board **ESP32S3 Dev Module**. If you use the board's USB port labelled "USB" (not "UART"), set **Tools → USB CDC On Boot → Enabled** or the Serial Monitor stays empty.
2. Upload `mechakin_comms/mechakin_comms.ino`. The first time, there is no Wi-Fi saved, so the display shows two QR pages in turn (every 7 s):
   - **1/2 Join robot Wi-Fi:** scan it with the phone camera and tap *Connect*. This joins hotspot **MechaKin-001** (password **mechakin123**, also printed on screen).
   - **2/2 Open setup page:** scan it to open the setup page, or wait for the phone's "Sign in to network" pop-up. It also works by typing `http://192.168.4.1`.
   - Tap your home Wi-Fi (2.4 GHz), type its password, then **Save and restart**.
   - Put the phone back on your home Wi-Fi. The display now shows the robot's IP, eyes, and `no movement link` (normal until step 3).
3. Display blank? Check the backlight pin: **LED/BL/BLK → 3V3**. Only grainy static? **DC (labelled A0) → GPIO9** isn't connected, or a header joint is bad. Picture shifted, noisy edge, or wrong colours? Change `TFT_TAB` at the top to `INITR_GREENTAB` or `INITR_REDTAB`.

### 3. Link the boards
Wire the UART (power off): movement **GPIO17 (TX2) → S3 GPIO18**, movement **GPIO16 (RX2) ← S3 GPIO17**, **GND ↔ GND**. Power both by USB.
The S3 prints `Movement board move-0.3.0 connected` / `Movement link OK`, and the display shows `friendly | idle`.

### 4. App
App → Robot tab → robot IP, port **81** → Connect → **Sync everything to robot**. Then try the Control sliders, Display test, a skill, and the STOP button. See `app/README.md`.

## Safety (all on the movement board, works even if Wi-Fi or the S3 fails)
- Joint min/max (and 0-180), speed ≤ joint max × mode % (60% until the S3 sends the mode).
- Stop button or app STOP: servos limp, latched until released from the app (button must be let go first). A button held at power-on starts stopped.
- Stops a move if the S3 goes quiet for 1.5 s. The S3 stops the move if the app disconnects or goes quiet for 3 s.
- The movement board keeps its own copy of the joint limits, so it boots safe.

## Changing Wi-Fi (no re-upload needed)
The S3 remembers the Wi-Fi in its own flash. **Every power-on or restart (comms-0.6.2+)** shows the setup QR codes and opens the **MechaKin-001** hotspot for 60 s (seconds left in the top-right corner, green once the saved Wi-Fi has joined), while it joins the saved Wi-Fi in the background. Scan the QR within that time to change the Wi-Fi; while someone is on the hotspot the window stays open. If nobody scans, it carries on with the saved Wi-Fi, or stays on the QR if the saved Wi-Fi isn't there. To move it to another network:
- **From the app:** Setup tab → Robot Wi-Fi → **Find networks near the robot** (the robot scans, you tap one) → password (type it, or read it from the phone's Wi-Fi **Share** QR code: screenshot or camera) → Send. Works over the home Wi-Fi or with the phone on the robot's hotspot (app IP 192.168.4.1). The robot restarts on the new network; read the new IP on its display.
- **Without the app (QR):** scan QR 1/2 on the display to join the **MechaKin-001** hotspot, then QR 2/2 (or open `192.168.4.1`). The setup page has a **dropdown of the networks the robot hears** (strongest first, signal bars, 🔒 for a password), with the saved one pre-selected, so you only type the password (with a Show option). Open networks hide the password box. "Other / hidden network…" lets you type a name. comms-0.6.4.
- **Forget it:** hold the S3's **BOOT** button for 3 seconds. It forgets the Wi-Fi and opens the setup hotspot.
- While in setup mode it retries the saved Wi-Fi every 30 s (when nobody is on the hotspot), so a router that was slow to start is fine. When a retry works it switches to normal mode without restarting. In the 60 s boot window it tries again every 12 s (the first join after power-on often fails).
- The QR codes are pre-made in `mechakin_comms/setup_qr.h`. If you change `AP_SSID`/`AP_PASS`, regenerate it: `cd tools/qr-gen && npm install && AP_SSID=... AP_PASS=... npm start`.
- `wifi_config.h` is optional. If present, it's only the starting default before anything is saved.

## Face on the display
White eyes with irises and pupils that look around and blink, plus a mouth. The style comes from the mode (`display.eyes`: `normal`, `happy`, `focused`, `sad`, `sleepy`). The colour of the irises and mouth comes from `display.color` (`#RRGGBB`). Default: Friendly = cyan, Gaming = orange. Change both in the app's Setup tab, then pick the mode again so it's sent.

## Alive: idle life, reactions, mood and energy (comms-0.5)
- **Idle life:** after 10 s without commands the eyes keep looking around and blinking. With **no app connected**, the head also glances around gently (35 °/s, ±25° from home, the eyes follow), and about every 1-2 min it plays the mode's `idle_skill`. With the app connected only the eyes move, so a pose being taught is never disturbed.
- **Sleep:** after 2 min quiet (45 s when energy is under 25) it yawns, the head goes home, and it sleeps (closed eyes, "z Z"). Any command, an app connecting, or the stop button wakes it (surprised → happy).
- **Reactions:** focused while playing a skill, happy when it ends, surprised after a STOP release, happy/sad/"LEVEL UP!" after training, happy + "New move!" when a taught move is saved, surprised at a command it doesn't understand.
- **Mood / energy (0-100, saved on the S3):** playing costs 2 energy and teaching 1 per 30 moves. Energy comes back +1/min resting and +3/min asleep. Mood rises with play (+1), training (+1 to +8), teaching (+5) and app visits (+2, once a minute at most), and falls 1 per 10 min when ignored, but never below 30. Shown as heart/lightning bars at the top of the screen and in the app.
- Turn idle life off in the app (Robot tab → Feelings). Settings are at the top of `mechakin_comms.ino` (`IDLE_START_MS`, `SLEEP_AFTER_MS`, ...).

## Sound and SD card (comms-0.6)
- **Speaker:** MAX98357A on I2S (BCLK 5, LRC 6, DIN 7), 16 kHz. Sounds are tones made in code (`beep`, `chirp`, `happy`, `sad`, `alert`, `scale`, `tone`) and play in a background task, so nothing else waits. Volume 0-100 (default 60) is saved on the S3 (Preferences `sound`). **Face and sound go together (comms-0.7):** a sound played from the app shows a matching face (chirp/happy/levelup = happy, sad = sad, alert/confused/wake = surprised, yawn = yawn, beep/scale/tone = normal), and while any sound plays the mouth opens and closes with it (wider on higher notes). Reactions make matching sounds: wake-up = `wake`, yawn = `yawn`, level up = `levelup`, good training or a new move = `happy`, poor training = `sad`, word not understood = `confused`, app hello = `chirp`, E-STOP = `alert`, STOP released = `beep`. Switch reaction sounds off in the app (Sound & SD card → Reaction sounds).
- **Diagnostics (comms-0.6.1):** the app's "No sound? Check speaker signals" plays a tone and checks BCLK/LRC/DIN really toggle (if they do, any silence is on the amp side). "Check card" on a card that can't be opened reports whether a card answers, its size and its format (blank, FAT32, exFAT, NTFS, Linux). Only FAT/FAT32 works (the ESP32 core has no exFAT); Format fixes the rest.
- **microSD: off since comms-0.7.1** (`USE_SD 0`). Moves are saved on the phone and sent when played. The code below is kept in case it comes back.
- (was) **microSD:** its own SPI bus (HSPI: SCK 15, MOSI 4, MISO 14, CS 13), so it never disturbs the display. Mounted at boot at 10 MHz (4 MHz fallback). Power from PCA9685 channel 15 (servo adapter must be on).
- **Erase** (app button, `sd_erase` with `confirm: "ERASE"`): deletes every file and folder; a card the S3 can't read (new, exFAT, Linux) is formatted FAT instead. A missing card is never formatted. Runs in the background; a format of a 16 GB card can take a minute.
- Skills, modes and the profile still live in the S3's flash (LittleFS). Moving them, sounds and training history to the SD card is a later step.

## Tuning
- `SERVOMIN` / `SERVOMAX` (movement sketch): pulse range, same as step 1. Narrow it if servos buzz at the ends.
- Pins are set at the top of each sketch and match `kb/docs/wiring-pins.md`. If your comms board is a regular ESP32 instead of an S3, the sketch switches to safe pins (display SCK 18, MOSI 23, CS 5, DC 2, RST 4; link RX 16, TX 17).
