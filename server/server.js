// BLE -> WebSocket bridge for the DiveSensor Arduino node, plus the
// companion-app pairing channel.
//
// Two WebSocket paths:
//   /           browser game/telemetry clients  (existing)
//   /companion  phone companion apps             (new)
//
// The server forwards typed control messages from game clients to every
// connected companion so the game can trigger haptics, audio, vitals, or
// webview content on the phone strapped to the player's arm.

const os = require('os');
const path = require('path');
const http = require('http');
const express = require('express');
const { WebSocketServer } = require('ws');
const QRCode = require('qrcode');

// `@abandonware/noble` is a native module that calls abort() when macOS
// Bluetooth permission isn't granted to the parent terminal — that takes
// the whole bridge down. Catch the load error AND any uncaught native
// crashes so the HTTP / WebSocket halves keep running and we surface a
// useful diagnostic message instead of dying silently.
let noble = null;
let bleLoadError = null;
try {
  noble = require('@abandonware/noble');
} catch (err) {
  bleLoadError = err;
  console.error('[ble] failed to load noble:', err.message);
}

process.on('uncaughtException', (err) => {
  console.error('[bridge] uncaught exception (continuing):', err && err.stack ? err.stack : err);
});
process.on('unhandledRejection', (reason) => {
  console.error('[bridge] unhandled rejection (continuing):', reason);
});

const PORT = process.env.PORT ? Number(process.env.PORT) : 3000;

const SERVICE_UUID  = '19b10010e8f2537e4f6cd104768a1214';
const IMU_CHAR_UUID = '19b10011e8f2537e4f6cd104768a1214';

const ACCEL_LSB_PER_G   = 16384; // +/- 2g
const GYRO_LSB_PER_DPS  = 131;   // +/- 250 dps

// ----- LAN IP discovery -----------------------------------------------------

function detectLanIp() {
  const ifaces = os.networkInterfaces();
  // Prefer en0 (Wi-Fi on macOS) when present, then any other non-internal v4.
  const ordered = [];
  if (ifaces.en0) ordered.push(...ifaces.en0.map((a) => ({ ...a, name: 'en0' })));
  for (const [name, addrs] of Object.entries(ifaces)) {
    if (name === 'en0') continue;
    ordered.push(...addrs.map((a) => ({ ...a, name })));
  }
  for (const addr of ordered) {
    if (addr.family === 'IPv4' && !addr.internal) return addr.address;
  }
  return '127.0.0.1';
}

const LAN_IP = detectLanIp();

// ----- HTTP + static --------------------------------------------------------

const app = express();
app.use(express.json({ limit: '256kb' }));
app.use(express.static(path.join(__dirname, 'public')));
app.use('/hud', express.static(path.join(__dirname, 'hud')));

// Pairing info: the URL the phone will hit after scanning.
function companionUrl() {
  return `ws://${LAN_IP}:${PORT}/companion`;
}

// Base http URL so the phone can load /hud in its webview.
function companionHttpBase() {
  return `http://${LAN_IP}:${PORT}`;
}

// Calibration control endpoints. POST /calibrate?hand=left starts the
// 80-sample zero-rate procedure. GET /calibration returns the current state
// (pollable from the web UI as a fallback to the WS messages).
app.post('/calibrate', (req, res) => {
  const hand = String(req.query.hand || '').toLowerCase();
  if (hand !== 'left' && hand !== 'right') {
    return res.status(400).json({ error: 'hand must be "left" or "right"' });
  }
  if (!peripheralsByHand[hand]) {
    return res.status(409).json({ error: `${hand} hand is not paired yet` });
  }
  startCalibration(hand);
  res.json({ ok: true, hand, status: calibration[hand].status, target: CALIBRATION_TARGET_SAMPLES });
});

// ----- Sample recording (for empirical stroke-detection tuning) ------------
//
// POST /record/start    — start capturing every IMU sample with timestamps
// POST /record/stop     — stop, return sample count + duration
// GET  /record/csv      — download the last recording as CSV
//
// While recording, both hands' samples land in `currentRecording.samples`
// with monotonic millisecond offsets from the recording start. The CSV
// columns are: t_ms,hand,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps
//
// Workflow:
//   1. POST /record/start
//   2. Perform a swim motion with the controllers
//   3. POST /record/stop
//   4. GET  /record/csv → save to disk → analyse
let currentRecording = null;
let lastRecording    = null;

