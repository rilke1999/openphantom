#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# /// script
# dependencies = ["pyyaml"]
# ///
"""uv run workbench/make_endpoints.py [--check]: writes js/endpoints.js from docs/openapi.yaml, so that the page knows every request."""
import json, pathlib, sys, yaml
here = pathlib.Path(__file__).parent
spec = yaml.safe_load((here.parent / "docs/openapi.yaml").read_text())
# These can start the motors; a restart makes the board home by itself
MOVES = {"/home", "/centre", "/move", "/goto", "/setup", "/magnet", "/game/new", "/game/move", "/game/takeback", "/game/change_sides", "/show", "/engine", "/restart", "/radio", "/reset", "/wifi"}
FILES = {"/games/{name}.pgn"}
SAMPLE = {"/reset": {}, "/wifi": {"ssid": "", "password": ""}, "/password": {"password": ""}}
def follow(x):
    while isinstance(x, dict) and "$ref" in x:
        y = spec
        for k in x["$ref"][2:].split("/"): y = y[k]
        x = y
    return x
out = []
for path, item in spec["paths"].items():
    for method in "get", "post":
        if method not in item: continue
        o, e = item[method], {"method": method.upper(), "path": path, "title": o_title if (o_title := item[method].get("summary")) else path, "group": item[method]["tags"][0]}
        body = follow(o.get("requestBody"))
        if body:
            c = body["content"]["application/json"]
            many = [follow(v)["value"] for v in c.get("examples", {}).values()]
            e["bodies"] = [SAMPLE[path]] if path in SAMPLE else many or [c.get("example", {})]
        if method == "post" and path in MOVES: e["moves"] = True
        e["path"] = path.replace("{id}", "1").replace("{name}", "all")
        out.append(e)
out = [e for e in out if e["path"] != "/events"]
text = "// Made by make_endpoints.py from docs/openapi.yaml. Do not edit.\nexport const ENDPOINTS = [\n" + "".join("  " + json.dumps(e, ensure_ascii=False) + ",\n" for e in out) + "];\n"
f = here / "js/endpoints.js"
if "--check" in sys.argv: sys.exit(0 if f.read_text() == text else "js/endpoints.js is out of date: run make_endpoints.py")
f.write_text(text); print(len(out), "requests")
