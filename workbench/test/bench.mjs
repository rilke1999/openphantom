// SPDX-License-Identifier: MIT
// node workbench/test/bench.mjs PORT FLASH_IMAGE: the workbench on http://127.0.0.1:PORT/, with a stand-in for the browser's
// USB access whose board is the emulator (sim/esp32sim). Flashing really happens there: FLASH_IMAGE is changed.
// ESP32SIM names the emulator's folder. With SERIAL=/dev/cu.… instead of an image it is a real board: pip install pyserial.
import http from "node:http"; import net from "node:net"; import fs from "node:fs"; import path from "node:path"; import { spawn } from "node:child_process"; import { fileURLToPath } from "node:url";
const [port = 8300, image] = process.argv.slice(2), root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../.."), sim = process.env.ESP32SIM || path.resolve(root, "../esp32sim");
const uartPort = +port + 1, webPort = +port + 2, sleep = ms => new Promise(r => setTimeout(r, ms));
let emulator = null, socket = null, reader = null, held = [], dtr = false, rts = false, download = false, starting = Promise.resolve();
const count = { fromChip: 0, toChip: 0, posts: 0, dropped: 0 };
const deliver = b => { count.fromChip += b.length; if (reader) reader.write(b); else { count.dropped += b.length; held.push(b); } };
async function start() {
  socket?.destroy(); socket = null; if (emulator) { const old = emulator; emulator = null; await new Promise(r => { old.once("exit", r); old.kill("SIGINT"); }); }     // writes the flash file
  const args = ["--chip", "esp32", "--flash-file", image, "--boot", "rom", "--rom", fs.readdirSync(path.join(sim, "roms")).filter(f => /^esp32_rev.*_rom.elf$/.test(f)).map(f => path.join(sim, "roms", f))[0],
    "--console", "none", "--realtime", "--uart-tcp", `127.0.0.1:${uartPort}`, "--wifi-sta", "ssid=OpenPhantom-setup", "--hostfwd", `tcp:127.0.0.1:${webPort}-192.168.4.1:80`, "--board", process.env.BOARD || "phantom", "--adc-raw", "36=1900", "--max-seconds", "3600", ...(process.env.SIM_ARGS || "").split(" ").filter(Boolean), ...(download ? ["--strap", "3"] : [])];
  const e = emulator = spawn(path.join(sim, "target/release/esp32sim"), args, { stdio: ["ignore", "pipe", "pipe"] }); let said = ""; for (const s of [e.stdout, e.stderr]) s.on("data", d => { said = (said + d).slice(-2000); });
  e.on("exit", c => { if (e === emulator) console.log(`emulator ended (${c})\n${said}`); });
  for (let i = 0; i < 100 && !socket; i++) { await sleep(100); await new Promise(r => { const s = net.connect(uartPort, "127.0.0.1", () => { socket = s; r(); }); s.on("error", r); s.on("data", deliver); }); }
  console.log(`emulator started${download ? " in download mode" : ""}`);
}
// As the two transistors of the USB bridge do it: RTS alone holds the reset line, DTR alone the boot pin
function signals(d, r) { const was = rts && !dtr, boot = dtr && !rts; dtr = d; rts = r; if (was && !(rts && !dtr)) { download = dtr && !rts; starting = starting.then(start); } }
const TYPES = { ".html": "text/html", ".js": "text/javascript", ".mjs": "text/javascript", ".css": "text/css", ".json": "application/json" };
http.createServer(async (q, a) => {
  const u = new URL(q.url, "http://x"), body = async () => { const p = []; for await (const c of q) p.push(c); return Buffer.concat(p); };
  if (u.pathname === "/uart" && q.method === "GET") { reader?.end(); reader = a; a.writeHead(200, { "Content-Type": "application/octet-stream", "Cache-Control": "no-store" }); a.flushHeaders(); held = []; q.on("close", () => { if (reader === a) reader = null; }); return; }
  if (u.pathname === "/uart") { const b = await body(); await starting; count.posts++; count.toChip += b.length; socket?.write(b); return a.end(); }
  if (u.pathname === "/count") { a.writeHead(200, { "Content-Type": "application/json" }); return a.end(JSON.stringify({ ...count, waiting: reader?.writableLength, reader: !!reader })); }
  if (u.pathname === "/signals") { const s = JSON.parse(await body()); signals(s.dtr, s.rts); await starting; return a.end(); }
  let f = path.join(root, u.pathname === "/" ? "workbench/index.html" : u.pathname.startsWith("/release/") ? "openphantom" + u.pathname : "workbench" + u.pathname);
  if (!f.startsWith(root) || !fs.existsSync(f) || fs.statSync(f).isDirectory()) { a.writeHead(404); return a.end(); }
  let b = fs.readFileSync(f); if (u.pathname === "/") b = b.toString().replace("<script type=\"module\"", "<script src=\"test/shim.js\"></script><script type=\"module\"");
  a.writeHead(200, { "Content-Type": TYPES[path.extname(f)] || "application/octet-stream", "Cache-Control": "no-store" }); a.end(b);
}).listen(+port, "127.0.0.1", () => { console.log(`http://127.0.0.1:${port}/  (the emulated board's own page: http://127.0.0.1:${webPort}/)`); starting = start(); });
for (const s of ["SIGINT", "SIGTERM"]) process.on(s, () => { emulator?.kill("SIGKILL"); process.exit(); });
