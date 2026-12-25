// SPDX-License-Identifier: MIT
// The page: connections, the simple mode and the tools of the advanced mode. The block editor is in editor.js.
import { UsbLink, WifiLink, BleLink, sleep } from "./link.js";
import * as F from "./flash.js";
import { ENDPOINTS } from "./endpoints.js";
import { startEditor } from "./editor.js";

export const $ = id => document.getElementById(id);
export const el = (tag, props = {}, ...kids) => { const e = Object.assign(document.createElement(tag), props); e.append(...kids.filter(k => k != null)); return e; };
export const store = { get(k, d) { try { return JSON.parse(localStorage.getItem("workbench." + k)) ?? d; } catch { return d; } }, set(k, v) { try { localStorage.setItem("workbench." + k, JSON.stringify(v)); } catch { /* private window */ } } };
export const saveFile = (name, data, type = "application/octet-stream") => { const a = el("a", { href: URL.createObjectURL(new Blob([data], { type })), download: name }); a.click(); setTimeout(() => URL.revokeObjectURL(a.href), 60000); };
export const today = () => { const d = new Date(), p = n => String(n).padStart(2, "0"); return `${d.getFullYear()}-${p(d.getMonth() + 1)}-${p(d.getDate())}-${p(d.getHours())}${p(d.getMinutes())}`; };

const usb = new UsbLink(), wifi = new WifiLink(), ble = new BleLink();
let status = null, busy = false, usbApi = null, list = { ours: [], theirs: [], problems: [] }, toastTimer;
Object.assign(window, { workbench: { usb, wifi, ble } });

export function toast(text, bad = false) { const t = $("toast"); t.textContent = text; t.className = bad ? "bad" : ""; t.hidden = false; clearTimeout(toastTimer); toastTimer = setTimeout(() => t.hidden = true, bad ? 9000 : 4000); }
const guard = f => async (...a) => { try { return await f(...a); } catch (e) { if (!/No port selected|cancelled|canceled/i.test(e.message)) toast(e.message || String(e), true); } };
export function ask(title, text, yes, check) {
  const d = $("ask"); $("askTitle").textContent = title; $("askText").replaceChildren(...[].concat(text).map(t => el("p", { textContent: t }))); $("askYes").textContent = yes;
  $("askCheck").hidden = !check; $("askBox").checked = !!check; $("askCheck").lastElementChild.textContent = check || ""; d.returnValue = ""; d.showModal();
  return new Promise(r => { $("askYes").onclick = () => d.close("yes"); $("askNo").onclick = () => d.close(""); d.onclose = () => r(d.returnValue === "yes" ? { yes: true, checked: $("askBox").checked } : null); });
}
let warned = false;
export async function mayMove() {
  if (warned) return true;
  const a = await ask("The motors will move pieces", ["Nobody's hands on the board, nothing on it but the pieces. You can stop at any time with the red button at the top."], "Go on", "Do not ask again until I close this page");
  if (a?.checked) warned = true; return !!a;
}

