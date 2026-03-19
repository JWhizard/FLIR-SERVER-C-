const $ = (id) => document.getElementById(id);
const $$ = (sel) => document.querySelectorAll(sel);

// STATE
const state = {
  activeView: 'view-dashboard',
  activeCam: 'rgb', // 'rgb' or 'thermal'
  
  // New PTZ State
  ptzDeltas: { pan: 0, tilt: 0 },
  zoomDelta: 0,

  // Joystick State
  joyActive: false,
  joyOrigin: { x: 0, y: 0 },
  joyMaxRadius: 0,

  // Zoom Slider State
  zoomActive: false,
  zoomMaxDist: 0,

  // Streams
  mainLoopRunning: false,
};

// CONFIG
const SPEEDS = {
  SLOW: 400,    // ms between commands
  NORMAL: 150,
  FAST: 50      // ms between commands
};

const MIN_JOYSTICK_DELAY = 50;   // Fastest speed (max drag)
const MAX_JOYSTICK_DELAY = 600;  // Slowest speed (min drag)

// --- THEME MANAGER ---
function initTheme() {
  const savedTheme = localStorage.getItem('flir_theme');
  const body = document.body;
  
  if (savedTheme === 'light') {
    body.classList.add('light-theme');
  }

  $('theme-toggle').addEventListener('click', () => {
    body.classList.toggle('light-theme');
    const isLight = body.classList.contains('light-theme');
    localStorage.setItem('flir_theme', isLight ? 'light' : 'dark');
  });
}

// --- NAVIGATION ---
function initNavigation() {
  $$('.nav-btn').forEach(btn => {
    btn.addEventListener('click', () => {
      const target = btn.dataset.target;
      switchView(target);
    });
  });
}

function switchView(viewId) {
  state.activeView = viewId;

  $$('.nav-btn').forEach(b => b.classList.remove('active'));
  $$(`.nav-btn[data-target="${viewId}"]`).forEach(b => b.classList.add('active'));

  $$('.view').forEach(v => v.classList.remove('active'));
  $(viewId).classList.add('active');

  if (viewId === 'view-camera') {
    // Ensure joystick size is calculated correctly after view becomes visible
    setTimeout(initJoystickGeometry, 100); 
    updateLiveControlFeed();
  }
}

// --- ANALOG JOYSTICK LOGIC ---
function initJoystick() {
  const zone = $('joystick-zone');
  const handle = $('joystick-handle');

  // Mouse events - only track when left button is held
  zone.addEventListener('mousedown', (e) => {
    if (e.button === 0) { // Left click only
      e.preventDefault();
      startJoy(e);
    }
  });

  document.addEventListener('mousemove', (e) => {
    // Only process if dragging AND left button is held
    if (!state.joyActive) return;
    if (!(e.buttons & 1)) { // Left button not held
      endJoy();
      return;
    }
    moveJoy(e);
  });

  document.addEventListener('mouseup', (e) => {
    if (e.button === 0 && state.joyActive) { // Left click released
      endJoy();
    }
  });

  // Touch events
  zone.addEventListener('touchstart', (e) => { e.preventDefault(); startJoy(e.touches[0]); });
  document.addEventListener('touchmove', (e) => { if(state.joyActive) { e.preventDefault(); moveJoy(e.touches[0]); } }, { passive: false });
  document.addEventListener('touchend', endJoy);
  document.addEventListener('touchcancel', endJoy);

  function startJoy(e) {
    initJoystickGeometry();
    state.joyActive = true;
    handle.style.transition = 'none';
    moveJoy(e);
  }

  function moveJoy(e) {
    const rect = zone.getBoundingClientRect();
    const dx = e.clientX - (rect.left + rect.width / 2);
    const dy = e.clientY - (rect.top + rect.height / 2);

    const distance = Math.min(state.joyMaxRadius, Math.sqrt(dx*dx + dy*dy));
    const angle = Math.atan2(dy, dx);

    // Move Handle UI
    handle.style.transform = `translate(calc(-50% + ${Math.cos(angle) * distance}px), calc(-50% + ${Math.sin(angle) * distance}px))`;

    // --- CONTROL LOGIC ---
    const intensity = distance / state.joyMaxRadius;

    if (intensity < 0.2) { // Deadzone
      updatePtzDeltas(0, 0);
      return;
    }

    const MIN_DEG_PER_TICK = 0.1;
    const MAX_DEG_PER_TICK = 2.5; // Max speed at full drag

    // Scale intensity from deadzone edge to max
    const effectiveIntensity = (intensity - 0.2) / 0.8;
    const speed = MIN_DEG_PER_TICK + (effectiveIntensity * (MAX_DEG_PER_TICK - MIN_DEG_PER_TICK));

    const unitDx = Math.cos(angle);
    const unitDy = Math.sin(angle);

    updatePtzDeltas(unitDx * speed, -unitDy * speed); // Invert Y for intuitive controls
  }

  function endJoy() {
    if (!state.joyActive) return;
    state.joyActive = false;
    handle.style.transition = 'none'; // Instant snap back
    handle.style.transform = 'translate(-50%, -50%)';
    updatePtzDeltas(0, 0);
  }
}

