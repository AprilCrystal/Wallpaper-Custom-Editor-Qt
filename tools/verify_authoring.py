"""Exercise phase 7 with the same PNG and native templates via CLI and MCP."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
from hashlib import sha256
import json
from pathlib import Path
from tempfile import TemporaryDirectory
from PIL import Image

from probe_structure import index, require, same_bytes, take
from verify_canvas import Pair, identical


def members(stream, path):
    version, base, table = index(stream, path.stat().st_size)

    def read(name):
        offset, size = table[name]
        stream.seek(base + offset)
        return take(stream, size)

    return version, base, table, read


def components(assets, name):
    source = assets / "effects" / name
    definition = (source / "effect.json").read_bytes()
    deps = json.loads(definition)["dependencies"]
    require(set(deps) == {f"materials/effects/{name}.json", f"shaders/effects/{name}.vert",
                          f"shaders/effects/{name}.frag"}, "unexpected dependencies")
    return {f"effects/{name}/effect.json": definition, **{dep: (source / dep).read_bytes() for dep in deps}}


def check_package(original, saved, layer, files):
    with original.open("rb") as a, saved.open("rb") as b:
        va, ba, ta, source = members(a, original)
        vb, bb, tb, result = members(b, saved)
        require(va == vb and list(tb)[:len(ta)] == list(ta), "changed original package order")
        expected = json.loads(source("scene.json"))
        expected["objects"].append(layer)
        require(json.loads(result("scene.json")) == expected, "unexpected change to original scene")
        for key, (offset, size) in ta.items():
            if key == "scene.json":
                continue
            require(tb[key][1] == size, "existing resource resized")
            a.seek(ba + offset)
            b.seek(bb + tb[key][0])
            same_bytes(a, b, size)
        for key, data in files.items():
            require(result(key) == data, "different component bytes")
        require(len(tb) == len(ta) + 3 + len(set(files) - ta.keys()), "unexpected new entries")
        return len(ta) - 1


def exercise(api, image, assets, digest, source=None):
    start = api("scene_status")
    count = len(api("tex_list")["entries"])
    data = api("image_import", path=str(image), name="湖湾 · 07")
    key = data["id"]
    require(api("layer_preview", id=key, metadataOnly=True)["rgbaSha256"] == digest, "pixel mismatch")
    require(len(api("tex_list")["entries"]) == count + 1, "missing TEX")
    original = api("scene_get", id=key)["value"]
    if not source:
        api("project_export", output="control", format="packed")
    conflicts = 0
    for name, values in (("scroll", {"speedx": 0.3, "speedy": 0, "repeat": "1 1"}),
                         ("pulse", {"speed": 3}), ("tint", {"alpha": 0.7})):
        files = components(assets, name)
        collision = False
        if source:
            with source.open("rb") as stream:
                _, _, table, read = members(stream, source)
                collision = any(path in table and read(path) != data for path, data in files.items())
        result = api("effect_add", root=str(assets), id=key, name=name, parameters=values, fail=collision)
        if collision:
            conflicts += 1
            require(api("scene_get", id=key)["value"] == original, "failed import changed object")
            continue
        break
    else:
        raise RuntimeError("no compatible template")
    layer = api("scene_get", id=key)["value"]
    effect = layer["effects"][0]
    require(result["index"] == 0 and effect["file"] == f"effects/{name}/effect.json", "wrong instance")
    constants = effect["passes"][0]["constantshadervalues"]
    require(all(constants[k] == v for k, v in values.items()), "lost parameter")
    api("scene_undo")
    require(api("scene_get", id=key)["value"] == original, "undo effect")
    status = api("scene_undo")
    require(not status["dirty"] and status["objects"] == start["objects"], "undo import")
    require(len(api("tex_list")["entries"]) == count, "orphaned TEX after undo")
    api("scene_redo")
    api("scene_redo")
    require(api("scene_get", id=key)["value"] == layer, "redo mismatch")
    require(api("layer_preview", id=key, metadataOnly=True)["rgbaSha256"] == digest, "cache mismatch")
    return key, layer, files, name, conflicts


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("exe", "samples", "assets", "image", "output"):
        parser.add_argument("--" + arg, type=Path, required=True)
    args = parser.parse_args()
    exe, samples, assets, image = [p.resolve(strict=True) for p in
                                    (args.exe, args.samples, args.assets, args.image)]
    work = args.output.resolve()
    require(not any(work.is_relative_to(path) for path in (assets, samples)), "use a separate output")
    packages = sorted(samples.rglob("scene.pkg"))
    require(len(packages) == 31, "expected 31 samples")
    with Image.open(image) as png:
        require(png.size == (1280, 720) and png.format == "PNG", "use the 1280x720 Qt fixture")
        digest = sha256(png.convert("RGBA").tobytes()).hexdigest()
    work.mkdir(parents=True)
    report = dict(samples=[], interfaces=["cli", "mcp"])
    with ExitStack() as stack:
        api = Pair(stack, exe, work, samples, assets, image.parent)
        templates = api("effect_list", root=str(assets))["effects"]
        report["templates"] = [t["name"] for t in templates]
        api("scene_new", title="暮色湖湾", width=1280, height=720, background="#20252B")
        key, layer, files, name, _ = exercise(api, image, assets, digest)
        require(key == 1 and name == "scroll", "blank document mismatch")
        for fmt in ("packed", "loose"):
            api("project_export", output=fmt, format=fmt)
            metadata = json.loads((api.cli_root / fmt / "project.json").read_bytes())
            require(metadata["title"] == "暮色湖湾" and metadata["general"]["properties"] == {},
                    "missing title or native control map")
        for keypath, data in files.items():
            require((api.cli_root / "loose" / keypath).read_bytes() == data, "loose dependency mismatch")
        for item in (api.cli_root / "loose").rglob("*"):
            if item.is_file():
                identical(item, api.mcp_root / item.relative_to(api.cli_root))
        identical(api.cli_root / "packed/scene.pkg", api.mcp_root / "packed/scene.pkg")
        for fmt in ("packed", "loose"):
            api("scene_open", input=fmt + "/project.json", discard=True)
            require(api("scene_get", id=key)["value"] == layer, "project reopen")
            require(api("scene_preview", metadataOnly=True)["rgbaSha256"] == digest, "static canvas mismatch")
        report["blank"] = dict(formats=["packed", "loose"], originalComponents=len(files), effect=name)
        for template in templates:
            api("effect_add", root=str(assets), id=key, name=template["name"])
            api("scene_undo")
        api("scene_close")
        for i, package in enumerate(packages, 1):
            sample = f"S{i:02}"
            before = package.stat()
            with TemporaryDirectory(dir=work) as folder, ExitStack() as pair:
                test = Pair(pair, exe, Path(folder), samples, assets, image.parent)
                test("scene_open", input=str(package))
                key, layer, files, name, conflicts = exercise(test, image, assets, digest, package)
                test("scene_save", output="edited.pkg")
                test("scene_close")
                saved = test.cli_root / "edited.pkg"
                identical(saved, test.mcp_root / "edited.pkg")
                preserved = check_package(package, saved, layer, files)
                test("scene_open", input=saved.name)
                require(test("scene_get", id=key)["value"] == layer, "reopen mismatch")
                require(test("layer_preview", id=key, metadataOnly=True)["rgbaSha256"] == digest, "reopen pixels")
                test("scene_close")
            after = package.stat()
            require((before.st_size, before.st_mtime_ns) == (after.st_size, after.st_mtime_ns), "input changed")
            report["samples"].append(dict(sample=sample, effect=name, protectedConflicts=conflicts,
                                          unchangedResources=preserved, verifiedComponents=len(files)))
            print(sample, name, preserved, flush=True)
    report["verifiedPackages"] = len(report["samples"])
    report["unchangedResources"] = sum(row["unchangedResources"] for row in report["samples"])
    (work / "report.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
