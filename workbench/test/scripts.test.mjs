// SPDX-License-Identifier: MIT
// node --test workbench/test/scripts.test.mjs
import test from "node:test"; import assert from "node:assert/strict";
import { run, make as m, clean, holds, movesPieces, EXAMPLES, BLOCKS } from "../js/scripts.js";
let t = 0; const time = { now: () => t, sleep: async ms => { t += ms || 1; } };
function board(over = {}) {
  const calls = [], heard = new Set(); let busy = 0;
  return { calls, tell: x => heard.forEach(h => h(x)), console: async l => calls.push("> " + l), ble: async (...a) => a.join(" "), messages: h => (heard.add(h), () => heard.delete(h)),
    api: async (method, path, body) => {
      calls.push(`${method} ${path}` + (body ? " " + JSON.stringify(body) : "")); if (over[path]) return over[path](method, body);
      if (path === "/status") return { status: 200, body: JSON.stringify({ state: busy-- > 0 ? "moving" : "idle", busy: busy > 0, queue_len: 0, heap_free: 50000, heap_low: 40000, pieces_detected: 32, homed: true, last_error: null, clock: { a: [5, 6] } }) };
      if (path === "/game") return { status: 200, body: JSON.stringify({ engine_thinking: false, board_matches: true, moves: 0 }) };
      if (path === "/selftest") return { status: 200, body: '{"sensors_ok":true,"drivers_answered":true}' };
      if (method === "POST") busy = 3; return { status: 202, body: '{"ok":true}' };
    } };
}
test("order, loops and names", async () => {
  const b = board(), r = await run([m("repeat", { times: "2" }, [m("each", { name: "q", list: "a b" }, [m("say", { text: "{{n}}{{q}}" })])]), m("play", { move: "e2e4" })], b, time);
  assert.equal(r.ok, true); assert.deepEqual(r.report.filter(x => x.name === "Note").map(x => x.text), ["1a", "1b", "2a", "2b"]); assert.ok(b.calls.includes('POST /game/move {"move":"e2e4"}'));
});
test("a failed check ends the script and says why, once", async () => {
  const b = board(), r = await run([m("repeat", { times: "3" }, [m("check", { field: "pieces_detected", value: "31" })]), m("home")], b, time);
  assert.equal(r.ok, false); assert.equal(r.report.length, 1); assert.match(r.error, /is 32, expected 31/); assert.ok(!b.calls.some(c => c.includes("/home")));
});
test("remember, compare, look deep", async () => {
  const r = await run([m("save", { field: "clock.a.1", name: "six" }), m("say", { text: "{{six}}" }), m("check", { field: "heap_free", op: "at least", value: "50000" }), m("check", { field: "last_error", value: "null" })], board(), time);
  assert.equal(r.ok, true, r.error); assert.equal(r.report[1].text, "6");
  assert.equal(holds("", "at least", "0"), false); assert.equal(holds(undefined, "is", "nothing"), true); assert.equal(holds(null, "is", "null"), true); assert.equal(holds(undefined, "is not", "blocked"), true); assert.equal(holds("blocked", "is", "nothing"), false); assert.equal(holds(undefined, "contains", ""), false); assert.equal(holds(null, "at most", "5"), false);
});
test("an unknown name, bad JSON, an error of the board", async () => {
  assert.match((await run([m("say", { text: "{{x}}" })], board(), time)).error, /not known/);
  assert.match((await run([m("api", { method: "POST", body: "{" })], board(), time)).error, /JSON/);
  assert.match((await run([m("home")], board({ "/home": () => ({ status: 409, body: '{"error":"safe_mode","detail":"read-only"}' }) }), time)).error, /safe_mode: read-only/);
});
test("busy is asked again, but only for a while", async () => {
  let n = 0; const b = board({ "/config": () => ++n < 3 ? { status: 503, body: "" } : { status: 200, body: "{}" } });
  assert.equal((await run([m("api", { path: "/config" })], b, time)).ok, true); assert.equal(n, 3);
  assert.equal((await run([m("api", { path: "/config", expect: "200" })], board({ "/config": () => ({ status: 503, body: "busy" }) }), time)).ok, false);
});
test("messages", async () => {
  const b = board(), p = run([m("event", { match: "type=game event=move", seconds: "5" })], b, { now: () => performance.now() }); setTimeout(() => { b.tell({ type: "game", event: "new" }); b.tell({ type: "game", event: "move" }); }, 30);
  assert.equal((await p).ok, true); assert.match((await run([m("event", { seconds: "1" })], board(), time)).error, /No message/);
});
test("stopping", async () => {
  const c = new AbortController(), p = run([m("wait", { seconds: "60" }), m("home")], board(), { signal: c.signal }); setTimeout(() => c.abort(), 30);
  const r = await p; assert.equal(r.stopped, true); assert.equal(r.report.length, 1);
});
test("scripts from outside are cleaned", () => {
  assert.throws(() => clean([{ type: "constructor" }])); assert.throws(() => clean({})); assert.throws(() => clean([{ type: "toString", args: {} }]));
  const c = clean([{ type: "say", args: { text: 5, evil: 1 }, children: [1] }]); assert.deepEqual(c, [{ type: "say", args: { text: "5" } }]);
  for (const e of Object.values(EXAMPLES)) assert.deepEqual(clean(JSON.parse(JSON.stringify(e))), e);
});
test("what moves pieces is known", () => {
  const names = Object.keys(EXAMPLES); assert.deepEqual(names.filter(n => !movesPieces(EXAMPLES[n])), [names[0], names[3]]);
  assert.equal(movesPieces([m("console", { text: "move e2e4" })]), true); assert.equal(movesPieces([m("console", { text: "status" })]), false);
  assert.equal(movesPieces([m("api", { method: "POST", path: "/{{x}}" })]), true); assert.equal(movesPieces([m("repeat", {}, [m("home")])]), true);
});
test("every example runs on a healthy board", async () => {
  for (const [name, e] of Object.entries(EXAMPLES)) { const b = board(); const p = setInterval(() => b.tell({ event: "wrong_move" }), 1); const r = await run(e, b, { now: () => t, sleep: async ms => { t += ms || 1; b.tell({ event: "wrong_move" }); } }); clearInterval(p); assert.equal(r.ok, true, name + ": " + r.error); }
});
