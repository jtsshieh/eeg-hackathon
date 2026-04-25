# CaveDiving — Unreal Engine 5.7

First-person cave diving game driven by two Arduino IMU controllers
(one in each hand). Hand orientation steers the camera; a swimming
arm-stroke gesture is detected from the accelerometer and converted into
a forward thrust impulse with water drag.

```
GY-521 ─► Nano 33 IoT (×2) ─► Node bridge ─► WS json (left/right) ─► UE IMUBridgeSubsystem
                                                                       │
                                                                       ├─ Madgwick filter / hand
                                                                       ├─ stroke detector / hand
                                                                       └─ fused yaw/pitch + OnSwimStroke
```

## Hardware

Two Arduino Nano 33 IoT boards, each wired to a GY-521 (MPU6050) per
the diagram in `../README.md`. The firmware in `../arduino/gyro_ble/`
takes a `DEVICE_ID` define:

```bash
# left hand
arduino-cli compile -b arduino:samd:nano_33_iot --build-property "build.extra_flags=-DDEVICE_ID=1"
# right hand
arduino-cli compile -b arduino:samd:nano_33_iot --build-property "build.extra_flags=-DDEVICE_ID=2"
```

(Equivalently: edit `gyro_ble.ino` and flip `DEVICE_ID` between `1`
and `2` between the two flashes.) The boards advertise as
`DiveSensor-01` and `DiveSensor-02`; the bridge keys hand routing off
that suffix.

## Bridge

```bash
cd ../server
npm start
```

Connects to both boards over BLE, decodes 12-byte IMU packets at 50 Hz,
and broadcasts `{ type: "sample", hand: "left"|"right", t, accel, gyro }`
on `ws://localhost:3000/`. Status messages include per-hand connection
state under `hands: { left, right }`.

## Build

```bash
./setup.sh
```

That generates project files, builds both targets (`CaveDivingEditor` and
`CaveDiving`), and creates the rpath symlinks the binary needs. Outputs
land in `Binaries/Mac/`.

Manual equivalent (if you need to debug a step):

```bash
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
"/Users/Shared/Epic Games/UE_5.7/Engine/Build/BatchFiles/Mac/Build.sh" \
    CaveDivingEditor Mac Development \
    -Project="$(pwd)/CaveDiving.uproject" -WaitMutex -FromMsBuild
```

## Run

```bash
./run.sh
```

That launches `UnrealEditor` in `-game` mode against the uncooked project,
which is the standard "Standalone Game" workflow — no cook step needed.

**First launch will spend ~5–10 minutes compiling shaders** (Lumen + volumetric
fog produces a few thousand permutations). Subsequent launches are fast
because the shader cache is on disk.

Optionally start the bridge first so the IMU input connects on launch:

```bash
( cd ../server && npm start ) &
./run.sh
```

### Why not run `Binaries/Mac/CaveDiving` directly?

The Development binary's `@rpath` chain assumes either the engine is
symlinked at `Binaries/UE/Engine/` (we set that up automatically) **and**
that the project's content has been cooked. Without a cook pass it fails
to load the global shader library. If you really want a self-contained
binary, run a cook + package via `RunUAT.sh BuildCookRun`. For development,
`./run.sh` is the right answer.

## Controls

- **IMU (preferred):** average yaw of both hands drives the camera; a
  hand stroke (peak |linear accel| > 1.4 g, 350 ms refractory per hand)
  fires a forward impulse. `R` re-centers yaw to "currently facing".
- **Keyboard fallback (no IMU):** mouse to look, `W`/`S` to swim, `R`
  to recenter.

## Game

- Procedural 240-ring meandering tunnel with two pinch sections and
  random stalactites/stalagmites.
- 6-minute oxygen tank, depletes faster the deeper you go.
- Bright teal beacon at the end of the tunnel — touch it to escape.
- HUD shows oxygen, depth, and per-hand connection state.

## Code map

| File | Role |
|------|------|
| `Source/CaveDiving/Public/IMUBridgeSubsystem.h` (+ `.cpp`) | Long-lived `UGameInstanceSubsystem` that owns the WebSocket, runs Madgwick + stroke detection per hand, broadcasts `OnSwimStroke`. |
| `CaveDivingCharacter.{h,cpp}` | First-person pawn. Reads bridge each tick, drives camera rotation, applies stroke impulses, water drag, wall slide. |
| `CaveTunnelGenerator.{h,cpp}` | Procedural cave: hermite-curve spine + noise-displaced rings + cone-stub stalactites in a `UProceduralMeshComponent`. |
| `CaveDivingGameMode.{h,cpp}` | Spawns the tunnel, fog, post-process, ambient lights, exit trigger, and player at runtime. Owns oxygen + win/lose state. |
| `CaveExitTrigger.{h,cpp}` | Sphere overlap volume placed at the cave exit; flips GameMode to `Escaped`. |
| `CaveDivingHUD.{h,cpp}` | Canvas-drawn O2 bar + depth + hand connection indicators + win/lose banner. |

## Realism: what's done in code, what needs the editor

**Done from code (no editor required):**

- Volumetric exponential height fog tuned for murky water
  (teal inscatter, scattering distribution 0.35, extinction 2.5).
- Camera + global post-process: cool color grade, chromatic aberration,
  vignette, AO, Lumen GI/reflections, auto-exposure.
- Headlamp `USpotLightComponent` with 2.5× volumetric scattering for
  god-ray cones in the fog.
- Ambient cool/warm point-light dots scattered along the tunnel spine
  for depth perception in zero ambient light.
- Bright teal beacon at the cave exit visible through the fog.

**Manual editor pass (recommended for higher realism):**

- Drop in a real wet-rock master material on
  `CaveTunnelGenerator.WallMaterial`. The fallback uses an engine
  built-in tinted to limestone, but a Quixel rock material with macro+
  detail normals and triplanar mapping would transform the look.
- Add a Niagara bubble emitter to the player camera and assign a
  suspended-particulate system to make the water feel populated.
- Drop in a SoundCue ambient drone + regulator-breath SFX.
- Add a caustics decal projector for the cave entrance.

None of those are required for the game to compile or be playable —
they're sensory polish that requires `.uasset` authoring.
