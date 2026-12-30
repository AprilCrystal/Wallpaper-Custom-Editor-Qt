# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Measure six independent frequency ranges in one dedicated native window.

Each column has an unmodulated red emitter, three modulated emitters, three
pulse effects and three independently scripted opacity references.  This
probe reads only the native image, never system audio or a microphone.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
from statistics import median
import tempfile
import time

from verify_audio_response import play, pulse
from verify_component_pixels import capture
from verify_live import Session, require
from verify_particles import set_value


RANGES = [(7,8),(8,9),(9,10),(10,11),(11,12),(12,13)]
CHANNELS = ("left","right","stereo")
WIDTH, HEIGHT = 720, 480


def place(api, ident, col, row):
    api("canvas_transform", id=ident, x=60+120*col, y=HEIGHT-(24+48*row))


def emitter(api, root, col, mode, start, end):
    ident = api("component_add", root=root, name="particle-basic")["id"]
    place(api, ident, col, mode)
    info = dict(id=ident, root=root)
    current = api("particle_get", **info)
    spec = current["nodes"][0]["definition"]
    require(current["particleCheck"]["ready"] and spec["material"]=="materials/particle/halo.json"
            and spec["emitter"][0]["name"]=="sphererandom" and not spec.get("renderer")
            and [x["name"] for x in spec["operator"]]==["movement","alphafade"], "unexpected base particle")
    controls = dict(audioprocessingmode=mode, audioprocessingfrequencystart=start,
                    audioprocessingfrequencyend=end, audioprocessingbounds=".54 .8")
    steps = [
        set_value("system", maxcount=48, starttime=0),
        set_value("controlpoint", 1, offset="0 0 0"),
        set_value("emitter", 0, distancemin=0, distancemax=0, rate=80, controlpoint=1, **controls),
        dict(op="remove", section="operator", index=1),
        set_value("operator", 0, gravity="0 0 0"),
        dict(op="add", section="renderer", name="sprite"),
    ]
    limits = dict(lifetimerandom=.28, sizerandom=22, velocityrandom="0 0 0", colorrandom="255 0 0")
    require({v["name"] for v in spec["initializer"]}==set(limits),"unexpected particle setup")
    for i,item in enumerate(spec["initializer"]):
        value = limits[item["name"]]
        steps.append(set_value("initializer", i, min=value, max=value))
    result = api("particle_edit", **info, expected=current["signature"], steps=steps)
    require(result["addedFiles"]==1 and result["changed"], "missing independent particle")
    return ident, controls


def prepare(api, assets):
    root = str(assets)
    api("scene_new", title="Response", width=WIDTH, height=HEIGHT, background="#000000", discard=True)
    label = api("solid_create",color="#00ff00",width=20,height=20)["id"]
    api("canvas_transform",id=label,x=12,y=HEIGHT-12)
    expected = {}
    for col,(first,last) in enumerate(RANGES):
        for mode in range(4):
            ident, data = emitter(api,root,col,mode,first,last)
            expected[ident] = data
        for mode,channel in enumerate(CHANNELS,1):
            ident = api("solid_create", color="#ffffff", width=60, height=26)["id"]
            place(api,ident,col,mode+3)
            api("effect_add", root=root, id=ident, name="pulse")
            args = dict(frequencymin=first,frequencymax=last,audiobounds="0 1",audioamount=1,audioexponent=1)
            api("effect_update", id=ident, index=0, parameters=args,
                combos=dict(AUDIOPROCESSING=mode, PULSECOLOR=0, PULSEALPHA=1))
            tile = api("solid_create", color="#ffffff", width=60, height=26)["id"]
            place(api,tile,col,mode+6)
            config = dict(bands=16, first=first, last=last, channel=channel,
                          aggregate="mean",low=0,high=1,gain=1)
            api("audio_bind", id=tile, path="/alpha", response=config)
    api("project_export", output="test", format="packed", preview=False)
    file = api.root/"test"/"scene.pkg"
    project = json.loads((file.parent/"project.json").read_bytes())
    require(project["general"]["supportsaudioprocessing"] and
            isinstance(project["general"]["properties"],dict),"incomplete project metadata")
    api("scene_open",input="test/project.json",discard=True)
    require(not api("scene_status")["dirty"],"expected reopened document")
    checks = api("asset_check",root=root)
    require(not checks["counts"]["missing"] and not checks["counts"]["blocked"]
            and checks["particleCheck"]["ready"]
            and checks["particleCheck"]["instances"]==len(expected),"asset verification")
    listing = api("audio_list",root=root)
    require(not listing["issues"] and len(listing["consumers"])==10*len(RANGES),"audio inventory")
    rows = [item for item in listing["consumers"] if item["kind"]=="particle"]
    require({row["id"]:row["parameters"] for row in rows}==expected,"particle audio round-trip")
    return sha256(file.read_bytes()).hexdigest()