app.post('/record/start', (_req, res) => {
  currentRecording = { startedAt: Date.now(), samples: [] };
  console.log('[record] started');
  res.json({ ok: true });
});

app.post('/record/stop', (_req, res) => {
  if (!currentRecording) return res.status(409).json({ error: 'no recording in progress' });
  lastRecording = currentRecording;
  const count = currentRecording.samples.length;
  const ms    = Date.now() - currentRecording.startedAt;
  currentRecording = null;
  console.log(`[record] stopped — ${count} samples over ${ms} ms`);
  res.json({ ok: true, samples: count, durationMs: ms });
});

app.get('/record/csv', (_req, res) => {
  const r = currentRecording || lastRecording;
  if (!r) return res.status(404).send('# no recording');
  res.setHeader('Content-Type', 'text/csv');
  res.setHeader('Content-Disposition', 'attachment; filename="dive-imu-recording.csv"');
  res.write('t_ms,hand,ax_g,ay_g,az_g,gx_dps,gy_dps,gz_dps\n');
  for (const s of r.samples) {
    res.write(`${s.t},${s.hand},${s.ax.toFixed(4)},${s.ay.toFixed(4)},${s.az.toFixed(4)},${s.gx.toFixed(2)},${s.gy.toFixed(2)},${s.gz.toFixed(2)}\n`);
  }
  res.end();
});

app.get('/record/state', (_req, res) => {
  if (currentRecording) {
    res.json({ recording: true, samples: currentRecording.samples.length, durationMs: Date.now() - currentRecording.startedAt });
  } else if (lastRecording) {
    res.json({ recording: false, lastSamples: lastRecording.samples.length });
  } else {
    res.json({ recording: false });
  }
});

app.get('/calibration', (_req, res) => {
  const summarize = (h) => ({
    status: calibration[h].status,
    progress: calibration[h].collected / CALIBRATION_TARGET_SAMPLES,
    gyroBias: calibration[h].gyroBias,
    accelRest: calibration[h].accelRest,
  });
  res.json({ left: summarize('left'), right: summarize('right'), target: CALIBRATION_TARGET_SAMPLES });
});

// Diagnostic dump for "why aren't my Arduinos pairing": shows the bridge's
// current BLE state, every peripheral we've seen advertising, and the
// per-hand attach state. Open http://localhost:3000/status in a browser.
app.get('/status', (_req, res) => {
  const peripherals = [];
  for (const [id, info] of seenById.entries()) {
    peripherals.push({
      id,
      name: info.name,
      rssi: info.rssi,
      services: info.services,
      lastSeenSecondsAgo: Math.round((Date.now() - info.lastSeenMs) / 1000),
      hand: handFor(info.name),
    });
  }
  peripherals.sort((a, b) => a.lastSeenSecondsAgo - b.lastSeenSecondsAgo);
  res.json({
    bleAvailable: !!noble,
    bleLoadError: bleLoadError ? String(bleLoadError.message || bleLoadError) : null,
    status: bleStatus,
    expectedNames: ['DiveSensor-01', 'DiveSensor-02'],
    serviceUuid: SERVICE_UUID,
    peripheralsSeen: peripherals,
    attached: {
      left:  peripheralsByHand.left  ? peripheralsByHand.left.advertisement.localName  : null,
      right: peripheralsByHand.right ? peripheralsByHand.right.advertisement.localName : null,
    },
    calibration: {
      left:  { status: calibration.left.status,  progress: calibration.left.collected  / CALIBRATION_TARGET_SAMPLES, gyroBias: calibration.left.gyroBias  },
      right: { status: calibration.right.status, progress: calibration.right.collected / CALIBRATION_TARGET_SAMPLES, gyroBias: calibration.right.gyroBias },
    },
    bothHandsConnected: !!(peripheralsByHand.left && peripheralsByHand.right),
    bothHandsCalibrated: calibration.left.status === 'calibrated' && calibration.right.status === 'calibrated',
    lastSampleByHand,
  });
});

