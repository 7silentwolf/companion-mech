# All-in-one humanoid prototype (from 2026-12-05)

## Why this changed
Instead of one MechaKin with one feature, build **one robot with every capability** to try things out, then split the features into separate products later. Product questions (children as users, age limits, child-safety rules, capsules, certification) are **parked** for this prototype. The earlier product docs (`product-concept.md`, `business-ip-safety.md`) stay as they are for later.

Engineering safety stays: joint limits, speed limits, E-STOP, and "stop when the app goes quiet" protect the hardware and the people near it.

## Target robot
| Part | Plan | Status |
|---|---|---|
| Head | 1 servo (turn left/right), display face, speaker | Working |
| Right arm | shoulder + elbow servos | Working |
| Left arm | shoulder + elbow servos (PCA9685 channels 3 and 4; already in the app's profile, switched off) | 2 servos to add |
| Moving | **2 DC gear motors + TB6612FNG driver** on the movement ESP32, plus a caster wheel | Parts to buy |
| Camera | **ESP32-CAM** (AI-Thinker, OV2640) as a third board, streams video over Wi-Fi to the app | Parts to buy |
| Storage | **Phone only.** Moves live in the app; the app sends a move each time it plays. SD card dropped | Done in the app (2026-12-05) |
| Training | **Written instructions** (sentences naming the parts) → step plan → play → save on the phone | Done in the app (2026-12-05) |

## Wheels: DC gear motors + TB6612FNG
Chosen over 360° servos: faster and stronger. Needs a driver board and, for driving around, a battery.

Proposed wiring (movement ESP32, all free pins; check against the board's pinout):

| TB6612FNG | Movement ESP32 / power | Note |
|---|---|---|
| PWMA | GPIO25 | left motor speed (PWM) |
| AIN1 / AIN2 | GPIO26 / GPIO33 | left motor direction |
| PWMB | GPIO32 | right motor speed (PWM) |
| BIN1 / BIN2 | GPIO18 / GPIO19 | right motor direction |
| STBY | GPIO23 | low = both motors off (E-STOP drives it low) |
| VM | battery + (6-12 V) | motor power, not the 5V logic rail |
| VCC | 3V3 | driver logic |
| GND | GND | shared with everything |
| A01/A02, B01/B02 | left motor, right motor | swap a motor's two wires if it runs backwards |

Firmware plan (movement board): a `drive` command with left/right speed -100..100 and a time limit. Motors stop on E-STOP, on the stop button, when the link to the S3 goes quiet, and when a drive command's time runs out (the app keeps sending while a button is held). Speed limit per mode, like the servos.

## Power (needed once it drives around)
Bench testing can stay on the 5V 3A adapter (wheels lifted). For a free-moving robot:
- **2S Li-ion pack** (2 × 18650, 7.4 V) with a holder and a 2S BMS/protection board, and a charger.
- Battery → TB6612 **VM** directly (motors).
- Battery → **5V buck converter, 5 A or more** (e.g. XL4015) → PCA9685 V+ (servos, amp), both ESP32s' 5V/VIN, ESP32-CAM 5V.
- 5 servos can pull 3-5 A together when they stall, which is why the buck must be 5 A or more. Keep the 470-1000 µF capacitor on the PCA9685.
- A main power switch on the battery lead.

## Camera: ESP32-CAM
- Separate board, joins the same Wi-Fi, serves an MJPEG video stream (`http://<cam-ip>:81/stream` style).
- The app gets a **Drive** screen: live video full width, with buttons on top (forward/back/left/right while held, head left/right, arm moves, STOP). Buttons send commands to the S3 over the existing WebSocket; video comes straight from the camera board.
- Wi-Fi setup the same way as the S3 (hotspot + QR printed or shown in the app).
- Needs: ESP32-CAM board + **ESP32-CAM-MB** USB programmer (or a USB-serial adapter), 5 V ≥ 500 mA.
- Local Wi-Fi first. Watching from outside the home (internet) is a later step.

## Written-instruction training (done in the app, 2026-12-05)
Teach tab → **Write it**. The user writes sentences; the app (`app/src/lib/script.ts`, no AI, works offline) turns them into a step plan, shows it, plays it on the robot, and saves it on the phone with the original text.
- New sentence, new line, or "then" / "after that" / "next" = next step. "and", commas, "while", "at the same time" = together.
- Parts: head (look left / right / ahead), right/left arm (raise / lower), right/left elbow (bend / straighten), "both arms".
- Amounts: halfway, a little, fully, 70%, to 45 degrees, by 20 degrees. Speed: slowly, quickly, in 2 seconds.
- Also: wait 1 second, go home, saved moves by name ("do wave twice"), repeat 3 times.
- Things it can't do are listed under the step (unknown words, wheels not fitted, a part not wired, a limit reached). Nothing is guessed.
- Every plan starts with a "get ready" step and is checked against the joint and speed limits before it plays.
- Wheels words ("drive forward 2 seconds") are recognised and skipped until the wheels exist.

## Storage on the phone
- Moves, modes, the digital twin and training live in the app (AsyncStorage on the phone).
- Playing a move sends the whole move to the robot (`play` with the skill inline). Nothing needs to be on the robot first.
- The robot still keeps the joint limits and modes (it enforces them) and a copy of the moves for its idle life ("Sync" on the Robot tab).
- The SD card is dropped: app section removed, firmware no longer uses it. That frees S3 GPIO4/13/14/15 and PCA9685 channel 15.

## Build order
1. Written training on today's 3 servos (done; test on the robot).
2. Add the 2 left-arm servos (channels 3/4), calibrate, switch them on in Setup.
3. Wheels on the bench (wheels lifted, adapter power): TB6612 + motors + `drive` firmware + app buttons.
4. ESP32-CAM: stream, then the Drive screen with video + buttons.
5. Battery power, then drive around.
6. Written training learns wheels ("drive forward 2 seconds, turn left").

## Shopping list
- 2 × micro servos for the left arm (same type as the others, e.g. MG90S)
- TB6612FNG motor driver module
- 2 × DC gear motors with wheels (TT "BO" motors, 3-6 V, or N20) + 1 caster wheel + a chassis plate
- ESP32-CAM (AI-Thinker, OV2640) + ESP32-CAM-MB programmer
- For battery power: 2 × 18650 cells, 2S holder, 2S BMS board, charger, 5 V 5 A buck converter (XL4015), power switch
