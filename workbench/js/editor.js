// SPDX-License-Identifier: MIT
// The block editor: drag with mouse, pen or finger, or use the buttons and the keyboard. Runs what scripts.js describes.
import { BLOCKS, EXAMPLES, make, clean, run, movesPieces } from "./scripts.js";
import { $, el, store, saveFile, today } from "./main.js";

export function startEditor({ board, mayMove, ask, toast, usb, ble }) {
  let script = [], past = [], stopper = null, last = null; const views = new Map();
  const saved = () => store.get("scripts", {});
  const keep = () => { past.push(JSON.stringify(script)); if (past.length > 100) past.shift(); $("undo").disabled = false; };
  const change = f => { keep(); f(); draw(); };
  const holder = (b, list = script) => { for (let i = 0; i < list.length; i++) { if (list[i] === b) return [list, i]; const x = list[i].children && holder(b, list[i].children); if (x) return x; } return null; };
  const inside = (b, x) => b === x || !!b.children?.some(c => inside(c, x));
  const lists = new Map();                             // the element of a list, and the list

  function draw() {
    store.set("draft", { name: $("scriptName").value, script }); views.clear(); lists.clear(); lists.set($("script"), script);
    $("script").replaceChildren(...script.map(view));
  }
  function view(b) {
    const [name, group, what, args] = BLOCKS[b.type], box = el("div", { className: `block ${group}` }), top = el("div", { className: "top" }), said = el("div", { className: "said", hidden: true });
    const grip = el("span", { className: "grip", textContent: name, title: what }); grip.onpointerdown = e => lift(e, b, name, group, box);
    top.append(grip);
    for (const [k, label, , choices] of args) {
      const i = choices ? el("select", {}, ...choices.map(c => el("option", { textContent: c }))) : el("input", { autocomplete: "off", spellcheck: false });
      if (choices && !choices.includes(b.args[k])) i.append(el("option", { textContent: b.args[k] }));
      i.value = b.args[k]; i.setAttribute("aria-label", `${name}: ${label || k}`); i.title = { path: "Request, such as /status", field: "Field of the answer, such as clock.running", value: "Value" }[k] || label || k; i.size = 1; i.style.flexGrow = { list: 4, body: 4, text: 4, field: 1.6, path: 1.4, op: .8, method: .6 }[k] || 1; let before;
      i.onfocus = () => before = JSON.stringify(script); i.oninput = () => { b.args[k] = i.value; store.set("draft", { name: $("scriptName").value, script }); };
      i.onchange = () => { if (before && before !== JSON.stringify(script)) { past.push(before); $("undo").disabled = false; before = JSON.stringify(script); } };
      top.append((l => (l.style.flexGrow = i.style.flexGrow, l))(el("label", {}, label ? document.createTextNode(label) : null, i)));
    }
    const act = (sign, title, f) => { const x = el("button", { type: "button", textContent: sign, onclick: f }); x.setAttribute("aria-label", `${title}: ${name}`); x.title = title; return x; };
    const step = d => () => { const [list, i] = holder(b), j = i + d; if (j >= 0 && j < list.length) change(() => { list.splice(i, 1); list.splice(j, 0, b); }); views.get(b)?.box.querySelectorAll(".do button")[d < 0 ? 0 : 1].focus(); };
    top.append(el("span", { className: "do" }, act("↑", "Up", step(-1)), act("↓", "Down", step(1)), act("⧉", "Copy", () => change(() => { const [list, i] = holder(b); list.splice(i + 1, 0, JSON.parse(JSON.stringify(b))); })), act("✕", "Remove", () => change(() => { const [list, i] = holder(b); list.splice(i, 1); }))));
    box.append(top);
    if (b.children) { const l = el("div", { className: "list" }); lists.set(l, b.children); l.append(...b.children.map(view)); box.append(l); }
    box.append(said); views.set(b, { box, said }); return box;
  }
  // --- Dragging
  function lift(e, b, name, group, box) {
    if (e.button || stopper) return; e.preventDefault();
    const from = [e.clientX, e.clientY], fresh = !box; let ghost = null, spot = null; const mark = el("div", { id: "mark" });
    const move = m => {
      if (!ghost) { if (Math.hypot(m.clientX - from[0], m.clientY - from[1]) < 6) return; ghost = el("div", { id: "ghost", className: `chip ${group}`, textContent: name }); document.body.append(ghost); box?.classList.add("lifted"); }
      ghost.style.left = `${m.clientX + 8}px`; ghost.style.top = `${m.clientY + 8}px`;
      if (m.clientY < 90) scrollBy(0, -12); else if (m.clientY > innerHeight - 60) scrollBy(0, 12);
      let l = document.elementFromPoint(m.clientX, m.clientY)?.closest(".list"); while (l && !fresh && [...views].some(([x, v]) => x !== b && v.box.contains(l) && inside(b, x) || x === b && v.box.contains(l))) l = l.parentElement.closest(".list");
      if (!l) { mark.remove(); spot = null; return; }
      const kids = [...l.children].filter(c => c !== mark), i = kids.findIndex(c => { const r = c.getBoundingClientRect(); return m.clientY < r.top + r.height / 2; });
      spot = [lists.get(l), i < 0 ? kids.length : i]; l.insertBefore(mark, i < 0 ? null : kids[i]);
    };
    const drop = up => {
      removeEventListener("pointermove", move); removeEventListener("pointerup", drop); removeEventListener("pointercancel", drop); ghost?.remove(); mark.remove(); box?.classList.remove("lifted");
      if (up.type === "pointercancel") return;
      if (!ghost) { if (fresh) change(() => script.push(b)); return; }
      if (!spot) return;
      change(() => { let [list, i] = spot; if (!fresh) { const [old, at] = holder(b); old.splice(at, 1); if (old === list && at < i) i--; } list.splice(i, 0, b); });
    };
    addEventListener("pointermove", move); addEventListener("pointerup", drop); addEventListener("pointercancel", drop);
  }
  for (const g of [...new Set(Object.values(BLOCKS).map(b => b[1]))]) {
    $("palette").append(el("h3", { textContent: g }));
    for (const [type, [name, group, what]] of Object.entries(BLOCKS)) if (group === g) { const c = el("button", { type: "button", className: `chip ${g}`, textContent: name, title: what }); c.onpointerdown = e => lift(e, make(type), name, group, null); c.onkeydown = e => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); change(() => script.push(make(type))); } }; $("palette").append(c); }
  }

  // --- Files
  const names = () => { const s = Object.keys(saved()); $("scriptOpen").replaceChildren(el("option", { value: "", textContent: "Open…" }), el("optgroup", { label: "Mine" }, ...s.map(n => el("option", { value: "m" + n, textContent: n }))), el("optgroup", { label: "Examples" }, ...Object.keys(EXAMPLES).map(n => el("option", { value: "e" + n, textContent: n })))); };
  const open = (name, s) => { const list = clean(JSON.parse(JSON.stringify(s))); keep(); script = list; $("scriptName").value = name; draw(); };
  $("scriptOpen").onchange = e => { const v = e.target.value; e.target.value = ""; if (v && !stopper) try { open(v.slice(1), v[0] === "m" ? saved()[v.slice(1)] : EXAMPLES[v.slice(1)]); } catch (x) { toast(x.message, true); } };
  $("scriptSave").onclick = () => { const n = $("scriptName").value.trim() || "My script"; $("scriptName").value = n; store.set("scripts", { ...saved(), [n]: script }); names(); toast(`Saved in this browser: ${n}`); };
  $("scriptExport").onclick = () => saveFile(`${($("scriptName").value.trim() || "script").replace(/[^\w -]/g, "")}.json`, JSON.stringify({ openphantom_script: 1, name: $("scriptName").value, script }, null, 2), "application/json");
  $("scriptImport").onclick = () => $("scriptFile").click();
  const read = async f => { try { const d = JSON.parse(await f.text()); open(String(d.name || f.name.replace(/\.json$/, "")), d.script); toast(`Opened ${$("scriptName").value}`); } catch (x) { toast(`This file is not a script: ${x.message}`, true); } };
  $("scriptFile").onchange = e => { const f = e.target.files[0]; e.target.value = ""; if (f) read(f); };
  $("p-scripts").ondragover = e => e.preventDefault(); $("p-scripts").ondrop = e => { e.preventDefault(); const f = e.dataTransfer.files[0]; if (f && !stopper) read(f); };
  $("undo").onclick = () => { if (past.length && !stopper) { script = JSON.parse(past.pop()); draw(); } $("undo").disabled = !past.length; };
  addEventListener("keydown", e => { if ((e.ctrlKey || e.metaKey) && e.key === "z" && !$("p-scripts").hidden && !/INPUT|TEXTAREA/.test(document.activeElement.tagName)) { e.preventDefault(); $("undo").click(); } });

  // --- Running
  const uses = (t, l = script) => l.some(b => b.type === t || (b.children && uses(t, b.children)));
  const web = l => l.some(b => !["console", "ble", "wait", "say", "event", "repeat", "each"].includes(b.type) || (b.children && web(b.children)));
  $("run").onclick = async () => {
    if (!script.length) return toast("The script is empty", true);
    if (web(script) && !board.link()) return toast("Connect the board first, over USB or WiFi", true);
    if (uses("console") && !usb.open) return toast("This script writes to the USB console. Connect over USB first", true);
    if (uses("ble") && !ble.open) return toast("This script uses Bluetooth. Connect over Bluetooth first", true);
    const moving = movesPieces(script); if (moving && !await mayMove()) return;
    stopper = new AbortController(); $("run").hidden = true; $("halt").hidden = false; $("report").replaceChildren(); $("reportSave").hidden = true; $("verdict").textContent = "Running…"; $("script").inert = true;
    for (const v of views.values()) { v.box.className = v.box.className.replace(/ (runs|ok|bad)\b/g, ""); v.said.hidden = true; }
    const began = new Date(), t = performance.now(), name = $("scriptName").value;
    const r = await run(script, board, { signal: stopper.signal, on(b, state, text) { const v = views.get(b); if (!v) return; v.box.classList.remove("runs", "ok", "bad"); v.box.classList.add(state === "stopped" ? "bad" : state); if (text) { v.said.hidden = false; v.said.textContent = String(text).slice(0, 400); } } });
    const secs = ((performance.now() - t) / 1000).toFixed(1); stopper = null; $("run").hidden = false; $("halt").hidden = true; $("script").inert = false;
    $("verdict").textContent = r.ok ? `Passed: ${r.report.length} steps in ${secs} s.` : `${r.stopped ? "Stopped" : "Failed"} after ${secs} s: ${r.error}`;
    $("report").append(...r.report.map(x => el("li", { className: x.ok ? "ok" : "bad", textContent: `${"  ".repeat(x.depth)}${x.name}: ${x.text} (${x.ms} ms)` })));
    last = { script: name, began: began.toISOString(), seconds: +secs, ok: r.ok, error: r.error, steps: r.report }; $("reportSave").hidden = false;
    if (r.stopped && moving && board.link()) board.api("POST", "/stop", {}).catch(() => {});
  };
  const halt = () => stopper?.abort(); $("halt").onclick = halt; document.addEventListener("halt", halt);
  $("reportSave").onclick = () => saveFile(`report-${today()}.json`, JSON.stringify(last, null, 2), "application/json");

  names(); const d = store.get("draft", null); try { script = clean(d.script); $("scriptName").value = d.name; } catch { const n = Object.keys(EXAMPLES)[0]; script = clean(JSON.parse(JSON.stringify(EXAMPLES[n]))); $("scriptName").value = n; }
  $("undo").disabled = true; draw();
  return { running: () => !!stopper, add: (type, args) => change(() => script.push(make(type, args))) };
}
