// SPDX-License-Identifier: MIT
// The three ways to a board: USB (Web Serial), WiFi (fetch) and Bluetooth (Web Bluetooth).
// Each is an EventTarget. Events: "line" {text}, "message" {object}, "change", "lost".

export const sleep = ms => new Promise(r => setTimeout(r, ms));
const tell = (t, name, detail) => t.dispatchEvent(new CustomEvent(name, { detail }));

export class UsbLink extends EventTarget {
  port = null; name = "USB"; firmware = null; #reader = null; #loop = null; #left = ""; #asked = []; #count = 0; #shift = null; #queue = Promise.resolve(); #writes = Promise.resolve();
  static available() { return !!(window.testSerial || navigator.serial); }
  get open() { return !!this.#reader; }

  async choose() {
    const serial = window.testSerial || navigator.serial;
    this.port = await serial.requestPort();
    serial.addEventListener?.("disconnect", e => { if (e.target === this.port || e.port === this.port) { this.#reader = null; tell(this, "lost"); } });
  }
  // The console. Opening the port restarts most boards.
  async start() {
    if (this.open) return;
    if (!this.port) await this.choose();
    this.#asked = []; this.#count = 0; this.#shift = null; this.#left = "";
    await this.port.open({ baudRate: 115200, bufferSize: 16384 });
    await this.port.setSignals({ dataTerminalReady: false, requestToSend: false });
    this.#reader = this.port.readable.getReader();
    this.#loop = this.#read(this.#reader);
    tell(this, "change");
  }
  async stop() {                                       // the port stays ours, for flashing
    const r = this.#reader; if (!r) return;
    this.#reader = null; await r.cancel().catch(() => {}); await this.#loop; await this.#writes.catch(() => {});
    await this.port.close().catch(() => {}); tell(this, "change");
  }
  async forget() { await this.stop(); this.port = null; this.firmware = null; tell(this, "change"); }
  async restart() {                                    // the reset line; IO0 stays high, so the program starts
    await this.port.setSignals({ dataTerminalReady: false, requestToSend: true }); await sleep(120);
    await this.port.setSignals({ dataTerminalReady: false, requestToSend: false });
  }
  async #read(reader) {
    const text = new TextDecoder();
    try {
      for (;;) {
        const { value, done } = await reader.read(); if (done) break;
        this.#left += text.decode(value, { stream: true });
        const lines = this.#left.split(/\r?\n/); this.#left = lines.pop().slice(-4000);
        for (const l of lines) this.#line(l);
      }
    } catch (e) { if (this.#reader === reader) { this.#reader = null; tell(this, "lost", String(e)); } }
    finally { reader.releaseLock(); }
  }
  #line(l) {
    const a = /^~(\d+) (.*)$/.exec(l);                 // an answer of the `api` command, see docs/WORKBENCH.md
    if (a) return this.#answer(+a[1], a[2]);
    const v = /OpenPhantom (\d[\w.-]*) starting/.exec(l); if (v) { this.firmware = v[1]; this.#asked = []; this.#count = 0; this.#shift = 0; tell(this, "change"); }      // it counts from 1 again
    if (l.startsWith("> {")) { try { tell(this, "message", JSON.parse(l.slice(2))); } catch { /* cut short */ } }
    if (l.trim()) tell(this, "line", l);
  }
  // The board numbers its answers, and we count our questions. So an answer that comes after we have given up is not taken for
  // the next one. If the board has not restarted, how far the two counts are apart shows at the first answer.
  #answer(n, rest) {
    if (this.#shift === null && this.#asked.length) this.#shift = n - this.#asked[0].number;
    const w = this.#asked.find(a => a.number === n - this.#shift); if (!w) return;
    this.#asked = this.#asked.filter(a => a.number >= w.number);
    if (w.status === undefined) { w.status = parseInt(rest); w.body = ""; return; }
    if (rest === "end") { this.#asked = this.#asked.filter(a => a !== w); w.done({ status: w.status, body: w.body.replace(/\\(.)/g, (_, c) => c === "n" ? "\n" : c) }); } else w.body += rest;
  }
  // The board reads its console every 20 ms and has room for 256 bytes, so a long line goes in pieces
  send(line) {
    const work = async () => {
      if (!this.open) throw new Error("The USB console is not open");
      const w = this.port.writable.getWriter(), b = new TextEncoder().encode(line + "\n");
      try { for (let i = 0; i < b.length; i += 64) { await w.write(b.slice(i, i + 64)); if (b.length > 200) await sleep(12); } } finally { w.releaseLock(); }
    };
    return this.#writes = this.#writes.catch(() => {}).then(work);
  }
  // The whole REST API through the cable: firmware 0.4.0 and later
  // While the motors run the board takes up to eight seconds for an answer.
  api(method, path, body, wait = 20000) {
    const work = async () => {
      let timer; const w = { number: ++this.#count };
      const answer = new Promise((done, fail) => { w.done = done; this.#asked.push(w); timer = setTimeout(() => fail(new Error("No answer over USB. The API over USB needs OpenPhantom 0.4.0 or newer, in WiFi mode")), wait); });
      try { await this.send(`api ${method} ${path}${body === undefined ? "" : " " + JSON.stringify(body)}`); return await answer; }
      finally { clearTimeout(timer); }
    };
    return this.#queue = this.#queue.catch(() => {}).then(work);
  }
}

export class WifiLink extends EventTarget {
  name = "WiFi"; address = ""; open = false; firmware = null; #ws = null;
  async start(address) {
    address = address.trim().replace(/^https?:\/\//, "").replace(/\/.*$/, "");
    if (!/^[\w.-]+(:\d+)?$/.test(address)) throw new Error("That is not an address. Try openphantom.local or 192.168.1.50");
    this.address = address;
    const r = await this.api("GET", "/status"); if (r.status !== 200) throw new Error(`The board answers ${r.status}`);
    this.firmware = JSON.parse(r.body).firmware; this.open = true; tell(this, "change"); this.#events();
  }
  stop() { this.open = false; this.#ws?.close(); tell(this, "change"); }
  async api(method, path, body) {
    const o = { method, signal: AbortSignal.timeout(12000), cache: "no-store" };
    if (location.protocol === "https:") o.targetAddressSpace = "local";                 // lets Chrome ask for the local network
    if (body !== undefined) { o.body = JSON.stringify(body); o.headers = { "Content-Type": "application/json" }; }
    let r; try { r = await fetch(`http://${this.address}/api/v1${path}`, o); }
    catch (e) { throw new Error(`No answer from ${this.address}. It needs OpenPhantom 0.4.0 or newer, the same network, and your permission for this page to reach local devices`); }
    return { status: r.status, body: await r.text() };
  }
  async #events() {
    try {
      const t = JSON.parse((await this.api("GET", "/ticket")).body).ticket;
      this.#ws = new WebSocket(`ws://${this.address}/api/v1/events?ticket=${encodeURIComponent(t)}`);
      this.#ws.onmessage = e => { try { const m = JSON.parse(e.data); if (m.type !== "alive") tell(this, "message", m); } catch { /* not ours */ } };
      this.#ws.onclose = () => { if (this.open) setTimeout(() => this.open && this.#events(), 4000); };
    } catch { /* a page on https may not be allowed to; then without events */ }
  }
}

const SERVICE = "fd31a840-22e7-11eb-adc1-0242ac120002";
export const CHARACTERISTICS = {
  GAME: "cc68a66e-3bfa-4614-a77f-f46954a4c103", STATE: "acb6543c-92ca-11ee-b9d1-0242ac120002", SELECT_MODE: "c08d3691-e60f-4467-b2d0-4a4b7c72777e",
  SCULPTURE: "7eeaef37-1078-4462-9fcc-1a2a1152da45", SPEED: "acb646cc-92ca-11ee-b9d1-0242ac120002", BATTERY: "7b204548-40c4-11eb-adc1-0242ac120002",
  VERSION: "392d9e66-937a-11ee-b9d1-0242ac120002", MATRIX: "1b034927-77e8-433e-ac4c-27302e5e853f", DIAGNOSTIC: "1b034928-77e8-433e-ac4c-27302e5e853f",
};
const BINARY = ["GAME", "SCULPTURE"];                  // the first byte is a number, the rest is text
export class BleLink extends EventTarget {
  name = "Bluetooth"; open = false; device = null; #c = {};
  static available() { return !!(window.testBluetooth || navigator.bluetooth); }
  async start() {
    this.device = await (window.testBluetooth || navigator.bluetooth).requestDevice({ filters: [{ services: [SERVICE] }, { namePrefix: "Phantom" }], optionalServices: [SERVICE] });
    this.device.addEventListener("gattserverdisconnected", () => { this.open = false; tell(this, "lost"); });
    const service = await (await this.device.gatt.connect()).getPrimaryService(SERVICE);
    this.#c = {};
    for (const c of await service.getCharacteristics()) {
      const name = Object.keys(CHARACTERISTICS).find(k => CHARACTERISTICS[k] === c.uuid); if (!name) continue;     // reset and update stay out of reach
      this.#c[name] = c;
      if (c.properties.notify) { c.addEventListener("characteristicvaluechanged", e => tell(this, "message", { characteristic: name, text: BleLink.show(name, e.target.value) })); await c.startNotifications(); }
    }
    this.open = true; tell(this, "change");
  }
  stop() { this.device?.gatt.disconnect(); this.open = false; tell(this, "change"); }
  names() { return Object.keys(CHARACTERISTICS).filter(k => this.#c[k]).map(k => ({ name: k, read: this.#c[k].properties.read, write: this.#c[k].properties.write })); }
  static show(name, v) {
    const b = new Uint8Array(v.buffer, v.byteOffset, v.byteLength), text = x => new TextDecoder().decode(x);
    return BINARY.includes(name) && b.length ? b[0].toString(16).padStart(2, "0") + " " + text(b.slice(1)) : text(b);
  }
  async read(name) { const c = this.#c[name]; if (!c) throw new Error(`This board has no ${name}`); return BleLink.show(name, await c.readValue()); }
  async write(name, text) {
    const c = this.#c[name]; if (!c) throw new Error(`This board has no ${name}`);
    let b = new TextEncoder().encode(text);
    if (BINARY.includes(name)) {
      const m = /^([0-9a-f]{2})(?: (.*))?$/is.exec(text); if (!m) throw new Error(`${name} begins with two hex digits, such as 03 M 1 e2-e4`);
      const rest = new TextEncoder().encode(m[2] || ""); b = new Uint8Array(1 + rest.length); b[0] = parseInt(m[1], 16); b.set(rest, 1);
    }
    await c.writeValueWithResponse(b);
  }
}
