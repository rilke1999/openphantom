// SPDX-License-Identifier: MIT
// Test scripts: what the blocks are, and how they are carried out. No page in here, so that it can be tested alone.
export const OPS = ["is", "is not", "at least", "at most", "contains"];
const VAL = [["path", "", "/status"], ["field", "", "state"], ["op", "", "is", OPS], ["value", "", "idle"]];      // without labels: the order says it
// type: [name, group, what it does, [[argument, label, default, choices?]...], {children, moves}]
export const BLOCKS = {
  play: ["Play a move", "Pieces", "In the game, with the rules of chess", [["move", "Move", "e2e4"]], { moves: 1 }],
  move: ["Carry a piece", "Pieces", "Without the game knowing, like a hand", [["from", "From", "e2"], ["to", "To", "e4"]], { moves: 1 }],
  newgame: ["New game", "Pieces", "The motors put every piece back", [["fen", "Position (empty: the usual one)", ""]], { moves: 1 }],
  home: ["Home", "Pieces", "Find the zero point", [], { moves: 1 }],
  centre: ["Centre all pieces", "Pieces", "About a minute", [], { moves: 1 }],
  goto: ["Drive the carriage", "Pieces", "Without a piece", [["x", "File 0.4 to 8.6", "4.5"], ["y", "Rank 0.6 to 8.4", "4.5"]], { moves: 1 }],
  rest: ["Wait until it rests", "Wait", "No motor runs, nothing is planned", [["seconds", "At most, s", "120"]]],
  wait: ["Wait", "Wait", "A fixed time", [["seconds", "Seconds", "1"]]],
  until: ["Wait until", "Wait", "Asks again and again", [...VAL, ["seconds", "At most, s", "30"]]],
  event: ["Wait for a message", "Wait", "From the board, by the names of its fields", [["match", "Fields", "event=move"], ["seconds", "At most, s", "30"]]],
  check: ["Check", "Check", "The script fails if it is not so", VAL],
  save: ["Remember", "Check", "Use it later as {{name}}", [["path", "Request", "/status"], ["field", "Field", "heap_free"], ["name", "Name", "before"]]],
  say: ["Note", "Check", "A line in the report", [["text", "Text", "Round {{n}}"]]],
  sound: ["Sound", "Commands", "The board's beeper", [["sound", "Sound", "check", ["check", "mate", "wrong_move", "time_up", "blunder"]]]],
  api: ["Web API request", "Commands", "Any request, any body", [["method", "", "GET", ["GET", "POST"]], ["path", "Request", "/status"], ["body", "Body (JSON)", ""], ["expect", "Expected status", "2xx"]]],
  console: ["USB console line", "Commands", "As if typed", [["text", "Line", "status"]]],
  ble: ["Bluetooth message", "Commands", "In Bluetooth mode, or to the original firmware", [["name", "Characteristic", "GAME", ["GAME", "STATE", "SELECT_MODE", "SCULPTURE", "SPEED", "BATTERY", "VERSION"]], ["action", "", "write", ["write", "read"]], ["text", "Text", "03 M 1 e2-e4"]]],
  repeat: ["Repeat", "Order", "{{n}} counts from 1", [["times", "Times", "3"]], { children: 1 }],
  each: ["For each", "Order", "One after the other", [["name", "Name", "move"], ["list", "Values", "e2e4 e7e5 g1f3"]], { children: 1 }],
  when: ["Only if", "Order", "Else these blocks are left out", VAL, { children: 1 }],
};
export const make = (type, args = {}, children) => ({ type, args: { ...Object.fromEntries(BLOCKS[type][3].map(a => [a[0], a[2]])), ...args }, ...(BLOCKS[type][4]?.children ? { children: children || [] } : {}) });

const MOVING = /^\/(home|centre|move|goto|setup|magnet|game\/(new|move|takeback|change_sides)|show|engine|restart|radio|reset|wifi)$/;
export function movesPieces(list) {
  return list.some(b => BLOCKS[b.type][4]?.moves || (b.children && movesPieces(b.children)) || (b.type === "api" && b.args.method === "POST" && (MOVING.test(b.args.path.trim()) || b.args.path.includes("{{")))
    || (b.type === "console" && !/^\s*(status|net|board|raw|drivers|config|help|stop|api GET .*)\s*$/i.test(b.args.text)) || (b.type === "ble" && b.args.action === "write"));
}
// Whatever comes from a file or from storage: only blocks we know, only text in them
export function clean(list, depth = 0) {
  if (!Array.isArray(list) || depth > 8) throw new Error("This is not a script");
  return list.slice(0, 500).map(b => {
    if (!b || !Object.hasOwn(BLOCKS, b.type)) throw new Error(`Unknown block: ${b && b.type}`);
    const args = {}; for (const [n] of BLOCKS[b.type][3]) if (b.args && b.args[n] != null) args[n] = String(b.args[n]);
    return make(b.type, args, BLOCKS[b.type][4]?.children ? clean(b.children || [], depth + 1) : undefined);
  });
}
export const dig = (o, path) => path.trim() === "" ? o : path.trim().split(".").reduce((x, k) => x == null ? undefined : x[k], o);
// A field that is not there or null counts as "nothing": the board leaves out what does not apply, such as last_error
const show = v => v == null ? "nothing" : typeof v === "object" ? JSON.stringify(v).slice(0, 200) : String(v);
export function holds(have, op, want) {
  if (have == null) return op === "is" ? /^(nothing|null|)$/.test(want.trim()) : op === "is not" && !/^(nothing|null|)$/.test(want.trim());
  const text = typeof have === "object" ? JSON.stringify(have) : String(have), n = Number(have), m = Number(want);
  if (op === "contains") return text.includes(want);
  if (op === "at least" || op === "at most") return want.trim() !== "" && have !== "" && Number.isFinite(n) && Number.isFinite(m) && (op === "at least" ? n >= m : n <= m);
  return (text === want.trim()) === (op === "is");
}