function initJoystickGeometry() {
  const zone = $('joystick-zone');
  if (!zone) return;
  state.joyMaxRadius = (zone.getBoundingClientRect().width / 2) * 0.8; 
}

// --- ZOOM SLIDER LOGIC ---
function initZoomSlider() {
  const zone = $('zoom-zone');
  const handle = $('zoom-handle');
  if(!zone || !handle) return;

  // Mouse events - only track when left button is held
  zone.addEventListener('mousedown', (e) => {
    if (e.button === 0) { // Left click only
      e.preventDefault();
      startZoom(e);
    }
  });

  document.addEventListener('mousemove', (e) => {
    // Only process if dragging AND left button is held
    if (!state.zoomActive) return;
    if (!(e.buttons & 1)) { // Left button not held
      endZoom();
      return;
    }
    moveZoom(e);
  });

  document.addEventListener('mouseup', (e) => {
    if (e.button === 0 && state.zoomActive) { // Left click released
      endZoom();
    }
  });

  // Touch events
  zone.addEventListener('touchstart', (e) => { e.preventDefault(); startZoom(e.touches[0]); });
  document.addEventListener('touchmove', (e) => { if(state.zoomActive) { e.preventDefault(); moveZoom(e.touches[0]); } }, { passive: false });
  document.addEventListener('touchend', endZoom);
  document.addEventListener('touchcancel', endZoom);

  function startZoom(e) {
    state.zoomActive = true;
    // Cache max dist (half height - padding)
    state.zoomMaxDist = (zone.getBoundingClientRect().height / 2) * 0.8;
    handle.style.transition = 'none';
    moveZoom(e);
  }

  function moveZoom(e) {
     const rect = zone.getBoundingClientRect();
     const centerY = rect.top + rect.height / 2;
     const dy = e.clientY - centerY;

     // Clamp distance
     const dist = Math.max(-state.zoomMaxDist, Math.min(state.zoomMaxDist, dy));

     // Visual Update
     handle.style.transform = `translate(-50%, calc(-50% + ${dist}px))`;

     // Logic: Up (neg dy) = Zoom In (+ delta), Down = Zoom Out (- delta)
     // Normalize -1 to 1
     const intensity = -dist / state.zoomMaxDist;

     // Deadzone
     if (Math.abs(intensity) < 0.15) {
        state.zoomDelta = 0;
        return;
     }

     const MAX_ZOOM_SPEED = 0.1; // Max increment per tick
     state.zoomDelta = intensity * MAX_ZOOM_SPEED;
  }

  function endZoom() {
    if (!state.zoomActive) return;
    state.zoomActive = false;
    handle.style.transition = 'none'; // Instant snap back
    handle.style.transform = 'translate(-50%, -50%)';
    state.zoomDelta = 0;
  }
}


// --- PTZ MANUAL INPUT CONTROLS ---
async function fetchPtzValues() {
  try {
    const res = await fetch('/api/ptz');
    if (!res.ok) throw new Error('Failed to fetch PTZ values');
    const data = await res.json();

    const panInput = $('ptz-pan-input');
    const tiltInput = $('ptz-tilt-input');
    const zoomInput = $('ptz-zoom-input');

    if (panInput && !panInput.matches(':focus')) {
      panInput.value = data.pan.toFixed(1);
    }
    if (tiltInput && !tiltInput.matches(':focus')) {
      tiltInput.value = data.tilt.toFixed(1);
    }
    if (zoomInput && !zoomInput.matches(':focus')) {
      zoomInput.value = data.zoom.toFixed(1);
    }
  } catch (err) {
    console.error('Error fetching PTZ values:', err);
  }
}

