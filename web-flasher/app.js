import { ESPLoader, Transport } from "./esptool.js";

const $ = (id) => document.getElementById(id);

let manifest = null;
let isFlashing = false;

// Serial monitor state
let monPort = null;
let monTransport = null;
let monClosing = false;
const textDecoder = new TextDecoder();

function showToast(msg) {
  const el = $("toast");
  el.textContent = msg;
  el.classList.add("show");
  clearTimeout(showToast._t);
  showToast._t = setTimeout(() => el.classList.remove("show"), 2400);
}

function fmtBytes(n) {
  if (!Number.isFinite(n)) return "—";
  if (n >= 1048576) return (n / 1048576).toFixed(2) + " MB (" + n.toLocaleString() + " B)";
  if (n >= 1024) return (n / 1024).toFixed(1) + " KB (" + n.toLocaleString() + " B)";
  return n + " B";
}

function appendLog(el, text, newline = true) {
  el.textContent += text + (newline ? "\n" : "");
  if (el.textContent.length > 120000) {
    el.textContent = el.textContent.slice(-90000);
  }
  el.scrollTop = el.scrollHeight;
}

function setProgress(pct, label) {
  $("progress_wrap").classList.remove("hidden");
  const clamped = Math.max(0, Math.min(100, Math.round(pct)));
  $("progress_fill").style.width = clamped + "%";
  $("progress_pct").textContent = clamped + "%";
  if (label) $("progress_label").textContent = label;
}

// Pure-JS RFC 1321 MD5 for Uint8Array -> lowercase 32-char hex (used by esptool-js flash verification)
function md5Hex(bytes) {
  const S = [
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
    5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20, 5,  9, 14, 20,
    4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
    6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21
  ];
  const K = new Uint32Array(64);
  for (let i = 0; i < 64; i++) {
    K[i] = Math.floor(Math.abs(Math.sin(i + 1)) * 0x100000000) >>> 0;
  }

  const origLen = bytes.length;
  const paddedLen = (((origLen + 8) >> 6) + 1) << 6;
  const buf = new Uint8Array(paddedLen);
  buf.set(bytes);
  buf[origLen] = 0x80;

  const dv = new DataView(buf.buffer);
  const bitLenLo = (origLen << 3) >>> 0;
  const bitLenHi = Math.floor(origLen / 0x20000000) >>> 0;
  dv.setUint32(paddedLen - 8, bitLenLo, true);
  dv.setUint32(paddedLen - 4, bitLenHi, true);

  let a0 = 0x67452301;
  let b0 = 0xefcdab89;
  let c0 = 0x98badcfe;
  let d0 = 0x10325476;

  const M = new Uint32Array(16);
  for (let offset = 0; offset < paddedLen; offset += 64) {
    for (let j = 0; j < 16; j++) {
      M[j] = dv.getUint32(offset + j * 4, true);
    }
    let A = a0, B = b0, C = c0, D = d0;
    for (let i = 0; i < 64; i++) {
      let F, g;
      if (i < 16) {
        F = (B & C) | (~B & D);
        g = i;
      } else if (i < 32) {
        F = (D & B) | (~D & C);
        g = (5 * i + 1) & 15;
      } else if (i < 48) {
        F = B ^ C ^ D;
        g = (3 * i + 5) & 15;
      } else {
        F = C ^ (B | ~D);
        g = (7 * i) & 15;
      }
      const sum = (A + F + K[i] + M[g]) >>> 0;
      A = D;
      D = C;
      C = B;
      const rot = (sum << S[i]) | (sum >>> (32 - S[i]));
      B = (B + rot) >>> 0;
    }
    a0 = (a0 + A) >>> 0;
    b0 = (b0 + B) >>> 0;
    c0 = (c0 + C) >>> 0;
    d0 = (d0 + D) >>> 0;
  }

  const out = new Uint8Array(16);
  const odv = new DataView(out.buffer);
  odv.setUint32(0, a0, true);
  odv.setUint32(4, b0, true);
  odv.setUint32(8, c0, true);
  odv.setUint32(12, d0, true);
  return Array.from(out, (b) => b.toString(16).padStart(2, "0")).join("");
}

async function copyText(text, label) {
  try {
    await navigator.clipboard.writeText(text);
    showToast("Copied " + label);
  } catch {
    showToast("Clipboard unavailable — select and copy manually");
  }
}

