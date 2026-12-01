# Decisions and Next Steps

## Decisions so far
- Business-first motivation; Pokemon was inspiration only.
- Audience: kids under 18; fun, not aggressive.
- Original creatures, not licensed characters.
- Mystery capsule concept is the original idea.
- Reuse the rrr smartphone-AI architecture.
- Trial 1 includes display, speaker, storage, modes loaded from storage, and training that updates saved data.
- No microphone on the robot; phone mic is used.
- Still keeping options open; idea not final.
- App stack: Expo (React Native, TypeScript), runs in Expo Go on Android during development. Android-first, iOS possible later.
- App ↔ robot: JSON over WebSocket, protocol v1 (`app-robot-protocol.md`).
- Trial 1 uses the two-board split from the start (wired per `wiring-pins.md`): ESP32-S3 comms + regular ESP32 movement over UART. First test without speaker and SD card.
- Voice v0: phone keyboard dictation + local keyword matching. Cloud AI later.
- Robot Wi-Fi is not compiled into the firmware. It's stored on the S3 and set through a setup hotspot (MechaKin-001, QR codes on the display) or from the app.
- The display shows the robot's personality: eyes with pupils (gaze, blink) and a mouth. Eye style and face colour are per mode (Friendly = cyan/happy, Gaming = orange/focused).
- Teaching makes data, not code: moves taught by the child are saved as skill files. Teach mode v1 works without AI (fixed words + buttons, offline, no child data leaves the phone). AI comes later, only to turn free sentences into the same commands.
- Parked idea (after AI action generation): companion voice chat, push-to-talk, the creature's own voice, memory with parental consent. Don't clone the child's voice.
- "Alive" lives on the robot (S3), so it works without the phone: idle life, sleep, reactions, mood and energy. Kid-friendly rules: mood never drops below 30, no punishment, idle head motion only when no app is connected.
- The movement board enforces all safety limits itself and keeps its own copy of the joint limits, so it stays safe even if the S3 or Wi-Fi fails.

## Open decisions
1. Capsule contents: complete creature / unfolding creature / body shell on common base?
2. What is the surprise: whole creature or rarity/traits?
3. Size: 10-15 cm / 20-30 cm / 30-50 cm?
4. Competition style: physical contact / sensor scoring / hybrid?
5. Training depth: behaviour-based / programmable / both?
6. Locomotion for v1: wheels / four legs / two legs?
7. Prototype budget.
8. Final product name (check trademark).

## Current step (2026-11-25)
The full loop already worked on 2026-11-23 (`trial-1-test-log.md`). Since then, new firmware: comms-0.4.0 (face, colours, QR Wi-Fi setup, Wi-Fi saved on the board) and move-0.2.1 (PCA9685 check, replies to typed commands). Next:
0. Laptop: check the disk health and keep a backup (see `dev-setup.md`). Push after every session.
1. Flash move-0.3.0 and comms-0.5.0 (both compile; includes the PCA9685 check and Step 2 "alive").
2. On the S3 (comms-0.4.0), save the home Wi-Fi once with the setup QR codes. The old `wifi_config.h` is gone, so it starts in setup mode.
3. Check the new face (pupils, mouth, colours) and the mode colour switch from the app.
4. Calibrate the servos in the app (Setup tab): horns off, find safe min/max, upload the profile.
5. Cardboard arm/head mock-up: test Wave, Nod, Dance.
6. Try training (Train tab) and confirm the updated skill files land on the robot (Robot tab → List files).
6b. Try Teach mode on the real arm: teach "jab" (guard → punch → guard), save it, build a combo, and train it. If "raise hand" goes down, switch on "Reversed" for that joint in Setup.
7. Then the speaker (MAX98357A already wired on GPIO5/6/7; firmware not written yet), later the SD card. Optional: PCA9685 OE → GPIO4 for a hardware stop.

## Later roadmap
Digital twin + validation -> JSON movement engine -> Android app -> AI action generation -> one creature prototype with simulated abilities -> two-robot arena test -> parent interviews, BIS and data-protection review, IP registration -> capsule pilot batch.