async function setPtzValue(type, value) {
  try {
    const body = `set_${type}:${value}`;
    const res = await fetch('/api/ptz', { method: 'POST', body });
    if (!res.ok) throw new Error('Failed to set PTZ value');
    // Refresh values after setting
    setTimeout(fetchPtzValues, 200);
  } catch (err) {
    console.error(`Error setting ${type}:`, err);
    alert(`Failed to set ${type}: ${err.message}`);
  }
}

function initPtzManualControls() {
  const panInput = $('ptz-pan-input');
  const tiltInput = $('ptz-tilt-input');
  const zoomInput = $('ptz-zoom-input');
  const panSetBtn = $('ptz-pan-set');
  const tiltSetBtn = $('ptz-tilt-set');
  const zoomSetBtn = $('ptz-zoom-set');
  const refreshBtn = $('ptz-refresh');

  // Helper to set value from input
  const setPan = () => {
    const value = parseFloat(panInput.value);
    if (!isNaN(value)) setPtzValue('pan', value);
  };
  const setTilt = () => {
    const value = parseFloat(tiltInput.value);
    if (!isNaN(value)) setPtzValue('tilt', value);
  };
  const setZoom = () => {
    const value = parseFloat(zoomInput.value);
    if (!isNaN(value)) setPtzValue('zoom', value);
  };

  // Button click handlers
  if (panSetBtn) panSetBtn.addEventListener('click', setPan);
  if (tiltSetBtn) tiltSetBtn.addEventListener('click', setTilt);
  if (zoomSetBtn) zoomSetBtn.addEventListener('click', setZoom);

  // Enter key handlers on inputs
  if (panInput) {
    panInput.addEventListener('keydown', (e) => {
      if (e.key === 'Enter') { e.preventDefault(); setPan(); }
    });
  }
  if (tiltInput) {
    tiltInput.addEventListener('keydown', (e) => {
      if (e.key === 'Enter') { e.preventDefault(); setTilt(); }
    });
  }
  if (zoomInput) {
    zoomInput.addEventListener('keydown', (e) => {
      if (e.key === 'Enter') { e.preventDefault(); setZoom(); }
    });
  }

  if (refreshBtn) {
    refreshBtn.addEventListener('click', fetchPtzValues);
  }

  // Initial fetch and periodic refresh
  fetchPtzValues();
  setInterval(fetchPtzValues, 2000); // Refresh every 2 seconds
}

// --- KEYBOARD & BUTTON CONTROL ---
function initKeyboardControls() {
  const KEY_SPEED = 0.8; // degrees per 50ms tick

  document.addEventListener('keydown', (e) => {
    if (state.activeView !== 'view-camera' || e.repeat) return;

    let pan = 0;
    let tilt = 0;

    switch(e.key) {
      case 'ArrowUp': case 'w': case 'W': tilt = KEY_SPEED; break;
      case 'ArrowDown': case 's': case 'S': tilt = -KEY_SPEED; break;
      case 'ArrowLeft': case 'a': case 'A': pan = -KEY_SPEED; break;
      case 'ArrowRight': case 'd': case 'D': pan = KEY_SPEED; break;
    }

    if (pan !== 0 || tilt !== 0) {
      updatePtzDeltas(pan, tilt);
    }
  });

  document.addEventListener('keyup', (e) => {
    if (['ArrowUp','ArrowDown','ArrowLeft','ArrowRight','w','a','s','d','W','A','S','D'].includes(e.key)) {
      updatePtzDeltas(0, 0);
    }
  });
}

// --- PTZ ENGINE ---
function updatePtzDeltas(pan, tilt) {
  state.ptzDeltas.pan = pan;
  state.ptzDeltas.tilt = tilt;
}

