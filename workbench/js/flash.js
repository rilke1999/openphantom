// SPDX-License-Identifier: MIT
// Writing, saving and restoring the board's memory over USB. Nothing here moves a motor, but the
// board restarts afterwards and then homes by itself.
import { ESPLoader, Transport } from "../vendor/esptool.js";
import { sleep } from "./link.js";

export const SIZE = 0x400000, APP = 0x10000, TABLE = 0x8000, OTA = 0xE000;
export const OURS = "https://raw.githubusercontent.com/rilke1999/openphantom/main/openphantom/release/";
export const MAKER = "https://phantom.serena.systems/v1/firmware/releases";

// --- MD5, because the chip can tell the MD5 of what has been written and browsers cannot work it out
const K = Array.from({ length: 64 }, (_, i) => Math.floor(Math.abs(Math.sin(i + 1)) * 2 ** 32) | 0);
const S = [7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21];
export function md5(data) {
  const n = data.length, all = new Uint8Array(((n + 8 >> 6) + 1) * 64); all.set(data); all[n] = 128;
  const v = new DataView(all.buffer); v.setUint32(all.length - 8, n * 8 >>> 0, true); v.setUint32(all.length - 4, Math.floor(n / 2 ** 29), true);
  let a = 0x67452301, b = 0xefcdab89 | 0, c = 0x98badcfe | 0, d = 0x10325476; const w = new Int32Array(16);
  for (let o = 0; o < all.length; o += 64) {
    for (let i = 0; i < 16; i++) w[i] = v.getInt32(o + i * 4, true);
    let A = a, B = b, C = c, D = d;
    for (let i = 0; i < 64; i++) {
      const r = i >> 4; let f, g;
      if (r === 0) { f = B & C | ~B & D; g = i; } else if (r === 1) { f = D & B | ~D & C; g = 5 * i + 1 & 15; }
      else if (r === 2) { f = B ^ C ^ D; g = 3 * i + 5 & 15; } else { f = C ^ (B | ~D); g = 7 * i & 15; }
      f = f + A + K[i] + w[g] | 0; A = D; D = C; C = B; const s = S[r * 4 + (i & 3)]; B = B + (f << s | f >>> 32 - s) | 0;
    }
    a = a + A | 0; b = b + B | 0; c = c + C | 0; d = d + D | 0;
  }
  const out = new DataView(new ArrayBuffer(16)); [a, b, c, d].forEach((x, i) => out.setInt32(i * 4, x, true));
  return hex(new Uint8Array(out.buffer));
}
export const hex = b => Array.from(b, x => x.toString(16).padStart(2, "0")).join("");
const sha256 = async b => hex(new Uint8Array(await crypto.subtle.digest("SHA-256", b)));

// --- What stands where in the memory
// The original's table: two program slots of 1280K. Written before its program, because ours has bigger ones.
export const ORIGINAL_TABLE = [["nvs", 1, 2, 0x9000, 0x5000], ["otadata", 1, 0, 0xE000, 0x2000], ["app0", 0, 16, 0x10000, 0x140000], ["app1", 0, 17, 0x150000, 0x140000], ["spiffs", 1, 0x82, 0x290000, 0x160000], ["coredump", 1, 3, 0x3F0000, 0x10000]];
export function makeTable(rows) {
  const b = new Uint8Array(0xC00).fill(255), v = new DataView(b.buffer);
  rows.forEach(([name, type, sub, at, size], i) => {
    const o = i * 32; b.fill(0, o, o + 32); v.setUint16(o, 0x50AA, true); b[o + 2] = type; b[o + 3] = sub; v.setUint32(o + 4, at, true); v.setUint32(o + 8, size, true);
    b.set(new TextEncoder().encode(name), o + 12);
  });
  const o = rows.length * 32; b[o] = b[o + 1] = 0xEB;
  b.set(md5(b.slice(0, o)).match(/../g).map(x => parseInt(x, 16)), o + 16);
  return b;
}
export function readTable(b) {
  const v = new DataView(b.buffer, b.byteOffset, b.byteLength), rows = [];
  for (let o = 0; o + 32 <= b.length && v.getUint16(o, true) === 0x50AA; o += 32)
    rows.push({ name: new TextDecoder().decode(b.slice(o + 12, o + 28)).replace(/\0.*$/s, ""), type: b[o + 2], sub: b[o + 3], at: v.getUint32(o + 4, true), size: v.getUint32(o + 8, true) });
  return rows;
}
export const crc32 = b => { let c = 0; for (const x of b) { c ^= x; for (let i = 0; i < 8; i++) c = c & 1 ? c >>> 1 ^ 0xEDB88320 : c >>> 1; } return ~c >>> 0; };
export function startFrom(slot) {                      // the record that says which of the two programs starts
  const b = new Uint8Array(0x2000).fill(255), v = new DataView(b.buffer), n = slot + 1;
  v.setUint32(0, n, true); v.setUint32(28, crc32(b.slice(0, 4)), true); return b;
}
// "Original", "OpenPhantom" or another, by the layout
export const whose = rows => { const a = rows.find(r => r.name === "app0"); return !a ? "empty" : a.size === 0x140000 ? "original" : a.size === 0x1E0000 ? "openphantom" : "other"; };

