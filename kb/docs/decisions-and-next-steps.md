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

- **2026-12-05: one all-in-one humanoid prototype first** (`humanoid-prototype-plan.md`). Product questions (children, age limits, child-safety rules, capsules) are parked for the prototype. Engineering safety (limits, E-STOP) stays.
- Wheels: 2 DC gear motors + TB6612FNG on the movement ESP32 (chosen over 360° servos). Camera: separate ESP32-CAM streaming to the app, with control buttons on the video screen.
- Storage: everything on the phone. The SD card is dropped; the app sends a move each time it plays.
- Training by written instructions (sentences naming the parts) → step plan, no AI (`app/src/lib/script.ts`).

## Open decisions
1. Capsule contents: complete creature / unfolding creature / body shell on common base?
2. What is the surprise: whole creature or rarity/traits?
3. Size: 10-15 cm / 20-30 cm / 30-50 cm?
4. Competition style: physical contact / sensor scoring / hybrid?
5. Training depth: behaviour-based / programmable / both?
6. ~~Locomotion for v1~~: decided 2026-12-05, wheels (DC gear motors).
7. Prototype budget.
8. Final product name (check trademark).

## Current step (2026-12-02, resume 2026-12-03)
Flashed: comms-0.6.1 (S3) + move-0.3.0. Speaker and SD card are wired; the app has Robot tab → Sound & SD card. Robot IP was 192.168.1.24 (`mechakin.local`). After every flash, its first Wi-Fi join failed and the 30 s retry worked.
1. **Confirm the amp power pins.** Sound works with the amp on the PCA9685 ("VCC and GND"). The KB assumes channel 14's middle pin (V+, 5V from the servo adapter) and its outer GND. If it is on the end header's VCC (3.3V from the movement ESP32), move it to V+. Update `wiring-pins.md` if it differs.
2. **SD card still can't be used.** Facts so far:
   - At 400 kHz the card answers and reports as a 121 MB standard-capacity "SD" card, blank (no boot signature in sector 0).
   - Mounting fails at 10 and 4 MHz, and **Format failed** (the app showed "No card answered").
   - So: either the card is a small old card that formats badly, or the bus is unreliable above 400 kHz (long jumpers, a loose or unsoldered pin, the module's level shifter). If the card's label says 8/16 GB, the size read is wrong, which points to a signal problem.
   - Next: check the card's printed size. Try formatting it FAT32 on the laptop (a card reader + `mkfs.vfat`, or the Disks app) and/or try another card. Firmware: report the exact FatFs error codes, mount and format at 400 kHz-1 MHz, and add a raw read/write test at low speed.
3. Then: the remaining Teach-mode issue (user said 2026-11-27 it "is not working as expected still"; details not given yet). Calibration, cardboard mock-up, Train on the real robot, as before.

Earlier steps (flash, Wi-Fi setup, face check) are done.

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
- 2026-12-02: Sound works with the amp powered from the PCA9685 instead of the S3's 5V pin (the S3's 5V pin gave no usable power). Diagram and tables: amp VIN/GND on PCA9685 channel 14 (V+/GND). SD card: found at 400 kHz (121 MB, blank) but mount and format fail; continue 2026-12-03 (see Current step).
- 2026-12-05: comms-0.6.2 (flashed): after every power-on/restart the display shows the Wi-Fi setup QR and the hotspot is on for 60 s, while the saved Wi-Fi joins in the background (retried every 12 s). Then it carries on with the saved Wi-Fi, or stays in setup if that isn't there. A later successful retry switches over without restarting (a restart would show the window again). Chosen by the user over "always QR" and "QR until skipped". Tested: the robot is at a new place (saved "Airtel_White-house" out of range), so it stays on the QR.
- 2026-12-05: Wi-Fi setup without typing the name. Android doesn't let apps read the phone's saved networks or passwords, so: the robot scans (`scan_wifi`, comms-0.6.3, flashed) and the app lists the 2.4 GHz networks it hears to tap; the password can be read from the phone's own Wi-Fi Share QR (screenshot → expo-image-picker + expo-camera `scanFromURLAsync`, or live camera scan of another phone). Parser `app/src/lib/wifiqr.ts` with tests (26 app tests). Not yet tested on the robot (it was on its hotspot, away from the saved network).
- 2026-12-05: comms-0.6.4 (flashed): the QR setup page shows nearby networks in a dropdown (signal, lock, saved one pre-selected) and asks only for the password; "Other / hidden network" for typing a name. Robot now on "Dreamsvision Thekkilakadan" (IP 192.168.1.10). `scan_wifi` tested on the robot: 3 networks found.
- 2026-12-05: comms-0.7.0 (flashed): face and sound in sync. App sounds show a matching face; the mouth animates with any sound; reactions play matching sounds (wake, yawn, levelup, happy, sad, confused, chirp on hello, alert on E-STOP, beep on release), with an app switch (`set_sound_fx`, saved). New sounds: confused, wake, yawn, levelup. Checked on the robot: chirp → happy face, sad → sad face.
- 2026-12-05: New direction: one all-in-one humanoid prototype (5 servos, wheels with DC motors + TB6612FNG, ESP32-CAM live video with control buttons, written-instruction training, phone-only storage). Product/child questions parked. App: Teach tab → "Write it" (sentences → plan → play → save on phone, 9 new tests, 35 in total); step-by-step teaching also saves on the phone only; SD section removed from the app (Sound card only).
- 2026-12-05: comms-0.7.1 (flashed): SD card off in firmware (`USE_SD 0`, pins free, SD commands reply with an error).