function initPtzEngine() {
  const PTZ_TICK_INTERVAL = 20; // Send commands every 20ms

  setInterval(() => {
    const { pan, tilt } = state.ptzDeltas;
    const zoom = state.zoomDelta;

    // Pan/Tilt
    if (pan !== 0 || tilt !== 0) {
      const body = `move:${pan},${tilt}`;
      fetch("/api/ptz", { method: "POST", body })
        .catch(() => {}); 
    }

    // Zoom
    if (Math.abs(zoom) > 0.001) {
      const body = `zoom:${zoom.toFixed(3)}`;
      fetch("/api/ptz", { method: "POST", body })
        .catch(() => {});
    }

  }, PTZ_TICK_INTERVAL);
}


function initRecordingControl() {
  const btn = $('record-btn');
  if (!btn) return;

  btn.addEventListener('click', async () => {
    const isRecording = btn.classList.contains('recording');
    const endpoint = isRecording ? '/api/recording/stop' : '/api/recording/start';
    
    btn.disabled = true;
    
    try {
      const res = await fetch(endpoint, { method: 'POST' });
      if (!res.ok) throw new Error('Failed');
    } catch (err) {
      console.error("Recording toggle failed", err);
      alert("Command failed: " + err.message);
    } finally {
      btn.disabled = false;
    }
  });
}

// --- STREAMS & STATUS ---
function startStream(imgId, endpoint) {
  const imgElement = $(imgId);
  if (!imgElement) return;
  let isRunning = true;
  const loadNext = () => {
    if (!isRunning || !document.body.contains(imgElement)) { isRunning = false; return; }
    const nextImage = new Image();
    nextImage.onload = () => {
      imgElement.src = nextImage.src;
      requestAnimationFrame(loadNext);
    };
    nextImage.onerror = () => setTimeout(loadNext, 1000);
    nextImage.src = `${endpoint}?ts=${Date.now()}`;
  };
  loadNext();
}

function startMainStream() {
  if (state.mainLoopRunning) return;
  state.mainLoopRunning = true;
  const img = $('main-live-feed');
  const load = () => {
    const endpoint = `/api/frame/${state.activeCam}`;
    const next = new Image();
    next.onload = () => {
      img.src = next.src;
      requestAnimationFrame(load);
    };
    next.onerror = () => setTimeout(load, 1000);
    next.src = `${endpoint}?ts=${Date.now()}`;
  };
  load();
}

function updateLiveControlFeed() {
  // Rely on startMainStream loop picking up the new 'state.activeCam'
  // Visual update of buttons
  $$('.cam-switch').forEach(b => {
    if (b.dataset.cam === state.activeCam) b.classList.add('active');
    else b.classList.remove('active');
  });
}

function formatUptime(seconds) {
  const days = Math.floor(seconds / 86400);
  const hours = Math.floor((seconds % 86400) / 3600);
  const mins = Math.floor((seconds % 3600) / 60);
  const secs = Math.floor(seconds % 60);

  if (days > 0) return `${days}d ${hours}h ${mins}m`;
  if (hours > 0) return `${hours}h ${mins}m ${secs}s`;
  if (mins > 0) return `${mins}m ${secs}s`;
  return `${secs}s`;
}

function formatSize(bytes) {
    if (bytes === 0) return '0 B';
    const k = 1024;
    const sizes = ['B', 'KB', 'MB', 'GB', 'TB'];
    const i = Math.floor(Math.log(bytes) / Math.log(k));
    return parseFloat((bytes / Math.pow(k, i)).toFixed(2)) + ' ' + sizes[i];
}

function initRecordingPathControl() {
  const btn = $('set-path-btn');
  const input = $('recording-path-input');

  if (btn && input) {
    btn.addEventListener('click', async () => {
      const path = input.value.trim();
      if (!path) return;

      btn.disabled = true;
      btn.textContent = "Setting...";

      try {
        const res = await fetch("/api/recording/directory", {
          method: "POST",
          headers: { "Content-Type": "application/json" },
          body: JSON.stringify({ path })
        });
        
        const data = await res.json();
        if (!res.ok) throw new Error(data.error || "Failed to set path");
        
        alert("Path updated successfully");
      } catch (err) {
        alert("Error: " + err.message);
      } finally {
        btn.disabled = false;
        btn.textContent = "Set";
      }
    });
  }
}