// --- Where the programs come from
export async function sources() {
  const get = async u => { const r = await fetch(u, { cache: "no-store" }); if (!r.ok) throw new Error(`${new URL(u).host} answers ${r.status}`); return r.json(); };
  const base = window.testRelease || OURS;
  const [ours, theirs] = await Promise.allSettled([get(base + "manifest.json"), get(MAKER)]);
  return {
    ours: ours.status === "fulfilled" ? ours.value.releases.map(r => ({ ...r, files: r.files.map(f => ({ ...f, url: base + f.path })) })) : [],
    theirs: theirs.status === "fulfilled" ? theirs.value.releases.filter(r => !r.withheld).map(r => ({ version: r.version, date: (r.uploaded || "").slice(0, 10), url: r.url, size: r.size, sha256: r.sha256, early: (r.minAppBuild || 0) > 100000 })) : [],
    problems: [ours, theirs].map((x, i) => x.status === "rejected" ? `${i ? "The maker's list" : "The OpenPhantom list"} is not available: ${x.reason.message}` : "").filter(Boolean),
  };
}
export async function download(file, progress = () => {}) {
  const r = await fetch(file.url); if (!r.ok) throw new Error(`Download failed: ${new URL(file.url).host} answers ${r.status}`);
  const parts = []; let n = 0;
  for (const reader = r.body.getReader(); ;) { const { value, done } = await reader.read(); if (done) break; parts.push(value); n += value.length; progress(n / file.size); }
  const b = new Uint8Array(await new Blob(parts).arrayBuffer());
  if (b.length !== file.size || await sha256(b) !== file.sha256) throw new Error("The downloaded file is damaged: its checksum is wrong. Nothing has been written");
  return b;
}
export function checkProgram(b) {
  if (b[0] !== 0xE9) throw new Error("This file is not a program for the board");
  if (b[12] !== 0 || b[13] !== 0) throw new Error("This program is for another chip, not for the ESP32 of the board");
}

