# Cave Diving — Recovery Operation Vahl

A first-person survival cave-dive simulator built for hardware controllers.
You play a recovery diver searching for **Dr. Eline Vahl**, a glaciologist
who entered a flooded ice-cave system 41 hours ago and never came back.
Your job is to follow her line into the sump, find her body, recover her
data slate, and escape before your air runs out.

The game is steered by two motion-sensing controllers strapped to your
hands and a phone strapped to your forearm that acts as the dive computer.
The whole rig is talking to a single Mac running the game, the bridge,
and the dive HUD — no internet required.

---

## What the experience is

You are alone underwater. You have a headlamp, two hands, an air tank,
and a phone on your wrist. Light only reaches as far as the beam; the
water beyond is dark and full of suspended limestone particulate. You
swim by **moving your arms** in a swim stroke; you tilt your **head and
hands** to look around; you **inhale** to rise and **exhale** to sink;
you **brush a wall** and the phone buzzes against your skin.

There is no ammunition, no enemies, no jump scares from creatures. The
horror is environmental: depth, narrowing passages, your own breathing
rate, the line of guide rope going slack ahead of you, and the silt that
follows your fin kicks until you can't see your own arm.

---

## The dive

A single dive runs ~10 minutes if you swim cleanly. You start at the
**Entrance Pool**, where Vahl's tether is anchored. The tether runs into
a meandering passage and reaches a wide chamber called **The Cathedral**
— this is where you find Vahl's primary tank with a slow trickle of
bubbles still escaping the cracked valve.

Past the Cathedral is **The Squeeze**, a passage barely wider than a
diver. As you exit it, the line goes slack. Look back: it has been cut.
**This is the point of no return.** From here on you are not following
Vahl's line — you're navigating from memory and from the data on your
slate.

