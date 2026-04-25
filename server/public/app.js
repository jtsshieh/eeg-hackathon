// Unified pairing dashboard: dual-hand IMU live view + companion-link modal +
// diagnostic /status integration. Replaces the prior single-hand telemetry
// page; the companion pair button + dialog markup is preserved.

// =============================================================================
// State
// =============================================================================

const handCards = {
  left:  document.querySelector('.hand-card[data-hand="left"]'),
  right: document.querySelector('.hand-card[data-hand="right"]'),
};

const seenTbody       = document.getElementById('seen-tbody');
const statusBadge     = document.getElementById('status');
const statusText      = document.getElementById('status-text');
const pairDialog      = document.getElementById('pair-dialog');
const pairBtn         = document.getElementById('link-companion');
const pairQr          = document.getElementById('pair-qr');
const pairUrl         = document.getElementById('pair-url');
const companionCountEl = document.getElementById('companion-count');

const handState = { left: newHandState(), right: newHandState() };
const sawFirstSample = { left: false, right: false };
const calibState = { left: { status: 'uncalibrated', progress: 0 }, right: { status: 'uncalibrated', progress: 0 } };

let activeWs = null;
let lastBleStatus = null;
let lastAttached = { left: null, right: null };

function newHandState() {
  return {
    lastSampleMs: 0,
    sampleCount: 0,
    rateLastMs: performance.now(),
    rate: 0,
    accel: { x: 0, y: 0, z: 1 },
    gyro:  { x: 0, y: 0, z: 0 },
    quat:  { w: 1, x: 0, y: 0, z: 0 },
    yaw: 0, pitch: 0, roll: 0,
  };
}

// =============================================================================
// Quaternion helpers (kept tiny — no Three.js dependency now)
// =============================================================================

function quatNormalize(q) {
  const n = Math.hypot(q.w, q.x, q.y, q.z);
  return n < 1e-9 ? { w: 1, x: 0, y: 0, z: 0 } : { w: q.w / n, x: q.x / n, y: q.y / n, z: q.z / n };
}
function quatMul(a, b) {
  return {
    w: a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    x: a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
    y: a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
    z: a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
  };
}
function quatFromAxisAngle(ax, ay, az, ang) {
  const h = ang / 2;
  const s = Math.sin(h);
  return { w: Math.cos(h), x: ax * s, y: ay * s, z: az * s };
}
function eulerFromQuat(q) {
  const sinp = 2 * (q.w * q.y - q.z * q.x);
  return {
    pitch: Math.asin(Math.max(-1, Math.min(1, sinp))),
    yaw:   Math.atan2(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.y * q.y + q.z * q.z)),
    roll:  Math.atan2(2 * (q.w * q.x + q.y * q.z), 1 - 2 * (q.x * q.x + q.y * q.y)),
  };
}

// =============================================================================
// Sample ingest
// =============================================================================

function ingestSample(hand, msg) {
  const s = handState[hand];
  if (!s) {
    console.warn('[pair] unknown hand label:', hand, msg);
    return;
  }

  // First-sample diagnostic — if "gyro is missing" looks like a real bug,
  // this line in the browser console will tell us instantly. Logs the FULL
  // shape of the message so we can see whether `gyro` was even sent.
  if (!sawFirstSample[hand]) {
    sawFirstSample[hand] = true;
    console.log(`[pair] first sample for ${hand} hand:`, msg);
    if (!msg.gyro || typeof msg.gyro.x !== 'number') {
      console.warn(`[pair] !! ${hand} hand sample is missing gyro field. msg:`, msg);
    }
    if (!msg.accel || typeof msg.accel.x !== 'number') {
      console.warn(`[pair] !! ${hand} hand sample is missing accel field. msg:`, msg);
    }
  }

  const now = performance.now();
  const dt = s.lastSampleMs > 0 ? Math.min(0.1, (now - s.lastSampleMs) / 1000) : 0.02;
  s.lastSampleMs = now;
  s.sampleCount++;

  // Defensive copy — keep our state shape stable even if a malformed message
  // lands on the wire (this fixes the "0.0 forever" bug if msg.gyro happened
  // to be undefined: previously `s.gyro = undefined` then s.gyro.x threw and
  // halted the rAF loop).
  if (msg.accel) {
    s.accel = {
      x: Number(msg.accel.x) || 0,
      y: Number(msg.accel.y) || 0,
      z: Number(msg.accel.z) || 0,
    };
  }
  if (msg.gyro) {
    s.gyro = {
      x: Number(msg.gyro.x) || 0,
      y: Number(msg.gyro.y) || 0,
      z: Number(msg.gyro.z) || 0,
    };
  }

  // Gyro integration for attitude indicator
  const gx = s.gyro.x * Math.PI / 180;
  const gy = s.gyro.y * Math.PI / 180;
  const gz = s.gyro.z * Math.PI / 180;
  const omega = Math.hypot(gx, gy, gz);
  if (omega > 1e-5) {
    const angle = omega * dt;
    const dq = quatFromAxisAngle(gx / omega, gy / omega, gz / omega, angle);
    s.quat = quatNormalize(quatMul(s.quat, dq));
  }

  const e = eulerFromQuat(s.quat);
  s.yaw = e.yaw; s.pitch = e.pitch; s.roll = e.roll;
}