export class Stopped extends Error {}
// board: { api(method, path, body), console(line), ble(name, action, text), messages(handler) -> remove }
export async function run(list, board, { signal, on = () => {}, sleep = ms => new Promise(r => setTimeout(r, ms)), now = () => performance.now() } = {}) {
  const vars = {}, report = [];
  const fill = s => String(s).replace(/\{\{\s*([\w]+)\s*\}\}/g, (all, k) => { if (!(k in vars)) throw new Error(`{{${k}}} is not known yet`); const v = vars[k]; return typeof v === "object" ? JSON.stringify(v) : v; });
  const go = () => { if (signal?.aborted) throw new Stopped("Stopped"); };
  const pause = async ms => { const end = now() + ms; do { go(); await sleep(Math.max(0, Math.min(100, end - now()))); } while (now() < end); go(); };
  const ask = async (method, path, body) => {
    for (let i = 0; ; i++) {
      const r = await board.api(method, path.startsWith("/") ? path : "/" + path, body);
      if (r.status === 503 && i < 8) { await pause(700); continue; }          // the board: try again in a moment
      return r;
    }
  };
  const read = async path => { const r = await ask("GET", path); if (r.status >= 300) throw new Error(`GET ${path}: ${r.status} ${r.body.slice(0, 120)}`); try { return JSON.parse(r.body); } catch { return r.body; } };
  const post = async (path, body) => { const r = await ask("POST", path, body); if (r.status >= 300) { let e = r.body; try { const d = JSON.parse(e); e = d.error + (d.detail ? ": " + d.detail : ""); } catch { /* as it is */ } throw new Error(`${path}: ${e || r.status}`); } return "done"; };
  const seconds = s => { const n = Number(s); if (!(n >= 0 && n <= 86400)) throw new Error(`"${s}" is not a number of seconds`); return n * 1000; };
  const rest = async ms => {
    const end = now() + ms; let quiet = 0, s;
    await pause(300);
    while (now() < end) {
      s = await read("/status"); const g = await read("/game");
      quiet = s.state === "idle" && !s.busy && !s.queue_len && g.sorting !== "running" && !g.engine_thinking ? quiet + 1 : 0;
      if (quiet > 1) { if (s.last_error) throw new Error(`The board reports: ${s.last_error}`); return "rests"; }
      await pause(400);
    }
    throw new Error(`Still ${s?.state} after ${ms / 1000} s`);
  };
  const compare = async a => { const have = dig(await read(a.path), a.field), ok = holds(have, a.op, a.value); return [ok, `${a.field || a.path} is ${show(have)}`]; };
  const acts = {
    play: async a => { await post("/game/move", { move: a.move.trim() }); return rest(120000); },
    move: async a => { await post("/move", { from: a.from.trim(), to: a.to.trim() }); return rest(60000); },
    newgame: async a => { await post("/game/new", a.fen.trim() ? { fen: a.fen.trim() } : {}); return rest(600000); },
    home: async () => { await post("/home", {}); return rest(200000); },
    centre: async () => { await post("/centre", {}); return rest(200000); },
    goto: async a => { const x = Number(a.x), y = Number(a.y); if (!(x >= 0.4 && x <= 8.6 && y >= 0.6 && y <= 8.4)) throw new Error("The carriage reaches files 0.4 to 8.6 and ranks 0.6 to 8.4"); await post("/goto", { x, y }); return rest(60000); },
    rest: a => rest(seconds(a.seconds)), wait: async a => { await pause(seconds(a.seconds)); return `${a.seconds} s`; },
    until: async a => { const end = now() + seconds(a.seconds); for (;;) { const [ok, text] = await compare(a); if (ok) return text; if (now() > end) throw new Error(`${text}, not ${a.op === "is" ? "" : a.op + " "}${a.value}, after ${a.seconds} s`); await pause(400); } },
    event: async a => {
      const want = a.match.trim().split(/\s+/).map(p => p.split("=")), end = now() + seconds(a.seconds); let hit;
      const off = board.messages(m => { if (want.every(([k, v]) => v !== undefined && String(dig(m, k)) === v)) hit ||= m; });
      try { while (!hit) { if (now() > end) throw new Error(`No message with ${a.match} in ${a.seconds} s`); await pause(50); } return JSON.stringify(hit).slice(0, 200); } finally { off(); }
    },
    check: async a => { const [ok, text] = await compare(a); if (!ok) throw new Error(`${text}, expected ${a.op === "is" ? "" : a.op + " "}${a.value}`); return text; },
    save: async a => { const v = dig(await read(a.path), a.field); if (v === undefined) throw new Error(`${a.path} has no ${a.field}`); vars[a.name.trim()] = v; return `${a.name} = ${typeof v === "object" ? JSON.stringify(v).slice(0, 200) : v}`; },
    say: async a => a.text, sound: async a => post("/sound", { sound: a.sound }),
    api: async a => {
      let body; if (a.method === "POST") try { body = a.body.trim() ? JSON.parse(a.body) : {}; } catch { throw new Error("The body is not valid JSON"); }
      const r = await ask(a.method, a.path.trim(), body), want = a.expect.trim() || "2xx";
      if (!(want === String(r.status) || (/^\dxx$/.test(want) && want[0] === String(r.status)[0]))) throw new Error(`${r.status}, expected ${want}: ${r.body.slice(0, 200)}`);
      return `${r.status} ${r.body.slice(0, 300)}`;
    },
    console: async a => { await board.console(a.text); return "sent"; }, ble: async a => board.ble(a.name, a.action, a.text),
  };
  const all = async (blocks, depth) => {
    for (const b of blocks) {
      go(); const began = now(), name = BLOCKS[b.type][0]; on(b, "runs");
      try {
        const a = Object.fromEntries(Object.entries(b.args).map(([k, v]) => [k, fill(v)])); let text;
        if (b.type === "repeat") { const n = Number(a.times); if (!(n >= 0 && n <= 100000)) throw new Error("How many times?"); const old = vars.n; for (let i = 1; i <= n; i++) { vars.n = i; on(b, "runs", `${i} of ${n}`); await all(b.children, depth + 1); await pause(0); } vars.n = old; if (old === undefined) delete vars.n; text = `${n} times`; }
        else if (b.type === "each") { const v = a.list.trim().split(/\s+/).filter(Boolean); for (const x of v) { vars[a.name.trim()] = x; on(b, "runs", x); await all(b.children, depth + 1); await pause(0); } text = `${v.length} values`; }
        else if (b.type === "when") { const [ok, t] = await compare(a); if (ok) await all(b.children, depth + 1); text = ok ? t : `left out: ${t}`; }
        else { text = await acts[b.type](a); report.push({ ok: true, depth, name, text, args: a, ms: Math.round(now() - began) }); }
        on(b, "ok", text);
      } catch (e) {
        if (!e.told) { e.told = true; report.push({ ok: false, depth, name, text: e.message, args: b.args, ms: Math.round(now() - began) }); }
        on(b, e instanceof Stopped ? "stopped" : "bad", e.message); throw e;
      }
    }
  };
  try { await all(list, 0); return { ok: true, report }; } catch (e) { return { ok: false, stopped: e instanceof Stopped, error: e.message, report }; }
}

