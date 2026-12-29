"""Verify package links and extraction, then test an explicitly supplied synthetic library."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter, defaultdict
from contextlib import ExitStack
import json
from pathlib import Path
import tempfile

from probe_structure import PAIR, U32, index, put_string, require, same_bytes
from verify_textures import Endpoint


ROOT = Path(__file__).resolve().parents[1]
TARGETS = ("cursorPosition", "mouse", "audioBars", "audio", "particle", "effect", "script")


def scripts(value, prefix=""):
    found = {}
    if isinstance(value, list):
        for i, item in enumerate(value):
            found.update(scripts(item, f"{prefix}/{i}"))
    elif isinstance(value, dict):
        for key, item in value.items():
            pointer = prefix + "/" + key.replace("~", "~0").replace("/", "~1")
            if key == "script" and isinstance(item, str):
                found[pointer] = item
            else:
                found.update(scripts(item, pointer))
    return found


def reachable(roots, children):
    pending = list(roots)
    result = set()
    while pending:
        here = pending.pop()
        if here not in result:
            result.add(here)
            pending.extend(children[here])
    return result


def verify_extract(endpoints, work, src, base, table, objects, selected, paths):
    expected_size = sum(table[path][1] for path in paths)
    listings, outputs = [], []
    for pos, ep in enumerate(endpoints):
        detail = ep.call("asset_list", id=selected)
        listings.append(detail)
        require([layer["id"] for layer in detail["layers"]] == [selected], "selection mismatch")
        target = work / f"assets-{pos}-{selected}"
        result = ep.call("asset_extract", id=selected, output=str(target))
        require(result["files"] == len(paths) and result["bytes"] == expected_size, "size mismatch")
        manifest = json.loads((target / "asset.json").read_bytes())
        require(manifest.pop("object") == objects[selected], "binding or object data changed")
        require(manifest.pop("format") == "wpe-asset-1" and manifest == detail, "different manifest")
        files_dir = target / "files"
        actual = {p.relative_to(files_dir).as_posix() for p in files_dir.rglob("*") if p.is_file()}
        require(actual == paths, "missing file or unrelated asset")
        for name in actual:
            offset, length = table[name]
            src.seek(base + offset)
            with (files_dir / name).open("rb") as copy:
                same_bytes(src, copy, length)
                require(not copy.read(1), "unexpected trailing bytes")
        outputs.append(result)
    require(listings[0] == listings[1] and outputs[0] == outputs[1], "different asset data")
    return expected_size


def verify_one(pkg, endpoints, work):
    def both(name, **arguments):
        first, second = (ep.call(name, **arguments) for ep in endpoints)
        require(first == second, f"{name} differs across interfaces")
        return first

    both("scene_open", input=str(pkg))
    data = both("asset_list")
    require(not data["libraryEnabled"] and not data["issues"], "unexpected external lookup or parse issue")
    counts = data["counts"]
    require(not counts["blocked"] and not counts["engine"], "unsafe or external link")
    with pkg.open("rb") as src:
        _, base, table = index(src, pkg.stat().st_size)
        offset, length = table["scene.json"]
        src.seek(base + offset)
        objects = {obj["id"]: obj for obj in json.loads(src.read(length))["objects"]}
        require([v["id"] for v in data["layers"]] == list(objects), "layer order mismatch")
        roots, children = defaultdict(set), defaultdict(set)
        for link in data["links"]:
            dest = link["path"]
            require((dest in table) == (link["source"] == "package"), "incorrect source")
            alias = dest.startswith(("materials/_rt_", "systemfont_")) and dest not in table
            require(alias == (link["source"] == "runtime"), "runtime alias mismatch")
            if "id" in link:
                require(link["id"] in objects and link["from"] == "scene.json", "invalid owner")
                roots[link["id"]].add(dest)
            else:
                require(link["from"] in table, "dangling source")
                children[link["from"]].add(dest)
        row = Counter(objects=len(objects), links=len(data["links"]))
        candidates = {}
        for item in data["layers"]:
            key = item["id"]
            obj, kinds = objects[key], item["kinds"]
            code = scripts(obj)
            require(sorted(code) == sorted(item["scriptPointers"]) and item["scripts"] == len(code),
                    "script inventory mismatch")
            require(("particle" in kinds) == bool(obj.get("particle")), "particle flag mismatch")
            fx = obj.get("effects", [])
            require(item["effects"] == len(fx), "effect count mismatch")
            for effect in fx:
                require(effect["file"] in roots[key], "missing effect link")
            if obj.get("particle"):
                require(obj["particle"] in roots[key], "missing particle link")
            if any("input.cursorWorldPosition" in x for x in code.values()):
                require({"cursorPosition", "mouse"}.issubset(kinds), "cursor reference missed")
            pointers = sorted(k for k, code_text in code.items() if "input.cursorWorldPosition" in code_text)
            require(sorted(item["cursorPointers"]) == pointers, "cursor script locations")
            require(("cursorOrigin" in kinds) == ("/origin/script" in pointers), "cursor origin misclassified")
            if any("registerAudioBuffers" in x for x in code.values()):
                require("audio" in kinds, "audio buffer reference missed")
            if any("audio_bars" in e["file"].lower() for e in fx):
                require("audioBars" in kinds, "audio bar reference missed")
            row.update(kinds)
            row.update(scripts=len(code), effects=len(fx))
            files = reachable(roots[key], children).intersection(table)
            budget = sum(table[path][1] for path in files)
            # Exercise every available category in every package, preferring small payloads.
            for kind in [*kinds, "any"]:
                candidate = (not files, budget, key, files)
                if kind not in candidates or candidate < candidates[kind]:
                    candidates[kind] = candidate
        for name in ("mouse", "cursorPosition", "audio", "audioBars", "particle", "effect", "scripts"):
            require(counts[name] == row[name], f"{name} counter mismatch")
        for name in ("package", "missing", "runtime", "engine", "blocked"):
            require(counts[name] == sum(l["source"] == name for l in data["links"]), "link count mismatch")
            row[name] = counts[name]

        selected = {candidates[kind][2]: candidates[kind][3] for kind in TARGETS if kind in candidates}
        if not selected:
            selected = {candidates["any"][2]: candidates["any"][3]}
        for key, paths in selected.items():
            size = verify_extract(endpoints, work, src, base, table, objects, key, paths)
            row.update(extractedLayers=1, extractedFiles=len(paths), extractedBytes=size)
    require(not both("scene_status")["dirty"], "inventory changed document")
    both("scene_close")
    return dict(row)


def verify_manual_library(endpoints, work):
    # Only generated test files. Even with a permitted root, the tool must
    # resolve loose assets only when the caller explicitly passes that root.
    package = work / "synthetic.pkg"
    scene = b'{"objects":[{"id":7,"particle":"particles/test.json"}]}'
    with package.open("xb") as out:
        put_string(out, "PKGV0024")
        out.write(U32.pack(1))
        put_string(out, "scene.json")
        out.write(PAIR.pack(0, len(scene)))
        out.write(scene)
    library = work / "wallpaper_engine" / "assets"
    source = library / "particles" / "test.json"
    source.parent.mkdir(parents=True)
    source.write_bytes(b'{"material":"materials/test.json"}')
    material = library / "materials" / "test.json"
    material.parent.mkdir()
    material.write_bytes(b'{"passes":[]}')
    for pos, ep in enumerate(endpoints):
        ep.call("scene_open", input=str(package))
        baseline = ep.call("asset_list")
        require(not baseline["libraryEnabled"] and baseline["counts"]["missing"] == 1, "automatic lookup")
        full = ep.call("asset_list", root=str(library))
        require(full == ep.call("asset_list", root=str(library.parent)), "manual install path differs")
        require(full["libraryEnabled"] and full["counts"]["engine"] == 2, "explicit library not used")
        directory = work / f"manual-{pos}"
        result = ep.call("asset_extract", root=str(library), id=7, output=str(directory))
        require(result["files"] == 2, "synthetic extraction count")
        for file in (source, material):
            copy = directory / "files" / file.relative_to(library)
            require(copy.read_bytes() == file.read_bytes(), "synthetic copy mismatch")
        require(ep.call("asset_list") == baseline, "explicit root persisted")
        ep.call("scene_close")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("workshop", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    samples = args.workshop.resolve(strict=True)
    pkgs = sorted(samples.rglob("scene.pkg"))
    require(len(pkgs) == 31, "expected the 31 stage 3 packages")
    scratch = ROOT / "build" / "asset-validation"
    scratch.mkdir(parents=True, exist_ok=True)
    rows, totals = {}, Counter()
    with ExitStack() as stack:
        endpoints = [Endpoint(stack, args.exe.resolve(strict=True), is_mcp, scratch, samples)
                     for is_mcp in (False, True)]
        for i, pkg in enumerate(pkgs, 1):
            key = f"S{i:02d}"
            with tempfile.TemporaryDirectory(dir=scratch) as folder:
                row = verify_one(pkg, endpoints, Path(folder))
            rows[key] = row
            totals.update(row)
            print(key, "OK", flush=True)
        with tempfile.TemporaryDirectory(dir=scratch) as folder:
            verify_manual_library(endpoints, Path(folder))
        print("Synthetic library OK")
    require(totals["objects"] == 1229 and totals["particle"] == 119 and totals["effects"] == 837,
            "different samples")
    report = dict(packages=len(pkgs), libraryEnabled=False, interfaces=["cli", "mcp"],
                  syntheticLibraryPassed=True, totals=totals, samples=rows)
    if args.report:
        args.report.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(dict(totals))


if __name__ == "__main__":
    main()