// --- Connections
export const board = {
  link: () => usb.open && usbApi !== false ? usb : wifi.open ? wifi : null,
  async api(method, path, body) { const l = this.link(); if (!l) throw new Error("Connect the board first, over USB or WiFi"); return l.api(method, path, body); },
  console: line => { log("sent", line); return usb.send(line); },
  async ble(name, action, text) { if (!ble.open) throw new Error("Connect over Bluetooth first"); if (action === "read") return ble.read(name); await ble.write(name, text); return "written"; },
  messages(h) { const f = e => h(e.detail); for (const l of [usb, wifi, ble]) l.addEventListener("message", f); return () => { for (const l of [usb, wifi, ble]) l.removeEventListener("message", f); }; },
};
const post = async (path, body = {}) => { const r = await board.api("POST", path, body); if (r.status >= 300) { let t = r.body; try { const d = JSON.parse(t); t = d.detail || d.error; } catch { /* as it is */ } throw new Error(`The board says: ${t}`); } return r; };
const lookUsb = async () => {                          // which firmware is there?
  usbApi = null; show();
  for (let i = 0; i < 12 && usb.open && !usb.firmware; i++) await sleep(250);                       // it says its name if it has just started
  if (usb.firmware && newer("0.4.0", usb.firmware)) { usbApi = false; show(); return; }            // too old for the API over USB
  if (usb.firmware) await sleep(1500);
  try { const r = await usb.api("GET", "/status", undefined, usb.firmware ? 20000 : 10000); if (r.status === 200) { status = JSON.parse(r.body); usb.firmware = status.firmware; usbApi = true; } } catch { /* the original does not know this command */ }
  if (!usbApi) usbApi = false; show();
};
const openUsb = guard(async () => { if (!UsbLink.available()) throw new Error("This browser cannot use USB. Take Chrome, Edge or Opera on a computer"); await usb.start(); await lookUsb(); });
const openWifi = () => { $("wifiAddress").value = store.get("address", "openphantom.local"); $("wifiProblem").textContent = ""; $("wifi").showModal(); };
$("wifiGo").onclick = async () => { $("wifiProblem").textContent = "Connecting…"; try { await wifi.start($("wifiAddress").value); store.set("address", wifi.address); $("wifi").close(); } catch (e) { $("wifiProblem").textContent = e.message; } };
$("wifiNo").onclick = () => $("wifi").close();
const openBle = guard(async () => { if (!BleLink.available()) throw new Error("This browser cannot use Bluetooth. Take Chrome, Edge or Opera on a computer or an Android phone"); await ble.start(); });
usb.addEventListener("lost", () => { toast("The USB cable was unplugged or the board switched off", true); usbApi = null; show(); });
ble.addEventListener("lost", () => { bleSay("bad", "Connection closed"); show(); });
for (const l of [usb, wifi, ble]) l.addEventListener("change", () => show());

const newer = (a, b) => { const n = v => v.split(/[.-]/).map(Number), x = n(a), y = n(b); for (let i = 0; i < 3; i++) if ((x[i] || 0) !== (y[i] || 0)) return (x[i] || 0) > (y[i] || 0); return false; };
function show() {
  const pill = (name, on, open, close) => { const b = el("button", { className: "pill" + (on ? " on" : ""), textContent: name }); b.title = on ? "Disconnect" : "Connect"; b.onclick = on ? close : open; return b; };
  const adv = !$("advanced").hidden;
  $("links").replaceChildren(pill("USB", usb.open, openUsb, () => { usbApi = null; usb.forget(); }), ...(adv ? [pill("WiFi", wifi.open, openWifi, () => wifi.stop()), pill("Bluetooth", ble.open, openBle, () => ble.stop())] : []));
  $("stop").hidden = !board.link();
  const v = board.link()?.firmware || usb.firmware, newest = list.ours[0], b = $("stateButtons"); b.replaceChildren();
  $("stateNote").hidden = !!(usb.open || wifi.open);
  if (!usb.open && !wifi.open) {
    $("state").textContent = "Connect your board"; $("stateText").textContent = UsbLink.available() ? "Plug the board into this computer with a USB-C cable that also carries data, and switch it on." : "This browser cannot reach USB devices. Open this page in Chrome, Edge or Opera on a computer.";
    if (UsbLink.available()) b.append(el("button", { className: "main", textContent: "Connect the board", onclick: openUsb }));
  } else if (v) {
    const old = newest && newer(newest.version, v);
    $("state").textContent = `OpenPhantom ${v}`;
    $("stateText").textContent = old ? `Version ${newest.version} is available.` : newest ? "This is the newest version." : "";
    if (status) $("stateText").textContent += ` ${status.pieces_detected} pieces seen${status.last_error ? `. The board reports: ${status.last_error}` : ""}.`;
    if (old && usb.open) b.append(el("button", { className: "main", textContent: `Update to ${newest.version}`, onclick: () => goOurs() }));
  } else if (usbApi === null) { $("state").textContent = "Asking the board…"; $("stateText").textContent = "That takes a few seconds."; }
  else { $("state").textContent = "Connected"; $("stateText").textContent = "The board does not answer like OpenPhantom. It probably has the original firmware."; }
  const have = newest && v && !newer(newest.version, v);
  $("oursText").textContent = newest ? `Version ${newest.version} of ${newest.date}. ${newest.what || ""}` : list.problems[0] || "Looking for the newest version…";
  $("goOurs").textContent = have ? `Install ${newest.version} again` : v ? `Update to ${newest?.version || ""}` : `Install OpenPhantom ${newest?.version || ""}`;
  $("goOurs").disabled = busy || !newest; $("goOrig").disabled = busy || !list.theirs.length; $("goSave").disabled = $("goRestore").disabled = busy;
  mini();
}
function mini() {
  const m = status?.matrix, cells = [];
  for (let r = 8; r; r--) for (let f = 1; f <= 8; f++) { const on = m ? m[r][f] : r < 3 || r > 6; cells.push(el("span", { className: ((r + f) % 2 ? "" : "d ") + (r > 4 ? "b" : "") + (m ? "" : " sim") }, on ? el("i") : null)); }
  $("mini").replaceChildren(...cells);
}