async function loadManifest() {
  const otaUrl = window.location.origin + "/firmware/lilygo_tcall_relay.bin";
  $("ota_url_input").value = otaUrl;
  try {
    const resp = await fetch("/firmware/manifest.json", { cache: "no-store" });
    if (!resp.ok) throw new Error("HTTP " + resp.status);
    manifest = await resp.json();

    const appUrl = window.location.origin + manifest.app_path;
    $("ota_url_input").value = appUrl;
    $("fw_badge").textContent = "FW " + manifest.version;
    $("fw_badge").classList.add("ok");
    $("target_badge").textContent = manifest.target || "LILYGO T-Call ESP32";
    $("meta_ver").textContent = manifest.version;
    $("meta_built").textContent = manifest.built_utc || "—";
    $("meta_size").textContent = fmtBytes(manifest.app_size);
    $("meta_sha").textContent = manifest.app_sha256 || "—";

    $("dl_app").href = manifest.app_path;
    $("dl_app").setAttribute("download", "lilygo_tcall_relay-" + manifest.version + ".bin");
    if (manifest.merged_path) {
      $("dl_merged").href = manifest.merged_path;
      $("dl_merged").setAttribute("download", "lilygo_tcall_relay-" + manifest.version + "-merged.bin");
    }

    const tbody = $("part_tbody");
    tbody.textContent = "";
    for (const p of manifest.parts) {
      const tr = document.createElement("tr");
      const cells = [
        "0x" + p.offset.toString(16).toUpperCase(),
        p.label,
        p.path.split("/").pop(),
        fmtBytes(p.size)
      ];
      for (const c of cells) {
        const td = document.createElement("td");
        td.textContent = c;
        tr.appendChild(td);
      }
      tbody.appendChild(tr);
    }
  } catch (err) {
    $("fw_badge").textContent = "Manifest error";
    $("fw_badge").classList.add("err");
    appendLog($("flash_log"), "[ERR] Could not load /firmware/manifest.json: " + err.message);
  }
}

function updateModeUI() {
  const mode = $("flash_mode").value;
  $("custom_box").classList.toggle("hidden", mode !== "custom");
  const hint = $("mode_hint");
  if (mode === "upgrade") {
    hint.innerHTML =
      "<strong>Upgrade mode:</strong> writes bootloader (<code>0x1000</code>), partition table (<code>0x8000</code>), " +
      "<code>boot_app0</code> (<code>0xE000</code>), and app firmware (<code>0x10000</code>) with full MD5 verification. " +
      "Your saved NVS Wi-Fi credentials, Node ID, and Server API Key at <code>0x9000</code> remain untouched.";
  } else if (mode === "clean") {
    hint.innerHTML =
      "<strong>Clean install mode:</strong> erases the entire 4 MB flash first (including NVS Wi-Fi/Node/API Key) " +
      "and flashes all 4 partitions fresh. After reboot, connect to the WPA2 Rescue AP <code>T-Call-Relay-&lt;node_id&gt;</code> " +
      "(passphrase printed on the serial monitor) at <code>http://192.168.4.1/</code>.";
  } else {
    hint.innerHTML =
      "<strong>Custom .bin mode:</strong> flashes a local <code>.bin</code> from your PC without uploading it to the server. " +
      "Use <code>0x10000</code> for compiled sketch binaries (<code>lilygo_tcall_relay.ino.bin</code>) or <code>0x0</code> for 4 MB merged images.";
  }
}

async function sha256Hex(bytes) {
  const digest = await crypto.subtle.digest("SHA-256", bytes);
  return Array.from(new Uint8Array(digest), (b) => b.toString(16).padStart(2, "0")).join("");
}

async function fetchBinary(path) {
  const r = await fetch(path, { cache: "no-store" });
  if (!r.ok) throw new Error("Failed to download " + path + " (HTTP " + r.status + ")");
  const buf = await r.arrayBuffer();
  return new Uint8Array(buf);
}

async function stopSerialMonitor() {
  if (!monTransport) return;
  monClosing = true;
  try {
    await monTransport.disconnect();
  } catch {
    // ignore disconnect errors
  }
  monTransport = null;
  monPort = null;
  $("mon_badge").textContent = "Disconnected";
  $("mon_badge").className = "badge mono";
  $("btn_mon_start").disabled = false;
  $("btn_mon_reset").disabled = true;
  $("btn_mon_stop").disabled = true;
}

