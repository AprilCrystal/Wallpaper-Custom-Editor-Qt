# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Opt-in, low-level technical test tones for an isolated native WPE preview.

Uses the default playback device unchanged. There is no recording device,
mixer access, audio loopback or external audio file. Keep the reports numeric.
"""
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
from io import BytesIO
from pathlib import Path
import argparse
import ctypes
import json
import math
import os
import statistics
import struct
import tempfile
import time
import wave

from verify_live import Session, require
from verify_spectrum import check_sequence


def pulse(freq, channel, dbfs, duration=.48):
    rate = 48000
    total = round(rate * duration)
    require(50 <= freq <= 5000 and channel in ("left", "right", "both")
            and -65 <= dbfs <= -38 and .1 <= duration <= .7, "unsafe calibration parameters")
    samples = bytearray()
    peak = 32767 * 10**(dbfs / 20)
    for i in range(total):
        edge = min(i, total-1-i, rate*.035) / (rate*.035)
        gain = (1 - math.cos(math.pi*edge)) / 2
        value = round(peak * gain * math.sin(2*math.pi*freq*i/rate))
        samples.extend(struct.pack("<hh", value if channel != "right" else 0,
                                   value if channel != "left" else 0))
    file = BytesIO()
    with wave.open(file, "wb") as stream:
        stream.setparams((2, 2, rate, 0, "NONE", "NONE"))
        stream.writeframes(samples)
    return file.getvalue()


def play(data):
    import winsound
    winsound.PlaySound(data, winsound.SND_MEMORY | winsound.SND_SYNC | winsound.SND_NODEFAULT)


def measure(items, start, end, channel, bands):
    other = "right" if channel == "left" else "left"
    group = [v for v in items if start <= v["elapsedMs"]/1000 <= end]
    require(len(group) >= 3, "insufficient frames in the measurement window")
    levels = [statistics.median(v[channel][i]-v[other][i] for v in group) for i in range(bands)]
    index = max(range(bands), key=levels.__getitem__)
    return dict(frames=len(group), band=index, difference=levels[index],
                signal=statistics.median(v[channel][index] for v in group),
                opposite=statistics.median(v[other][index] for v in group))


def calibration(api):
    # The two bass pulses differ only in level. Measure differential energy
    # instead of assuming the user's other applications are silent.
    tones = [(148,"left",-50), (148,"left",-38), (1250,"right",-38), (4160,"left",-40)]
    data = [pulse(*params) for params in tones]
    bands, count = 64, 120
    with ThreadPoolExecutor(max_workers=1) as executor:
        origin = time.perf_counter()
        result = executor.submit(api, "native_spectrum", listen=True, bands=bands, samples=count, intervalMs=60)
        until = origin + 8
        while not result.done() and time.perf_counter() < until:
            markers = list(api.root.glob("wpe-native-*/project/project.json"))
            if markers:
                break
            time.sleep(.025)
        if result.done():
            result.result()
            raise RuntimeError("native sampling ended before calibration")
        require(len(markers)==1, "expected exactly one isolated project")
        time.sleep(1.85)
        marker = markers[0]
        manifest = json.loads(marker.read_text(encoding="utf-8-sig"))
        require(manifest["title"] == "WPE AudioBuffers" and manifest["general"]["supportsaudioprocessing"]
                and (marker.parent/"scene.pkg").is_file(), "not the intended audio monitor")
        starts = []
        for signal in data:
            require(not result.done() and marker.is_file(), "native sampling ended during calibration")
            starts.append(time.perf_counter()-origin)
            play(signal)
            time.sleep(.48)
        samples = check_sequence(result.result(), bands, count)
    rows = []
    for (freq, channel, level), t in zip(tones, starts):
        item = measure(samples, t+.15, t+.52, channel, bands)
        item.update(frequencyHz=freq, channel=channel, dBFS=level)
        rows.append(item)
    err = max(abs(row["average"][b]-(row["left"][b]+row["right"][b])/2)
              for b in range(bands) for row in samples)
    checks = dict(channel=all(r["difference"]>.001 for r in rows),
                  levels=rows[1]["difference"] > rows[0]["difference"]+.002,
                  bands=abs(rows[0]["band"]-rows[1]["band"])<=1 and
                        rows[1]["band"] < rows[2]["band"] < rows[3]["band"],
                  average=err<1.e-5)
    return dict(bands=bands,samples=count,measurements=rows,averageError=err,checks=checks)


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"] = "1"
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        api = Session(stack,args.exe.resolve(),args.player.resolve(),args.assets.resolve(),
                      Path(folder)/"isolated",True)
        require(not api("native_status")["active"], "stop the current native session")
        response = calibration(api)
        require(not api("native_status")["active"], "native monitor left a window open")
        return response


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--tones", required=True, action="store_true",
                        help="User authorized playing brief low-level test tones on the default output")
    parser.add_argument("--listen", required=True, action="store_true",
                        help="User authorized inspecting native spectrum data")
    for key in ("exe","player","assets","report"):
        parser.add_argument("--"+key, required=True, type=Path)
    args = parser.parse_args()
    output = run(args)
    args.report.write_text(json.dumps(output,indent=2)+"\n",encoding="utf-8")
    print(json.dumps(output))
    require(all(output["checks"].values()), "inconclusive audio response")
