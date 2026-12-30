"""Trusted local Video test. No sound track, no desktop wallpaper changes."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
import ctypes
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile
import time

import numpy as np
from PIL import Image, ImageDraw
from verify_live import Session, require, verify_png
from verify_wallpaper_recovery import restore_fixture

SIZE = (640, 360)
COLORS = [(23, 81, 162), (28, 143, 91), (201, 80, 30), (120, 30, 184)]


def fixture(player_dir, target):
    data = bytearray()
    for index in range(96):
        im = Image.new("RGB", SIZE, COLORS[index//24])
        x = 64 + index * 5
        draw = ImageDraw.Draw(im)
        draw.rectangle((x-18, 152, x+17, 207), fill="white")
        data.extend(im.tobytes())
    subprocess.run([player_dir/"ffmpeg.exe", "-loglevel", "error", "-n", "-f", "rawvideo",
                    "-pix_fmt", "rgb24", "-s", "640x360", "-r", "24", "-i", "pipe:0",
                    "-an", "-c:v", "libx264", "-pix_fmt", "yuv420p", "-threads", "1",
                    "-g", "96", "-crf", "12", "-movflags", "+faststart", target],
                   input=data, check=True, timeout=30, creationflags=subprocess.CREATE_NO_WINDOW)


def read_frame(image):
    require(image.size == SIZE, f"frame size {image.size}")
    pixels = np.asarray(image.convert("RGB"))
    color = pixels[50:100, 50:100].mean(axis=(0, 1))
    diff = np.max(np.abs(np.array(COLORS)-color), axis=1)
    idx = int(diff.argmin())
    # The shape is defined by luma. A one-pixel-wide chroma fringe is
    # expected on odd x positions in subsampled H.264 4:2:0 frames.
    mask = np.asarray(image.convert("L")) > 220
    x = float(mask.nonzero()[1].mean()) + 0.5 if mask.any() else -1
    return idx, round(float(diff[idx]), 2), x, int(mask.sum())


def prepare(api, exe, restore=False):
    clip = api.root/"control.mp4"
    fixture(exe.parent, clip)
    begin = api("wallpaper_open", input=clip.name)
    require(begin["video"]["audioTracks"] == 0 and begin["video"]["samples"] == 96, "invalid control")
    api("wallpaper_update", title="WPE isolated clip", values={"schemecolor": "0.1 0.3 0.2"})
    api("wallpaper_preview", timeMs=1000, output="cover.png", maxEdge=256)
    api("wallpaper_cover", path="cover.png")
    cut = api("wallpaper_trim", inMs=1000, outMs=3000, audioTrack=-1)
    info = cut["video"]
    require(info["samples"] == 48 and info["durationMs"] == 2000 and info["audioTracks"] == 0, "bad edit")
    if restore:
        restore_fixture(api, "video")
    api("wallpaper_save", output="video")
    api("wallpaper_close")
    opened = api("wallpaper_open", input="video/project.json")
    require(opened["video"] == info and not opened["dirty"], "reopened different media")
    digest = hashlib.sha256((api.root/"video/control.mp4").read_bytes()).hexdigest()
    require(digest == info["sha256"], "inconsistent clip")
    for ms, index in [(0, 24), (500, 36), (1000, 48), (1999, 71)]:
        name = f"frame-{ms}.png"
        api("wallpaper_preview", timeMs=ms, output=name)
        with Image.open(api.root/name) as frame:
            block, error, x, area = read_frame(frame)
        require(block == index//24 and error <= 6 and abs(x-(64+index*5)) < 1 and abs(area-2016)<80,
                f"wrong frame at {ms}ms")
    return digest


def measure(api, digest):
    starts = []
    rows = []
    ignored = 0
    try:
        state = api("wallpaper_play", width=SIZE[0], height=SIZE[1], trusted=True)
        require(state["active"] and state["windowName"].startswith("WPE-Preview-"), "not active")
        if api.mcp:
            project, = api.root.glob("wpe-native-*/project")
            require(project.resolve().is_relative_to(api.root), "escaped output root")
            require((project/"project.json").read_bytes()==(api.root/"video/project.json").read_bytes(), "metadata")
            require(hashlib.sha256((project/"control.mp4").read_bytes()).hexdigest()==digest, "player MP4 bytes")
        end = time.monotonic()+12
        while time.monotonic()<end and (len(starts)<3 or len(rows)<72):
            path = api.root/"native.png"
            meta = api("native_frame", output=path.name, timeoutMs=7000)
            require(meta["sourceMatch"], "WGC pixels differ")
            verify_png(path, meta)
            with Image.open(path) as im:
                block, diff, x, area = read_frame(im)
            path.unlink()
            if not rows and (diff > 30 or x<0):
                ignored += 1
                continue
            timestamp = meta["timestamp100ns"] / 10000
            if rows and block == 1 and rows[-1][1] == 2:
                starts.append(timestamp)
            rows.append((timestamp,block,diff,x,area))
        status = api("native_status")
        require(status["active"] and not status["stale"] and status["windowName"]==state["windowName"],
                "lost session")
    finally:
        api("native_stop")
    require(not api("native_status")["active"], "player window left active")
    require(rows, f"no clip pixels ({ignored} startup frames)")
    times = [row[0] for row in rows]
    blocks = [row[1] for row in rows]
    xs = [row[3] for row in rows]
    # Each sample is independently classified. A wrong frame from the
    # discarded part of the source must fail even if the other frames move.
    frames = [round((x-64)/5) for x in xs]
    return dict(frames=len(rows), warmupFrames=ignored, blockCounts=[blocks.count(i) for i in range(4)],
                maxColorError=max(row[2] for row in rows),
                maxAreaError=max(abs(row[4]-2016) for row in rows),
                maxCenterError=round(max(abs(x-(64+f*5)) for x,f in zip(xs,frames)),3),
                wrongBlock=sum(f//24!=block for f,block in zip(frames,blocks)),
                backwards=sum(a>b and (a,b)!=(2,1) for a,b in zip(blocks,blocks[1:])),
                reversedMotion=sum(0<a-b<25 for a,b in zip(frames,frames[1:])),
                firstSourceIndex=min(frames), lastSourceIndex=max(frames), uniquePositions=len(set(frames)),
                maxGapMs=round(max((b-a for a,b in zip(times,times[1:])),default=0),2),
                loopMs=[round(b-a,2) for a,b in zip(starts,starts[1:])])


def validate(s):
    counts = s["blockCounts"]
    require(not counts[0] and not counts[3] and min(counts[1:3]) >= 20, "wrong color sequence")
    require(s["maxColorError"]<=12 and s["maxAreaError"]<=80 and s["maxCenterError"]<=1, "marker geometry or RGB")
    require(s["wrongBlock"]==s["backwards"]==s["reversedMotion"]==0, "unexpected marker sequence")
    require(24<=s["firstSourceIndex"]<=26 and 69<=s["lastSourceIndex"]<=71 and s["uniquePositions"]>=36, "trim")
    require(len(s["loopMs"])>=2 and all(abs(ms-2000)<=180 for ms in s["loopMs"]), "loop length")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe","assets","report"):
        parser.add_argument("--"+key,type=Path,required=True)
    parser.add_argument("--player", type=Path)
    parser.add_argument("--restore", action="store_true", help="Restore a checkpoint before exporting the control")
    parser.add_argument("--mode", choices=["both","cli","mcp"], default="both")
    args = parser.parse_args()
    os.environ["WPE_TEST_UNATTENDED"]="1"
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    results={}
    with tempfile.TemporaryDirectory() as folder:
        for mode in (["cli","mcp"] if args.mode=="both" else [args.mode]):
            with ExitStack() as stack:
                api = Session(stack,args.exe.resolve(),args.player.resolve() if args.player else None,
                              args.assets.resolve(),Path(folder)/mode,mode=="mcp")
                result = {"sha256": prepare(api, args.exe.resolve(), args.restore), "restored": args.restore}
                if args.player:
                    result.update(measure(api, result["sha256"]))
                results[mode]=result
                args.report.write_text(json.dumps(results,indent=2)+"\n", encoding="utf-8")
                print(mode,result,flush=True)
                if args.player:
                    validate(result)
    require(len({r["sha256"] for r in results.values()})==1, "different rendered clips")