// --- Reading the board again and again, while somebody looks
const heap = [];
async function poll() {
  for (;;) {
    await sleep(document.hidden ? 4000 : 1300);
    if (busy || !board.link() || (usbApi === null && usb.open && !wifi.open)) continue;
    try {
      const [s, b] = [await board.api("GET", "/status"), await board.api("GET", "/board")];
      if (s.status !== 200 || b.status !== 200) continue;
      status = { ...JSON.parse(s.body), matrix: JSON.parse(b.body).matrix }; heap.push([Date.now(), status.heap_free, status.heap_low]); if (heap.length > 400) heap.shift();
      facts(); if ($("advanced").hidden) show();
    } catch { /* once more in a moment */ }
  }
}
function facts() {
  const s = status, yes = x => x ? "yes" : "no"; if (!s) return;
  const rows = { Firmware: s.firmware + (s.safe_mode ? ", motors locked" : ""), State: s.state, Homed: yes(s.homed), "Last error": s.last_error || "none", Pieces: s.pieces_detected, Carriage: `${(+s.x).toFixed(2)}, ${(+s.y).toFixed(2)}`, "Motor drivers": s.drivers_answered ? "both answer" : "no answer", "Board version": s.board_version + (s.board_tested ? "" : ", untested"),
    Battery: `${s.battery_pct} %${s.charging ? ", charging" : ""}`, Address: s.ip, Running: `${Math.floor(s.uptime_s / 3600)} h ${Math.floor(s.uptime_s / 60) % 60} min` };
  $("facts").replaceChildren(...Object.entries(rows).flatMap(([k, v]) => [el("dt", { textContent: k }), el("dd", { textContent: v })]));
  const cells = [];
  for (let r = 9; r >= 0; r--) for (let f = 0; f < 10; f++) { const inside = r > 0 && r < 9 && f > 0 && f < 9, corner = (r % 9 === 0) && (f % 9 === 0); cells.push(el("span", { className: (inside ? ((r + f) % 2 ? "" : "d") : corner ? "no" : "lane") + (s.matrix[r][f] ? " on" : ""), title: inside ? "abcdefgh"[f - 1] + r : "edge" })); }
  const c = el("b"); c.style.left = `${(s.x + .5) * 10}%`; c.style.bottom = `${(s.y + .5) * 10}%`; if (s.homed) cells.push(c); $("matrix").replaceChildren(...cells);
  const w = $("heap").clientWidth, h = 90, top = Math.max(...heap.map(p => p[1]), 1) * 1.1, a = heap[0][0], b = Math.max(heap.at(-1)[0], a + 60000), x = t => (t - a) / (b - a) * w, y = v => h - v / top * h;
  if (w) $("heap").innerHTML = `<path d="M${heap.map(p => `${x(p[0]).toFixed(1)} ${y(p[1]).toFixed(1)}`).join("L")}" fill="none" stroke="var(--acc)" stroke-width="2"/><path d="M0 ${y(s.heap_low).toFixed(1)}H${w}" stroke="var(--bad)" stroke-dasharray="4 4"/>`;
  $("heapText").textContent = `Free memory ${Math.round(s.heap_free / 1024)} KB, the lowest since the start ${Math.round(s.heap_low / 1024)} KB (dashed)`;
}