async function fetchStatus() {
  try {
    const res = await fetch("/api/status", { cache: "no-store" });
    if (!res.ok) throw new Error("status " + res.status);
    const data = await res.json();

    // console.log('Full API response:', data); // Reduced log spam

    // Update dashboard clock
    if ($('dashboard-clock')) {
      $('dashboard-clock').textContent = new Date().toLocaleTimeString();
    }
    
    // Recording Status
    if (data.hasOwnProperty('recording')) {
        const btn = $('record-btn');
        const txt = $('recording-status-text');
        if (btn && txt) {
            if (data.recording) {
                btn.textContent = "STOP RECORDING";
                btn.classList.remove('stopped');
                btn.classList.add('recording');
                txt.textContent = "REC: " + formatSize(data.bytes_written || 0);
                // Disable path input while recording
                if ($('recording-path-input')) $('recording-path-input').disabled = true;
                if ($('set-path-btn')) $('set-path-btn').disabled = true;
            } else {
                btn.textContent = "START RECORDING";
                btn.classList.remove('recording');
                btn.classList.add('stopped');
                txt.textContent = "Ready";
                // Enable path input when not recording
                if ($('recording-path-input')) $('recording-path-input').disabled = false;
                if ($('set-path-btn')) $('set-path-btn').disabled = false;
            }
        }
        
        // Update Base Path Input if not focused
        if (data.base_path && $('recording-path-input') && document.activeElement !== $('recording-path-input')) {
            $('recording-path-input').value = data.base_path;
        }
    }

    // Mini Sidebar Status
    if ($('global-status-text')) {
      if (data.connected) {
        $('global-status-text').textContent = "SYSTEM ONLINE";
        $('global-status-dot').style.background = "var(--success)";
        $('global-status-dot').style.boxShadow = "0 0 8px rgba(16, 185, 129, 0.4)";
      } else {
        $('global-status-text').textContent = "DISCONNECTED";
        $('global-status-dot').style.background = "#FFA500"; // Orange
        $('global-status-dot').style.boxShadow = "none";
      }
    }

    // Update System Status page if data exists
    if (data.system) {
      const sys = data.system;
      console.log('System data:', sys);

      // CPU Usage
      if ($('cpu-usage')) {
        const cpu = sys.cpu_usage_percent ?? 0;
        $('cpu-usage').textContent = `${cpu.toFixed(1)}%`;
        if ($('cpu-bar')) {
          $('cpu-bar').style.width = `${cpu}%`;
        }
      }

      // RAM Usage
      if ($('ram-usage') && sys.ram) {
        const ramPercent = sys.ram.percent ?? 0;
        const ramUsed = sys.ram.used_mb ?? 0;
        const ramTotal = sys.ram.total_mb ?? 0;
        $('ram-usage').textContent = `${ramPercent.toFixed(1)}% (${(ramUsed/1024).toFixed(1)}/${(ramTotal/1024).toFixed(1)} GB)`;
        if ($('ram-bar')) {
          $('ram-bar').style.width = `${ramPercent}%`;
        }
      }

      // SWAP Usage
      if ($('swap-usage') && sys.swap) {
        const swapPercent = sys.swap.percent ?? 0;
        const swapUsed = sys.swap.used_mb ?? 0;
        const swapTotal = sys.swap.total_mb ?? 0;
        $('swap-usage').textContent = `${swapPercent.toFixed(1)}% (${(swapUsed/1024).toFixed(1)}/${(swapTotal/1024).toFixed(1)} GB)`;
        if ($('swap-bar')) {
          $('swap-bar').style.width = `${swapPercent}%`;
        }
      }

      // CPU Temperature
      if ($('cpu-temp') && sys.temperatures) {
        const temp = sys.temperatures.cpu ?? 0;
        $('cpu-temp').textContent = `${temp.toFixed(1)}°C`;
      }

      // Uptime
      if ($('uptime')) {
        const uptime = sys.uptime ?? 0;
        $('uptime').textContent = formatUptime(uptime);
      }

      // Core CPU Usage Table
      if ($('core-cpu-table') && sys.core_usages && sys.core_usages.length > 0) {
        const rows = sys.core_usages.map(core => [
          `Core ${core.core_id}`,
          `${(core.usage || 0).toFixed(1)}%`
        ]);
        updateTable('core-cpu-table', ['Core', 'Usage'], rows);
      }

      // Disk Usage Table
      if ($('disk-usage-table') && sys.disks) {
        const rows = [];
        if (sys.disks.data) {
          rows.push([
            'Data',
            `${sys.disks.data.used_gb.toFixed(1)} GB`,
            `${sys.disks.data.total_gb.toFixed(1)} GB`,
            `${sys.disks.data.percent.toFixed(1)}%`
          ]);
        }
        if (sys.disks.root) {
          rows.push([
            'Root',
            `${sys.disks.root.used_gb.toFixed(1)} GB`,
            `${sys.disks.root.total_gb.toFixed(1)} GB`,
            `${sys.disks.root.percent.toFixed(1)}%`
          ]);
        }
        if (rows.length > 0) {
          updateTable('disk-usage-table', ['Partition', 'Used', 'Total', 'Usage'], rows);
        }
      }

      // Disk I/O Table
      console.log('Disk I/O data:', sys.disk_io);
      if ($('disk-io-table') && sys.disk_io && sys.disk_io.length > 0) {
        const rows = sys.disk_io.map(disk => [
          disk.device,
          formatSpeed(disk.read_bps),
          formatSpeed(disk.write_bps)
        ]);
        console.log('Updating disk-io-table with rows:', rows);
        updateTable('disk-io-table', ['Device', 'Read', 'Write'], rows);
      } else {
        console.log('Disk I/O table not updated. Element exists:', !!$('disk-io-table'), 'Data:', sys.disk_io);
      }

      // Network I/O Table
      console.log('Network data:', sys.network);
      if ($('network-io-table') && sys.network && sys.network.length > 0) {
        const rows = sys.network.map(net => [
          net.interface,
          formatSpeed(net.rx_bps),
          formatSpeed(net.tx_bps)
        ]);
        console.log('Updating network-io-table with rows:', rows);
        updateTable('network-io-table', ['Interface', 'RX', 'TX'], rows);
      } else {
        console.log('Network table not updated. Element exists:', !!$('network-io-table'), 'Data:', sys.network);
      }
    }

  } catch (err) {
    if ($('global-status-text')) {
      $('global-status-text').textContent = "OFFLINE";
      $('global-status-dot').style.background = "var(--danger)";
      $('global-status-dot').style.boxShadow = "none";
    }
  }
}

