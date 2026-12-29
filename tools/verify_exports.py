"""Verify independent packed and loose project exports via desktop CLI and stdio MCP."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from hashlib import sha256
import json
import math
import os
from pathlib import Path
import tempfile

from PIL import Image

from probe_structure import SCENE, index, require, same_bytes
from verify_canvas import (ROOT, Pair, TOLERANCE, area, check_state, close, displayed,
                           expect_vector, identical, read_scene, validate_output, vector)

KEEP = ("general", "version", "contentrating", "ratingsex", "ratingviolence", "tags")
PROJECT = "project.json"
MANIFEST = "wpe-package.json"
COVER = "preview.png"
PACKAGE = "scene.pkg"
SHIFT = 30
EDGE = 512


def snapshot(api):
    return api("scene_status"), api("canvas_state")


def check_rejection(api, output, *, mcp_only=False):
    # The CLI is unrestricted. Exercise traversal only against the MCP sandbox,
    # with a target in this test's temporary directory, never the sample root.
    before = snapshot(api)
    request = dict(name="project_export", arguments=dict(output=output, preview=False))
    failure = api.rpc("tools/call", **request)
    require(failure["isError"] and failure["content"][0]["text"], "MCP accepted unsafe export")
    if not mcp_only:
        api.send(api.cli, request)
        error = json.loads(api.cli.stdout.readline()).get("error")
        require(error, "CLI accepted unsafe export")

        def normalize(message, root):
            # CLI keeps the requested relative path, MCP resolves against --root.
            return message.replace("\\", "/").replace(root.as_posix() + "/", "")

        require(normalize(error, api.cli_root) == normalize(failure["content"][0]["text"], api.mcp_root),
                "inconsistent export rejection")
    require(snapshot(api) == before, "rejected export changed selection or history")


def export(api, output, count, **options):
    before = snapshot(api)
    result = api("project_export", output=output, **options)
    fmt = options.get("format", "packed")
    title = options.get("title", Path(output).name)
    require(result == dict(output=output, format=fmt, title=title, files=count,
                           preview=options.get("preview", True), project=PROJECT,
                           entry=PACKAGE if fmt == "packed" else SCENE), "wrong export summary")
    require(snapshot(api) == before, "export changed selection or history")


def read_pixels(path, meta):
    with Image.open(path) as image:
        require(image.format == "PNG" and image.size == (meta["renderWidth"], meta["renderHeight"]),
                "incorrect preview type or dimensions")
        rgba = image.convert("RGBA").tobytes()
    require(sha256(rgba).hexdigest() == meta["rgbaSha256"], "incorrect preview pixels")
    return rgba


def preview(api, output=None):
    options = dict(output=output) if output else dict(metadataOnly=True)
    meta = api("scene_preview", maxEdge=EDGE, **options)
    require(meta["failed"] == 0 and max(meta["renderWidth"], meta["renderHeight"]) == EDGE,
            "preview rendering failed")
    if output:
        identical(api.cli_root / output, api.mcp_root / output)
    return meta


def move_visible_layer(api, scene, images):
    original = preview(api, "original.png")
    before = read_pixels(api.cli_root / "original.png", original)
    w, h = original["width"], original["height"]
    lookup = {o["id"]: o for o in scene["objects"]}
    # Prefer a large, visible root with an unbound position. A solid layer may
    # cover those images, in which case try the actual hit at the scene centre.
    def rank(obj):
        return "parent" not in obj and isinstance(obj.get("origin"), str), area(obj)

    ordered = [(o, SHIFT) for o in sorted(images, key=rank, reverse=True) if displayed(o, lookup)]
    hit = api("canvas_select", x=w / 2, y=h / 2)
    if hit["selected"]:
        top = lookup[hit["id"]]
        if top != ordered[0][0]:
            ordered.insert(1, (top, SHIFT))
        # An oversized solid can hide every edit behind it even after moving
        # 30 px. Reveal a strip of the scene by bringing its left edge in view.
        margin = math.ceil(-min(point[0] for point in hit["corners"]))
        if margin > 0:
            ordered.insert(2, (top, SHIFT + margin))
    for obj, shift in ordered:
        start = api("canvas_select", id=obj["id"])
        check_state(start, obj, lookup, h)
        moved = api("canvas_drag", dx=shift, dy=0)
        close(moved["canvasX"], start["canvasX"] + shift, TOLERANCE)
        close(moved["canvasY"], start["canvasY"], TOLERANCE)
        if preview(api)["rgbaSha256"] != original["rgbaSha256"]:
            break
        require(not api("scene_undo")["dirty"], "could not undo covered image edit")
    else:
        raise ValueError("no visible movement")
    expect_vector(api, obj, "origin", (moved["x"], moved["y"], vector(obj, "origin")[2]))
    check_state(moved, obj, lookup, h)
    edited = preview(api, "edited.png")
    after = read_pixels(api.cli_root / "edited.png", edited)
    require(len(before) == len(after), "scene dimensions changed")
    changed = sum(a != b for a, b in zip(memoryview(before).cast("I"), memoryview(after).cast("I")))
    require(changed > 0, "edited preview unchanged")
    kind = "localImage" if obj in images else "text" if "text" in obj else "otherImage"
    return start, moved, edited, dict(editedLayer=obj["id"], layerType=kind, dx=shift,
                                      changedPixels=changed, previewPixels=len(after) // 4)


def check_files(api, folder, metadata, expected_names, cover=None):
    cli, mcp = api.cli_root / folder, api.mcp_root / folder
    names = set(expected_names) | {PROJECT}
    if cover:
        names.add(COVER)
    for project in (cli, mcp):
        files = {p.relative_to(project).as_posix() for p in project.rglob("*") if p.is_file()}
        require(files == names, "missing or extra project files")
    for name in names:
        identical(cli / name, mcp / name)
    data = json.loads((cli / PROJECT).read_bytes())
    require(data == metadata, "metadata changed or publication identity retained")
    if cover:
        identical(cli / COVER, api.cli_root / "edited.png")
        read_pixels(cli / COVER, cover)


def check_loose(archive, project, version, names):
    manifest = json.loads((project / MANIFEST).read_bytes())
    require(manifest == dict(format="wpe-scene-1", version=version, entries=names),
            "loose version, order or format mismatch")
    with archive.open("rb") as f:
        _, base, index_entries = index(f, archive.stat().st_size)
        for key, (offset, size) in index_entries.items():
            path = project / key
            require(path.stat().st_size == size, "loose asset length mismatch")
            f.seek(base + offset)
            with path.open("rb") as loose:
                same_bytes(f, loose, size)


def reopen(api, name, initial, moved, bindings, controls, digest, repack=False):
    require(api("scene_open", input=name) == initial, "incorrect reopened status")
    require(api("canvas_state") == {"selected": False}, "stale selection")
    require(api("scene_controls")["controls"] == controls, "project controls changed")
    require(api("scene_bindings")["bindings"] == bindings, "bindings changed")
    require(api("canvas_select", id=moved["id"]) == moved, "saved position changed")
    require(preview(api)["rgbaSha256"] == digest, "reopened pixels changed")
    # Prove that these are editable documents with a fresh undo stack.
    shifted = api("canvas_drag", dx=-SHIFT, dy=0)
    close(shifted["canvasX"], moved["canvasX"] - SHIFT, TOLERANCE)
    require(not api("scene_undo")["dirty"] and api("canvas_state") == moved, "reopened undo failed")
    if name in ("packed", "loose"):
        check_rejection(api, name + "/nested")
        for root in (api.cli_root, api.mcp_root):
            require(not (root / name / "nested").exists(), "exported inside input project")
    if repack:
        api("scene_save", output="repacked.pkg")
        for root in (api.cli_root, api.mcp_root):
            identical(root / "repacked.pkg", root / "packed" / PACKAGE)
    api("scene_close")



def verify_one(api, package, ref):
    sample = ref["sample"]
    with package.open("rb") as f:
        version, _, table = index(f, package.stat().st_size)
    names = list(table)
    metadata = json.loads(package.with_name(PROJECT).read_bytes())
    kept = {key: metadata[key] for key in KEEP if key in metadata}
    kept.update(type="scene", file=SCENE)
    controls = metadata["general"]["properties"]
    scene, images, _ = read_scene(package)
    initial = api("scene_open", input=str(package))
    require(initial["hasProject"] and not initial["dirty"], "expected clean project")
    require(len(names) == ref["entries"] and version == ref["pkg"], "source package changed")

    # A clean export should roundtrip byte-for-byte, use the directory title,
    # and omit both the preview key and image when requested.
    export(api, "baseline", len(names), preview=False)
    check_files(api, "baseline", dict(kept, title="baseline"), [PACKAGE])
    identical(package, api.cli_root / "baseline" / PACKAGE)

    start, moved, cover, row = move_visible_layer(api, scene, images)
    bindings = api("scene_bindings")["bindings"]
    # Leave one undo and one redo available to detect history reset on export.
    api("canvas_drag", dx=0, dy=9)
    history = api("scene_undo")
    require(history["dirty"] and history["undoCount"] == history["redoCount"] == 1
            and api("canvas_state") == moved, "missing history before export")
    check_rejection(api, "../outside", mcp_only=True)
    require(not (api.mcp_root.parent / "outside").exists(), "MCP wrote outside root")
    api("project_export", output="bad-format", format="invalid", fail=True)
    require(snapshot(api) == (history, moved), "invalid format changed editor state")
    for fmt in ("packed", "loose"):
        title = f"WPE {sample} {fmt}"
        export(api, fmt, len(names), format=fmt, title=title)
        check_rejection(api, fmt)
        expected = [PACKAGE] if fmt == "packed" else [MANIFEST, *names]
        check_files(api, fmt, dict(kept, title=title, preview=COVER), expected, cover)
    packed = api.cli_root / "packed" / PACKAGE
    assets = validate_output(package, packed, scene)
    check_loose(packed, api.cli_root / "loose", version, names)
    for root in (api.cli_root, api.mcp_root):
        require({p.name for p in root.iterdir()} ==
                {"baseline", "packed", "loose", "original.png", "edited.png"},
                "partial or unexpected files left by export")

    api("scene_redo")
    close(api("canvas_state")["canvasY"], moved["canvasY"] + 9, TOLERANCE)
    api("scene_undo")
    require(api("canvas_state") == moved, "redo history changed on export")
    require(not api("scene_undo")["dirty"] and api("canvas_state") == start,
            "undo history changed on export")
    api("scene_redo")
    require(api("canvas_state") == moved, "exported edit did not redo")
    require(not api("scene_save", output="standalone.pkg")["dirty"], "save was not marked clean")
    for root in (api.cli_root, api.mcp_root):
        identical(packed, root / "standalone.pkg")
    api("scene_close")

    for fmt in ("packed", "loose"):
        for name in (fmt, fmt + "/" + PROJECT):
            reopen(api, name, initial, moved, bindings, controls, cover["rgbaSha256"],
                   repack=name == "loose/" + PROJECT)
    return dict(sample=sample, **row, files=len(names), unchangedAssets=assets,
                controls=len(controls), bindings=len(bindings))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("--exe", type=Path, default=ROOT / "build/phase5/wpe-tools.exe")
    parser.add_argument("--report", type=Path, help="anonymous JSON report outside the samples")
    parser.add_argument("--retain", type=Path, help="new directory for edited CLI projects only")
    parser.add_argument("--jobs", type=int, choices=range(1, 5), default=1,
                        help="sample pairs to check concurrently, each with its own CLI/MCP roots")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    samples = args.samples.resolve(strict=True)
    baseline = json.loads((ROOT / "docs/sample-summary.json").read_bytes())["packages"]
    packages = sorted(samples.rglob(PACKAGE))
    require(len(packages) == len(baseline), "expected the phase 1 samples")
    if args.report:
        require(args.report.suffix == ".json" and not args.report.resolve().is_relative_to(samples),
                "write the report outside the sample directory")
    if args.retain:
        require(not os.path.lexists(args.retain) and args.retain.parent.is_dir(),
                "retain needs a new directory under an existing parent")
        scratch = args.retain.parent.resolve()
    else:
        scratch = (ROOT / "build/export-validation").resolve()
        require(scratch.is_relative_to(ROOT), "unexpected scratch root")
    require(not scratch.is_relative_to(samples), "write projects outside the sample directory")
    scratch.mkdir(parents=True, exist_ok=True)
    if os.name == "nt":
        import ctypes
        ctypes.windll.kernel32.SetErrorMode(0x8003)

    rows, totals = [], Counter()
    with tempfile.TemporaryDirectory(dir=scratch) as staging:
        retained = Path(staging) / "verified"
        def run(pkg, ref):
            sample = ref["sample"]
            print(sample, "checking", flush=True)
            before = pkg.stat()
            original = pkg.with_name(PROJECT).read_bytes()
            require(before.st_size == ref["bytes"], "sample size mismatch")
            with tempfile.TemporaryDirectory(dir=staging) as work:
                with ExitStack() as stack:
                    api = Pair(stack, exe, Path(work), samples)
                    names = {t["name"] for t in api.rpc("tools/list")["tools"]}
                    require("project_export" in names, "project_export not advertised")
                    row = verify_one(api, pkg, ref)
                require(pkg.stat().st_mtime_ns == before.st_mtime_ns and
                        pkg.with_name(PROJECT).read_bytes() == original, "source changed")
                if args.retain:
                    target = retained / sample
                    target.mkdir(parents=True)
                    for fmt in ("packed", "loose"):
                        (api.cli_root / fmt).rename(target / fmt)
            print(sample, "OK", flush=True)
            return row

        require(all(ref["sample"] == f"S{i:02}" for i, ref in enumerate(baseline, 1)),
                "unexpected sample identifier")
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            rows = list(pool.map(run, packages, baseline))
        for row in rows:
            totals.update({k: row[k] for k in ("files", "unchangedAssets", "controls", "bindings")})
            totals.update(uneditedIdentical=1, packed=1, loose=1, standaloneIdentical=1,
                          looseRepackedIdentical=1, previewPixelsVerified=2, projectReopens=4,
                          overwriteRejected=2, nestedRejected=2, invalidFormatRejected=1, mcpEscapeRejected=1,
                          historyPreserved=1, cliMcpEqual=1)
        if args.retain:
            retained.rename(args.retain)
    report = dict(samples=len(rows), defaultDx=SHIFT, dy=0, previewMaxEdge=EDGE,
                  totals=totals, packages=rows)
    print(json.dumps(totals))
    if args.report:
        args.report.write_bytes((json.dumps(report, indent=2) + "\n").encode())


if __name__ == "__main__":
    main()