// --- The chip
export class Flasher {
  constructor(usb, { say = () => {}, baud = 230400 } = {}) { this.usb = usb; this.say = say; this.baud = baud; }
  async open() {
    await this.usb.stop();
    if (!this.usb.port) await this.usb.choose();
    await this.#enter();
  }
  async #enter() {
    const quiet = { clean() {}, writeLine: x => this.say(x), write: () => {} };
    this.transport = new Transport(this.usb.port, false); this.transport.trace = () => {};
    this.loader = new ESPLoader({ transport: this.transport, serialOptions: { bufferSize: 65536 }, baudrate: this.baud, romBaudrate: 115200, terminal: quiet });
    // A real chip answers the first call late, and then every one that came meanwhile, eight times each. The library
    // goes on after the first answer and stumbles over the rest. So wait until it is quiet.
    const sync = this.loader.sync.bind(this.loader);
    this.loader.sync = async () => { const r = await sync(); await this.transport.drainInput(150, 1500); return r; };
    try { this.chip = await this.loader.main(); }
    catch (e) { await this.close(); throw new Error(`The board does not answer. Unplug the cable, plug it in again and try once more. (${e.message || e})`); }
    if (!/ESP32/.test(this.chip) || /ESP32-/.test(this.chip.replace(/ESP32-(D0|U4|PICO|WROOM|WROVER|D2)/, ""))) { await this.close(); throw new Error(`This is a ${this.chip}, not the board's ESP32`); }
    this.size = { 0x15: 2, 0x16: 4, 0x17: 8, 0x18: 16 }[await this.loader.readFlashId() >> 16 & 255] * 0x100000 || 0;
    this.loader.FLASH_READ_TIMEOUT = 4000;                // the library waits 100 s for a lost byte
    if (this.size < SIZE) { await this.close(); throw new Error("The memory of this chip is smaller than that of a Phantom board"); }
  }
  // A byte got lost on the way, and the two no longer understand each other: start again from the reset
  async #again(what, e, tries) {
    this.say(`${what}: ${e.message || e}. Connecting again`); if (tries > 4) throw new Error(`The connection breaks off again and again. Try another cable, or a lower speed in the advanced mode. (${e.message || e})`);
    await this.transport.disconnect().catch(() => {}); await sleep(200); await this.#enter();
  }
  async close(restart = true) {
    try { await this.transport.disconnect(); } catch { /* the same */ }
    // First listen, then restart, or the board's first words are lost. Not with the library's "hard_reset": that only lets go
    // of the reset line, without having pulled it.
    await sleep(100); try { await this.usb.start(); if (restart) await this.usb.restart(); } catch { /* the same */ }
  }
  // files: [{at, data}]. Each is compared with what the chip has read back.
  async write(files, progress = () => {}) {
    const total = files.reduce((n, f) => n + f.data.length, 0); let before = 0;
    for (const f of files) {
      for (let tries = 1; ; tries++) try {
        await this.loader.writeFlash({ fileArray: [{ address: f.at, data: f.data }], flashMode: "keep", flashFreq: "keep", flashSize: "keep", eraseAll: false, compress: true, calculateMD5Hash: md5, reportProgress: (_, n, of) => progress((before + f.data.length * (n / of || 0)) / total) });
        break;
      } catch (e) { await this.#again(`Writing at 0x${f.at.toString(16)}`, e, tries); }
      before += f.data.length;
    }
  }
  // In pieces of 64 KB. The chip closes each with the MD5 of what it has sent. The library leaves that unread,
  // and a command that comes before it is lost.
  async read(at, size, progress = () => {}) {
    const all = new Uint8Array(size), PIECE = 0x10000;
    for (let o = 0; o < size; o += PIECE) {
      const n = Math.min(PIECE, size - o);
      for (let tries = 1; ; tries++) {
        let why = new Error("the checksum is wrong");
        try { const b = await this.loader.readFlash(at + o, n, (_, got) => progress((o + got) / size)), sum = hex(await this.transport.read(4000)); if (b.length === n && md5(b) === sum) { all.set(b, o); break; } } catch (e) { why = e; }
        await this.#again(`Reading at 0x${(at + o).toString(16)}`, why, tries);
      }
    }
    return all;
  }
  async layout() { const b = await this.read(TABLE, 0x1000); return readTable(b); }
}

// --- What the simple page does with it
export const installOurs = async (release, progress) => {
  const files = []; for (const f of release.files) { const data = await download(f, x => progress("Downloading", x * 0.98)); if (f.at === APP) checkProgram(data); files.push({ at: f.at, data }); }
  return [...files, { at: OTA, data: startFrom(0) }];
};
export const installOriginal = async (release, progress) => {
  const data = await download(release, x => progress("Downloading", x * 0.98)); checkProgram(data);
  if (data.length > 0x140000) throw new Error("This program is too big for the board");
  return [{ at: TABLE, data: makeTable(ORIGINAL_TABLE) }, { at: APP, data }, { at: OTA, data: startFrom(0) }];
};
export function checkBackup(b) {
  if (b.length !== SIZE) throw new Error(`A backup of the whole memory has 4,194,304 bytes, this file has ${b.length.toLocaleString("en")}`);
  if (b[0x1000] !== 0xE9 || !readTable(b.slice(TABLE, TABLE + 0xC00)).length) throw new Error("This file is not a backup of an ESP32: it has no start program or no table");
}
