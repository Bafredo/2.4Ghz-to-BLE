import './style.css';
import {
  GetStatus,
  ConnectMouse,
  Unlock,
  Lock,
  ChangePassword,
  ApplySettings,
  ResetDefaults,
  RefreshSensor,
} from '../wailsjs/go/main/App';

const CPI_OPTIONS = [
  { idx: 0, label: '400 CPI' },
  { idx: 1, label: '500 CPI' },
  { idx: 2, label: '600 CPI (default)' },
  { idx: 3, label: '800 CPI' },
  { idx: 4, label: '1000 CPI' },
  { idx: 5, label: '1200 CPI' },
  { idx: 6, label: '1600 CPI' },
];

document.querySelector('#app').innerHTML = `
  <div class="container">
    <div class="header">
      <div class="title-block">
        <h1>KA9 BLE Mouse Configurator</h1>
        <div class="subtitle" id="deviceMeta">Searching BlueZ for KA9 BLE Mouse...</div>
      </div>
      <div class="header-actions">
        <span class="badge" id="connBadge">Checking...</span>
        <button class="secondary" id="connectBtn">Connect</button>
        <button class="secondary" id="refreshBtn">Refresh</button>
      </div>
    </div>

    <div class="card">
      <h2>Mouse Password Lock</h2>
      <div class="row">
        <span class="badge" id="lockBadge">Locked</span>
        <input type="password" id="passwordInput" placeholder="Mouse password (default: ka9mouse)" />
        <button id="unlockBtn">Unlock</button>
        <button class="secondary" id="lockBtn">Lock</button>
      </div>
      <div class="row" id="changePassRow" style="margin-top: 10px; display: none;">
        <input type="password" id="newPassInput" placeholder="New password (4-32 chars)" />
        <button class="secondary" id="changePassBtn">Change Password</button>
      </div>
    </div>

    <div class="grid">
      <div class="card">
        <h2>Axes &amp; Orientation</h2>
        <div class="toggle"><span>Swap X / Y</span><input type="checkbox" id="swapXY" /></div>
        <div class="toggle"><span>Invert X</span><input type="checkbox" id="invertX" /></div>
        <div class="toggle"><span>Invert Y</span><input type="checkbox" id="invertY" /></div>
        <div class="toggle"><span>Invert Scroll Wheel</span><input type="checkbox" id="invertWheel" /></div>
      </div>

      <div class="card">
        <h2>Tracking &amp; Power</h2>
        <div class="field">
          <label for="cpiIndex"><span>Sensor CPI</span></label>
          <select id="cpiIndex">
            ${CPI_OPTIONS.map((o) => `<option value="${o.idx}">${o.label}</option>`).join('')}
          </select>
        </div>
        <div class="field">
          <label for="motionScale"><span>Sensitivity Scale</span><span id="scaleVal">1.00x</span></label>
          <input type="range" id="motionScale" min="0.05" max="5.00" step="0.05" value="1.00" />
        </div>
        <div class="toggle"><span>Keep Awake (Disable Sleep)</span><input type="checkbox" id="noSleep" /></div>
      </div>

      <div class="card">
        <h2>Scroll &amp; Polling Timing</h2>
        <div class="field">
          <label for="wheelDiv"><span>Encoder Steps / Detent</span></label>
          <select id="wheelDiv">
            <option value="1">1 (Fastest)</option>
            <option value="2">2 (Standard)</option>
            <option value="3">3</option>
            <option value="4">4 (1 per full cycle)</option>
          </select>
        </div>
        <div class="field">
          <label for="pollMs"><span>Sensor Poll Interval (ms)</span><span id="pollVal">3 ms</span></label>
          <input type="range" id="pollMs" min="1" max="20" step="1" value="3" />
        </div>
        <div class="field">
          <label for="bleIntervalMs"><span>BLE Report Interval (ms)</span><span id="bleVal">12 ms</span></label>
          <input type="range" id="bleIntervalMs" min="5" max="50" step="1" value="12" />
        </div>
      </div>
    </div>

    <div class="card footer">
      <div class="row">
        <button id="applyBtn">Apply &amp; Save to Mouse</button>
        <button class="danger" id="resetBtn">Reset Defaults</button>
      </div>
      <div class="toast" id="toast">Ready</div>
    </div>
  </div>
`;

const el = (id) => document.getElementById(id);

function setToast(msg, kind = '') {
  const toast = el('toast');
  toast.textContent = msg;
  toast.className = `toast ${kind}`;
}

function setControlsEnabled(enabled) {
  const ids = [
    'swapXY', 'invertX', 'invertY', 'invertWheel',
    'cpiIndex', 'motionScale', 'noSleep',
    'wheelDiv', 'pollMs', 'bleIntervalMs',
    'applyBtn', 'resetBtn',
  ];
  for (const id of ids) {
    el(id).disabled = !enabled;
  }
}

