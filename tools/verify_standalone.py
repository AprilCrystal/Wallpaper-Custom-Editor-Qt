"""Round-trip loose Video projects via both APIs. No player, audio output or uploads."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
import copy
import ctypes
import hashlib
import json
import os
from pathlib import Path
import tempfile

from verify_canvas import Pair, identical, require


def digest(path):
    sha = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1024 * 1024), b""):
            sha.update(block)
    return sha.hexdigest()


def check(api, project, number):
    root = project.parent
    raw = project.read_bytes()
    meta = json.loads(raw)
    state = api("wallpaper_open", input=str(project))
    src, cover = root/state["file"], root/state["preview"]
    info = state["video"]
    require(state["source"] == info and not state["dirty"], "initial state")
    require(info["sha256"] == digest(src) and info["bytes"] == src.stat().st_size, "source snapshot")
    require(info["videoTracks"] == 1 and info["durationMs"] >= 1600, "expected a long enough single video")
    folder = f"original-{number:02d}"
    front = api("wallpaper_preview", view="cover", metadataOnly=True)
    require(front["width"] > 0 and front["height"] > 0, "missing cover pixels")
    start = api("wallpaper_preview", maxEdge=480, metadataOnly=True)
    at = api("wallpaper_preview", timeMs=info["durationMs"]-1, maxEdge=480, metadataOnly=True)
    require(0 <= at["timeMs"]-at["seekMs"] <= 100, "tail seek exceeded expected frame")
    full = api("wallpaper_save", output=folder)
    detached = {k for k in meta if k.lower() in {"workshopid", "workshopurl", "publishedfileid"}}
    require(set(full["detached"]) == detached, "wrong published fields removed")
    expected = {k: v for k, v in meta.items() if k not in detached}
    for path in (api.cli_root, api.mcp_root):
        out = path/folder
        require(json.loads((out/"project.json").read_bytes()) == expected, "unexpected metadata edit")
        identical(src, out/state["file"])
        identical(cover, out/state["preview"])
    identical(api.cli_root/folder/"project.json", api.mcp_root/folder/"project.json")
    again = api("wallpaper_open", input=folder)
    require(again == state, "video did not reopen identically")
    require(api("wallpaper_preview", maxEdge=480, metadataOnly=True) == start, "different first frame")
    patch = dict(title=f"Test {number}", description="海岸\nAfter", tags=["WPE", "潮汐"])
    expected = copy.deepcopy(expected)
    expected.update(patch)
    expected["general"]["properties"]["schemecolor"]["value"] = "0.1 0.2 0.3"
    api("wallpaper_update", **patch, values={"schemecolor": "0.1 0.2 0.3"})
    edited = api("wallpaper_trim", inMs=300, outMs=1300, audioTrack=-1)
    trimmed = edited["video"]
    require(abs(trimmed["durationMs"]-1000) <= 50 and not trimmed["audioTracks"], "clip duration or audio")
    require(edited["source"] == info and edited["undoCount"] == 2, "source or history changed")
    require(api("wallpaper_undo")["video"] == info, "lost source")
    require(not api("wallpaper_undo")["dirty"], "failed to reach clean state")
    api("wallpaper_redo")
    require(api("wallpaper_redo")["video"] == trimmed, "redo re-encoded media")
    frame = api("wallpaper_preview", timeMs=200, maxEdge=480, metadataOnly=True)
    saved = f"edited-{number:02d}"
    api("wallpaper_save", output=saved)
    for path in (api.cli_root, api.mcp_root):
        out = path/saved
        require(json.loads((out/"project.json").read_bytes()) == expected, "changed extra fields")
        require(digest(out/state["file"]) == trimmed["sha256"], "clip checksum")
        identical(cover, out/state["preview"])
    identical(api.cli_root/saved/"project.json", api.mcp_root/saved/"project.json")
    restored = api("wallpaper_open", input=saved)
    require(restored["video"] == trimmed and restored["source"] == trimmed, "clip did not reopen")
    require(api("wallpaper_preview", timeMs=200, maxEdge=480, metadataOnly=True) == frame, "different clip frame")
    require(api("wallpaper_preview", view="cover", metadataOnly=True) == front, "different cover")
    api("wallpaper_close")
    require(project.read_bytes() == raw and digest(src) == info["sha256"], "source changed")
    return dict(sample=f"V{number:02d}", bytes=info["bytes"], cover=cover.suffix.lower(),
                tracks=info["audioTracks"], durationMs=info["durationMs"],
                lastSeekBackMs=at["timeMs"]-at["seekMs"], cutMs=trimmed["durationMs"],
                detached=len(detached))


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--exe", type=Path, required=True)
    p.add_argument("--source", type=Path, required=True)
    p.add_argument("--assets", type=Path)  # common regression runner
    p.add_argument("--report", type=Path)
    args = p.parse_args()
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    projects = [f for f in sorted(args.source.resolve().glob("*/project.json"))
                if str(json.loads(f.read_bytes()).get("type")).lower() == "video"]
    require(len(projects) == 15, "expected fifteen Video projects")
    rows = []
    for i, project in enumerate(projects, 1):
        with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
            api = Pair(stack, args.exe.resolve(), Path(folder), args.source.resolve())
            rows.append(check(api, project, i))
        print(f"V{i:02d} full movie, cover, silent cut, undo/redo and reopen OK", flush=True)
    summary = dict(videos=len(rows), bytes=sum(r["bytes"] for r in rows),
                   covers=Counter(r["cover"] for r in rows), tracks=Counter(r["tracks"] for r in rows),
                   cutRangeMs=[min(r["cutMs"] for r in rows), max(r["cutMs"] for r in rows)],
                   maxSeekBackMs=max(r["lastSeekBackMs"] for r in rows))
    print(json.dumps(summary))
    if args.report:
        args.report.write_text(json.dumps(dict(summary=summary, samples=rows), indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    main()
