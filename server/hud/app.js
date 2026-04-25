// HUD page loaded in the phone's WKWebView. Subscribes to the companion WS
// channel and renders the latest vitals.

const els = {
  o2:          document.getElementById('o2'),
  o2Bar:       document.getElementById('o2-bar'),
  o2Tile:      document.getElementById('o2-tile'),
  depth:       document.getElementById('depth'),
  depthTile:   document.getElementById('depth-tile'),
  depthMax:    document.getElementById('depth-max'),
  airtime:     document.getElementById('airtime'),
  airtimeTile: document.getElementById('airtime-tile'),
  ndl:         document.getElementById('ndl'),
  ndlTile:     document.getElementById('ndl-tile'),
  time:        document.getElementById('time'),
  label:       document.getElementById('label'),
  conn:        document.getElementById('conn'),
};

// History for derivative-based gauges
let lastO2Frac = null;
let lastO2T    = null;
let dRatePerSec = 0;   // O2 fraction consumed per second, smoothed
let maxDepth   = 0;    // peak depth this session

function setConn(state) {
  els.conn.textContent = state;
  els.conn.classList.toggle('up',   state === 'link');
  els.conn.classList.toggle('down', state !== 'link');
}

function fmtTime(sec) {
  if (!Number.isFinite(sec)) return '--:--';
  const s = Math.max(0, Math.floor(sec));
  const m = Math.floor(s / 60);
  const r = s % 60;
  return `${String(m).padStart(2, '0')}:${String(r).padStart(2, '0')}`;
}

function ingestVitals(v) {
  const tNow = performance.now() / 1000;

  if (Number.isFinite(v.o2)) {
    const pct = Math.max(0, Math.min(1, v.o2));
    els.o2.textContent = `${Math.round(pct * 100)}%`;
    els.o2Bar.style.width = `${pct * 100}%`;
    els.o2Tile.classList.toggle('low',  pct < 0.20);
    els.o2Tile.classList.toggle('warn', pct >= 0.20 && pct < 0.40);

    // Derive consumption rate (per real second) from successive O2 deltas.
    if (lastO2Frac !== null && lastO2T !== null) {
      const dt = Math.max(0.05, tNow - lastO2T);
      const drop = lastO2Frac - pct;     // positive when consuming
      if (drop > 0) {
        // EWMA smoothing so refill bursts don't yank the gauge
        const inst = drop / dt;
        dRatePerSec = dRatePerSec === 0 ? inst : 0.7 * dRatePerSec + 0.3 * inst;
      }
    }
    lastO2Frac = pct;
    lastO2T    = tNow;

    // AIR TIME = O2 fraction / (consumption per second). Render as MM:SS.
    let secsLeft = NaN;
    if (dRatePerSec > 1e-5) {
      secsLeft = pct / dRatePerSec;
    }
    if (Number.isFinite(secsLeft) && secsLeft >= 0) {
      els.airtime.textContent = fmtTime(secsLeft);
      els.airtimeTile.classList.toggle('low',  secsLeft < 60);
      els.airtimeTile.classList.toggle('warn', secsLeft >= 60 && secsLeft < 180);
    } else {
      els.airtime.textContent = '∞';
      els.airtimeTile.classList.remove('low', 'warn');
    }
  }

  // NDL: a deliberately coarse no-decompression-limit approximation.
  // Below 10m: 60 - depth*2 (e.g. 20m → 20 min)
  // Below 30m: 60 - depth*3
  // Below 40m: <5 min (decompression imminent)
  if (Number.isFinite(v.depth)) {
    // Render with one decimal place when shallow, no-decimals when deep —
    // matches Shearwater / Suunto display convention.
    els.depth.textContent = v.depth >= 10 ? v.depth.toFixed(0) : v.depth.toFixed(1);

    if (v.depth > maxDepth) maxDepth = v.depth;
    if (els.depthMax) els.depthMax.textContent = maxDepth.toFixed(1);

    // Color the centre depth tile based on depth band.
    if (els.depthTile) {
      els.depthTile.classList.toggle('warn', v.depth >= 30 && v.depth < 40);
      els.depthTile.classList.toggle('bad',  v.depth >= 40);
    }

    let ndl = Infinity;
    if (v.depth >= 10) ndl = Math.max(0, 60 - v.depth * 2);
    if (v.depth >= 30) ndl = Math.max(0, 60 - v.depth * 3);
    if (v.depth >= 40) ndl = Math.max(0, 25 - (v.depth - 40) * 1.5);

    els.ndl.textContent = Number.isFinite(ndl) ? Math.round(ndl) : '∞';
    els.ndlTile.classList.toggle('low',  Number.isFinite(ndl) && ndl < 5);
    els.ndlTile.classList.toggle('warn', Number.isFinite(ndl) && ndl >= 5 && ndl < 15);
  }

  if (Number.isFinite(v.time)) els.time.textContent = fmtTime(v.time);

  if (typeof v.label === 'string' && v.label) {
    els.label.textContent = v.label.toUpperCase();
    const crit = /ASCEND|BAIL|DIE|CRIT|DANGER|OUT OF AIR/.test(v.label.toUpperCase());
    const warn = /WARN|LOW|CAUTION|FIND THE/.test(v.label.toUpperCase());
    els.label.classList.toggle('bad',  crit);
    els.label.classList.toggle('warn', !crit && warn);
  }
}

function connect() {
  const proto = location.protocol === 'https:' ? 'wss' : 'ws';
  const ws = new WebSocket(`${proto}://${location.host}/hud-feed`);

  ws.addEventListener('open',  () => setConn('link'));
  ws.addEventListener('close', () => {
    setConn('lost');
    setTimeout(connect, 1000);
  });
  ws.addEventListener('error', () => ws.close());
  ws.addEventListener('message', (ev) => {
    let msg;
    try { msg = JSON.parse(ev.data); } catch { return; }
    if (msg.type === 'vitals') ingestVitals(msg);
  });
}

setConn('lost');
connect();
