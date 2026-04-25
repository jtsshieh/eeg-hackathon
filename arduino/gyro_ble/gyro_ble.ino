// Cave-dive horror game — IMU node
// Streams raw MPU6050 samples over BLE notify at ~50 Hz.
//
// Board:    Arduino Nano 33 IoT
// Sensor:   GY-521 (MPU6050) over I2C
// Library:  ArduinoBLE (Tools -> Manage Libraries)
//
// Wire format of the IMU characteristic (12 bytes, little-endian int16):
//   [ax, ay, az, gx, gy, gz]
// Accel scale: +/- 2g    -> 16384 LSB/g
// Gyro  scale: +/- 250 dps -> 131 LSB/(deg/s)

#include <Wire.h>
#include <ArduinoBLE.h>

// Per-board identity. Flash the LEFT-hand board with DEVICE_ID 1 and the
// RIGHT-hand board with DEVICE_ID 2. The bridge keys hands off the
// advertised name suffix.
#ifndef DEVICE_ID
#define DEVICE_ID 1
#endif
#if DEVICE_ID == 1
  #define DEVICE_NAME_STR "DiveSensor-01"
#elif DEVICE_ID == 2
  #define DEVICE_NAME_STR "DiveSensor-02"
#else
  #error "DEVICE_ID must be 1 or 2"
#endif

static const uint8_t MPU_ADDR     = 0x68;
static const uint8_t REG_PWR_MGMT = 0x6B;
static const uint8_t REG_GYRO_CFG = 0x1B;
static const uint8_t REG_ACCEL_CFG= 0x1C;
static const uint8_t REG_ACCEL_X  = 0x3B; // start of 14 byte accel/temp/gyro burst

static const char* DEVICE_NAME    = DEVICE_NAME_STR;
static const char* SERVICE_UUID   = "19b10010-e8f2-537e-4f6c-d104768a1214";
static const char* IMU_CHAR_UUID  = "19b10011-e8f2-537e-4f6c-d104768a1214";

BLEService imuService(SERVICE_UUID);
BLECharacteristic imuChar(IMU_CHAR_UUID, BLERead | BLENotify, 12, true);

static const uint16_t SAMPLE_PERIOD_MS = 20; // 50 Hz
static const uint16_t DEBUG_PERIOD_MS  = 500; // print to Serial twice per second
unsigned long lastSampleAt = 0;
unsigned long lastDebugAt  = 0;

// On-device gyro bias, computed once in setup() while the board is at rest.
// Each MPU6050 has an intrinsic offset of a few dps per axis (datasheet:
// ±20 dps typical). Subtracting it on the device gives the host clean
// samples without needing a separate calibration step.
int16_t gxBias = 0, gyBias = 0, gzBias = 0;
static const uint16_t CALIBRATION_SAMPLES = 75;   // ~1.5s at 50 Hz

void mpuWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

bool mpuReadIMU(int16_t* ax, int16_t* ay, int16_t* az,
                int16_t* gx, int16_t* gy, int16_t* gz) {
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(REG_ACCEL_X);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)MPU_ADDR, 14) != 14) return false;

  *ax = (int16_t)((Wire.read() << 8) | Wire.read());
  *ay = (int16_t)((Wire.read() << 8) | Wire.read());
  *az = (int16_t)((Wire.read() << 8) | Wire.read());
  (void)Wire.read(); (void)Wire.read(); // skip temperature
  *gx = (int16_t)((Wire.read() << 8) | Wire.read());
  *gy = (int16_t)((Wire.read() << 8) | Wire.read());
  *gz = (int16_t)((Wire.read() << 8) | Wire.read());
  return true;
}