app.get('/pair', (_req, res) => {
  res.json({
    ws: companionUrl(),
    http: companionHttpBase(),
    hud: `${companionHttpBase()}/hud`,
  });
});

// PNG QR of the ws:// URL. Default size tuned for a modal on a laptop screen.
app.get('/qr.png', async (req, res) => {
  const size = Math.max(128, Math.min(1024, Number(req.query.size) || 320));
  try {
    const buf = await QRCode.toBuffer(companionUrl(), {
      type: 'png',
      errorCorrectionLevel: 'M',
      margin: 1,
      width: size,
      color: { dark: '#000000', light: '#ffffff' },
    });
    res.setHeader('Content-Type', 'image/png');
    res.setHeader('Cache-Control', 'no-store');
    res.send(buf);
  } catch (err) {
    console.error('[qr] render failed:', err);
    res.status(500).send('qr render failed');
  }
});

const server = http.createServer(app);

// ----- WebSocket wiring -----------------------------------------------------
//
// Two WS servers sharing one HTTP server, routed by pathname on upgrade.

const wssGame      = new WebSocketServer({ noServer: true });
const wssCompanion = new WebSocketServer({ noServer: true });
const wssHud       = new WebSocketServer({ noServer: true });

server.on('upgrade', (req, socket, head) => {
  // UE's WebSocket client sends `GET // HTTP/1.1` on the upgrade — `new URL("//", "http://x")`
  // throws because protocol-relative URLs need a host. Normalise leading
  // duplicate slashes to a single `/` before parsing, then fall back to `/`.
  const rawUrl = (req.url || '/').replace(/^\/{2,}/, '/');
  let pathname = '/';
  try {
    pathname = new URL(rawUrl, 'http://x').pathname || '/';
  } catch (err) {
    console.warn('[upgrade] using fallback "/" for malformed request URL:', JSON.stringify(req.url));
    pathname = '/';
  }
  // Collapse any internal duplicate slashes too — `///companion` → `/companion`.
  pathname = pathname.replace(/\/{2,}/g, '/');

  if (pathname === '/companion') {
    wssCompanion.handleUpgrade(req, socket, head, (ws) => wssCompanion.emit('connection', ws, req));
  } else if (pathname === '/hud-feed') {
    wssHud.handleUpgrade(req, socket, head, (ws) => wssHud.emit('connection', ws, req));
  } else {
    wssGame.handleUpgrade(req, socket, head, (ws) => wssGame.emit('connection', ws, req));
  }
});

let lastSample = null;            // most-recent sample from any hand (legacy)
const lastSampleByHand = {};      // { left: sample, right: sample }
const peripheralsByHand = {};     // { left: peripheral, right: peripheral }
const seenById = new Map();       // id -> { name, rssi, services, lastSeenMs }
let bleStatus = { state: 'starting', device: null, hands: {} };
let lastVitals = null;

// --- Per-hand calibration state -------------------------------------------
// Each hand gets a small zero-rate procedure: hold the controller still for
// N samples, accumulate raw gyro & accel, derive
//   gyroBias    — mean gyro reading, subtracted from each subsequent sample
//   accelRest   — mean accel direction, used as the body's "down" reference
// Subsequent samples have bias subtracted before broadcast and carry a
// `calibrated: true` flag so UE / the web HUD can trust orientation math.
const CALIBRATION_TARGET_SAMPLES = 80;   // ~1.6s at 50 Hz
const calibration = {
  left:  { status: 'uncalibrated', collected: 0, gxSum: 0, gySum: 0, gzSum: 0, axSum: 0, aySum: 0, azSum: 0, gyroBias: { x: 0, y: 0, z: 0 }, accelRest: { x: 0, y: 0, z: 1 } },
  right: { status: 'uncalibrated', collected: 0, gxSum: 0, gySum: 0, gzSum: 0, axSum: 0, aySum: 0, azSum: 0, gyroBias: { x: 0, y: 0, z: 0 }, accelRest: { x: 0, y: 0, z: 1 } },
};

