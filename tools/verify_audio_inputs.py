# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check an external spectrum sampler on a synthetic, silent native scene.

Uses only the pre-reviewed local shader pair and a generated RGBA data image.
No sound output, spectrum recording, or changes to the original workspace.
"""
import argparse
from contextlib import ExitStack
import ctypes
from hashlib import sha256
from itertools import product
import json
import math
import os
from pathlib import Path
import tempfile

from PIL import Image

from probe_structure import index, take
from verify_audio_pixels import variants, swap_pair
from verify_component_pixels import capture
from verify_live import Session, read_scene, require


def pattern(bands, variant):
    data = Image.new("RGBA", (bands, 4))
    values = [0, 32, 64, 96, 128, 160, 192, 224, 255, 160, 16, 240, 48, 128, 255, 0]
    for x in range(bands):
        level = values[(x + 5 * (x // 16)) % 16]
        if variant == "all":
            rgba = (level,) * 4
        elif variant == "single":
            rgba = tuple(level if c == x % 4 else 0 for c in range(4))
        else:
            rgba = (0,) * 4
        for y in range(data.height):
            data.putpixel((x, y), rgba)
    return data


def reference_scene(api, assets, name):
    # Build a separate control using the existing image importer and an
    # explicit slot in an ordinary loose project. It predates the new
    # effect_audio_source path and it does not set the optional helper flag.
    folder = name + "-reference"
    imported = api("image_import", path="signal.png")
    api("canvas_visible", id=imported["id"], visible=False)
    api("project_export", output=folder, format="loose", preview=False)
    root = api.root / folder
    path = root / "scene.json"
    scene = json.loads(path.read_bytes())
    original = scene["objects"][0]["effects"][0]["passes"][0]
    require(len(scene["objects"]) == 3 and len(original.get("textures", [])) == 0, "unexpected control scene")
    image = imported["texture"]
    require((root / image).is_file() and image in json.loads((root / "wpe-package.json").read_bytes())["entries"],
            "missing indexed control image")
    original["textures"] = [None, image[10:-4]]
    original["combos"]["SOURCE"] = 0
    require("HasExternalAudioBuffer" not in original["combos"], "expected unset flag")
    path.write_text(json.dumps(scene, ensure_ascii=False), encoding="utf-8")
    api("scene_open", input=folder + "/project.json", discard=True)
    info = api("effect_stack", id=scene["objects"][0]["id"])["effects"][0]["passes"][0]["audioInput"]
    require(info["entry"] == image and info["mode"] == "external", "control sampler mismatch")
    counts = api("asset_check", root=str(assets))["counts"]
    require(not counts["blocked"] and not counts["missing"], "control has unresolved assets")
    return folder + "/project.json"


def prepare(api, assets, pair, bands, shape, variant, clip):
    name = f"signal-{bands}-{shape}-{variant}-{clip}"
    api("scene_new", title="Signal checker", width=640, height=360, background="#000000", discard=True)
    bars = api("component_add", root=str(assets), name="audio-bars")["id"]
    api("canvas_transform", id=bars, x=320, y=180)
    swatch = api("solid_create", color="#ffffff", width=20, height=20)["id"]
    api("canvas_transform", id=swatch, x=16, y=344)
    swap_pair(api, name, pair)
    options = dict(RESOLUTION=bands, SHAPE=shape, ANTIALIAS=0, CLIP_LOW=clip, CLIP_HIGH=0,
                   BAR_STYLE=0, HOLLOW=0, SEGMENT=0, HID_BTM=0, V_REMAPPING=0)
    values = {"Bar Count": bands, "Bar Spacing": .1, "Lower/Upper Bar Bounds": "0 1"}
    api("effect_update", id=bars, index=0, parameters=values, combos=options)
    source = pattern(bands, variant)
    source.save(api.root / "signal.png")
    clean = name + "-base"
    api("project_export", output=clean, format="packed", preview=False)
    reference = reference_scene(api, assets, name)
    api("scene_open", input=clean + "/project.json", discard=True)

    def stack():
        return api("effect_stack", id=bars)

    def info():
        return stack()["effects"][0]["passes"][0]["audioInput"]

    def edit(mode, **kw):
        return api("effect_audio_source", id=bars, index=0, mode=mode, **kw)

    before = stack()
    require(info()["binding"] == "unassigned" and info()["editable"], "unexpected initial input")
    old = api("scene_status")["undoCount"]
    require(edit("external", path="signal.png")["changed"], "no import")
    require(api("scene_status")["undoCount"] == old + 1, "non-atomic import")
    bound, configured = info(), stack()
    entry = bound["entry"]
    require(bound["binding"] == "project" and bound["mode"] == "external" and
            entry in configured["audioTextures"] and bound["explicitFlag"] == 1, "missing binding")
    require(not edit("external", path="signal.png")["changed"], "duplicate import")
    api("scene_undo")
    require(stack() == before, "undo did not remove the new TEX")
    api("scene_redo")
    require(stack() == configured, "redo did not restore TEX and settings")
    edit("internal")
    require(info()["mode"] == "internal" and info()["entry"] == entry, "lost dormant texture")
    edit("external")
    require(stack() == configured, "reusing dormant texture changed the input")
    edit("clear")
    require(info()["binding"] == "unassigned" and entry in stack()["audioTextures"], "destructive clear")
    edit("external", texture=entry)
    require(stack() == configured, "project TEX assignment")
    api("project_export", output=name, format="packed", preview=False)
    pkg = api.root / name / "scene.pkg"
    with pkg.open("rb") as stream:
        _, base, table = index(stream, pkg.stat().st_size)
        require(entry in table, "missing external TEX in export")
        for ext, blob in pair.items():
            pos, size = table["shaders/wpe/Simple_Audio_Bars." + ext]
            stream.seek(base + pos)
            require(take(stream, size) == blob, "shader bytes changed")
    scene = read_scene(pkg)[0]
    require(len(scene["objects"]) == 2, "a data image must not add a layer")
    shader = scene["objects"][0]["effects"][0]["passes"][0]
    require(shader["textures"] == [None, bound["texture"]] and shader["combos"]["SOURCE"] == 0,
            "source not wired to slot 1")
    api("scene_open", input=name + "/project.json", discard=True)
    require(not api("scene_status")["dirty"] and stack() == configured, "changed on reopen")
    counts = api("asset_check", root=str(assets))["counts"]
    require(not counts["blocked"] and not counts["missing"], "unresolved dependency")
    consumers = api("audio_list", root=str(assets))["consumers"]
    require(len(consumers) == 1 and consumers[0]["audioInput"] == bound and
            consumers[0]["state"] == "external-bound", "wrong F11 consumer")
    return source, reference, dict(pkg=sha256(pkg.read_bytes()).hexdigest(), binding=bound, counts=counts)


def check_native(api, data, shape, frames, clip):
    # Measure binary coverage in the actual native output. These arrays only
    # classify samples. Nothing from this code supplies pixels to the player.
    import numpy as np
    levels = np.asarray(data)[0].mean(axis=1) / 255.0
    n = len(levels)
    yy, xx = np.mgrid[:300, :600] + .5
    if not shape:
        along, height = xx/600, 1 - yy/300
    else:
        x, y = xx/300 - 1, yy/150 - 1
        along = (np.arctan2(y, x) + math.pi) / (2 * math.pi)
        radius = np.hypot(x, y)
        height = radius if shape == 4 else 1 - radius
    bins = np.floor(along * n).astype(int)
    inset = .45 - abs(along * n - bins - .5)
    level = levels[bins]
    # The outer arrangement measures inwards from r=1. Without lower
    # clipping the shader can also light points *outside* the ellipse.
    expected = (inset >= 0) & (height <= level)
    if clip:
        expected &= height > 0
    # Count every differing pixel. Classify edge cases in physical pixels,
    # including the distance to a slot edge on the 2:1 elliptical display.
    if shape:
        turn = np.where(along * n - bins > .5, inset, -inset) / n
        angle = (along + turn) * (2 * math.pi) - math.pi
        sn, cs = np.sin(angle), np.cos(angle)
        side = abs(x * sn - y * cs) / np.hypot(sn / 300, cs / 150)
        unit = radius / np.hypot(x / 300, y / 150)
    else:
        side, unit = abs(inset) * 600 / n, 300
    distance = np.minimum(side, abs(height - level) * unit)
    if clip:
        distance = np.minimum(distance, abs(height) * unit)
    # A 2x2 group spanning different sectors has a discontinuous sampling
    # coordinate. Track such pixels separately without assuming any specific
    # player, filtering, or shader derivative implementation.
    mixed = (np.ptp(bins.reshape(150, 2, 300, 2), axis=(1, 3)) > 0).repeat(2, axis=0).repeat(2, axis=1)
    samples = []
    try:
        api("native_start", width=640, height=360)
        for _ in range(frames + 16):
            image = capture(api)
            require(image.size == (640, 360), "wrong frame dimensions")
            if image.getpixel((16, 16))[0] < 240:
                continue
            pixels = np.asarray(image)[30:330, 20:620, :3]
            observed = pixels[:, :, 0] >= 128
            changed = observed != expected
            item = dict(rgb=sha256(image.tobytes()).hexdigest(), mixed=int((changed & mixed).sum()),
                        unexplained=int((changed & ~mixed & (distance > .25)).sum()),
                        mismatches=int(changed.sum()), interior=int((changed & (distance > .25)).sum()),
                        furthestError=float(distance[changed].max(initial=0)),
                        outside=int((observed & (height < 0)).sum()),
                        lit=int(observed.sum()), expected=int(expected.sum()),
                        colorMismatch=int((pixels.max(axis=2) != pixels.min(axis=2)).sum()))
            if not shape:
                centers = np.floor((np.arange(n) + .5) * 600/n).astype(int)
                measured = observed[:, centers].sum(axis=0)
                item.update(heights=measured.tolist(), maxHeightError=float(abs(measured-levels*300).max()))
            samples.append(item)
            if len(samples) == frames:
                break
    finally:
        api("native_stop")
    require(len(samples) == frames, "missing steady native control")
    return dict(frames=frames, width=600, height=300, maxMismatch=max(s["mismatches"] for s in samples),
                maxInterior=max(s["interior"] for s in samples),
                maxUnexplained=max(s["unexplained"] for s in samples),
                maxColorMismatch=max(s["colorMismatch"] for s in samples),
                unique=len({json.dumps(s) for s in samples}), sample=samples[-1])


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    pair = dict(variants(args.source))["8993311e"]
    report = []
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        root = Path(folder)
        for flag in [False, True]:
            key = "mcp" if flag else "cli"
            api = Session(stack, args.exe.resolve(), args.player.resolve() if args.player else None,
                          args.assets.resolve(), root/key, flag)
            for bands, shape, variant, clip in product(args.bands, args.shapes, args.patterns, [0, 1]):
                if clip and shape != 5:
                    continue
                source, reference, result = prepare(api, args.assets.resolve(), pair, bands, shape, variant, clip)
                row = dict(interface=key, bands=bands, shape=shape, pattern=variant, clip=clip, result=result)
                if args.player:
                    row["native"] = check_native(api, source, shape, args.frames, clip)
                    api("scene_open", input=reference, discard=True)
                    row["control"] = check_native(api, source, shape, args.frames, clip)
                    row["sameNativeRGB"] = row["control"]["sample"]["rgb"] == row["native"]["sample"]["rgb"]
                report.append(row)
                print(key, bands, shape, variant, clip, row.get("native", {}).get("maxMismatch", "ok"), flush=True)
        half = len(report)//2
        require([r["result"] for r in report[:half]] == [r["result"] for r in report[half:]],
                "CLI and MCP results differ")
        if args.player:
            require([r["native"]["sample"]["rgb"] for r in report[:half]] ==
                    [r["native"]["sample"]["rgb"] for r in report[half:]], "transport changed rendered RGB")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bands", type=int, choices=[16, 32, 64], nargs="+", default=[16, 32, 64])
    parser.add_argument("--shapes", type=int, choices=[0, 4, 5], nargs="+", default=[0, 4, 5])
    parser.add_argument("--patterns", choices=["all", "single", "zero"], nargs="+", default=["all", "single", "zero"])
    parser.add_argument("--frames", type=int, choices=range(1, 121), default=8)
    parser.add_argument("--player", type=Path)
    for option in ["exe", "assets", "source", "report"]:
        parser.add_argument("--" + option, type=Path, required=True)
    args = parser.parse_args()
    rows = run(args)
    args.report.write_text(json.dumps(rows, indent=2) + "\n", encoding="utf-8")
    if args.player:
        require(all(r["sameNativeRGB"] and r["control"]["unique"] == 1 for r in rows),
                "native RGB differs from independent control")
        require(all(r["native"]["maxUnexplained"] == 0 and r["native"]["unique"] == 1 and
                    r["native"]["maxColorMismatch"] == 0 and r["native"]["sample"].get("maxHeightError", 0) <= .5
                    for r in rows), "native signal coverage did not match, inspect report")
