// SPDX-License-Identifier: MIT
// ESP32SIM=… node workbench/test/flash.test.mjs BACKUP.bin: saves, installs, goes back and restores on an emulated chip.
// BACKUP.bin is a copy of a board's whole memory; it is only read. The original firmware comes from the maker's server.
import fs from "node:fs"; import net from "node:net"; import os from "node:os"; import path from "node:path"; import { spawn, execFileSync } from "node:child_process"; import assert from "node:assert/strict"; import { fileURLToPath } from "node:url";
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../.."), sim = process.env.ESP32SIM || path.resolve(root, "../esp32sim"), sleep = ms => new Promise(r => setTimeout(r, ms));
const dir = fs.mkdtempSync(path.join(os.tmpdir(), "workbench-")), image = path.join(dir, "flash.bin"), port = 8400 + process.pid % 500, backup = new Uint8Array(fs.readFileSync(process.argv[2])); fs.writeFileSync(image, backup);
globalThis.window = {}; globalThis.addEventListener ??= () => {};
const F = await import("../js/flash.js"), { UsbLink } = await import("../js/link.js");

class Chip {                                            // a Web Serial port that ends in the emulator
  #s = { dataTerminalReady: false, requestToSend: false }; run = null; text = ""; extra = []; from = []; to = []; came = 0; went = 0; lost = 0;       // lose a byte of these big pieces
 