function startCalibration(hand) {
  const c = calibration[hand];
  if (!c) return false;
  c.status = 'calibrating';
  c.collected = 0;
  c.gxSum = c.gySum = c.gzSum = 0;
  c.axSum = c.aySum = c.azSum = 0;
  console.log(`[calib:${hand}] started — hold the controller still…`);
  broadcastTo(wssGame, { type: 'calibration', hand, status: 'calibrating', progress: 0 });
  return true;
}

function applyCalibrationSample(hand, sample) {
  const c = calibration[hand];
  if (!c || c.status !== 'calibrating') return;
  c.gxSum += sample.gyro.x;  c.gySum += sample.gyro.y;  c.gzSum += sample.gyro.z;
  c.axSum += sample.accel.x; c.aySum += sample.accel.y; c.azSum += sample.accel.z;
  c.collected++;
  if (c.collected % 10 === 0 || c.collected === CALIBRATION_TARGET_SAMPLES) {
    broadcastTo(wssGame, {
      type: 'calibration', hand, status: 'calibrating',
      progress: c.collected / CALIBRATION_TARGET_SAMPLES,
    });
  }
  if (c.collected >= CALIBRATION_TARGET_SAMPLES) {
    const n = c.collected;
    c.gyroBias  = { x: c.gxSum / n, y: c.gySum / n, z: c.gzSum / n };
    c.accelRest = { x: c.axSum / n, y: c.aySum / n, z: c.azSum / n };
    c.status = 'calibrated';
    console.log(`[calib:${hand}] DONE — gyro bias dps=(${c.gyroBias.x.toFixed(2)}, ${c.gyroBias.y.toFixed(2)}, ${c.gyroBias.z.toFixed(2)})`);
    broadcastTo(wssGame, {
      type: 'calibration', hand, status: 'calibrated',
      gyroBias: c.gyroBias, accelRest: c.accelRest,
    });
  }
}

function applyBias(hand, sample) {
  const c = calibration[hand];
  if (!c || c.status !== 'calibrated') return sample;
  return {
    t: sample.t,
    accel: sample.accel,
    gyro: {
      x: sample.gyro.x - c.gyroBias.x,
      y: sample.gyro.y - c.gyroBias.y,
      z: sample.gyro.z - c.gyroBias.z,
    },
  };
}

// DiveSensor-01 -> left hand, DiveSensor-02 -> right hand. Strict match:
// previously the regex allowed any string ending in "01"/"02" through, so
// random nearby BLE devices like "Govee_H617A_3042" got bound as a hand.
function handFor(name) {
  if (!name) return null;
  const m = name.match(/^DiveSensor[-_]?0?([12])$/i);
  if (m) return m[1] === '1' ? 'left' : 'right';
  if (/^DiveSensor[-_]Left$/i.test(name))  return 'left';
  if (/^DiveSensor[-_]Right$/i.test(name)) return 'right';
  return null;
}

function broadcastTo(wss, message) {
  const json = JSON.stringify(message);
  for (const client of wss.clients) {
    if (client.readyState === 1) client.send(json);
  }
}

function setStatus(state, device = bleStatus.device) {
  // hands snapshot: { left: 'streaming', right: 'scanning' } so the UE side
  // can render per-hand connection state.
  const hands = {};
  for (const h of ['left', 'right']) {
    hands[h] = peripheralsByHand[h] ? 'streaming' : (state === 'scanning' ? 'scanning' : 'absent');
  }
  bleStatus = { state, device, hands };
  console.log(`[ble] ${state}${device ? ` (${device})` : ''}  L:${hands.left} R:${hands.right}`);
  broadcastTo(wssGame, { type: 'status', ...bleStatus });
}

// --- Game channel (existing telemetry viewer) -------------------------------