// --- Logs
const lines = [];
const row = (box, cls, text, keep = 1500) => { const at = new Date().toTimeString().slice(0, 8), li = el("li", { className: cls }, el("time", { textContent: at }), document.createTextNode(text)); box.append(li); while (box.children.length > keep) box.firstChild.remove(); return `${at} ${text}`; };
const stick = (box, f) => { const end = box.scrollHeight - box.scrollTop - box.clientHeight < 40; f(); if (end) box.scrollTop = box.scrollHeight; };
const fits = t => t.toLowerCase().includes($("filter").value.toLowerCase());
function log(cls, text) { const line = { cls, text, at: new Date().toTimeString().slice(0, 8) }; lines.push(line); if (lines.length > 20000) lines.shift(); if (fits(text)) { const b = $("console"); row(b, cls, (cls === "sent" ? "› " : "") + text); if ($("follow").checked) b.scrollTop = b.scrollHeight; } }
usb.addEventListener("line", e => log(/error|fail|warning|\[E\]/i.test(e.detail) ? "bad" : "", e.detail));
for (const l of [usb, wifi]) l.addEventListener("message", e => { if (e.detail.type !== "board") stick($("events"), () => row($("events"), e.detail.ok === false || e.detail.error ? "bad" : "", JSON.stringify(e.detail), 300)); });
$("filter").oninput = () => { $("console").replaceChildren(...lines.filter(l => fits(l.text)).slice(-1500).map(l => el("li", { className: l.cls }, el("time", { textContent: l.at }), document.createTextNode(l.text)))); };
$("logSave").onclick = () => saveFile(`openphantom-console-${today()}.txt`, lines.map(l => `${l.at} ${l.cls === "sent" ? "> " : ""}${l.text}`).join("\n"), "text/plain");
$("logClear").onclick = () => { lines.length = 0; $("console").replaceChildren(); };
$("restart").onclick = guard(async () => { if (!usb.open) throw new Error("Connect over USB first"); if (await ask("Restart the board?", "It homes and centres the pieces afterwards.", "Restart")) { await usb.restart(); await lookUsb(); } });
$("lines").append(...["help", "status", "net", "board", "raw", "drivers", "config", "home", "centre", "stop", "move e2e4", "play e2e4", "goto 4.5 4.5", "set sound 1", "radio bluetooth", "radio wifi", "api GET /status"].map(v => el("option", { value: v })));
const said = store.get("said", []); let back = said.length;
$("line").onkeydown = e => { if (e.key !== "ArrowUp" && e.key !== "ArrowDown") return; e.preventDefault(); back = Math.max(0, Math.min(said.length, back + (e.key === "ArrowUp" ? -1 : 1))); $("line").value = said[back] || ""; };
const QUIET = /^\s*(status|net|board|raw|drivers|config|help|stop|set \w+ .*|api GET .*)\s*$/i;
$("consoleForm").onsubmit = guard(async e => {
  e.preventDefault(); const t = $("line").value.trim(); if (!t) return; if (!usb.open) throw new Error("Connect over USB first");
  if (/^reset settings/.test(t) && !await ask("Erase settings and network?", "The board forgets its settings, the WiFi network and the password.", "Erase")) return;
  if (!QUIET.test(t) && !await mayMove()) return;
  await board.console(t); if (said.at(-1) !== t) said.push(t); store.set("said", said.slice(-50)); back = said.length; $("line").value = "";
});

// --- Board tab
const quick = [["Home", "/home", {}, 1], ["Centre all pieces", "/centre", {}, 1], ["New game", "/game/new", {}, 1], ["Beep", "/sound", { sound: "check" }], ["Stop", "/stop", {}]];
$("quick").append(...quick.map(([t, p, b, moves]) => el("button", { textContent: t, onclick: guard(async () => { if (moves && !await mayMove()) return; await post(p, b); toast(`${t}: sent`); }) })));
$("stop").onclick = guard(async () => { document.dispatchEvent(new Event("halt")); await post("/stop"); toast("Stopped. Home the board before it moves again"); });

// --- Web API tab
let picked = null;
const pick = e => { picked = e; $("apiTitle").textContent = e.title; $("apiMethod").value = e.method; $("apiPath").value = e.path; $("apiBody").value = e.bodies ? JSON.stringify(e.bodies[0], null, 2) : ""; $("apiBody").hidden = !e.bodies;
  $("apiSamples").replaceChildren(...(e.bodies?.length > 1 ? e.bodies.map((b, i) => el("button", { type: "button", textContent: `Example ${i + 1}`, title: JSON.stringify(b), onclick: () => $("apiBody").value = JSON.stringify(b, null, 2) })) : [])); listApi(); };