async function startSerialMonitor() {
  if (!("serial" in navigator)) {
    showToast("Web Serial requires Chrome or Edge");
    return;
  }
  if (isFlashing) {
    showToast("Wait for flashing to finish first");
    return;
  }
  await stopSerialMonitor();
  try {
    const port = await navigator.serial.requestPort();
    monPort = port;
    monTransport = new Transport(port, false);
    await monTransport.connect(115200);
    monClosing = false;

    $("mon_badge").textContent = "Connected · 115200";
    $("mon_badge").className = "badge ok mono";
    $("btn_mon_start").disabled = true;
    $("btn_mon_reset").disabled = false;
    $("btn_mon_stop").disabled = false;

    const monEl = $("mon_log");
    appendLog(monEl, "\n--- Serial Monitor connected at 115200 baud ---");

    // Non-blocking read loop
    monTransport.rawRead(
      (chunk) => {
        const str = textDecoder.decode(chunk, { stream: true });
        if (str) appendLog(monEl, str, false);
      },
      () => monClosing
    ).catch((err) => {
      if (!monClosing) {
        appendLog(monEl, "\n[MONITOR] Closed: " + (err?.message || err));
      }
    }).finally(() => {
      if (!monClosing) stopSerialMonitor();
    });
  } catch (err) {
    if (err?.name !== "NotFoundError") {
      appendLog($("mon_log"), "[ERR] Serial monitor failed: " + (err?.message || err));
      showToast("Could not open serial port");
    }
    await stopSerialMonitor();
  }
}

async function resetBoardViaMonitor() {
  if (!monTransport) return;
  try {
    await monTransport.setDTR(false);
    await monTransport.setRTS(true);
    await new Promise((r) => setTimeout(r, 120));
    await monTransport.setRTS(false);
    appendLog($("mon_log"), "\n--- Sent hardware reset (RTS pulse) ---");
  } catch (err) {
    appendLog($("mon_log"), "\n[ERR] Reset failed: " + (err?.message || err));
  }
}

