"""Validate the packaged Qt CLI and stdio server with the Python MCP client."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import asyncio
from collections import Counter
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from mcp import ClientSession, StdioServerParameters
from mcp.client.stdio import stdio_client
from probe_structure import SCENE, index, member_span, move_one, require, same_bytes, take

ROOT = Path(__file__).resolve().parents[1]


def read_scene(source):
    with source.open("rb") as f:
        _, base, entries = index(f, source.stat().st_size)
        offset, length = entries[SCENE]
        f.seek(base + offset)
        return take(f, length)


def check_saved(source, output, expected):
    with source.open("rb") as a, output.open("rb") as b:
        va, ba, ea = index(a, source.stat().st_size)
        vb, bb, eb = index(b, output.stat().st_size)
        require((va, ba, list(ea)) == (vb, bb, list(eb)), "index changed")
        for key, (off, size) in ea.items():
            new_off, new_size = eb[key]
            b.seek(bb + new_off)
            if key == SCENE:
                require(take(b, new_size) == expected, "scene changed outside selected tokens")
            else:
                require(size == new_size, "asset resized")
                a.seek(ba + off)
                same_bytes(a, b, size)
        return len(ea) - 1


def edit_default(raw, objects):
    # Build an independent byte-level oracle for the first bound visibility.
    for i, obj in enumerate(objects):
        visible = obj.get("visible")
        if not isinstance(visible, dict) or type(visible.get("value")) is not bool:
            continue
        text = raw.decode()
        start = len(text) - len(text.lstrip())
        for k in ("objects", i, "visible", "value"):
            start, end = member_span(text, start, k)
        new = not visible["value"]
        expected = (text[:start] + json.dumps(new) + text[end:]).encode()
        return expected, dict(id=obj["id"], path="/visible", value=new)
    return raw, None


def scenario(pkg, baseline, folder, original, controls):
    objects = json.loads(original)["objects"]
    item = next(i for i, o in enumerate(objects) if o["id"] == baseline["edited_origin_id"])
    obj = objects[item]
    moved = move_one(original, item)
    new_origin = json.loads(moved)["objects"][item]["origin"]
    expected, toggle = edit_default(moved, objects)
    calls = {}

    def add(key, tool, **params):
        calls[key] = dict(name=tool, arguments=params)

    add("index", "pkg_list", input=str(pkg))
    add("single", "pkg_extract", input=str(pkg), entry=SCENE, output=str(folder / "single.json"))
    add("unpack", "pkg_unpack", input=str(pkg), output=str(folder / "work"))
    add("pack", "pkg_pack", input=str(folder / "work"), output=str(folder / "same.pkg"))
    add("workspace", "scene_open", input=str(folder / "work"))
    add("open", "scene_open", input=str(pkg))
    add("start", "scene_status")
    add("tree", "scene_tree")
    add("controls", "scene_controls")
    add("bindings", "scene_bindings")
    add("graph", "scene_resources")
    add("layerGraph", "scene_resources", id=obj["id"])
    add("move", "scene_set", id=obj["id"], path="/origin", value=new_origin)
    add("undo", "scene_undo")
    add("restored", "scene_get", id=obj["id"], path="/origin")
    add("redo", "scene_redo")
    if toggle:
        add("toggle", "scene_set", **toggle)
        add("undoDefault", "scene_undo")
        add("redoDefault", "scene_redo")
    # Exercise creation/removal separately from the edits that are saved.
    bound = next(((o["id"], key) for o in objects for key, prop in o.items()
                  if isinstance(prop, dict) and "user" in prop and "value" in prop), None)
    if bound:
        link = dict(id=bound[0], path="/" + bound[1], user=None)
    else:
        link = dict(id=obj["id"], path="/origin", user=next(iter(controls)))
    add("link", "scene_bind", **link)
    add("bindingValue", "scene_get", id=link["id"], path=link["path"])
    add("undoLink", "scene_undo")
    add("save", "scene_save", output=str(folder / "edited.pkg"))
    add("close", "scene_close")
    add("bare", "scene_open", input=str(folder / "edited.pkg"))
    add("bareBindings", "scene_bindings")
    add("bareGraph", "scene_resources")
    add("reopen", "scene_open", input=str(folder / "edited.pkg"), project=str(pkg.with_name("project.json")))
    add("read", "scene_get", id=obj["id"], path="/origin")
    add("reopenedBindings", "scene_bindings")
    add("end", "scene_close")
    return calls, expected


def validate(data, calls, obj, controls):
    layers = obj["objects"]
    tree = data["tree"]
    require(data["open"] == data["start"] == data["reopen"], "status after reopening")
    require(data["open"]["hasProject"] and not data["bare"]["hasProject"]
            and not data["workspace"]["hasProject"], "project handling")
    require(data["controls"]["controls"] == controls, "control definitions changed")
    require(tree["roots"] == [o["id"] for o in layers if "parent" not in o], "roots changed")
    require(len(tree["nodes"]) == len(layers), "missing nodes")
    for i, (node, layer) in enumerate(zip(tree["nodes"], layers)):
        children = [o["id"] for o in layers if o.get("parent") == layer["id"]]
        require((node["order"], node["id"], node["name"], node.get("parent"), node["children"]) ==
                (i, layer["id"], layer["name"], layer.get("parent"), children), "hierarchy mismatch")
    require(not data["undo"]["dirty"] and data["undo"]["canRedo"] and data["redo"]["dirty"], "bad history")
    move = calls["move"]["arguments"]
    old = next(o for o in layers if o["id"] == move["id"])
    require(data["restored"]["value"] == old["origin"] and data["read"]["value"] == move["value"],
            "wrong origin after undo or reload")
    link = calls["link"]["arguments"]
    link_value = data["bindingValue"]["value"]
    require((not isinstance(link_value, dict) or "user" not in link_value) if link["user"] is None else
            link_value["user"] == link["user"], "binding edit failed")
    require(not data["save"]["dirty"], "dirty after save")
    graph = data["graph"]
    require(graph == data["bareGraph"] and not graph["issues"], "graph or resource errors")
    edges = graph["edges"]
    names = {e["path"] for e in data["index"]["entries"]}
    require(all((e["status"] == "local") == (e["to"] in names) for e in edges), "wrong resource status")
    require(all(e in edges for e in data["layerGraph"]["edges"]), "layer subgraph mismatch")
    direct = {(e["id"], e["kind"], e["to"]) for e in edges if "id" in e}
    for o in layers:
        for field in ("image", "particle", "font"):
            ref = o.get(field)
            if isinstance(ref, str) and ref:
                require((o["id"], field, ref) in direct, "missing layer reference")
        for fx in o.get("effects") or []:
            require((o["id"], "effect", fx["file"]) in direct, "missing effect")
        for snd in o.get("sound") or []:
            require((o["id"], "sound", snd) in direct, "missing sound")

    bindings = data["bindings"]["bindings"]
    lookup = {(b.get("id"), b["path"]): b for b in bindings}
    resolved = missing = wrappers = 0
    for o in layers:
        for key, value in o.items():
            if not isinstance(value, dict) or "value" not in value:
                continue
            b = lookup[(o["id"], "/" + key)]
            wrappers += 1
            require((b["value"], b["script"], b["animation"]) ==
                    (value["value"], "script" in value, "animation" in value), "binding content")
            if "user" in value:
                user = value["user"]
                name = user if isinstance(user, str) else user["name"]
                status = "resolved" if name in controls else "missing"
                require(b["user"] == user and b["resolution"] == status, "control resolution")
                resolved += int(status == "resolved")
                missing += int(status == "missing")
    require(all(b.get("resolution") in (None, "noProject") for b in data["bareBindings"]["bindings"]),
            "controls leaked between documents")
    after = data["reopenedBindings"]["bindings"]
    if "toggle" in calls:
        toggle = calls["toggle"]["arguments"]
        lookup[toggle["id"], "/visible"]["value"] = toggle["value"]
    require(bindings == after, "changed unrelated binding")
    return dict(objects=len(layers), parents=sum("parent" in o for o in layers), edges=len(edges),
                controls=len(controls), direct_wrappers=wrappers, resolved=resolved, missing=missing,
                default_toggled=int("toggle" in calls), binding_edited=1, history_verified=1,
                without_project=1, saved_and_reopened=1, cli_mcp_equal=1)


async def check_one(exe, client, pkg, baseline, folder, env):
    before = pkg.stat()
    original = read_scene(pkg)
    meta = pkg.with_name("project.json")
    metadata = meta.read_bytes()
    controls = json.loads(metadata)["general"]["properties"]
    results = []
    for mode in ("cli", "mcp"):
        path = folder / mode
        path.mkdir()
        calls, expected = scenario(pkg, baseline, path, original, controls)
        if mode == "cli":
            batch = json.dumps(list(calls.values())).encode()
            proc = subprocess.run([exe, "run", "-"], input=batch, capture_output=True, timeout=180, env=env)
            require(proc.returncode == 0, proc.stderr.decode(errors="replace"))
            responses = [json.loads(line) for line in proc.stdout.splitlines()]
        else:
            responses = []
            for key, call in calls.items():
                reply = await client.call_tool(call["name"], call["arguments"])
                require(not reply.isError, key + ": " + reply.content[0].text[:160])
                result = json.loads(reply.content[0].text)
                require(result == reply.structuredContent, "inconsistent MCP content")
                responses.append(result)
        require(len(responses) == len(calls), "incomplete responses")
        data = dict(zip(calls, responses))
        for k in ("single", "pack", "unpack"):
            require(data[k].pop("output") == calls[k]["arguments"]["output"], "wrong output path")
        require((path / "single.json").read_bytes() == original, "bad extraction")
        with pkg.open("rb") as source, (path / "same.pkg").open("rb") as same:
            same_bytes(source, same, before.st_size)
            require(not same.read(1), "trailing package bytes")
        unchanged = check_saved(pkg, path / "edited.pkg", expected)
        results.append(data)
    require(results[0] == results[1], "CLI and MCP results differ")
    require(before.st_mtime_ns == pkg.stat().st_mtime_ns and meta.read_bytes() == metadata, "input changed")
    stats = validate(results[0], calls, json.loads(original), controls)
    return dict(sample=baseline["sample"], unchanged=unchanged, **stats)


async def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("--exe", type=Path, default=ROOT / "dist/wpe-tools/wpe-tools.exe")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    samples = args.samples.resolve(strict=True)
    packages = sorted(samples.rglob("scene.pkg"))
    baseline = json.loads((ROOT / "docs/sample-summary.json").read_bytes())["packages"]
    require(len(packages) == len(baseline), "expected the phase 1 sample set")
    scratch = (ROOT / "build/scene-validation").resolve()
    require(scratch.is_relative_to(ROOT), "unexpected scratch root")
    scratch.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    if os.name == "nt":
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(0x8003)
        env["PATH"] = os.environ["SystemRoot"]
        env["PATH"] += ";" + os.environ["SystemRoot"] + "\\System32"
    params = StdioServerParameters(command=str(exe), args=["mcp", "--root", str(scratch),
                                   "--read-root", str(samples)], env={"PATH": env["PATH"]})
    results, totals = [], Counter()
    async with stdio_client(params) as (reader, writer), ClientSession(reader, writer) as client:
        server = await client.initialize()
        names = {t.name for t in (await client.list_tools()).tools}
        require(len([n for n in names if n.startswith(("pkg_", "scene_")) and n != "scene_preview"]) >= 17,
                "missing package or scene tools")
        for pkg, ref in zip(packages, baseline):
            require(pkg.stat().st_size == ref["bytes"], "baseline package changed")
            with tempfile.TemporaryDirectory(dir=scratch, prefix=ref["sample"] + "-") as temp:
                row = await check_one(exe, client, pkg, ref, Path(temp), env)
            results.append(row)
            totals.update({k: v for k, v in row.items() if k != "sample"})
            print(ref["sample"], "OK", file=sys.stderr, flush=True)
    print(json.dumps(dict(protocol=server.protocolVersion, tools=len(names), samples=len(results),
                          totals=totals, packages=results), indent=2))


if __name__ == "__main__":
    asyncio.run(main())