def read(api):
    im = capture(api)
    require(im.size==(WIDTH,HEIGHT),"incorrect window size")
    px = im.load()
    if px[12,12][1]<220:
        return [[-1]*len(RANGES) for _ in range(10)]
    return [[px[60+120*col,24+48*row][0] for col in range(len(RANGES))] for row in range(10)]


def measure(api, tones):
    samples = []
    try:
        api("native_start",width=WIDTH,height=HEIGHT)
        due = time.perf_counter()+10
        stable = 0
        while time.perf_counter()<due:
            before = read(api)
            stable = stable+1 if min(before[0])>128 else 0
            if stable>=3:
                break
            time.sleep(.045)
        else:
            im = capture(api)
            red = im.getchannel("R").point(lambda v:255 if v>20 else 0)
            raise RuntimeError(f"emitter check failed, {im.getextrema()}, {red.getbbox()}, last check {before}")
        start = time.perf_counter()
        def collect(phase, length):
            until = time.perf_counter()+length
            while time.perf_counter()<until:
                screen = read(api)
                samples.append((phase,round(time.perf_counter()-start,4),screen))
        collect("background",1.2 if tones else 3.0)
        if tones:
            with ThreadPoolExecutor(max_workers=1) as pool:
                for channel in ("left","right","both"):
                    blob = pulse(4160,channel,-40,duration=.55)
                    job = pool.submit(play,blob)
                    collect(channel,.60)
                    job.result()
                    collect("pause",.78)
    finally:
        api("native_stop")
    return samples


def particle_checks(samples):
    # The particle outlives an isolated peak. Only test absence after quiet
    # persisted longer than its .28 s lifetime. Sparse frames are inconclusive.
    summary = {}
    for row,key in enumerate(CHANNELS,1):
        high,low = [],[]
        for i,(_,t,f) in enumerate(samples):
            if t<.47:
                continue
            points = [(a,r) for _,a,r in samples[:i+1] if t-a<.43]
            if len(points)<5 or t-points[0][0]<.31 or any(b[0]-a[0]>.12 for a,b in zip(points,points[1:])):
                continue
            window = [r for _,r in points]
            for c in range(len(RANGES)):
                if max(r[row+6][c] for r in window)<=65:
                    low.append(f[row][c])
                if min(r[row+6][c] for r in window[-2:])>204:
                    high.append(f[row][c])
        summary[key] = dict(strong=len(high), present=sum(v>=128 for v in high),
                            quiet=len(low), absent=sum(v<128 for v in low))
    return summary


def assess(report, tones):
    require(report["maxError"]<=2 and report["minControl"]>128,"unexpected pulse or control pixels")
    if tones:
        for key,row in report["emitters"].items():
            require(row["strong"]>=3 and row["quiet"]>=3,
                    f"{key}: need both sustained quiet and active bands, measurement is inconclusive")
            require(row["present"]==row["strong"] and row["absent"]==row["quiet"],
                    f"{key}: unexpected particle response")


def summarize(samples):
    result = {}
    for name in dict.fromkeys(s[0] for s in samples):
        frames = [s[2] for s in samples if s[0]==name]
        measured = [[median(f[row][c] for f in frames) for c in range(len(RANGES))] for row in range(10)]
        result[name] = dict(frames=len(frames), medians=measured)
    def smooth(x):
        return x*x*(3-2*x)
    errors = [abs(f[4+i][c]-255*smooth(f[7+i][c]/255)) for _,_,f in samples
              for c in range(len(RANGES)) for i in range(3)]
    return dict(phases=result, emitters=particle_checks(samples), frames=len(samples),
                pulsePairs=len(errors),maxError=max(errors),
                over2=sum(e>2 for e in errors), minControl=min(min(f[0]) for _,_,f in samples))


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    report = {}
    with tempfile.TemporaryDirectory() as d, ExitStack() as stack:
        for mode in ("cli","mcp"):
            api=Session(stack,args.exe.resolve(),args.player.resolve() if args.player else None,
                        args.assets.resolve(),Path(d)/mode,mode=="mcp")
            report[mode]=dict(sha256=prepare(api,args.assets.resolve()))
            if mode=="mcp":
                require(report["cli"]["sha256"]==report["mcp"]["sha256"],"API mismatch")
                if args.player:
                    frames = measure(api,args.tones)
                    report.update(summarize(frames))
                    if args.detail:
                        args.detail.write_text(json.dumps(frames)+"\n",encoding="utf-8")
    return report


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe","report","assets"):
        parser.add_argument("--"+name,type=Path,required=True)
    parser.add_argument("--player",type=Path)
    parser.add_argument("--listen",action="store_true")
    parser.add_argument("--tones",action="store_true",help="play three low-level test tones with explicit consent")
    parser.add_argument("--detail",type=Path)
    args = parser.parse_args()
    if (args.player and not args.listen) or (args.tones and not args.player):
        parser.error("native readings require --player --listen, audible output also requires --tones")
    result = run(args)
    args.report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print(json.dumps(result))
    if args.player:
        assess(result,args.tones)