async function runFlash() {
  if (!("serial" in navigator)) {
    showToast("Web Serial requires Chrome or Edge over HTTPS");
    return;
  }
  if (isFlashing) return;

  const mode = $("flash_mode").value;
  const baudrate = parseInt($("baud_rate").value, 10) || 460800;
  const logEl = $("flash_log");

  if (mode !== "custom" && !manifest) {
    showToast("Firmware manifest not loaded");
    return;
  }

  let customFile = null;
  let customOffset = 0x10000;
  if (mode === "custom") {
    customFile = $("custom_file").files?.[0] || null;
    if (!customFile) {
      showToast("Choose a local .bin file first");
      return;
    }
    customOffset = parseInt($("custom_offset").value, 16);
  }

  // Must request port directly inside user gesture before any long await!
  if (monTransport) {
    appendLog(logEl, "[INFO] Closing Serial Monitor before flashing...");
    await stopSerialMonitor();
  }

  let port;
  try {
    port = await navigator.serial.requestPort();
  } catch (err) {
    if (err?.name !== "NotFoundError") {
      appendLog(logEl, "[ERR] Port selection failed: " + (err?.message || err));
    }
    return;
  }

  isFlashing = true;
  $("btn_flash").disabled = true;
  $("btn_mon_start").disabled = true;
  logEl.textContent = "";
  setProgress(0, "Downloading firmware images…");

  let transport = null;
  try {
    const fileArray = [];
    const labels = [];

    if (mode === "custom") {
      appendLog(logEl, "[FILE] Reading local file: " + customFile.name + " (" + fmtBytes(customFile.size) + ")");
      const arr = new Uint8Array(await customFile.arrayBuffer());
      if (arr.length < 16 || (customOffset === 0x10000 && arr[0] !== 0xe9)) {
        throw new Error("File does not start with ESP32 image magic byte (0xE9). Make sure you picked an ESP32 .bin.");
      }
      fileArray.push({ data: arr, address: customOffset });
      labels.push(customFile.name + " @ 0x" + customOffset.toString(16).toUpperCase());
    } else {
      for (const part of manifest.parts) {
        const expectedSha = String(part.sha256 || "").trim().toLowerCase();
        if (!/^[0-9a-f]{64}$/.test(expectedSha)) {
          throw new Error(
            "Refusing to flash unverified manifest part " + part.path +
            ": missing valid 64-char SHA-256 checksum in /firmware/manifest.json"
          );
        }
        appendLog(logEl, "[FETCH] " + part.path + " (" + fmtBytes(part.size) + ")…");
        const data = await fetchBinary(part.path);
        const actual = await sha256Hex(data);
        if (actual !== expectedSha) {
          throw new Error(
            "SHA-256 mismatch for " + part.path +
            " (expected " + expectedSha + ", got " + actual + ")"
          );
        }
        appendLog(logEl, "[VERIFY] SHA-256 OK (" + actual.slice(0, 16) + "…)");
        fileArray.push({ data, address: part.offset });
        labels.push(part.label + " @ 0x" + part.offset.toString(16).toUpperCase());
      }
    }

    const totalBytes = fileArray.reduce((acc, f) => acc + f.data.length, 0);
    const cumulativeBefore = [];
    let running = 0;
    for (const f of fileArray) {
      cumulativeBefore.push(running);
      running += f.data.length;
    }

    setProgress(2, "Connecting to ESP32 bootloader…");
    transport = new Transport(port, false);
    const terminal = {
      clean() { logEl.textContent = ""; },
      writeLine(d) { appendLog(logEl, d, true); },
      write(d) { appendLog(logEl, d, false); }
    };

    const esploader = new ESPLoader({
      transport,
      baudrate,
      romBaudrate: 115200,
      terminal
    });

    const chip = await esploader.main("default_reset");
    const mac = await esploader.chip.readMac(esploader);
    $("chip_badge").textContent = chip + (mac ? " · " + mac : "");
    $("chip_badge").className = "badge ok mono";
    appendLog(logEl, "[OK] Connected: " + chip + (mac ? " (MAC " + mac + ")" : ""));

    if (mode === "clean") {
      setProgress(5, "Erasing entire flash…");
    }

    await esploader.writeFlash({
      fileArray,
      flashSize: "keep",
      flashMode: "keep",
      flashFreq: "keep",
      eraseAll: mode === "clean",
      compress: true,
      calculateMD5Hash: (image) => md5Hex(image),
      reportProgress: (fileIndex, written, total) => {
        const frac = total > 0 ? Math.min(1, written / total) : 0;
        const done = cumulativeBefore[fileIndex] + frac * fileArray[fileIndex].data.length;
        const pct = totalBytes > 0 ? (done / totalBytes) * 100 : frac * 100;
        const partPct = Math.round(frac * 100);
        setProgress(pct, "Flashing " + labels[fileIndex] + " (" + partPct + "%)");
      }
    });

    setProgress(100, "Hard resetting ESP32…");
    await esploader.after("hard_reset");
    appendLog(logEl, "\n[SUCCESS] Flash complete & verified! ESP32 is booting into the new firmware.");
    setProgress(100, "Flash complete & MD5 verified!");
    showToast("ESP32 flashed successfully!");
  } catch (err) {
    appendLog(logEl, "\n[ERROR] " + (err?.message || err));
    setProgress(0, "Flash failed");
    $("chip_badge").className = "badge err mono";
    showToast("Flash failed — check log");
  } finally {
    if (transport) {
      try { await transport.disconnect(); } catch { /* ignore */ }
    }
    isFlashing = false;
    $("btn_flash").disabled = false;
    $("btn_mon_start").disabled = false;
  }
}

// Wire up events
if (!("serial" in navigator)) {
  $("browser_warn").classList.remove("hidden");
  $("btn_flash").disabled = true;
  $("btn_mon_start").disabled = true;
}

$("btn_copy_url").addEventListener("click", () => copyText($("ota_url_input").value, "OTA URL"));
$("btn_copy_sha").addEventListener("click", () => copyText($("meta_sha").textContent, "SHA-256"));
$("flash_mode").addEventListener("change", updateModeUI);
$("custom_file").addEventListener("change", () => {
  const f = $("custom_file").files?.[0];
  if (f && f.size >= 4000000) {
    $("custom_offset").value = "0x0";
  } else if (f) {
    $("custom_offset").value = "0x10000";
  }
});
$("btn_flash").addEventListener("click", runFlash);
$("btn_clear_flash_log").addEventListener("click", () => { $("flash_log").textContent = ""; });
$("btn_mon_start").addEventListener("click", startSerialMonitor);
$("btn_mon_reset").addEventListener("click", resetBoardViaMonitor);
$("btn_mon_stop").addEventListener("click", stopSerialMonitor);
$("btn_mon_copy").addEventListener("click", () => copyText($("mon_log").textContent, "serial output"));
$("btn_mon_clear").addEventListener("click", () => { $("mon_log").textContent = ""; });

updateModeUI();
loadManifest();