wssGame.on('connection', (ws) => {
  ws.send(JSON.stringify({ type: 'status', ...bleStatus }));
  if (lastSample) ws.send(JSON.stringify({ type: 'sample', ...lastSample }));
  for (const [hand, sample] of Object.entries(lastSampleByHand)) {
    ws.send(JSON.stringify({ type: 'sample', hand, ...sample }));
  }
  ws.send(JSON.stringify({
    type: 'pair',
    ws: companionUrl(),
    hud: `${companionHttpBase()}/hud`,
    companions: wssCompanion.clients.size,
  }));

  ws.on('message', (raw) => {
    let msg;
    try { msg = JSON.parse(raw.toString()); } catch { return; }
    if (!msg || typeof msg.type !== 'string') return;

    // The game can push control messages to companions. We accept a small
    // fixed vocabulary and forward each to every connected phone.
    switch (msg.type) {
      case 'haptic':
        broadcastTo(wssCompanion, {
          type: 'haptic',
          pattern: typeof msg.pattern === 'string' ? msg.pattern : 'tap',
          intensity: clamp01(msg.intensity, 1),
          sharpness: clamp01(msg.sharpness, 0.5),
        });
        break;
      case 'audio':
        broadcastTo(wssCompanion, {
          type: 'audio',
          action: msg.action === 'stop' ? 'stop' : 'play',
          url: typeof msg.url === 'string' ? msg.url : null,
          loop: !!msg.loop,
          volume: clamp01(msg.volume, 1),
          id: typeof msg.id === 'string' ? msg.id : null,
        });
        break;
      case 'display':
        broadcastTo(wssCompanion, {
          type: 'display',
          url: typeof msg.url === 'string' ? msg.url : null,
          html: typeof msg.html === 'string' ? msg.html : null,
        });
        break;
      case 'vitals': {
        const v = sanitizeVitals(msg);
        lastVitals = v;
        broadcastTo(wssHud, { type: 'vitals', ...v });
        break;
      }
      default:
        // ignore
    }
  });
});

// --- Companion channel (phones) ---------------------------------------------

wssCompanion.on('connection', (ws, req) => {
  const remote = req.socket.remoteAddress;
  console.log(`[companion] connected from ${remote} (total ${wssCompanion.clients.size})`);
  broadcastTo(wssGame, { type: 'companionCount', count: wssCompanion.clients.size });

  // Tell the phone where to point its webview.
  ws.send(JSON.stringify({
    type: 'display',
    url: `${companionHttpBase()}/hud`,
  }));

  ws.on('message', (raw) => {
    let msg;
    try { msg = JSON.parse(raw.toString()); } catch { return; }
    if (!msg || typeof msg.type !== 'string') return;
    if (msg.type === 'hello' || msg.type === 'log') {
      console.log(`[companion] ${msg.type}:`, msg);
    }
  });

  ws.on('close', () => {
    console.log(`[companion] disconnected (${wssCompanion.clients.size} remaining)`);
    broadcastTo(wssGame, { type: 'companionCount', count: wssCompanion.clients.size });
  });
});

// --- HUD feed (webview inside the companion app) ----------------------------

wssHud.on('connection', (ws) => {
  if (lastVitals) ws.send(JSON.stringify({ type: 'vitals', ...lastVitals }));
});

function clamp01(v, fallback) {
  const n = Number(v);
  if (!Number.isFinite(n)) return fallback;
  return Math.max(0, Math.min(1, n));
}

function sanitizeVitals(msg) {
  const num = (v) => (Number.isFinite(Number(v)) ? Number(v) : null);
  return {
    o2:    num(msg.o2),
    depth: num(msg.depth),
    hr:    num(msg.hr),
    temp:  num(msg.temp),
    time:  num(msg.time),
    label: typeof msg.label === 'string' ? msg.label.slice(0, 80) : null,
  };
}

// ----- BLE / IMU pipeline (unchanged behavior) ------------------------------