function formatSpeed(bytes_per_second) {
    if (bytes_per_second < 1024) {
        return `${bytes_per_second.toFixed(0)} B/s`;
    } else if (bytes_per_second < 1024 * 1024) {
        return `${(bytes_per_second / 1024).toFixed(1)} KB/s`;
    } else if (bytes_per_second < 1024 * 1024 * 1024) {
        return `${(bytes_per_second / (1024 * 1024)).toFixed(1)} MB/s`;
    } else {
        return `${(bytes_per_second / (1024 * 1024 * 1024)).toFixed(1)} GB/s`;
    }
}

function updateTable(tableId, headers, rows) {
    const table = document.getElementById(tableId);
    if (!table) return;

    // Create or get thead
    let thead = table.tHead;
    if (!thead) {
        thead = table.createTHead();
        const headerRow = thead.insertRow();
        headers.forEach(text => {
            const th = document.createElement('th');
            th.textContent = text;
            headerRow.appendChild(th);
        });
    }

    // Clear and recreate tbody
    let tbody = table.tBodies[0];
    if (tbody) {
        tbody.remove();
    }
    tbody = table.createTBody();

    // Populate rows
    rows.forEach(rowData => {
        const row = tbody.insertRow();
        rowData.forEach(cellData => {
            const cell = row.insertCell();
            cell.textContent = cellData;
        });
    });
}

// --- BOOTSTRAP ---
function bootstrap() {
  initTheme();
  initNavigation();
  initRecordingControl();
  initRecordingPathControl(); // Initialize path control
  initPtzEngine();
  initJoystick();
  initZoomSlider();
  initPtzManualControls();
  initKeyboardControls();

  // Init Switches
  $$('.cam-switch').forEach(btn => {
    btn.addEventListener('click', () => {
      state.activeCam = btn.dataset.cam;
      updateLiveControlFeed();
    });
  });

  // Streams
  startStream("dash-rgb-frame", "/api/frame/rgb");
  startStream("dash-thermal-frame", "/api/frame/thermal");
  startMainStream();

  // Status
  fetchStatus();
  setInterval(fetchStatus, 1000);
  $('force-refresh-btn').addEventListener('click', fetchStatus);
}

document.addEventListener("DOMContentLoaded", bootstrap);