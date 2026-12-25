// SPDX-License-Identifier: MIT
// Stands in for navigator.serial in tests: a port that ends in bench.mjs. The programs come from this folder.
{
  class Port {
    #abort = null; #s = { dataTerminalReady: true, requestToSend: true };
    getInfo() { return { usbVendorId: 0x1a86, usbProductId: 0x7523 }; }
    async open() {
      if (this.readable) throw new Error("The port is already open"); this.#abort = new AbortController(); const r = await fetch("/uart", { signal: this.#abort.signal }), body = r.body.getReader();
      this.readable = new ReadableStream({ async pull(c) { try { const { value, done } = await body.read(); if (done) { console.warn("uart stream ended"); c.close(); } else { port.got = (port.got || 0) + value.length; c.enqueue(value); } } catch (e) { console.warn("uart stream: " + e); c.close(); } } });
      this.writable = new WritableStream({ async write(b) { await fetch("/uart", { method: "POST", body: b }); } });
    }
    async setSignals(s) { Object.assign(this.#s, s); await fetch("/signals", { method: "POST", body: JSON.stringify({ dtr: this.#s.dataTerminalReady, rts: this.#s.requestToSend }) }); }
    async close() { if (this.readable?.locked || this.writable?.locked) throw new Error("The port is in use"); this.#abort.abort(); this.readable = this.writable = null; }
  }
  const port = new Port(); window.testSerial = { requestPort: async () => port, addEventListener() {} }; window.testRelease = location.origin + "/release/";
}