function decodeSample(buf) {
  if (buf.length < 12) return null;
  const ax = buf.readInt16LE(0);
  const ay = buf.readInt16LE(2);
  const az = buf.readInt16LE(4);
  const gx = buf.readInt16LE(6);
  const gy = buf.readInt16LE(8);
  const gz = buf.readInt16LE(10);
  return {
    t: Date.now(),
    accel: { x: ax / ACCEL_LSB_PER_G, y: ay / ACCEL_LSB_PER_G, z: az / ACCEL_LSB_PER_G },
    gyro:  { x: gx / GYRO_LSB_PER_DPS, y: gy / GYRO_LSB_PER_DPS, z: gz / GYRO_LSB_PER_DPS },
  };
}

async function attachToPeripheral(peripheral, hand) {
  const label = peripheral.advertisement.localName || peripheral.id;
  // The discover handler reserved peripheralsByHand[hand] before invoking us.
  // We log every step so a stall is immediately diagnosable from the console.
  setStatus('connecting', label);
  console.log(`[ble:${hand}] step 1/4: connectAsync ${label}…`);
  await peripheral.connectAsync();
  setStatus('connected', label);
  console.log(`[ble:${hand}] step 2/4: connected.`);

  peripheral.once('disconnect', () => {
    console.log(`[ble:${hand}] disconnected from ${label}`);
    if (peripheralsByHand[hand] === peripheral) delete peripheralsByHand[hand];
    delete lastSampleByHand[hand];
    calibration[hand].status = 'uncalibrated';
    calibration[hand].collected = 0;
    setStatus('disconnected', label);
    if (Object.keys(peripheralsByHand).length < 2) {
      noble.startScanningAsync([SERVICE_UUID], false).catch((err) => {
        console.error('[ble] re-scan failed:', err);
      });
    }
  });

  console.log(`[ble:${hand}] step 3/4: discovering IMU service/characteristic…`);
  const { characteristics } = await peripheral.discoverSomeServicesAndCharacteristicsAsync(
    [SERVICE_UUID],
    [IMU_CHAR_UUID]
  );
  const imuChar = characteristics[0];
  if (!imuChar) throw new Error('IMU characteristic not found on peripheral');
  console.log(`[ble:${hand}] step 3/4: characteristic found.`);

  let logCounter = 0;
  imuChar.on('data', (buf) => {
    const raw = decodeSample(buf);
    if (!raw) return;

    // Feed raw samples into the calibration accumulator if active.
    applyCalibrationSample(hand, raw);

    // Subtract gyro bias if this hand is calibrated.
    const sample = applyBias(hand, raw);
    const calStatus = calibration[hand].status;

    lastSample = sample;
    lastSampleByHand[hand] = sample;
    broadcastTo(wssGame, { type: 'sample', hand, calibrated: calStatus === 'calibrated', ...sample });

    // Capture into the active recording if one is in progress.
    if (currentRecording) {
      currentRecording.samples.push({
        t:  Date.now() - currentRecording.startedAt,
        hand,
        ax: sample.accel.x, ay: sample.accel.y, az: sample.accel.z,
        gx: sample.gyro.x,  gy: sample.gyro.y,  gz: sample.gyro.z,
      });
    }

    if (++logCounter % 50 === 0) {
      const a = sample.accel, g = sample.gyro;
      console.log(
        `[imu:${hand}] accel  x=${a.x.toFixed(2)} y=${a.y.toFixed(2)} z=${a.z.toFixed(2)}` +
        `   gyro  x=${g.x.toFixed(1)} y=${g.y.toFixed(1)} z=${g.z.toFixed(1)}`
      );
    }
  });

  console.log(`[ble:${hand}] step 4/4: subscribing to notifications…`);
  await imuChar.subscribeAsync();
  console.log(`[ble:${hand}] STREAMING — IMU samples flowing to /, /hud-feed and any UE clients.`);
  setStatus('streaming', label);
}

