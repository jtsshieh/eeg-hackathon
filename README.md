# DiveSensor — IMU pipeline

End-to-end stack for streaming Arduino IMU data into a browser. First building
block for the cave-diving horror game: the player's physical motion lives on a
GY-521 (MPU6050) wired to an Arduino Nano 33 IoT, broadcast over BLE, bridged
through a Node.js process, and rendered live on a web page.

```
GY-521 ── I2C ──► Nano 33 IoT ── BLE notify ──► Node bridge ── WebSocket ──► Browser viz
```

## 1. Hardware: GY-521 → Arduino Nano 33 IoT

The Nano 33 IoT runs at 3.3 V — wire VCC to **3V3**, never to 5V.

| GY-521 pin | Nano 33 IoT pin | Notes                                    |
|------------|------------------|------------------------------------------|
| `VCC`      | `3V3`            | Module has an onboard regulator, but 3V3 is safer for the SAMD MCU's I/O lines. |
| `GND`      | `GND`            |                                          |
| `SCL`      | `A5 / SCL`       | Hardware I2C clock                       |
| `SDA`      | `A4 / SDA`       | Hardware I2C data                        |
| `XDA`      | — (leave open)   | Auxiliary I2C master, unused             |
| `XCL`      | — (leave open)   |                                          |
| `AD0`      | `GND` (or open)  | Selects I2C address `0x68` (default)     |
| `INT`      | — (leave open)   | Optional; not used by this firmware      |

The MPU6050 has internal pull-ups on SDA/SCL, so no external resistors are
needed for a single sensor on a short bench wire. For longer runs or multiple
slaves, add 4.7 kΩ pull-ups to 3V3.

## 2. Firmware

`arduino/gyro_ble/gyro_ble.ino`

Install once via the Arduino IDE Library Manager:

- **ArduinoBLE** (Arduino)

Board package: **Arduino SAMD Boards** (for the Nano 33 IoT).

Then open the sketch, select *Tools → Board → Arduino Nano 33 IoT*, pick the
serial port, and upload. The board advertises as `DiveSensor-01` and exposes
one notify characteristic (12 bytes per sample at ~50 Hz):

| Byte offset | Field           | Encoding            | Scale            |
|-------------|-----------------|---------------------|------------------|
| 0..1        | accel X         | int16, little-endian| 16384 LSB / g    |
| 2..3        | accel Y         | "                   | "                |
| 4..5        | accel Z         | "                   | "                |
| 6..7        | gyro  X         | int16, little-endian| 131 LSB / (°/s)  |
| 8..9        | gyro  Y         | "                   | "                |
| 10..11      | gyro  Z         | "                   | "                |

Service UUID: `19b10010-e8f2-537e-4f6c-d104768a1214`
IMU char UUID: `19b10011-e8f2-537e-4f6c-d104768a1214`

## 3. Node.js bridge + visualizer

```
cd server
npm install
npm start
```

Then open <http://localhost:3000>.

The bridge uses `@abandonware/noble` for BLE central duties, decodes the
12-byte packet into engineering units, and fans samples out over a WebSocket.
The browser page renders:

- A 3D orientation gizmo driven by a complementary filter (gyro integration +
  accel-based tilt correction).
- Per-axis bar meters for accel (g) and gyro (°/s).
- Live sample-rate and BLE status indicators.

### macOS BLE permissions  *(IF HANDS WON'T PAIR — READ THIS)*

The `@abandonware/noble` native module **aborts the entire process with
SIGABRT (rc=134)** if the parent terminal isn't authorised to use
Bluetooth. Symptoms:

- `npm start` prints the URLs and "Waiting for the DiveSensor BLE node..."
- A few seconds later the process exits silently
- `lsof -nP -iTCP:3000` shows nothing
- The UE HUD's L-HAND / R-HAND indicators stay red forever

**Fix**: open **System Settings → Privacy & Security → Bluetooth** and
enable the terminal you run `npm start` from (Terminal.app, iTerm,
VS Code's integrated terminal, etc.). If your terminal isn't in the list,
launch `npm start` once — macOS should prompt for access on the first run
and add it to the list. Quit/relaunch the terminal afterwards.

`unauthorized` / `unsupported` BLE states are also surfaced explicitly in
the bridge log so you can tell permissions apart from missing-board issues.

If `noble` fails to install at all, you may need Xcode command-line tools:
`xcode-select --install`.

### Re-flashing / power-cycling the board

The bridge resumes scanning automatically when the peripheral disconnects, so
flashing a new sketch or rebooting the Arduino will reconnect without
restarting the server.

## Next steps

- Add more sensor nodes — the bridge currently latches the first peripheral
  it sees; extend it to track multiple peripherals keyed by address.
- Pipe samples into the game engine over the same WebSocket (or a UDP
  side-channel if latency matters).
- Calibrate gyro bias on the device once the rig is mounted.