void setup() {
  Serial.begin(115200);
  // Don't block on Serial — sensor must run headless once flashed.

  Wire.begin();
  Wire.setClock(400000); // fast-mode I2C

  // Wake the MPU6050 (clears sleep bit) and pin clocksource to PLL/X gyro.
  mpuWrite(REG_PWR_MGMT,  0x01);
  mpuWrite(REG_GYRO_CFG,  0x00); // +/- 250 dps
  mpuWrite(REG_ACCEL_CFG, 0x00); // +/- 2g

  // ---- Startup gyro zeroing ----
  // Sample the gyro at rest for ~1.5s; average per axis as the bias to
  // subtract from every subsequent sample. Hold the board still while the
  // onboard LED is off (before BLE.advertise()) to capture a clean bias.
  delay(150);   // let the I2C bus + MPU stabilise
  int32_t sxAcc = 0, syAcc = 0, szAcc = 0;
  uint16_t collected = 0;
  while (collected < CALIBRATION_SAMPLES) {
    int16_t ax, ay, az, gx, gy, gz;
    if (mpuReadIMU(&ax, &ay, &az, &gx, &gy, &gz)) {
      sxAcc += gx; syAcc += gy; szAcc += gz;
      collected++;
    }
    delay(SAMPLE_PERIOD_MS);
  }
  gxBias = (int16_t)(sxAcc / (int32_t)CALIBRATION_SAMPLES);
  gyBias = (int16_t)(syAcc / (int32_t)CALIBRATION_SAMPLES);
  gzBias = (int16_t)(szAcc / (int32_t)CALIBRATION_SAMPLES);
  Serial.print("Gyro bias dps: x="); Serial.print(gxBias / 131.0f, 2);
  Serial.print(" y=");                Serial.print(gyBias / 131.0f, 2);
  Serial.print(" z=");                Serial.println(gzBias / 131.0f, 2);

  if (!BLE.begin()) {
    Serial.println("BLE init failed");
    while (1) { delay(1000); }
  }

  BLE.setLocalName(DEVICE_NAME);
  BLE.setDeviceName(DEVICE_NAME);
  BLE.setAdvertisedService(imuService);
  imuService.addCharacteristic(imuChar);
  BLE.addService(imuService);

  uint8_t zero[12] = {0};
  imuChar.writeValue(zero, sizeof(zero));

  BLE.advertise();
  Serial.print("Advertising as ");
  Serial.println(DEVICE_NAME);
}

void loop() {
  BLEDevice central = BLE.central();
  if (!central) return;

  Serial.print("Connected: ");
  Serial.println(central.address());

  while (central.connected()) {
    unsigned long now = millis();
    if (now - lastSampleAt < SAMPLE_PERIOD_MS) continue;
    lastSampleAt = now;

    int16_t ax, ay, az, gx, gy, gz;
    if (!mpuReadIMU(&ax, &ay, &az, &gx, &gy, &gz)) continue;

    // Apply the per-board startup bias so downstream consumers see ≈0 at rest.
    gx -= gxBias;
    gy -= gyBias;
    gz -= gzBias;

    uint8_t buf[12];
    buf[0]  = ax & 0xFF; buf[1]  = (ax >> 8) & 0xFF;
    buf[2]  = ay & 0xFF; buf[3]  = (ay >> 8) & 0xFF;
    buf[4]  = az & 0xFF; buf[5]  = (az >> 8) & 0xFF;
    buf[6]  = gx & 0xFF; buf[7]  = (gx >> 8) & 0xFF;
    buf[8]  = gy & 0xFF; buf[9]  = (gy >> 8) & 0xFF;
    buf[10] = gz & 0xFF; buf[11] = (gz >> 8) & 0xFF;

    imuChar.writeValue(buf, sizeof(buf));

    if (now - lastDebugAt >= DEBUG_PERIOD_MS) {
      lastDebugAt = now;
      // Engineering units, printed straight from the source so you can compare
      // them to whatever the browser shows. At rest one accel axis should read
      // ~1.00 g (gravity) and gyro should sit near 0.0 dps.
      float axg = ax / 16384.0f, ayg = ay / 16384.0f, azg = az / 16384.0f;
      float gxd = gx / 131.0f,   gyd = gy / 131.0f,   gzd = gz / 131.0f;
      Serial.print("ACCEL g  x="); Serial.print(axg, 2);
      Serial.print(" y=");          Serial.print(ayg, 2);
      Serial.print(" z=");          Serial.print(azg, 2);
      Serial.print("   GYRO dps  x="); Serial.print(gxd, 1);
      Serial.print(" y=");              Serial.print(gyd, 1);
      Serial.print(" z=");              Serial.println(gzd, 1);
    }
  }

  Serial.println("Disconnected");
}