if (!noble) {
  setStatus(bleLoadError ? 'ble-load-failed' : 'no-ble');
  console.error('[ble] noble unavailable — HTTP + WebSocket are still up at port', PORT);
  console.error('[ble] If on macOS: grant Bluetooth access to the terminal that runs `npm start`');
  console.error('[ble]   System Settings → Privacy & Security → Bluetooth → enable Terminal/iTerm.');
} else {
  noble.on('stateChange', async (state) => {
    if (state === 'poweredOn') {
      setStatus('scanning');
      try {
        // Filter on our service UUID so noble only fires `discover` for
        // matching peripherals — broad scan with allowDuplicates=true
        // produced hundreds of events per second and starved the
        // event loop, preventing connect from ever completing.
        // allowDuplicates=false here so we don't re-fire for the same board.
        await noble.startScanningAsync([SERVICE_UUID], false);
      } catch (err) {
        console.error('[ble] scan start failed:', err);
      }
    } else if (state === 'unauthorized') {
      setStatus('ble-unauthorized');
      console.error('[ble] Bluetooth NOT AUTHORIZED for this terminal.');
      console.error('[ble] System Settings → Privacy & Security → Bluetooth → enable the terminal that runs npm start.');
    } else if (state === 'unsupported') {
      setStatus('ble-unsupported');
      console.error('[ble] Bluetooth adapter unsupported by noble on this OS/version.');
    } else {
      setStatus(`adapter:${state}`);
      try { await noble.stopScanningAsync(); } catch (_) { /* ignore */ }
    }
  });

  noble.on('discover', async (peripheral) => {
    const name = peripheral.advertisement.localName;
    const services = peripheral.advertisement.serviceUuids || [];
    const id = peripheral.id;

    const wasSeen = seenById.has(id);
    seenById.set(id, {
      name: name || '(no name)',
      rssi: peripheral.rssi,
      services,
      lastSeenMs: Date.now(),
    });

    if (!wasSeen) {
      const svc = services.length ? services.join(',') : '(none advertised)';
      console.log(`[ble] saw '${name || '(no name)'}' rssi=${peripheral.rssi} services=[${svc}] id=${id}`);
    }

    const hand = handFor(name);
    if (!hand) return;
    // RESERVE THE HAND SLOT SYNCHRONOUSLY before any await — otherwise
    // multiple concurrent discover events for the same board all pass the
    // `if (peripheralsByHand[hand]) return` guard and all try to connect.
    if (peripheralsByHand[hand]) return;
    peripheralsByHand[hand] = peripheral;

    // Stop scanning *before* connecting — CoreBluetooth on macOS times out
    // if you call connect while the central is still scanning. Resume only
    // if the OTHER hand is still missing after this attach completes.
    try { await noble.stopScanningAsync(); } catch (_) {}

    console.log(`[ble] >>> attaching ${name} as ${hand} hand (id=${id})`);
    try {
      await attachToPeripheral(peripheral, hand);
      console.log(`[ble] <<< ${hand} hand streaming. Other hand: ${peripheralsByHand[hand === 'left' ? 'right' : 'left'] ? 'attached' : 'not yet'}`);
    } catch (err) {
      console.error(`[ble] attach failed for ${hand}:`, err && err.message ? err.message : err);
      // Release the slot so we can try again on the next discover.
      if (peripheralsByHand[hand] === peripheral) delete peripheralsByHand[hand];
    }

    // Once both hands are bound, halt scanning and stream only.
    if (peripheralsByHand.left && peripheralsByHand.right) {
      try { await noble.stopScanningAsync(); } catch (_) {}
      console.log('[ble] both hands bound — scan stopped, streaming only.');
      setStatus('streaming');
    } else {
      // Resume filtered scan looking for the other hand.
      noble.startScanningAsync([SERVICE_UUID], false).catch(() => {});
    }
  });
}

server.listen(PORT, () => {
  console.log(`Telemetry viewer : http://localhost:${PORT}`);
  console.log(`Companion pair   : ${companionUrl()}`);
  console.log(`HUD (webview)    : ${companionHttpBase()}/hud`);
  if (!noble) {
    console.log('!! BLE unavailable — bridge running in HTTP-only mode.');
  } else {
    console.log('Waiting for the DiveSensor BLE node...');
  }
});

function shutdown() {
  console.log('\nShutting down.');
  if (noble) {
    try { noble.stopScanning(() => process.exit(0)); } catch (_) { process.exit(0); }
  } else {
    process.exit(0);
  }
}
process.on('SIGINT', shutdown);
process.on('SIGTERM', shutdown);
