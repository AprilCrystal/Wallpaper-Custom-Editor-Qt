"""Compare a local, silent Web project with its named Wallpaper Engine window."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
import ctypes
import hashlib
import json
import os
from pathlib import Path
import tempfile
import time

import numpy as np
from PIL import Image
from verify_live import Session, require, verify_png
from verify_wallpaper_recovery import restore_fixture

SIZE = (640, 360)
HTML = """<!DOCTYPE html>
<html><head><meta charset="utf-8">
<link rel="stylesheet" href="style.css">
<script src="main.js" defer></script>
</head><body><div id="color"></div><div id="pulse"></div>
<i style="left:0;background:#254982"></i><i style="left:25%;background:#33cc66"></i>
<i style="left:50%;background:#e67731"></i><i style="left:75%;background:#29bc81"></i>
</body></html>
"""
CSS = """body { margin: 0; background: #254982; overflow: hidden; }
div { position: absolute; top: 25%; height: 50%; width: 25%; }
#color { left: 12.5%; background: #101010; }
#pulse { left: 62.5%; background: #e67731; }
#pulse.alt { background: #29bc81; }
i { position: absolute; top: 0; width: 25%; height: 10%; }
"""
JS = """const color = document.getElementById('color');
const pulse = document.getElementById('pulse');
window.wallpaperPropertyListener = {
    applyUserProperties(properties) {
        if (!properties.schemecolor) return;
        const rgb = properties.schemecolor.value.split(' ').map(x => Math.round(Number(x) * 255));
        color.style.backgroundColor = 'rgb(' + rgb.join(',') + ')';
    }
};
window.setInterval(() => pulse.classList.toggle('alt'), 400);
"""


def fingerprint(path):
    digest = hashlib.sha256()
    for file in sorted(path.iterdir()):
        require(file.is_file() and file.name in {"index.html", "main.js", "style.css", "project.json"}, "unexpected asset")
        digest.update(file.name.encode() + b"\0" + file.read_bytes())
    return digest.hexdigest()


def prepare(api, restore=False):
    api("web_new", title="WPE Web local reference")
    for path, text in (("index.html", HTML), ("style.css", CSS), ("main.js", JS)):
        page = api("web_source", path=path)
        api("web_edit", path=path, expectedHash=page["sha256"], start=0, length=page["length"], text=text)
    api("wallpaper_update", values={"schemecolor": "0.2 0.8 0.4"})
    if restore:
        restore_fixture(api, "web")
    api("wallpaper_save", output="web")
    api("wallpaper_close")
    state = api("wallpaper_open", type="web", input="web/project.json")
    require(not state["dirty"] and state["properties"]["schemecolor"]["value"] == "0.2 0.8 0.4", "properties")
    check = api("web_check")
    require(check["inspected"] == 3 and len(check["links"]) == check["counts"]["local"] == 2 and
            check["skipped"] == check["blocked"] == check["syntaxErrors"] == 0, "unexpected fixture references")
    for path, text in (("index.html", HTML), ("style.css", CSS), ("main.js", JS)):
        require((api.root/"web"/path).read_bytes() == text.encode(), "different fixture source")
    return fingerprint(api.root/"web")


def measure(api, digest):
    rows, changes = [], []
    ignored = 0
    background = [37, 73, 130]
    scheme = [51, 204, 102]
    colors = [[230, 119, 49], [41, 188, 129]]
    ref = np.zeros((SIZE[1], SIZE[0], 3), dtype=np.int16)
    last = palette = None
    try:
        state = api("wallpaper_play", width=SIZE[0], height=SIZE[1], trusted=True)
        require(state["active"] and state["windowName"].startswith("WPE-Preview-"), "not active")
        if api.mcp:
            project, = api.root.glob("wpe-native-*/project")
            require(project.resolve().is_relative_to(api.root) and fingerprint(project) == digest, "player snapshot")
        end = time.monotonic() + 12
        while time.monotonic() < end and (len(changes)<6 or len(rows)<32):
            path = api.root/"native.png"
            meta = api("native_frame", output=path.name, timeoutMs=7000)
            require(meta["sourceMatch"], "WGC pixels differ")
            verify_png(path, meta)
            with Image.open(path) as frame:
                require(frame.size == SIZE, "resized window")
                pixels = np.asarray(frame.convert("RGB"), dtype=np.int16)
            path.unlink()
            last = [pixels[y, x].tolist() for x, y in ((32, 45), (160, 180), (480, 180))]
            # A Web renderer may color-manage the entire HWND. Compare dynamic
            # blocks against literal CSS swatches in the *same frame*, and
            # report the raw difference to nominal CSS values separately.
            chips = pixels[18, [80, 240, 400, 560], :]
            if not rows and (np.any(np.max(np.abs(chips-np.array([background,scheme,*colors])),axis=1)>65)
                              or np.max(np.abs(chips[1]-last[1]))>4):
                ignored += 1
                continue
            if palette is None:
                palette = chips.copy()
            idx = int(np.max(np.abs(palette[2:]-last[2]), axis=1).argmin())
            ref[:] = palette[0]
            for i, chip in enumerate(palette):
                ref[:36, i*160:i*160+160, :] = chip
            ref[90:270, 80:240, :] = palette[1]
            ref[90:270, 400:560, :] = palette[idx+2]
            delta = np.max(np.abs(ref-pixels), axis=2)
            worst = int(delta.max())
            if not rows and worst>1:
                ignored += 1
                continue
            t = meta["timestamp100ns"]/10000
            if rows and rows[-1][1] != idx:
                changes.append(t)
            rows.append((t, idx, worst, int((delta>1).sum())))
        status = api("native_status")
        require(status["active"] and not status["stale"] and status["windowName"] == state["windowName"],
                "lost Web preview")
    finally:
        api("native_stop")
    require(not api("native_status")["active"], "unclosed Web preview")
    require(rows, f"no usable Web frames after {ignored} samples, last probes {last}")
    return dict(cssChips=palette.tolist(), maxCssDifference=int(np.max(np.abs(palette-[background,scheme,*colors]))),
                frames=len(rows), warmupFrames=ignored, probes=last, maxColorError=max(row[2] for row in rows),
                changedPixelsOverOne=sum(row[3] for row in rows),
                states=[sum(r[1] == n for r in rows) for n in range(2)],
                gapMs=[round(b-a,2) for a,b in zip(changes,changes[1:])])


def validate(s):
    require(min(s["states"]) >= 8 and len(s["gapMs"]) >= 5, "missing transitions")
    require(all(240 <= x <= 560 for x in s["gapMs"]), "unexpected page timer")
    require(s["maxColorError"]<=1 and not s["changedPixelsOverOne"], "unexpected CSS or property color")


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
                result = {"sha256": prepare(api, args.restore), "restored": args.restore}
                if args.player:
                    result.update(measure(api, result["sha256"]))
                results[mode]=result
                args.report.write_text(json.dumps(results,indent=2)+"\n", encoding="utf-8")
                print(mode,result,flush=True)
                if args.player:
                    validate(result)
    require(len({r["sha256"] for r in results.values()})==1, "different Web snapshots")
