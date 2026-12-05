# MechaKin Knowledge Base (v2)

Working name: **MechaKin** (alternatives: Capsoids, BytePals, Zorix, Kinbotz). Check trademark availability with IP India before committing.

## Goal
A physical robotic-creature ecosystem for kids under 18 in India. A child buys a sealed mystery capsule, discovers an original robotic creature, bonds with it, trains it through a phone app, and enters friendly (non-destructive) competitions. Revenue: robots, capsules, parts/accessories, events, sponsorships, media.

## Technology backbone ("rrr")
Smartphone = AI brain and microphone. Robot = execution layer with low-cost controllers. AI never drives motors directly: request -> AI -> validated movement sequence -> movement controller. Modes (friendly, gaming...) are data files loaded from storage, not code. Training happens in the app and its results are saved to the robot as data.

## Direction (2026-12-05)
Building **one all-in-one humanoid prototype** first: head + two arms (5 servos), wheels (DC motors), camera with live video in the app, sound, face, written-instruction training, everything saved on the phone. Features get split into products later; child/age/product questions are parked. Plan: `docs/humanoid-prototype-plan.md`.

## Status (2026-11-25)
Idea stage. No company yet. Trial-1 hardware is wired as the two-board layout in `docs/wiring-pins.md` (ESP32-S3 comms + display, regular ESP32 movement + PCA9685 + 3 servos + stop button). No speaker or SD card yet.
- **First full-loop test passed on 2026-11-23** (`docs/trial-1-test-log.md`): phone app → Wi-Fi → S3 → UART → ESP32 → PCA9685 → servos, plus display, STOP and skills.
- Firmware for both boards compiles, is flashed, and the UART link between them works.
- The display shows a face (eyes with pupils, mouth, colour per mode), plus QR codes for Wi-Fi setup.
- The robot's Wi-Fi is set without re-flashing (setup hotspot page or app).
- Mobile app v0.1 (Expo) works with the robot. Next: calibrate the servos, test on a cardboard mock-up, try training, then add the speaker.
- **Laptop warning:** the laptop's disk showed filesystem corruption on 2026-11-23, and 4 files reached GitHub as zero bytes (repaired 2026-11-25). Check the disk (`dev-setup.md`) and push after every session.

## Contents
- `docs/humanoid-prototype-plan.md` - **current plan**: all-in-one humanoid (5 servos, wheels, camera, written training, phone storage), wiring for the motor driver, power, shopping list
- `docs/trial-1-plan.md` - what trial 1 includes and build order
- `docs/step-1-servo-test.md` - wiring and code for the first servo test
- `docs/mode-and-skill-format.md` - mode, skill, profile and training file formats
- `docs/app-robot-protocol.md` - WebSocket messages between app and robot, and the UART link between the boards
- `docs/dev-setup.md` - laptop tools, which board is on which port, build/flash/run commands, gotchas
- `docs/trial-1-test-log.md` - results of hardware test sessions, lessons, where to resume
- `docs/wiring-pins.html` / `wiring-pins.md` - pin-by-pin wiring for both boards, display, PCA9685, stop button (open the HTML in a browser)
- `docs/architecture.md` - combined technical architecture
- `docs/product-concept.md` - capsule, creatures, competitions, revenue
- `docs/business-ip-safety.md` - IP, child safety, compliance, costs, risks
- `docs/parts-list.md` - parts bought and still-needed items
- `docs/decisions-and-next-steps.md` - decisions, open questions, log
- Code lives next to the KB: `../app` (mobile app), `../firmware` (both boards), `../tools` (mock robot, QR generator)
- `sources/` - add the original PDFs here (Pokemon_IP_Protection.pdf, rrr.pdf)

## Caveat
Costs, BIS standards, pin mappings and legal points are unverified. Confirm with suppliers, datasheets, BIS and an Indian IP lawyer.