function renderStatus(status) {
  const connBadge = el('connBadge');
  const lockBadge = el('lockBadge');
  const meta = el('deviceMeta');

  if (!status.found) {
    connBadge.textContent = 'Not Paired';
    connBadge.className = 'badge err';
    meta.textContent = status.error || 'Pair KA9 BLE Mouse in Bluetooth settings';
    setControlsEnabled(false);
    return;
  }

  if (!status.connected) {
    connBadge.textContent = 'Disconnected';
    connBadge.className = 'badge warn';
    meta.textContent = `${status.name} (${status.address}) — Disconnected`;
    setControlsEnabled(false);
    return;
  }

  if (!status.gattReady) {
    connBadge.textContent = 'GATT Pending';
    connBadge.className = 'badge warn';
    meta.textContent = `${status.name} (${status.address}) — ${status.error}`;
    setControlsEnabled(false);
    return;
  }

  connBadge.textContent = 'Connected';
  connBadge.className = 'badge ok';
  const s = status.state;
  meta.textContent = `${status.name} (${status.address}) | Sensor ID ${s.id} | SQUAL ${s.squal}`;

  const unlocked = !s.locked;
  lockBadge.textContent = unlocked ? 'Unlocked' : 'Locked';
  lockBadge.className = `badge ${unlocked ? 'ok' : 'warn'}`;
  el('unlockBtn').disabled = unlocked;
  el('lockBtn').disabled = !unlocked;
  el('changePassRow').style.display = unlocked ? 'flex' : 'none';

  el('swapXY').checked = !!s.sw;
  el('invertX').checked = !!s.ix;
  el('invertY').checked = !!s.iy;
  el('invertWheel').checked = !!s.iw;
  el('cpiIndex').value = String(s.cpi);
  el('motionScale').value = Number(s.sc).toFixed(2);
  el('scaleVal').textContent = `${Number(s.sc).toFixed(2)}x`;
  el('noSleep').checked = !!s.ns;
  el('wheelDiv').value = String(s.wd);
  el('pollMs').value = String(s.pm);
  el('pollVal').textContent = `${s.pm} ms`;
  el('bleIntervalMs').value = String(s.bm);
  el('bleVal').textContent = `${s.bm} ms`;

  setControlsEnabled(unlocked);
}

async function refreshAll() {
  try {
    const st = await GetStatus();
    renderStatus(st);
  } catch (e) {
    setToast(`Error: ${e}`, 'err');
  }
}

el('motionScale').addEventListener('input', (e) => {
  el('scaleVal').textContent = `${Number(e.target.value).toFixed(2)}x`;
});
el('pollMs').addEventListener('input', (e) => {
  el('pollVal').textContent = `${e.target.value} ms`;
});
el('bleIntervalMs').addEventListener('input', (e) => {
  el('bleVal').textContent = `${e.target.value} ms`;
});

el('connectBtn').addEventListener('click', async () => {
  setToast('Connecting...');
  const st = await ConnectMouse();
  renderStatus(st);
  setToast(st.gattReady ? 'Connected to KA9 BLE Mouse' : (st.error || 'Connect failed'), st.gattReady ? 'ok' : 'err');
});

el('refreshBtn').addEventListener('click', async () => {
  const res = await RefreshSensor();
  renderStatus(res.status);
  setToast(res.reply, res.ok ? 'ok' : 'err');
});

el('unlockBtn').addEventListener('click', async () => {
  const pw = el('passwordInput').value;
  if (!pw) {
    setToast('Enter mouse password', 'err');
    return;
  }
  const res = await Unlock(pw);
  renderStatus(res.status);
  setToast(res.reply, res.ok ? 'ok' : 'err');
});

el('lockBtn').addEventListener('click', async () => {
  const res = await Lock();
  el('passwordInput').value = '';
  renderStatus(res.status);
  setToast(res.reply, res.ok ? 'ok' : 'err');
});

el('changePassBtn').addEventListener('click', async () => {
  const nextPw = el('newPassInput').value;
  const res = await ChangePassword(nextPw);
  if (res.ok) el('newPassInput').value = '';
  renderStatus(res.status);
  setToast(res.reply, res.ok ? 'ok' : 'err');
});

el('applyBtn').addEventListener('click', async () => {
  const payload = {
    invertX: el('invertX').checked,
    invertY: el('invertY').checked,
    swapXY: el('swapXY').checked,
    invertWheel: el('invertWheel').checked,
    motionScale: parseFloat(el('motionScale').value),
    cpiIndex: parseInt(el('cpiIndex').value, 10),
    wheelDiv: parseInt(el('wheelDiv').value, 10),
    pollMs: parseInt(el('pollMs').value, 10),
    bleIntervalMs: parseInt(el('bleIntervalMs').value, 10),
    noSleep: el('noSleep').checked,
  };
  const res = await ApplySettings(payload);
  renderStatus(res.status);
  setToast(res.reply, res.ok ? 'ok' : 'err');
});

el('resetBtn').addEventListener('click', async () => {
  const res = await ResetDefaults();
  renderStatus(res.status);
  setToast(res.reply, res.ok ? 'ok' : 'err');
});

refreshAll();