  getInfo() { return { usbVendorId: 0x1a86, usbProductId: 0x7523 }; }
  async power(download) {
    await this.off(); const rom = fs.readdirSync(path.join(sim, "roms")).find(f => /^esp32_rev.*_rom.elf$/.test(f));
    this.run = spawn(path.join(sim, "target/release/esp32sim"), ["--chip", "esp32", "--flash-file", image, "--boot", "rom", "--rom", path.join(sim, "roms", rom), "--console", "none", "--uart-tcp", `127.0.0.1:${port}`, "--board", "phantom", "--adc-raw", "36=1900", "--max-seconds", "3600", "--no-dump", "--realtime", "--wifi-sta", "ssid=OpenPhantom-setup", ...(download ? ["--strap", "3"] : this.extra)], { stdio: "ignore" });
    for (let i = 0; i < 100 && !this.socket; i++) { await sleep(60); await new Promise(r => { const s = net.connect(port, "127.0.0.1", () => { this.socket = s; r(); }); s.setNoDelay(true); s.on("error", r); s.on("data", b => { const wait = this.late - Date.now(); if (wait > 0 || this.line) { this.line = (this.line || sleep(wait)).then(async () => { for (let i = 0; i < b.length; i += 9) { this.sink?.enqueue(new Uint8Array(b.subarray(i, i + 9))); await sleep(2); } }); return; }
        if (b.length > 400 && this.from.includes(++this.came)) { this.lost++; b = b.subarray(1); } this.text = (this.text + b.toString("latin1")).slice(-200000); this.sink?.enqueue(new Uint8Array(b)); }); }); }
  }
  late = 0; hesitates = false;                          // a real chip answers the first calls late and all at once
  async off() { this.socket?.destroy(); this.socket = null; if (this.run) { const gone = new Promise(r => this.run.once("exit", r)); this.run.kill("SIGINT"); await gone; this.run = null; } }
  async open() { this.readable = new ReadableStream({ start: c => { this.sink = c; }, cancel: () => { this.sink = null; } }); this.writable = new WritableStream({ write: b => { if (b.length > 1000 && this.to.includes(++this.went)) { this.lost++; b = b.subarray(1); } return new Promise((r, x) => this.socket ? this.socket.write(b, e => e ? x(e) : r()) : r()); } }); }
  async close() { assert.ok(!this.readable.locked && !this.writable.locked, "port closed while in use"); this.sink = null; this.readable = this.writable = null; }
  async setSignals(s) { const was = this.#s.requestToSend && !this.#s.dataTerminalReady; Object.assign(this.#s, { ...(s.dataTerminalReady === undefined ? {} : { dataTerminalReady: s.dataTerminalReady }), ...(s.requestToSend === undefined ? {} : { requestToSend: s.requestToSend }) }); if (was && !(this.#s.requestToSend && !this.#s.dataTerminalReady)) { const d = this.#s.dataTerminalReady && !this.#s.requestToSend; await this.power(d); this.late = d && this.hesitates ? Date.now() + 450 : 0; this.line = null; } }
}
const chip = new Chip(), usb = new UsbLink(); usb.port = chip; const say = process.env.VERBOSE ? x => console.log("   ", x) : () => {};
const only = process.env.ONLY && new RegExp(process.env.ONLY); const step = async (name, f) => { if (only && !only.test(name)) return; const t = Date.now(); await f(); console.log(`ok  ${name} (${((Date.now() - t) / 1000).toFixed(1)} s)`); };
const flash = async f => { const x = new F.Flasher(usb, { say }); await x.open(); try { return await f(x); } finally { await x.close(); } };
const boots = async (want, s = 25) => { chip.text = ""; const end = Date.now() + s * 1000; await usb.restart(); while (!want.test(chip.text)) { assert.ok(Date.now() < end, `never said ${want}:\n${chip.text.slice(-1500)}`); await sleep(200); } };
const list = await F.sources(), ours = JSON.parse(fs.readFileSync(path.join(root, "openphantom/release/manifest.json"))).releases[0], got = globalThis.fetch;
globalThis.fetch = async (u, o) => String(u).startsWith("file:") ? new Response(fs.readFileSync(fileURLToPath(u))) : got(u, o);
ours.files.forEach(f => f.url = "file://" + path.join(root, "openphantom/release", f.path));
try {
  await chip.power(false); await usb.start();
  await step("save a backup, equal to the chip's memory", async () => { const b = await flash(x => x.read(0, F.SIZE)); F.checkBackup(b); fs.writeFileSync(path.join(dir, "saved.bin"), b); const other = b.findIndex((v, i) => v !== backup[i] && !(i >= 0x9000 && i < 0xE000)); assert.equal(other, -1, `differs at 0x${other.toString(16)}`); });
  await step("install OpenPhantom over the original", async () => { const files = await F.installOurs(ours, () => {}); chip.text = ""; await flash(x => x.write(files));
    for (let i = 0; !chip.text.includes(`OpenPhantom ${ours.version} starting`); i++) { assert.ok(i < 80, "the board does not start by itself afterwards"); await sleep(250); } assert.equal(usb.firmware, ours.version); assert.equal(F.whose(await flash(x => x.layout())), "openphantom"); });
  await step("the web API through the cable", async () => { await boots(/Ready on port 80/); const r = await usb.api("GET", "/status"); assert.equal(r.status, 200); assert.equal(JSON.parse(r.body).firmware, ours.version); const e = await usb.api("GET", "/engine"); assert.ok(JSON.parse(e.body).clocks.length > 5);
    const pgn = `1. e4 e5 ${Array.from({ length: 70 }, (_, i) => `${2 * i + 2}. Nf3 Nf6 ${2 * i + 3}. Ng1 Ng8`).join(" ")}`; assert.equal((await usb.api("POST", "/show/pgn", { pgn })).status, 200); assert.equal((await usb.api("GET", "/nothing")).status, 404); const two = await Promise.all([usb.api("GET", "/game"), usb.api("GET", "/board")]); assert.ok(two.every(x => x.status === 200 && JSON.parse(x.body))); });
  const orig = list.theirs.find(r => !r.early);
  await step(`back to the original ${orig.version}, from the maker's server`, async () => { const files = await F.installOriginal(orig, () => {}); await flash(x => x.write(files)); assert.equal(F.whose(await flash(x => x.layout())), "original");
    // The emulator needs the names of the original's Bluetooth functions, as in sim/esp32sim/run-stock.sh
    const names = path.join(dir, "names.elf"); execFileSync("python3", [path.join(root, "sim/esp32sim/stock_symbols.py"), names]); chip.extra = ["--elf", names, "--ble"]; await boots(/Driver 1 \| Micro/); await sleep(3000); assert.ok(!/OpenPhantom|Guru|panic/i.test(chip.text), chip.text.slice(-1500)); chip.extra = []; });
  await step("restore the backup", async () => { const b = new Uint8Array(fs.readFileSync(path.join(dir, "saved.bin"))); await flash(x => x.write([{ at: 0, data: b }])); const back = await flash(x => x.read(0x10000, 0x40000)); assert.deepEqual(back, backup.slice(0x10000, 0x50000)); });
  // A real board once could not be reached because of this, before flash.js waited for quiet. The emulator does not show the
  // fault: this passes without the wait too.
  await step("a chip that answers late, as a real one does", async () => { chip.hesitates = true; try { assert.equal(F.whose(await flash(x => x.layout())), "original"); } finally { chip.hesitates = false; } });
  await step("an answer that comes too late is not taken for the next", async () => {
    const u = new UsbLink(); let feed; u.port = { async open() { this.readable = new ReadableStream({ start: c => { feed = t => c.enqueue(new TextEncoder().encode(t)); } }); this.writable = new WritableStream({ write() {} }); }, async setSignals() {}, async close() {} };
    await u.start(); await assert.rejects(u.api("GET", "/a", undefined, 50)); const b = u.api("GET", "/b"); await sleep(20); feed("~41 200\n~41 first\n~41 end\n"); feed("~42 201\n~42 sec\n> {\"type\":\"x\"}\n~42 ond\n~42 end\n"); assert.deepEqual(await b, { status: 201, body: "second" });
    feed("\nOpenPhantom 9.9.9 starting\n"); await sleep(20); assert.equal(u.firmware, "9.9.9"); const c = u.api("GET", "/c"); await sleep(20); feed("~1 200\n~1 a\\nb\n~1 end\n"); assert.deepEqual(await c, { status: 200, body: "a\nb" }); });
  await step("lost bytes: read and written all the same", async () => {
    const x = new F.Flasher(usb, { say }); await x.open();
    try {
      Object.assign(chip, { from: [20, 90], came: 0 }); assert.deepEqual(await x.read(0x10000, 0x60000), backup.slice(0x10000, 0x70000)); assert.equal(chip.lost, 2);
      const some = backup.slice(0x20000, 0x40000).map(v => v ^ 0x5A); Object.assign(chip, { from: [], to: [3], went: 0 }); await x.write([{ at: 0x300000, data: some }]); assert.equal(chip.lost, 3); chip.to = [];
      assert.deepEqual(await x.read(0x300000, some.length), some);
    } finally { Object.assign(chip, { from: [], to: [] }); await x.close(); } });
  await step("a wrong checksum writes nothing", async () => { await assert.rejects(F.download({ ...orig, sha256: "0".repeat(64) }), /checksum/); assert.throws(() => F.checkProgram(new Uint8Array(100)), /not a program/); assert.throws(() => F.checkBackup(new Uint8Array(5)), /4,194,304/); });
} finally { await usb.stop().catch(() => {}); await chip.off(); fs.rmSync(dir, { recursive: true }); }