function listApi() {
  const q = $("apiFind").value.toLowerCase(), box = $("apiList"), at = box.scrollTop; box.replaceChildren();
  for (const g of [...new Set(ENDPOINTS.map(e => e.group))]) {
    const some = ENDPOINTS.filter(e => e.group === g && `${e.path} ${e.title}`.toLowerCase().includes(q)); if (!some.length) continue;
    box.append(el("h3", { textContent: g }), ...some.map(e => el("button", { type: "button", className: e === picked ? "now" : "", onclick: () => pick(e) }, el("code", { textContent: `${e.method} ${e.path}`, className: e.moves ? "moves" : "" }), el("small", { textContent: e.title }))));
  }
  box.scrollTop = at;
}
$("apiFind").oninput = listApi; $("apiMethod").onchange = () => $("apiBody").hidden = $("apiMethod").value === "GET";
const request = () => { const method = $("apiMethod").value, path = $("apiPath").value.trim().replace(/^\/?api\/v1/, "").replace(/^([^/])/, "/$1"); let body; if (method === "POST") try { body = JSON.parse($("apiBody").value || "{}"); } catch (e) { throw new Error(`The body is not valid JSON: ${e.message}`); } return { method, path, body }; };
$("apiForm").onsubmit = guard(async e => {
  e.preventDefault(); const { method, path, body } = request(), known = ENDPOINTS.find(x => x.method === method && x.path === path);
  if (["/reset", "/wifi", "/password"].includes(path) && method === "POST" && !await ask(`Send ${path}?`, ["This changes how you reach the board, or erases its settings.", JSON.stringify(body)], "Send")) return;
  if (method === "POST" && (!known || known.moves) && !await mayMove()) return;
  $("apiStatus").textContent = "Waiting…"; $("apiAnswer").textContent = ""; const t = performance.now();
  try { const r = await board.api(method, path, body); let text = r.body; try { text = JSON.stringify(JSON.parse(text), null, 2); } catch { /* a PGN */ } $("apiStatus").textContent = `${r.status} in ${Math.round(performance.now() - t)} ms over ${board.link()?.name}, ${r.body.length.toLocaleString("en")} characters`; $("apiAnswer").textContent = text; }
  catch (x) { $("apiStatus").textContent = ""; throw x; }
});

// --- Bluetooth tab
const bleSay = (c, t) => stick($("bleLog"), () => row($("bleLog"), c, t));
ble.addEventListener("message", e => bleSay("", `${e.detail.characteristic}: ${e.detail.text}`));
ble.addEventListener("change", () => { if (ble.open) { $("bleName").replaceChildren(...ble.names().map(n => el("option", { textContent: n.name }))); bleSay("ok", `Connected to ${ble.device.name || "the board"}`); } $("bleWifi").hidden = !ble.open; });
$("bleOpen").onclick = openBle;
$("bleMode").onclick = guard(async () => { if (!await ask("Bluetooth mode?", ["The board restarts, homes and centres. Its web page and the Web API are gone until you switch back: here, on the USB console with “radio wifi”, or with four pawns on the middle squares."], "Restart in Bluetooth mode")) return; if (usb.open) await board.console("radio bluetooth"); else await post("/radio", { mode: "bluetooth" }); usbApi = null; toast("The board restarts. Connect in about ten seconds"); });
const bleWrite = async (n, t) => { await ble.write(n, t); bleSay("sent", `› ${n} ${t}`); };
$("bleWifi").onclick = guard(async () => { await bleWrite("SELECT_MODE", "wifi"); toast("The board restarts in WiFi mode"); });
$("bleForm").onsubmit = guard(async e => { e.preventDefault(); if (!ble.open) throw new Error("Connect over Bluetooth first"); if (!await mayMove()) return; await bleWrite($("bleName").value, $("bleText").value); });
$("bleRead").onclick = guard(async () => { if (!ble.open) throw new Error("Connect over Bluetooth first"); bleSay("ok", `${$("bleName").value} = ${await ble.read($("bleName").value)}`); });
$("bleSamples").append(...[["Play mode", "SELECT_MODE", "2"], ["Centre", "SELECT_MODE", "7"], ["Speed medium", "SPEED", "3"], ["Move e2-e4", "GAME", "03 M 1 e2-e4"]].map(([t, n, v]) => el("button", { textContent: t, title: `${n}: ${v}`, onclick: () => { $("bleName").value = n; $("bleText").value = v; } })));

