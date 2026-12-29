"""Opt-in Windows player test for the trusted outputs of verify_authoring.py."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
import ctypes
import json
from pathlib import Path
import subprocess
import tempfile
import time

import numpy as np
from PIL import Image

from probe_structure import require
from verify_live import Session, verify_png
from verify_player import sample, exists


def idle():
    processes = subprocess.check_output(["tasklist.exe", "/fo", "csv", "/nh"]).lower()
    for program in (b"native-zoom-test", b"direct-input-test", b"wpe-capture", b"tst_viewer", b"pointer-test"):
        require(b'"' + program + b'.exe"' not in processes, "another preview test is active")


def pixels(path):
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB"), dtype=np.float32)


def profile(data):
    # Center horizontally across each row to isolate the landscape's lateral
    # features. Recover horizontal displacement by circular correlation.
    x = data[::12, :, 0]
    return np.fft.rfft(x - x.mean(axis=1, keepdims=True), axis=1)


def play(api, project, reference, moving):
    api("scene_open", input=str(project))
    values, shifts, times = [], [], []
    baseline = profile(reference)
    width = reference.shape[1]
    title = None
    try:
        title = api("native_start", width=width, height=reference.shape[0])["windowName"]
        require(exists(title), "missing preview window")
        time.sleep(1.2)
        for i in range(6):
            image = f"frame-{i}.png"
            frame = api("native_frame", output=image)
            require(frame["sourceMatch"] and verify_png(api.root / image, frame) > 3, "invalid frame")
            rgb = pixels(api.root / image)
            require(rgb.shape == reference.shape, "unexpected native dimensions")
            corr = np.fft.irfft((profile(rgb) * baseline.conj()).sum(axis=0), n=width)
            shift = int(corr.argmax()) if moving else 0
            difference = np.abs(rgb - np.roll(reference, shift, axis=1))
            shifts.append(shift)
            values.append(round(float(difference.mean()), 4))
            times.append(frame["timestamp100ns"])
            time.sleep(0.11)
    finally:
        api("native_stop")
    require(not exists(title) and not api("native_status")["active"], "preview was not closed")
    intervals = np.diff(times) / 1e7
    require(np.all(intervals > 0), "stale frame")
    motion = (np.diff(shifts) + width // 2) % width - width // 2
    speed = float(motion.sum() / width / intervals.sum())
    report = dict(frames=len(times), shiftsPx=shifts, rgbMeanAbsoluteErrorAfterShift=values,
                  widthsPerSecond=round(speed, 4), closed=True)
    print(project.parent.name, report, flush=True)
    require(max(values) < 5, "landscape does not match original")
    if moving:
        # The installed scroll template squares the signed speed magnitude.
        # Increasing U moves the sampled features to the left. This is an
        # independent measurement against real frames, never a preview shader.
        expected = -(0.3 ** 2)
        require(abs(speed - expected) < .012 and all(motion < 0), "scroll speed mismatch")
    return report


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "player", "helper", "image", "work"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    exe, player, helper, image, work = [p.resolve(strict=True) for p in
                                        (args.exe, args.player, args.helper, args.image, args.work)]
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    reports = {}
    original = pixels(image)
    require(original.shape == (720, 1280, 3), "use the Qt landscape fixture")
    for name in ("control", "packed", "loose"):
        project = work / "cli" / name / "project.json"
        meta = json.loads(project.read_bytes())
        require(meta["type"] == "scene" and meta["general"]["properties"] == {}, "unexpected project")
        idle()
        stats, _ = sample(player, helper, project, 1.8)
        print(name, stats, flush=True)
        require(stats["contrast"] > 3 and (stats["variation"] > 0) == (name != "control"),
                "unexpected motion in direct playback")
        reports[name] = dict(direct=stats)
        # Both interfaces use the same native preview class as the two Qt layouts.
        mcp = name == "loose"
        idle()
        with tempfile.TemporaryDirectory(dir=work) as out, ExitStack() as stack:
            api = Session(stack, exe, player, project.parent, Path(out) / "live", mcp)
            reports[name]["mcp" if mcp else "cli"] = play(api, project, original, name != "control")
    (work / "native.json").write_text(json.dumps(reports, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