function tickRates() {
  const now = performance.now();
  for (const h of ['left', 'right']) {
    const s = handState[h];
    const dt = (now - s.rateLastMs) / 1000;
    if (dt > 0.5) {
      s.rate = s.sampleCount / dt;
      s.sampleCount = 0;
      s.rateLastMs = now;
    }
  }
}

// =============================================================================
// DOM updates
// =============================================================================

function updateCard(hand) {
  const card = handCards[hand];
  if (!card) return;
  const s = handState[hand];

  const pill = card.querySelector('[data-pill]');
  const stateLabel = lastBleStatus?.hands?.[hand] || 'absent';
  pill.textContent = stateLabel;
  card.dataset.handState = stateLabel;

  card.querySelector('[data-field="attached"]').textContent = lastAttached[hand] || '—';
  card.querySelector('[data-field="rate"]').textContent =
    s.rate > 0 ? `${s.rate.toFixed(0)} Hz` : '— Hz';
  const sinceMs = s.lastSampleMs ? performance.now() - s.lastSampleMs : null;
  card.querySelector('[data-field="last"]').textContent =
    sinceMs == null ? '—' : `${(sinceMs / 1000).toFixed(1)}s ago`;

  card.querySelector('[data-field="ax"]').textContent = s.accel.x.toFixed(2);
  card.querySelector('[data-field="ay"]').textContent = s.accel.y.toFixed(2);
  card.querySelector('[data-field="az"]').textContent = s.accel.z.toFixed(2);
  card.querySelector('[data-field="gx"]').textContent = s.gyro.x.toFixed(1);
  card.querySelector('[data-field="gy"]').textContent = s.gyro.y.toFixed(1);
  card.querySelector('[data-field="gz"]').textContent = s.gyro.z.toFixed(1);

  card.querySelector('[data-field="yaw"]').textContent   = `${(s.yaw   * 180 / Math.PI).toFixed(0)}°`;
  card.querySelector('[data-field="pitch"]').textContent = `${(s.pitch * 180 / Math.PI).toFixed(0)}°`;
  card.querySelector('[data-field="roll"]').textContent  = `${(s.roll  * 180 / Math.PI).toFixed(0)}°`;

  const cal = calibState[hand];
  card.querySelector('[data-field="calib"]').textContent = cal.status;
  card.querySelector('[data-field="calib-fill"]').style.width =
    `${Math.round(Math.min(1, Math.max(0, cal.progress)) * 100)}%`;
  const calBtn = card.querySelector('[data-action="calibrate"]');
  if (calBtn) {
    calBtn.disabled = cal.status === 'calibrating' || stateLabel === 'absent';
    calBtn.textContent = cal.status === 'calibrating'
      ? `Calibrating… ${Math.round((cal.progress || 0) * 100)}%`
      : (cal.status === 'calibrated' ? 'Recalibrate' : 'Calibrate (hold still)');
  }
}

function drawAttitude(canvas, s) {
  if (!canvas) return;
  const ctx = canvas.getContext('2d');
  const W = canvas.width, H = canvas.height;
  ctx.clearRect(0, 0, W, H);

  const cx = W / 2, cy = H / 2;
  const r = Math.min(W, H) * 0.42;

  ctx.save();
  ctx.beginPath();
  ctx.arc(cx, cy, r, 0, Math.PI * 2);
  ctx.clip();

  ctx.translate(cx, cy);
  ctx.rotate(-s.roll);

  const offset = Math.tan(s.pitch) * r;

  const skyGrad = ctx.createLinearGradient(0, -r, 0, r);
  skyGrad.addColorStop(0, '#5fc8ea');
  skyGrad.addColorStop(1, '#0a304b');
  ctx.fillStyle = skyGrad;
  ctx.fillRect(-r * 1.5, -r * 1.5, r * 3, r * 1.5 + offset);

  const seaGrad = ctx.createLinearGradient(0, 0, 0, r);
  seaGrad.addColorStop(0, '#0e1e2c');
  seaGrad.addColorStop(1, '#020608');
  ctx.fillStyle = seaGrad;
  ctx.fillRect(-r * 1.5, offset, r * 3, r * 3);

  ctx.strokeStyle = 'rgba(255,255,255,0.7)';
  ctx.lineWidth = 1.5;
  ctx.beginPath();
  ctx.moveTo(-r, offset);
  ctx.lineTo(r, offset);
  ctx.stroke();
  ctx.restore();

  ctx.beginPath();
  ctx.arc(cx, cy, r, 0, Math.PI * 2);
  ctx.strokeStyle = 'rgba(150, 200, 230, 0.7)';
  ctx.lineWidth = 2;
  ctx.stroke();

  ctx.save();
  ctx.translate(cx, cy);
  ctx.rotate(-s.yaw);
  ctx.fillStyle = '#6df0a4';
  ctx.beginPath();
  ctx.moveTo(0, -r - 6);
  ctx.lineTo(-6, -r - 18);
  ctx.lineTo( 6, -r - 18);
  ctx.closePath();
  ctx.fill();
  ctx.restore();

  ctx.fillStyle = '#ffd86b';
  ctx.fillRect(cx - 18, cy - 1, 36, 2);
  ctx.fillRect(cx - 1, cy - 4, 2, 8);
}