// --- Flashing
function working(title, steps) {
  busy = true; show(); const d = $("work"); $("workTitle").textContent = title; $("workText").textContent = "Leave the cable in and this page open."; $("workClose").hidden = true; $("workBar").style.width = "0"; let now = -1;
  $("workSteps").replaceChildren(...steps.map(t => el("li", { textContent: t }))); d.oncancel = e => e.preventDefault(); if (!d.open) d.showModal();
  const li = $("workSteps").children;
  return {
    step(i) { if (now >= 0) li[now].className = "done"; now = i; if (li[i]) li[i].className = "now"; this.at(0); },
    at(x) { $("workBar").style.width = `${Math.min(100, x * 100).toFixed(1)}%`; },
    end(text, bad) { if (bad && li[now]) li[now].className = "failed"; else for (const x of li) x.className = "done"; if (!bad) this.at(1); $("workTitle").textContent = bad ? "That did not work" : "Done"; $("workText").textContent = text; $("workClose").hidden = false; $("workClose").focus(); busy = false; show(); },
  };
}
$("workClose").onclick = () => $("work").close();
addEventListener("beforeunload", e => { if (busy) e.preventDefault(); });
const memSay = t => { if (t.trim()) stick($("memLog"), () => row($("memLog"), "", t.trim(), 400)); };
const flasher = () => new F.Flasher(usb, { say: memSay, baud: +$("baud").value });
const choose = async () => { if (!UsbLink.available()) throw new Error("This browser cannot use USB. Take Chrome, Edge or Opera on a computer"); if (editor.running()) throw new Error("A script is running. Stop it first"); if (!usb.port) await usb.choose(); };

// make: gives the files to write, with everything downloaded and checked before the chip is touched
async function write(title, make, after, backup) {
  await choose(); const steps = ["Fetching and checking the files", ...(backup ? ["Saving a backup, about four minutes"] : []), "Writing, each part is compared afterwards", "Restarting the board"], w = working(title, steps); let f, written = false;
  try {
    w.step(0); const files = await make((_, x) => w.at(x)); f = flasher(); await f.open(); let n = 1;
    if (backup) { w.step(n++); saveFile(`phantom-backup-${today()}.bin`, await f.read(0, F.SIZE, x => w.at(x))); store.set("backup", today()); }
    w.step(n++); written = true; await f.write(files, x => w.at(x)); w.step(n); usb.firmware = null; status = null; usbApi = null; await f.close(); f = null; w.end(after); if (usb.open) lookUsb();
  } catch (e) { if (f?.transport) await f.close(!written).catch(() => {}); w.end((e.message || String(e)) + (written ? " The board may not start now. Nothing is lost: connect it again and repeat this, or restore a backup." : " Nothing has been changed on the board."), true); }
}
const MOVES = "Afterwards the board restarts, finds its zero point and centres the pieces: hands off for a minute and a half.";
const firstTime = () => !(usb.firmware || store.get("backup", ""));
const goOurs = guard(async (r = list.ours[0]) => {
  const fresh = firstTime(), a = await ask(`Install OpenPhantom ${r.version}?`, [fresh ? "It replaces the original firmware. That may end your warranty. You can go back at any time." : "Settings, network and kept games stay.", MOVES], "Install", fresh ? "Save a backup of everything first (about four minutes)" : "");
  if (a) await write(`Installing OpenPhantom ${r.version}`, p => F.installOurs(r, p), fresh ? "Now join the WiFi network OpenPhantom-setup with your phone and choose your own network. After that the board is at http://openphantom.local" : "The board restarts with the new version. Hands off until it rests.", fresh && a.checked);
});
const goOrig = guard(async (r = list.theirs[$("origPick").value]) => {
  if (!r) return;
  const fresh = firstTime(), a = await ask(`Install the original firmware ${r.version}?`, ["It comes from the maker's server and replaces OpenPhantom. Kept games may be lost; save a backup if you want them back.", "Afterwards use the Phantom app again. The board moves when it starts."], "Install", fresh ? "Save a backup of everything first (about four minutes)" : "");
  if (a) await write(`Installing the original ${r.version}`, p => F.installOriginal(r, p), "The board restarts with the original firmware. Use the Phantom app with it.", fresh && a.checked);
});
$("goOurs").onclick = () => goOurs(); $("goOrig").onclick = () => goOrig();
$("goSave").onclick = guard(async () => {
  await choose(); if (!await ask("Save a backup?", ["Nothing is changed. The board restarts before and after, so it homes and centres."], "Save")) return;
  const w = working("Saving a backup", ["Connecting to the chip", "Reading 4 MB, each part is compared", "Restarting the board"]); let f;
  try { w.step(0); f = flasher(); await f.open(); w.step(1); const b = await f.read(0, F.SIZE, x => w.at(x)); F.checkBackup(b); const name = `phantom-backup-${today()}.bin`; saveFile(name, b); store.set("backup", today()); w.step(2); usbApi = null; await f.close(); f = null; w.end(`The file ${name} is in your downloads. Keep it to yourself: your WiFi password can be in it.`); if (usb.open) lookUsb(); }
  catch (e) { if (f?.transport) await f.close().catch(() => {}); w.end(e.message, true); }
});
$("goRestore").onclick = () => $("restoreFile").click();
$("restoreFile").onchange = guard(async e => {
  const file = e.target.files[0]; if (!file) return; const b = new Uint8Array(await file.arrayBuffer()); e.target.value = ""; F.checkBackup(b);
  const whose = { original: "the original firmware", openphantom: "OpenPhantom" }[F.whose(F.readTable(b.slice(F.TABLE, F.TABLE + 0xC00)))] || "a firmware we do not know";
  if (await ask("Restore this backup?", [`${file.name} contains ${whose}. Everything in the board is replaced by it, settings and games too.`, "The board moves when it starts."], "Restore")) await write("Restoring the backup", async () => [{ at: 0, data: b }], "The board is as it was when the backup was saved.");
});

