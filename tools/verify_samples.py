"""Drive the Qt CLI on real scene packages and cross-check it with the Python reader."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

from probe_structure import SCENE, index, move_one, require, same_bytes, take

ROOT = Path(__file__).resolve().parents[1]


def cli_runner(exe):
    env = os.environ.copy()
    if os.name == "nt":
        # Fail as an exit status instead of displaying a loader dialog on missing DLLs.
        ctypes.windll.kernel32.SetErrorMode(0x8003)
        windows = os.environ["SystemRoot"]
        env["PATH"] = os.pathsep.join([str(Path(windows) / "System32"), windows])
        for key in ("QTDIR", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"):
            env.pop(key, None)

    def run(*args):
        child = subprocess.run([exe, *args], env=env, capture_output=True, timeout=180)
        if child.returncode:
            raise RuntimeError(f"{args[0]} exited {child.returncode}: {child.stderr.decode(errors='replace')}")
        return child.stdout
    return run


def compare_index(run, pkg, reader):
    tag, base, entries = index(reader, pkg.stat().st_size)
    listed = json.loads(run("list", pkg))
    expected = [{"path": name, "offset": o, "size": n} for name, (o, n) in entries.items()]
    require(listed == dict(version=tag, dataStart=base, entries=expected), "Qt/Python index mismatch")
    return tag, base, entries


def verify(run, pkg, temp, sample, baseline):
    workspace = temp / "工作副本"
    files = workspace / "files"
    same, modified = temp / "same.pkg", temp / "modified.pkg"
    before = pkg.stat()
    with pkg.open("rb") as source:
        tag, base, entries = compare_index(run, pkg, source)
        if baseline:
            require((sample, tag, before.st_size, len(entries)) ==
                    (baseline["sample"], baseline["pkg"], baseline["bytes"], baseline["entries"]),
                    "sample does not match the reference set")

        run("unpack", pkg, workspace)
        manifest = json.loads((workspace / "wpe-package.json").read_bytes())
        require(manifest == dict(format="wpe-pkg-1", version=tag, entries=list(entries)),
                "wrong workspace manifest")
        actual = {entry.relative_to(files).as_posix() for entry in files.rglob("*") if entry.is_file()}
        require(actual == set(entries), "unpacked asset set changed")
        for name, (offset, size) in entries.items():
            source.seek(base + offset)
            asset = files / name
            require(asset.stat().st_size == size, "unpacked asset size changed")
            with asset.open("rb") as unpacked:
                same_bytes(source, unpacked, size)

        chosen = next((name for name in entries if not name.isascii()), SCENE)
        run("extract", pkg, chosen, temp / "单项.bin")
        with (temp / "单项.bin").open("rb") as selected, (files / chosen).open("rb") as reference:
            same_bytes(selected, reference, entries[chosen][1])
            require(not selected.read(1), "trailing bytes in selected entry")

        run("pack", workspace, same)
        require(same.stat().st_size == before.st_size, "unedited package size changed")
        source.seek(0)
        with same.open("rb") as rebuilt:
            same_bytes(source, rebuilt, before.st_size)

        scene = files / SCENE
        raw = scene.read_bytes()
        objects = json.loads(raw)["objects"]
        item = next(i for i, obj in enumerate(objects)
                    if isinstance(obj.get("origin"), str)
                    and (obj["id"] == baseline["edited_origin_id"] if baseline
                         else isinstance(obj.get("image"), str)))
        patch = move_one(raw, item)
        delta = len(patch) - len(raw)
        scene.write_bytes(patch)
        run("pack", workspace, modified)
        require(modified.stat().st_size == before.st_size + delta, "unexpected edited size")
        run("extract", modified, SCENE, temp / "reopened.json")
        require((temp / "reopened.json").read_bytes() == patch, "Qt failed to reopen edited scene")
        shifted = 0
        with modified.open("rb") as edited:
            new_tag, new_base, new_entries = compare_index(run, modified, edited)
            require((tag, base, list(entries)) == (new_tag, new_base, list(new_entries)),
                    "version, paths or order changed")
            shift = 0
            for name, (o, size) in entries.items():
                offset, length = new_entries[name]
                require(offset == o + shift, "edited offset mismatch")
                shifted += int(shift != 0)
                edited.seek(new_base + offset)
                if name == SCENE:
                    require(take(edited, length) == patch, "wrong edited scene")
                    shift = delta
                else:
                    require(size == length, "untouched entry size changed")
                    source.seek(base + o)
                    same_bytes(source, edited, size)
        if baseline:
            require(shifted == baseline["shifted_entries"], "shift count differs from baseline")
    after = pkg.stat()
    require((before.st_size, before.st_mtime_ns) == (after.st_size, after.st_mtime_ns),
            "original package changed during test")
    return dict(sample=sample, version=tag, bytes=before.st_size, extracted=len(entries),
                identical=True, modified_reopened=True, delta=delta, shifted=shifted,
                unchanged=len(entries) - 1, non_ascii_selection=not chosen.isascii())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path)
    parser.add_argument("--exe", type=Path, default=ROOT / "dist/wpe-tools/wpe-pkg.exe")
    parser.add_argument("--baseline", type=Path, help="Expected test set, e.g. docs/sample-summary.json")
    args = parser.parse_args()
    run = cli_runner(args.exe.resolve(strict=True))
    packages = sorted(args.samples.rglob("scene.pkg"))
    require(packages, "no scene.pkg found")
    baseline = None
    if args.baseline:
        baseline = json.loads(args.baseline.read_bytes())["packages"]
        require(len(packages) == len(baseline), "baseline sample count mismatch")
    scratch = (ROOT / "build" / "verification").resolve()
    require(scratch.is_relative_to(ROOT), "scratch path outside project")
    scratch.mkdir(parents=True, exist_ok=True)
    results = []
    for i, pkg in enumerate(packages):
        sample = f"S{i + 1:02d}"
        with tempfile.TemporaryDirectory(dir=scratch, prefix=sample + "-") as temp:
            row = verify(run, pkg, Path(temp), sample, baseline[i] if baseline else None)
            results.append(row)
        print(f"{sample} {row['version']} {row['extracted']} entries OK", file=sys.stderr, flush=True)
    totals = {key: sum(row[key] for row in results) for key in
              ("bytes", "extracted", "identical", "modified_reopened", "shifted",
               "unchanged", "non_ascii_selection")}
    totals["packages"] = len(results)
    print(json.dumps(dict(totals=totals, packages=results), indent=2))


if __name__ == "__main__":
    main()