Past the Squeeze is the **Sump**, the deepest section. Here Vahl's body
rests against the wall in the dim warm beam of her still-burning primary
light. Pick up the slate (touch the cyan flicker beside her) and the
HUD's objective flips from `RECOVER VAHL'S SLATE` to `ESCAPE TO
ENTRANCE`. Now turn around and live.

Three **air pockets** are hidden at chamber ceilings along the way —
small bubbles of trapped air that refill your tank if you surface above
their water-line. You can spot them by the warm orange ceiling glow
visible through the fog. Branching passages off the main spine lead to
dead ends; some hold setpieces and one is dangerously easy to mistake
for the way out.

---

## Failure states

Each ends with a short cinematic — no quick-save, no reload, just a
respawn back at the Entrance Pool with a counter that ticks up.

- **Out of air** — drown. Camera tilts and sinks; bubbles streaming past
  the mask trail off; vignette closes; fade to black.
- **Lost** — silt fills the frame; light cone fills with particulate;
  compass spins; muffled voice underwater says your character's name;
  hard cut to black.
- **Squeeze panic** — wall textures crowd via FOV distortion; gas
  consumption doubles from heart rate; scrape audio overpowers ambient;
  cut to black.
- **Ascent rupture** — internal cracking sound; chromatic aberration
  spikes; bubble stream goes briefly arterial-red; fade to white.

---

## The hardware rig

The whole setup runs on three pieces and a Mac:

| Piece | What it does |
|---|---|
| **Two Arduinos** (Nano 33 IoT + GY-521 MPU6050 IMU each) | One in each hand. Each board reads accelerometer + gyro at 50 Hz, broadcasts over Bluetooth LE. Boards advertise as `DiveSensor-01` and `DiveSensor-02`. The board does on-device gyro-bias calibration during the first ~1.5 s after reset, so subsequent samples read clean. |
| **Phone** (iPhone, runs the Cave Diving companion app) | Mounted on the forearm. Subscribes to a WebSocket from the bridge, plays haptic patterns on impacts and alarms, plays audio cues, and renders the dive HUD in a webview. |
| **Mac** (runs the game + the bridge + serves the HUD) | Unreal Engine 5.7 game in the foreground, Node.js bridge in a terminal. The Mac scans BLE for the two boards, decodes their IMU packets, and broadcasts them over WebSocket. UE consumes that stream and drives the camera + swim impulses. |

The dive HUD displayed on the phone is a real-dive-computer-style
landscape layout:

- **DEPTH** dominates the centre (cyan, glowing, with a max-depth badge
  underneath). Goes orange at 30 m and pulsing red below 40 m.
- **GAS** (top-left) — percentage of tank remaining, with a bar.
- **AIR TIME** (bottom-left) — minutes of gas left at the current
  depth-adjusted consumption rate. Goes warn / red as it drops.
- **NDL** (top-right) — coarse no-decompression-limit estimate.
- **DIVE TIME** (bottom-right) — elapsed since dive start.

A central status banner at the top flashes labels driven by the game:
`OBJECTIVE: RECOVER VAHL'S SLATE`, `LINE TWITCH`, `LINE CUT — NO
RETURN`, `SUIT IMPACT`, `WARN: LOW AIR`, `OUT OF AIR`.

---

## Controls

The IMUs are the primary controls. Mouse + keyboard is a fully equivalent
fallback so you can play without the rig.

| Action | IMU | Keyboard |
|---|---|---|
| Look around | tilt head / hands | mouse |
| Swim forward | swim-stroke gesture (peak detection on accel ≥ 1.4 g, 350 ms refractory per hand) | `W` (continuous) |
| Strafe back | reverse stroke | `S` |
| Breathe in (rise) | — | `Space` (held) |
| Breathe out (sink) | — | `LeftShift` (held) |
| Recentre yaw | press the rig's recentre button | `R` |
| Pause | — | `Esc` |

Buoyancy auto-recentres toward neutral when you stop holding a breath
key, so trim is something you maintain actively — float mid-water by
not pressing anything.

---

## The setting and tone

The cave is **subglacial Arctic**, not tropical. The palette runs from
pale cyan-white at the surface, through crushed blue at mid-cave, to
near-black in the sump. Volumetric fog is heavy. The headlamp is a
narrow cone with strong volumetric scattering — light visibly thickens
through water and silt. Walls are textured limestone with macro and
micro detail; stalactites hang from ring positions; ambient
bioluminescent point lights along the spine give a faint sense of
forward progress.

A scare director runs through the dive, firing authored beats keyed to
spine progress + dive time:

- **Distant click** at 90 s
- **Line twitch** when you enter Passage A
- **Vahl's cutter** on the floor mid-passage
- **Vahl's tank** in the Cathedral, valve cracked
- **Line cut** at the Squeeze exit (climax)
- **Light flicker** in the deep
- **Vahl's body** in the Sump (climax)

Each beat dispatches a label, an audio cue, and a haptic pattern through
the bridge to the phone. The game side flashes the label across the dive
HUD; the phone buzzes and plays the cue.

---

## Key safety design choices

- The slate **must** be recovered before the exit chamber will count as
  an escape — touching the exit beacon without the slate gives you
  `FIND THE SLATE FIRST` and a `warn` haptic, not a win.
- The squeeze is **wide enough to fit** at every point — pinch radius
  scales were chosen so per-ring noise can't punch the passage smaller
  than the player's collision capsule.
- Wall friction is light (`0.92` slide multiplier), so brushing the cave
  wall doesn't grab you and stop you in place.
- Three air pockets at chamber ceilings refill the tank if you surface
  above their water-line — a real cenote feature, not an arcade
  pickup.

---

## What this directory contains

| Folder | What's in it |
|---|---|
| `arduino/gyro_ble/` | Single Arduino sketch flashed to both boards (`-DDEVICE_ID=1` for left, `-DDEVICE_ID=2` for right). 50 Hz IMU broadcast over BLE notify. |
| `server/` | Node.js bridge — BLE central + Express + 3 WebSocket channels. Hosts the dive-pairing dashboard and the phone HUD. Includes per-hand calibration endpoints. |
| `cavediving_ue/` | Unreal Engine 5.7 C++ project. Contains the procedural cave generator, the IMU bridge subsystem, the diver pawn, the horror director, the air pockets, the slate recovery trigger, and the in-game HUD. Run with `./cavediving_ue/run.sh`. |
| `cavedivingapp/` | The iOS companion app (Swift + SwiftUI). Pairs over QR + WebSocket, plays Core Haptics patterns, plays audio cues, displays the HUD as a webview. |
| `cavern-walls-ue/` | The PBR texture set imported by the cave generator at editor bootstrap (albedo / normal / roughness / AO / height / metallic). |
| `docs/` | Wiring diagrams. |

---

## Running the whole stack

Three terminals, in this order:

```bash
# 1. Bridge (must have macOS Bluetooth permission granted to the terminal app)
cd server && npm start

# 2. Game
cd cavediving_ue && ./run.sh

# 3. Phone:
#    - Open the iOS companion app
#    - Scan the QR shown in http://localhost:3000/  (Link Companion button)
#    - The HUD webview loads automatically
```

When all three are up:

- the **dashboard** at `http://localhost:3000/` shows live attitude
  indicators for both hands, calibration buttons, and a live table of
  every advertising BLE device the bridge has seen,
- the **game** running in the Unreal window pulls IMU samples from the
  bridge every frame,
- the **phone HUD** at `http://localhost:3000/hud` (loaded by the
  companion app) renders dive-computer telemetry sent by the game.

If the hands won't pair, open `http://localhost:3000/status` for a JSON
dump of every peripheral the bridge has heard advertising — the most
common cause is macOS Bluetooth permission not granted to the terminal
running `npm start`. The bridge will print a clear diagnostic in that
case.

---

## Status

Single-player, single-dive, ~10–15 minute experience. Built incrementally
from a Three.js prototype design spec, ported to UE5 for the visual
fidelity (Lumen GI, volumetric fog, Nanite-friendly procedural mesh).
The hardware integration runs over BLE rather than the original spec's
Web Serial — same controllers, same intent, different transport.