// --- Memory tab
const num = s => { const n = Number(s.trim()); if (!Number.isInteger(n) || n < 0) throw new Error(`"${s}" is not a number. Write 65536 or 0x10000`); return n; };
const chip = async (title, step, job) => { await choose(); const w = working(title, ["Connecting to the chip", step, "Restarting the board"]); let f; try { w.step(0); f = flasher(); await f.open(); $("memChip").textContent = `${f.chip}, ${f.size / 0x100000} MB`; w.step(1); const text = await job(f, x => w.at(x)); w.step(2); usbApi = null; await f.close(); f = null; w.end(text); if (usb.open) lookUsb(); } catch (e) { if (f?.transport) await f.close().catch(() => {}); w.end(e.message, true); } };
$("memLook").onclick = guard(() => chip("Looking into the chip", "Reading the table", async f => {
  const t = await f.layout(), o = await f.read(F.OTA, 0x2000), v = new DataView(o.buffer), seq = [0, 0x1000].map(a => { const n = v.getUint32(a, true); return n !== 0xFFFFFFFF && F.crc32(o.slice(a, a + 4)) === v.getUint32(a + 28, true) ? n : 0; }), best = Math.max(...seq), slot = best ? (best - 1) % 2 : 0;
  $("memTable").replaceChildren(el("tr", {}, ...["Name", "From", "Size", ""].map(x => el("th", { textContent: x }))), ...t.map(r => el("tr", {}, ...[r.name, "0x" + r.at.toString(16), `${r.size / 1024} KB`, r.name === `app${slot}` ? "starts" : ""].map(x => el("td", { textContent: x })))));
  return { original: "The memory is divided as by the original firmware.", openphantom: "The memory is divided as by OpenPhantom." }[F.whose(t)] || "This division is unknown.";
}));
$("memRead").onsubmit = guard(async e => { e.preventDefault(); const at = num($("readAt").value), n = num($("readSize").value); if (!n || at + n > F.SIZE) throw new Error("That is outside the 4 MB"); await chip("Reading", "Reading", async (f, p) => { saveFile(`phantom-0x${at.toString(16)}-${today()}.bin`, await f.read(at, n, p)); return `${n} bytes read.`; }); });
$("memWrite").onsubmit = guard(async e => { e.preventDefault(); const at = num($("writeAt").value), file = $("writeFile").files[0]; if (!file) throw new Error("Choose a file"); const b = new Uint8Array(await file.arrayBuffer()); if (at % 0x1000) throw new Error("The address has to be a multiple of 0x1000"); if (at + b.length > F.SIZE) throw new Error("The file does not fit"); if (at === F.APP) F.checkProgram(b);
  if (await ask("Write this file?", [`${file.name}, ${b.length.toLocaleString("en")} bytes, to 0x${at.toString(16)}. What stood there is gone.`, "Save a backup first if you have none."], "Write")) await write("Writing", async () => [{ at, data: b }], "Written and compared."); });