## Log
- 2026-11-18: Knowledge base created from two chat exports.
- 2026-11-23: v2. Parts bought, trial 1 scope expanded (modes, storage, training, display, speaker), step 1 wiring/code, file formats added.
- 2026-11-23: Mobile app v0.1 (connect, E-STOP, joint control, pose recording, skill editor with validation, modes, training), protocol v1, trial-1 firmware v0.1 and mock robot added.
- 2026-11-23: Added `wiring-pins.html` (pin numbers for trial 1 and the later two-controller split). Decision: files Claude makes in chat are saved into this folder so VS Code sees the same docs.
- 2026-11-23: Firmware v0.2 split into `mechakin_movement` (ESP32) + `mechakin_comms` (S3 with display eyes), per the wiring diagram. App: movement-link warning, display test, eye styles. Speaker and SD skipped for the first test.
- 2026-11-23: First full-loop test passed (see `trial-1-test-log.md`). Display fix: A0 (= DC) wasn't connected. The laptop disk showed filesystem corruption.
- 2026-11-24: Robot Wi-Fi is saved in the S3's flash, not compiled in. It's set from the setup hotspot page (MechaKin-001), from the app's Setup tab, or reset with BOOT held 3 s. `wifi_config.h` is now optional.
- 2026-11-24: Both boards flashed and the UART link confirmed working (first real compile: no errors). Display face v2: eyes with irises/pupils (gaze + blink) and mouth; per-mode face colour (`display.color`). Setup mode shows QR codes on screen (join hotspot, open setup page).
- 2026-11-25: KB brought up to date: status, current step, trial-1 progress, parts confirmed (ESP32-S3 with 8 MB PSRAM + ESP32 with CP2102), new `dev-setup.md` (tools, ports, build/flash commands, gotchas).
- 2026-11-25: GitHub had 4 zero-filled files from the 2026-11-23 corrupted-disk session. Merged, keeping intact local copies plus the test log. The lost movement change (PCA9685 detection, replies to typed commands) was rewritten as move-0.2.1.
- 2026-11-25: Teach mode v1 (no AI) replaces the Control tab. Teach a move with words or buttons, correct it, keep poses, make it faster or slower, save it, build combos. Joint `reverse` flag added. 10 new tests.
- 2026-11-25: Step 2 "alive": comms-0.5.0 (idle life, yawn/sleep/wake, reactions, mood/energy with bars on screen) and move-0.3.0 (slow `dps` option for set_joint). App: Feelings card with an idle-life switch, plus training/teach reactions. Mock + smoke test updated (27 checks).
- 2026-11-26: Teach-mode test on hardware. Fixed: saved moves not moving (get-ready step), faster/slower now whole-move/combo, combo preview play before saving. 4 regression tests (22 total).
- 2026-12-02: Speaker connected. SD module power moved to the PCA9685's free channel 15 (V+ 5V, GND), because the S3's 3V3 pins (display VCC + backlight) and 5V pin (amp) are taken and no breadboard is used. Only valid for an SD module with its own 3.3V regulator. Wiring page and diagram updated. Firmware for speaker and SD not written yet.
- 2026-12-02: SD card moved to its own SPI bus: SCK GPIO15, MOSI GPIO4 (MISO GPIO14, CS GPIO13 unchanged). GPIO12/11 stay display-only, so no shared wires. Also fixed the diagram: the S3 link RX is GPIO18 (as in the firmware), not GPIO16.
- 2026-12-02: comms-0.6.0 (compiled, not flashed yet): speaker test sounds + saved volume (I2S, background task), microSD on its own SPI bus with check, 64 KB read/write test and erase (deletes all, or formats an unreadable card; needs confirm "ERASE"; runs in background). App: Sound & SD card on the Robot tab. Mock + smoke test updated.
- 2026-12-02: Hardware test of comms-0.6.0: SD and sound both failed. comms-0.6.1 adds diagnostics. SD probe: the card answers (wiring OK), 121 MB standard SD, blank (never formatted), so it just needs Format (exFAT isn't supported by the ESP32 core, only FAT). Speaker check: BCLK/LRC/DIN all toggle, so the S3 sends sound and the fault is at the amp (power/GND, amp SD pin, unsoldered headers, speaker wires). Wiring page: backlight wire and amp SD/GAIN pins (leave unconnected) added. Default volume 60, louder curve.