const m = make;
export const EXAMPLES = {
  "Health check, nothing moves": [m("check", { path: "/selftest", field: "sensors_ok", value: "true" }), m("check", { path: "/selftest", field: "drivers_answered", value: "true" }), m("check", { path: "/status", field: "pieces_detected", value: "32" }),
    m("check", { path: "/status", field: "heap_free", op: "at least", value: "20000" }), m("check", { path: "/status", field: "last_error", value: "nothing" }), m("each", { name: "tone", list: "check mate" }, [m("sound", { sound: "{{tone}}" }), m("wait", { seconds: "1" })])],
  "Play an opening and put it back": [m("newgame"), m("each", { name: "move", list: "e2e4 e7e5 g1f3 b8c6 f1b5" }, [m("play", { move: "{{move}}" }), m("check", { path: "/game", field: "board_matches", value: "true" })]), m("newgame"), m("check", { path: "/status", field: "pieces_detected", value: "32" })],
  "Endurance of the motors": [m("home"), m("repeat", { times: "5" }, [m("goto", { x: "2", y: "2" }), m("goto", { x: "7", y: "7" }), m("goto", { x: "2", y: "7" }), m("goto", { x: "7", y: "2" }), m("check", { path: "/status", field: "homed", value: "true" }), m("say", { text: "Round {{n}} done" })])],
  "Watch the memory": [m("save", { field: "heap_low", name: "before" }), m("repeat", { times: "10" }, [m("api", { path: "/config" }), m("api", { path: "/engine" }), m("wait", { seconds: "2" })]), m("check", { field: "heap_low", op: "at least", value: "15000" }), m("say", { text: "Lowest free memory before: {{before}}" })],
  "A wrong move by hand": [m("newgame"), m("api", { method: "POST", path: "/move", body: "{\"from\": \"e2\", \"to\": \"e5\"}" }), m("event", { match: "event=wrong_move", seconds: "20" }), m("rest"), m("move", { from: "e5", to: "e2" }), m("check", { path: "/game", field: "moves", value: "0" })],
};