for (const s of [0, 1]) $("slot" + s).onclick = guard(async () => { if (await ask(`Start the ${s ? "second" : "first"} program from now on?`, "If there is none, the chip falls back to the other one.", "Yes")) await write("Choosing the program", async () => [{ at: F.OTA, data: F.startFrom(s) }], "Done."); });
$("anyGo").onclick = guard(() => { const [who, i] = $("anyPick").value.split(":"); return who === "ours" ? goOurs(list.ours[i]) : goOrig(list.theirs[i]); });

// --- Modes and tabs
const TABS = { board: "Board", console: "USB console", api: "Web API", ble: "Bluetooth", scripts: "Scripts", memory: "Memory" };
const tab = name => { for (const k in TABS) { $("p-" + k).hidden = k !== name; $("t-" + k).setAttribute("aria-selected", k === name); $("t-" + k).tabIndex = k === name ? 0 : -1; } store.set("tab", name); if (name === "board") facts(); };
document.querySelector("nav").append(...Object.entries(TABS).map(([k, t]) => { const b = el("button", { id: "t-" + k, textContent: t, onclick: () => tab(k) }); b.setAttribute("role", "tab"); b.setAttribute("aria-controls", "p-" + k); $("p-" + k).setAttribute("aria-labelledby", "t-" + k); return b; }));
document.querySelector("nav").onkeydown = e => { const k = Object.keys(TABS), d = { ArrowRight: 1, ArrowLeft: -1 }[e.key]; if (d) { const n = k[(k.indexOf(store.get("tab", "board")) + d + k.length) % k.length]; tab(n); $("t-" + n).focus(); } };
const mode = async adv => {
  if (adv && !store.get("advanced", false)) { if (!await ask("Advanced mode", ["For people who want to look inside: raw commands, any request, any part of the memory. A wrong command can move pieces into each other, and a wrong file can keep the board from starting until you install a firmware again."], "I understand")) return; store.set("advanced", true); }
  $("simple").hidden = adv; $("advanced").hidden = !adv; $("toSimple").setAttribute("aria-pressed", !adv); $("toAdvanced").setAttribute("aria-pressed", adv); store.set("mode", adv ? 1 : 0); show(); if (adv) tab(store.get("tab", "board") in TABS ? store.get("tab", "board") : "board");
};
$("toSimple").onclick = () => mode(false); $("toAdvanced").onclick = () => mode(true);
const editor = startEditor({ board, mayMove, ask, toast, usb, ble });
$("apiToScript").onclick = guard(async () => { const r = request(); editor.add("api", { method: r.method, path: r.path, body: r.body ? JSON.stringify(r.body) : "" }); toast("Added at the end of the script"); });

pick(ENDPOINTS[0]); show(); if (store.get("mode", 0) && store.get("advanced", false)) mode(true); poll();
F.sources().then(s => {
  list = s; const all = s.theirs.map((r, i) => ({ r, i }));
  const good = all.filter(x => !newer("0.3.0", x.r.version)), first = good.find(x => !x.r.early) || good[0];      // older ones do not know the motors of newer boards
  $("origPick").replaceChildren(...good.map(x => el("option", { value: x.i, textContent: `${x.r.version} (${x.r.date})${x.r.early ? ", not yet offered by the app" : ""}`, selected: x === first })));
  $("anyPick").replaceChildren(...s.ours.map((r, i) => el("option", { value: `ours:${i}`, textContent: `OpenPhantom ${r.version}` })), ...all.map(x => el("option", { value: `theirs:${x.i}`, textContent: `Original ${x.r.version} (${x.r.date})` })));
  if (s.problems.length) toast(s.problems.join(". "), true); show();
});
