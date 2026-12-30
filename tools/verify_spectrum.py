# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Inspect native Wallpaper Engine responses in one isolated preview at a time."""
import argparse
import ctypes
import json
import math
import os
import tempfile
from contextlib import ExitStack
from pathlib import Path

from verify_live import Session, require

CHANNELS = ("left", "right", "average")


def check_sequence(r, bands, count):
    require(r["complete"] and r["bands"] == bands and r["state"] == "observed"
            and len(r["samples"]) == count, f"unconfirmed signal: {r['state']}, {r['rejectedFrames']} rejected")
    last, seconds = 0, -1
    for item in r["samples"]:
        require(item["sequence"] > last and item["seconds"] >= seconds, "stale spectrum frame")
        last, seconds = item["sequence"], item["seconds"]
        for key in CHANNELS:
            require(len(item[key]) == bands and all(math.isfinite(v) and v >= 0 for v in item[key]),
                    "invalid buffer layout")
        require(len(item["stereo"]) == bands and all(x == (a+b)/2 for x,a,b in
            zip(item["stereo"],item["left"],item["right"])), "inconsistent stereo mean")
    return r["samples"]


def observe(api, bands):
    count = 12
    result = api("native_spectrum", listen=True, bands=bands, samples=count, intervalMs=50)
    samples = check_sequence(result, bands, count)
    require(not api("native_status")["active"], "native spectrum leaked a window")
    return dict(bands=bands, samples=len(samples), rejected=result["rejectedFrames"],
                frames=result["capturedFrames"], seconds=samples[-1]["seconds"]-samples[0]["seconds"],
                peak={channel: max(max(s[channel]) for s in samples) for channel in CHANNELS})


def native(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        root = Path(folder)
        result = {}
        for flag in (False, True):
            name = "mcp" if flag else "cli"
            api = Session(stack, args.exe.resolve(), args.player.resolve(), args.assets.resolve(), root/name, flag)
            require(not api("native_status")["active"], "stop the current native session")
            result[name] = [observe(api, bands) for bands in args.bands]
        return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--listen", required=True, action="store_true",
                        help="Permission to read the selected player's spectrum, without recording audio")
    parser.add_argument("--exe", required=True, type=Path)
    parser.add_argument("--player", required=True, type=Path)
    parser.add_argument("--assets", required=True, type=Path)
    parser.add_argument("--report", type=Path)
    parser.add_argument("--bands", type=int, choices=[16,32,64], nargs="+", default=[16,32,64])
    args = parser.parse_args()
    report = native(args)
    if args.report:
        args.report.write_text(json.dumps(report, indent=2)+"\n", encoding="utf-8")
    print(json.dumps(report))
