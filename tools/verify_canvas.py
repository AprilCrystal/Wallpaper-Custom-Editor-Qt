"""Read-only Stage 4 regression on the local workshop via Qt CLI and MCP stdio."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import copy
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile

from probe_structure import SCENE, index, member_span, require, same_bytes, take

ROOT = Path(__file__).resolve().parents[1]
COMMANDS = {"canvas_select", "canvas_state", "canvas_drag", "canvas_transform",
            "canvas_visible", "canvas_opacity", "canvas_text"}
DX, DY = 19.25, -13.75
TEXT = 'WPE · 测试 "A"\\B\n第二行'
TOLERANCE = 0.01  # native canvas pixels, including deep parent transforms


class Pair:
    """Isolate writable roots. The same relative save path works in both processes."""
    def __init__(self, stack, exe, work, samples, *extra_read_roots):
        self.i = 0
        self.cli_root, self.mcp_root = work / "cli", work / "mcp"
        env = os.environ.copy()
        if os.name == "nt":
            env["PATH"] = os.environ["SystemRoot"] + ";" + os.environ["SystemRoot"] + r"\System32"
            env.pop("QT_PLUGIN_PATH", None)
            env.pop("QT_QPA_PLATFORM_PLUGIN_PATH", None)

        def launch(directory, *args):
            directory.mkdir()
            p = stack.enter_context(subprocess.Popen([exe, *args], env=env, cwd=directory,
                                                     stdin=subprocess.PIPE, stdout=subprocess.PIPE))
            stack.callback(p.stdin.close)
            return p

        self.cli = launch(self.cli_root, "session")
        roots = [arg for path in (samples, *extra_read_roots) for arg in ("--read-root", path)]
        self.mcp = launch(self.mcp_root, "mcp", "--root", self.mcp_root, *roots)
        self.rpc("initialize", protocolVersion="2025-11-25", capabilities={},
                 clientInfo=dict(name="canvas-check", version="1"))
        self.send(self.mcp, dict(jsonrpc="2.0", method="notifications/initialized"))
        names = {t["name"] for t in self.rpc("tools/list")["tools"]}
        require(COMMANDS <= names, "missing canvas tools")

    @staticmethod
    def send(p, request):
        p.stdin.write(json.dumps(request).encode() + b"\n")
        p.stdin.flush()

    def rpc(self, method, **params):
        self.i += 1
        self.send(self.mcp, dict(jsonrpc="2.0", id=self.i, method=method, params=params))
        reply = json.loads(self.mcp.stdout.readline())
        require(reply.get("id") == self.i and "result" in reply, "invalid MCP response")
        return reply["result"]

    def __call__(self, name, /, *, fail=False, **arguments):
        message = dict(name=name, arguments=arguments)
        self.send(self.cli, message)
        result = json.loads(self.cli.stdout.readline())
        body = self.rpc("tools/call", **message)
        require(("error" in result) == body["isError"] == fail, "unexpected status for " + name)
        if fail:
            require(result["error"] == body["content"][0]["text"], "error discrepancy: " + name)
            return
        require(result["result"] == body["structuredContent"] == json.loads(body["content"][0]["text"]),
                "CLI/MCP discrepancy: " + name)
        return result["result"]


def read_scene(package):
    with package.open("rb") as f:
        _, base, table = index(f, package.stat().st_size)

        def resource(entry):
            if entry not in table:
                return {}
            offset, size = table[entry]
            f.seek(base + offset)
            return json.loads(take(f, size))

        scene = resource(SCENE)
        images = [o for o in scene["objects"] if
                  resource(resource(value(o, "image")).get("material"))]
        texts = [o for o in scene["objects"] if isinstance(value(o, "text"), str)]
        return scene, images, texts


def identical(a, b):
    length = a.stat().st_size
    require(b.stat().st_size == length, "different package lengths")
    with a.open("rb") as left, b.open("rb") as right:
        same_bytes(left, right, length)


def check_scene_bytes(original, saved, expected):
    # Recreate just the changed scalar tokens and insertions. Everything else,
    # including script source, unknown fields, numeric spelling and CRLF, must
    # be byte-identical. New fields may be appended in any order.
    actual = json.loads(saved)
    require(actual == expected, "unexpected changes in saved scene")
    text = original.decode()
    root = len(text) - len(text.lstrip("\ufeff \t\r\n"))
    objects, _ = member_span(text, root, "objects")
    patches = []
    for i, old in enumerate(json.loads(original)["objects"]):
        new = expected["objects"][i]
        if old == new:
            continue
        start, end = member_span(text, objects, i)
        for field in old:
            if old[field] == new[field]:
                continue
            a, b = member_span(text, start, field)
            if isinstance(old[field], dict):
                a, b = member_span(text, a, "value")
            patches.append((a, b, json.dumps(value(new, field), ensure_ascii=False)))
        added = {k: new[k] for k in actual["objects"][i] if k not in old}
        if added:
            pos = len(text[:end - 1].rstrip())
            patches.append((pos, pos, "," + json.dumps(added, separators=(",", ":"))[1:-1]))
    for a, b, literal in sorted(patches, reverse=True):
        text = text[:a] + literal + text[b:]
    require(saved == text.encode(), "scene bytes changed outside edited tokens")


def validate_output(source, saved, expected):
    with source.open("rb") as a, saved.open("rb") as b:
        va, ba, ea = index(a, source.stat().st_size)
        vb, bb, eb = index(b, saved.stat().st_size)
        require((va, ba, list(ea)) == (vb, bb, list(eb)), "changed index or order")
        for key, (pa, na) in ea.items():
            pb, nb = eb[key]
            b.seek(bb + pb)
            if key == SCENE:
                a.seek(ba + pa)
                check_scene_bytes(take(a, na), take(b, nb), expected)
            else:
                require(na == nb, "asset length changed")
                a.seek(ba + pa)
                same_bytes(a, b, na)
    return len(ea) - 1


def value(obj, field, default=None):
    v = obj.get(field, default)
    return v.get("value", default) if isinstance(v, dict) else v


def vector(obj, field):
    default = "1 1 1" if field == "scale" else "0 0 0"
    return tuple(map(float, value(obj, field, default).split()))


def ancestors(obj, lookup):
    while "parent" in obj:
        obj = lookup[obj["parent"]]
        yield obj


def canvas_xy(obj, lookup, height):
    # Independent forward transform of the anchor. Walking towards the root
    # applies the nearest parent's scale, then rotation, then translation.
    x, y, _ = vector(obj, "origin")
    for parent in ancestors(obj, lookup):
        px, py, _ = vector(parent, "origin")
        sx, sy, _ = vector(parent, "scale")
        angle = vector(parent, "angles")[2]
        c, s = math.cos(angle), math.sin(angle)
        x, y = px + c * sx * x - s * sy * y, py + s * sx * x + c * sy * y
    return x, height - y


def displayed(obj, lookup):
    return all(value(o, "visible", True) and value(o, "alpha", 1) > 0
               for o in (obj, *ancestors(obj, lookup)))


def parent_effects(obj, lookup):
    chain = list(ancestors(obj, lookup))
    rotated = any(vector(o, "angles")[2] != 0 for o in chain)
    scaled = any(vector(o, "scale")[:2] != (1, 1) for o in chain)
    return len(chain), rotated, scaled


def close(a, b, tolerance=1e-4):
    require(abs(a - b) < tolerance, "numeric mismatch")


def check_state(state, obj, lookup, height):
    require(state["selected"] and state["id"] == obj["id"], "unexpected layer selected")
    require(state["effectiveVisible"] == displayed(obj, lookup), "wrong inherited visibility")
    x, y, _ = vector(obj, "origin")
    sx, sy, _ = vector(obj, "scale")
    close(state["x"], x, TOLERANCE)
    close(state["y"], y, TOLERANCE)
    close(state["scaleX"], sx)
    close(state["scaleY"], sy)
    close(math.radians(state["rotation"]), vector(obj, "angles")[2])
    close(state["opacity"], value(obj, "alpha", 1))
    require(state["visible"] is value(obj, "visible", True), "wrong local visibility")
    if "text" in obj:
        require(state["text"] == value(obj, "text"), "wrong text")
    cx, cy = canvas_xy(obj, lookup, height)
    close(state["canvasX"], cx, TOLERANCE)
    close(state["canvasY"], cy, TOLERANCE)


def expect_field(obj, field, new_value):
    if isinstance(obj.get(field), dict):
        obj[field]["value"] = new_value
    else:
        obj[field] = new_value


def expect_vector(api, obj, field, target):
    # Accept Qt's formatting only after independently validating every component.
    raw = api("scene_get", id=obj["id"], path="/" + field)["value"]
    encoded = raw["value"] if isinstance(raw, dict) else raw
    values = tuple(map(float, encoded.split()))
    require(len(values) == len(target), "vector length changed")
    for actual, expected in zip(values, target):
        close(actual, expected)
    expect_field(obj, field, encoded)
    require(raw == obj[field], "changed vector binding")


def exercise_layers(api, images, texts, lookup, height, stats):
    # Edit the underlying document while the canvas has a selection.
    layer = next(o for o in images if "origin" in o)
    before = api("canvas_select", id=layer["id"])
    expected = copy.deepcopy(layer)
    x, y, z = vector(layer, "origin")
    origin = f"{x + 1.25} {y - .75} {z}"
    expect_field(expected, "origin", origin)
    api("scene_set", id=layer["id"], path="/origin", value=origin)
    check_state(api("canvas_state"), expected, lookup, height)
    require(not api("scene_undo")["dirty"] and api("canvas_state") == before,
            "property edit did not sync with canvas")
    stats.update(propertySync=1)

    for obj in images:
        state = api("canvas_select", id=obj["id"])
        check_state(state, obj, lookup, height)
        moved = api("canvas_drag", dx=DX, dy=DY)
        edited = copy.deepcopy(obj)
        expect_vector(api, edited, "origin", (moved["x"], moved["y"], vector(obj, "origin")[2]))
        check_state(moved, edited, lookup, height)
        x, y = canvas_xy(obj, lookup, height)
        close(moved["canvasX"], x + DX, TOLERANCE)
        close(moved["canvasY"], y + DY, TOLERANCE)
        require(not api("scene_undo")["dirty"] and api("canvas_state") == state,
                "one drag did not undo in one step")
        depth, rotated, scaled = parent_effects(obj, lookup)
        stats.update(drags=1, parentDrags=bool(depth), transformedParentDrags=rotated or scaled,
                     rotatedParentDrags=rotated, nestedDrags=depth >= 2)
    for obj in texts:
        state = api("canvas_select", id=obj["id"])
        check_state(state, obj, lookup, height)
        require(api("canvas_text", text=TEXT)["text"] == TEXT, "text edit failed")
        edited = copy.deepcopy(obj)
        expect_field(edited, "text", TEXT)
        require(api("scene_get", id=obj["id"], path="/text")["value"] == edited["text"],
                "changed text binding")
        require(not api("scene_undo")["dirty"] and api("canvas_state") == state,
                "text undo failed")
        stats.update(textEdits=1, boundTexts=isinstance(obj["text"], dict))



def preview(api, width, height):
    result = api("scene_preview", metadataOnly=True, maxEdge=512)
    require(result["failed"] == 0, "preview resource error")
    require((result["width"], result["height"]) == (width, height), "canvas size")
    require(max(result["renderWidth"], result["renderHeight"]) == 512, "preview size")
    return result["rgbaSha256"]


def check_selection(api, lookup, width, height):
    require(api("canvas_state") == {"selected": False}, "unexpected initial selection")
    for x, y in ((.5, .5), (.3, .3), (.7, .7), (.3, .7), (.7, .3)):
        hit = api("canvas_select", x=x * width, y=y * height)
        if hit.get("selected"):
            break
    require(hit.get("selected") and hit == api("canvas_state"), "no visible layer picked")
    picked = lookup[hit["id"]]
    check_state(hit, picked, lookup, height)
    require(displayed(picked, lookup), "picked a hidden layer")
    require(api("canvas_select") == {"selected": False}, "deselect failed")
    api("canvas_drag", dx=DX, dy=DY, fail=True)
    require(api("scene_status")["undoCount"] == 0, "selection changed history")
    return picked


def edit(api, command, **args):
    # Each gesture must be a single undo step even for multi-field transforms.
    before = api("canvas_state")
    count = api("scene_status")["undoCount"]
    result = api(command, **args)
    require(before != result and api("canvas_state") == result, command + " did not update selection")
    undo = api("scene_undo")
    require(undo["undoCount"] == count and undo["redoCount"] == 1 and api("canvas_state") == before,
            command + " undo failed")
    redo = api("scene_redo")
    require(redo["undoCount"] == count + 1 and redo["dirty"] and api("canvas_state") == result,
            command + " redo failed")
    return result


def area(obj):
    w, h = map(float, value(obj, "size").split())
    return abs(w * h * math.prod(vector(obj, "scale")[:2]))


def edit_and_save(api, package, initial, scene, images, texts, stats):
    lookup = {o["id"]: o for o in scene["objects"]}
    projection = scene["general"]["orthogonalprojection"]
    width, height = projection["width"], projection["height"]
    original = preview(api, width, height)
    picked = check_selection(api, lookup, width, height)
    bindings = api("scene_bindings")["bindings"]
    exercise_layers(api, images, texts, lookup, height, stats)
    api("scene_save", output="reverted.pkg")
    for folder in (api.cli_root, api.mcp_root):
        identical(package, folder / "reverted.pkg")

    # The parsed objects become the expected edited document only here.
    def priority(obj):
        depth, rotated, scaled = parent_effects(obj, lookup)
        return depth > 0, rotated, scaled, displayed(obj, lookup), depth, area(obj)

    obj = max(images, key=priority)
    changed = {obj["id"]}
    start = api("canvas_select", id=obj["id"])
    status = api("scene_status")
    api("canvas_opacity", opacity=1.5, fail=True)
    api("canvas_transform", x=2, scaleX="invalid", fail=True)
    api("canvas_text", text=TEXT, fail=True)
    require(api("canvas_state") == start and api("scene_status") == status,
            "invalid edits changed the document")

    moved = edit(api, "canvas_drag", dx=DX, dy=DY)
    expect_vector(api, obj, "origin", (moved["x"], moved["y"], vector(obj, "origin")[2]))
    close(moved["canvasX"], start["canvasX"] + DX, TOLERANCE)
    close(moved["canvasY"], start["canvasY"] + DY, TOLERANCE)
    transformed = edit(api, "canvas_transform", x=moved["x"], y=moved["y"],
                       scaleX=1.125, scaleY=.875, rotation=17.5)
    expect_vector(api, obj, "scale", (1.125, .875, vector(obj, "scale")[2]))
    expect_vector(api, obj, "angles", (*vector(obj, "angles")[:2], math.radians(17.5)))
    check_state(transformed, obj, lookup, height)

    expect_field(obj, "visible", not start["visible"])
    check_state(edit(api, "canvas_visible", visible=not start["visible"]), obj, lookup, height)
    opacity = .375 if start["opacity"] != .375 else .625
    expect_field(obj, "alpha", opacity)
    check_state(edit(api, "canvas_opacity", opacity=opacity), obj, lookup, height)
    if texts:
        text = max(texts, key=lambda o: (displayed(o, lookup), isinstance(o["text"], dict)))
        api("canvas_select", id=text["id"])
        changed.add(text["id"])
        expect_field(text, "text", TEXT)
        check_state(edit(api, "canvas_text", text=TEXT), text, lookup, height)

    digest = preview(api, width, height)
    # Some child layers are masked, off-screen, or hidden by their parent. Try
    # the picked layer first as even a built-in solid can cover the full canvas.
    for other in [picked, *sorted(images, key=area, reverse=True)]:
        if digest != original:
            break
        if other["id"] in changed or not displayed(other, lookup):
            continue
        api("canvas_select", id=other["id"])
        changed.add(other["id"])
        opacity = .25 if value(other, "alpha", 1) > .5 else .875
        expect_field(other, "alpha", opacity)
        check_state(edit(api, "canvas_opacity", opacity=opacity), other, lookup, height)
        digest = preview(api, width, height)
        stats.update(extraOpacityEdits=1)
    require(digest != original, "edits did not change rendered pixels")

    api("scene_close", fail=True)
    history = api("scene_status")["undoCount"]
    require(not api("scene_save", output="edited.pkg")["dirty"], "dirty after save")
    api("scene_close")
    saved = api.cli_root / "edited.pkg"
    identical(saved, api.mcp_root / saved.name)
    resources = validate_output(package, saved, scene)
    reopened = api("scene_open", input=saved.name, project=str(package.with_name("project.json")))
    require(initial == reopened, "inconsistent reopened document")
    require(api("canvas_state") == {"selected": False}, "stale selection after reopening")
    for key in sorted(changed):
        check_state(api("canvas_select", id=key), lookup[key], lookup, height)
    for binding in bindings:
        key = binding.get("id")
        field = binding["path"].removeprefix("/")
        if key in changed and field in {"origin", "angles", "scale", "visible", "alpha", "text"}:
            binding["value"] = value(lookup[key], field)
    require(api("scene_bindings")["bindings"] == bindings, "reopened bindings differ")
    require(preview(api, width, height) == digest, "reopened pixels differ")
    api("scene_close")
    stats.update(savedParentedLayers=int("parent" in obj), textScenes=int(bool(texts)),
                 unchangedAssetEntries=resources, bindings=len(bindings), undoRedoEdits=history,
                 pickVerified=1, undoBytesIdentical=1, savedReopened=1, pixelsChanged=1,
                 pixelsReopened=1, cliMcpEqual=1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("--exe", type=Path, default=ROOT / "build/phase4/wpe-tools.exe")
    parser.add_argument("--report", type=Path, help="write the anonymous JSON report")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    samples = args.samples.resolve(strict=True)
    if args.report:
        require(args.report.suffix == ".json" and not args.report.resolve().is_relative_to(samples),
                "write the report to a JSON file outside the sample directory")
    packages = sorted(samples.rglob("scene.pkg"))
    baseline = json.loads((ROOT / "docs/sample-summary.json").read_bytes())["packages"]
    require(len(packages) == len(baseline), "expected the phase 1 sample set")
    scratch = (ROOT / "build/canvas-validation").resolve()
    require(scratch.is_relative_to(ROOT), "unexpected scratch root")
    scratch.mkdir(parents=True, exist_ok=True)
    if os.name == "nt":
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(0x8003)

    rows, totals = [], Counter()
    for package, ref in zip(packages, baseline):
        print(ref["sample"], end=" ", flush=True)
        before = package.stat()
        metadata = package.with_name("project.json")
        project = metadata.read_bytes()
        require(before.st_size == ref["bytes"], "changed sample")
        scene, images, texts = read_scene(package)
        require(len(images) == ref["direct_layers"], "image count mismatch")
        stats = Counter(extraOpacityEdits=0)
        with ExitStack() as stack:
            work = stack.enter_context(tempfile.TemporaryDirectory(dir=scratch))
            api = Pair(stack, exe, Path(work), samples)
            initial = api("scene_open", input=str(package))
            edit_and_save(api, package, initial, scene, images, texts, stats)
        require(package.stat().st_mtime_ns == before.st_mtime_ns and metadata.read_bytes() == project,
                "source changed")
        rows.append(dict(sample=ref["sample"], drags=stats["drags"], parentDrags=stats["parentDrags"],
                         textEdits=stats["textEdits"], boundTexts=stats["boundTexts"],
                         undoRedoEdits=stats["undoRedoEdits"], extraOpacityEdits=stats["extraOpacityEdits"]))
        totals.update(stats)
        print("OK", flush=True)
    summary = dict(samples=len(rows), previewMaxEdge=512, pixelTolerance=TOLERANCE,
                   totals=totals, packages=rows)
    print(json.dumps(totals))
    if args.report:
        args.report.write_bytes((json.dumps(summary, indent=2) + "\n").encode())


if __name__ == "__main__":
    main()