// =============================================================================
// /status diagnostic poller
// =============================================================================

function escapeHtml(s) {
  return String(s ?? '').replace(/[&<>"']/g, (c) =>
    ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;' }[c]));
}

async function refreshDiagnostics() {
  try {
    const r = await fetch('/status');
    if (!r.ok) return;
    const data = await r.json();
    lastAttached = data.attached || { left: null, right: null };

    seenTbody.innerHTML = '';
    for (const p of data.peripheralsSeen || []) {
      const tr = document.createElement('tr');
      if (p.hand) tr.classList.add('matched');
      tr.innerHTML = `
        <td>${escapeHtml(p.name)}</td>
        <td>${p.rssi} dBm</td>
        <td>${(p.services || []).slice(0, 2).join(',') || '—'}</td>
        <td>${p.lastSeenSecondsAgo}s ago</td>
        <td>${p.hand || '—'}</td>`;
      seenTbody.appendChild(tr);
    }

    if (data.bleAvailable === false || data.status?.state === 'ble-unauthorized') {
      setStatus('down', 'Bluetooth not authorised — see /status');
    }
  } catch (_) { /* ignore */ }
}

// =============================================================================
// Status badge + connection
// =============================================================================

function setStatus(stateClass, text) {
  statusBadge.classList.remove('status--unknown', 'status--up', 'status--down', 'status--scanning', 'status--streaming');
  statusBadge.classList.add(`status--${stateClass}`);
  statusText.textContent = text;
}

function connect() {
  const proto = location.protocol === 'https:' ? 'wss' : 'ws';
  const ws = new WebSocket(`${proto}://${location.host}/`);
  activeWs = ws;

  ws.addEventListener('open',  () => setStatus('up', 'connected to bridge'));
  ws.addEventListener('close', () => {
    setStatus('down', 'disconnected — retrying');
    activeWs = null;
    setTimeout(connect, 1000);
  });
  ws.addEventListener('error', () => ws.close());
  ws.addEventListener('message', (ev) => {
    let msg;
    try { msg = JSON.parse(ev.data); } catch { return; }

    if (msg.type === 'sample' && msg.hand) {
      ingestSample(msg.hand, msg);
    } else if (msg.type === 'sample') {
      // Legacy single-hand sample (no `hand` field) — assume left for back-compat
      ingestSample('left', msg);
    } else if (msg.type === 'status') {
      lastBleStatus = msg;
      setStatus(msg.state === 'streaming' ? 'streaming' : 'scanning', msg.state);
    } else if (msg.type === 'pair') {
      if (pairUrl && !pairUrl.textContent.startsWith('ws://')) pairUrl.textContent = msg.ws;
      if (companionCountEl) companionCountEl.textContent = String(msg.companions ?? 0);
    } else if (msg.type === 'companionCount') {
      if (companionCountEl) companionCountEl.textContent = String(msg.count ?? 0);
    } else if (msg.type === 'calibration') {
      // { hand, status, progress?, gyroBias?, accelRest? }
      const c = calibState[msg.hand];
      if (c) {
        c.status = msg.status;
        if (typeof msg.progress === 'number') c.progress = msg.progress;
        if (msg.status === 'calibrated') c.progress = 1;
      }
    }
  });
}

// =============================================================================
// Companion pairing modal + test triggers (preserved from legacy)
// =============================================================================

function sendGameMessage(msg) {
  if (activeWs && activeWs.readyState === 1) activeWs.send(JSON.stringify(msg));
}

if (pairBtn) {
  pairBtn.addEventListener('click', () => {
    pairQr.src = `/qr.png?size=360&t=${Date.now()}`;
    fetch('/pair').then((r) => r.json()).then((info) => {
      pairUrl.textContent = info.ws;
    }).catch(() => { pairUrl.textContent = '?'; });
    pairDialog.showModal();
  });
}

document.querySelectorAll('[data-trigger]').forEach((btn) => {
  btn.addEventListener('click', () => {
    switch (btn.dataset.trigger) {
      case 'haptic-tap':
        sendGameMessage({ type: 'haptic', pattern: 'tap', intensity: 0.6, sharpness: 0.5 });
        break;
      case 'haptic-warn':
        sendGameMessage({ type: 'haptic', pattern: 'warn', intensity: 0.8, sharpness: 0.6 });
        break;
      case 'haptic-critical':
        sendGameMessage({ type: 'haptic', pattern: 'critical', intensity: 1.0, sharpness: 1.0 });
        break;
      case 'haptic-alarm':
        sendGameMessage({ type: 'haptic', pattern: 'alarm', intensity: 1.0, sharpness: 1.0 });
        break;
      case 'audio-alarm':
        sendGameMessage({ type: 'audio', action: 'play', id: 'alarm', loop: true, volume: 1 });
        break;
      case 'audio-stop':
        sendGameMessage({ type: 'audio', action: 'stop' });
        break;
      case 'vitals-healthy':
        sendGameMessage({ type: 'vitals', o2: 0.92, depth: 8, hr: 72, temp: 18, time: 240, label: 'SAFE' });
        break;
      case 'vitals-critical':
        sendGameMessage({ type: 'vitals', o2: 0.12, depth: 46, hr: 148, temp: 9, time: 60, label: 'ASCEND NOW' });
        break;
    }
  });
});

// =============================================================================
// Render loop + boot
// =============================================================================

function frame() {
  tickRates();
  for (const h of ['left', 'right']) {
    if (handCards[h]) {
      updateCard(h);
      drawAttitude(handCards[h].querySelector('[data-canvas]'), handState[h]);
    }
  }
  requestAnimationFrame(frame);
}

// Per-hand "Calibrate" buttons. Hits POST /calibrate?hand=<h> on the bridge,
// which sends a WS `calibration` message back with progress.
for (const hand of ['left', 'right']) {
  const card = handCards[hand];
  if (!card) continue;
  const btn = card.querySelector('[data-action="calibrate"]');
  if (!btn) continue;
  btn.addEventListener('click', async () => {
    btn.disabled = true;
    try {
      await fetch(`/calibrate?hand=${hand}`, { method: 'POST' });
    } catch (err) {
      console.error('[calib] start failed:', err);
      btn.disabled = false;
    }
  });
}

// Recording panel — start/stop + status poller
{
  const recStart    = document.getElementById('rec-start');
  const recStop     = document.getElementById('rec-stop');
  const recStatus   = document.getElementById('rec-status');
  const recDownload = document.getElementById('rec-download');
  let recording = false;

  function setRecState(on, msg) {
    recording = on;
    if (recStart) recStart.disabled = on;
    if (recStop)  recStop.disabled  = !on;
    if (recStatus) {
      recStatus.textContent = msg;
      recStatus.classList.toggle('live', on);
    }
    if (recDownload) recDownload.style.opacity = on ? '0.4' : '1';
  }

  if (recStart) {
    recStart.addEventListener('click', async () => {
      try {
        const r = await fetch('/record/start', { method: 'POST' });
        if (r.ok) setRecState(true, '● recording…');
      } catch (err) { console.error('[rec] start failed', err); }
    });
  }
  if (recStop) {
    recStop.addEventListener('click', async () => {
      try {
        const r = await fetch('/record/stop', { method: 'POST' });
        if (r.ok) {
          const data = await r.json();
          setRecState(false, `${data.samples} samples / ${(data.durationMs/1000).toFixed(1)}s`);
        }
      } catch (err) { console.error('[rec] stop failed', err); }
    });
  }

  // Poll for live sample count while recording
  setInterval(async () => {
    if (!recording) return;
    try {
      const r = await fetch('/record/state');
      if (!r.ok) return;
      const data = await r.json();
      if (data.recording && recStatus) {
        recStatus.textContent = `● recording  ${data.samples} samples  ${(data.durationMs/1000).toFixed(1)}s`;
      }
    } catch (_) {}
  }, 500);
}

// Pull initial calibration state on load
fetch('/calibration').then((r) => r.ok ? r.json() : null).then((data) => {
  if (!data) return;
  for (const h of ['left', 'right']) {
    if (data[h]) {
      calibState[h].status = data[h].status;
      calibState[h].progress = data[h].progress || 0;
    }
  }
}).catch(() => {});

setStatus('unknown', 'connecting…');
connect();
setInterval(refreshDiagnostics, 1500);
refreshDiagnostics();
requestAnimationFrame(frame);
