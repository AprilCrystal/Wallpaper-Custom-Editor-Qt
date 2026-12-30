# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compare original shader bars and numeric SceneScript bindings within the same frame.

Builds and reopens independent projects. No workshop scripts, tone generation,
audio recording, synthetic spectra, desktop capture or global player commands.
"""
import argparse
import ctypes
from contextlib import ExitStack
from hashlib import sha256
from itertools import product
import json
import os
from pathlib import Path
from statistics import median
import tempfile

from probe_structure import index, take
from verify_component_pixels import capture
from verify_live import Session, require, read_scene


# Only exercise the six known fragment+vertex pairs. Do not load project
# SceneScripts or any other workshop files into the live probe.
_BASIC = "cbe7c41f414468a69ff24a92007dfaa9139a7f5a8c0cd804375339a73e16fe60"
_ENHANCED = "c70a5978bff0a016a9dc4f77ede6327d06a776a74268b0d3eff2cd57f899ea3a"
_EXPECTED = {
    "65ce71ebbfcc4ba450e540336262dce3e9580cd90c4157e5f21205bedcc64493": _BASIC,
    "3ef3b5682caa3779d2b90520e77e1c6fffd28aeaafbb206eadc736830df79020": _BASIC,
    "4fb5eed2c8bf8abbdd29403cc82bb743c5350a9d37ffec48ad2b8c7edd8b7278":
        "0608e9e36f29234827179234ab8186e389dbff043df8ed80386a1fb14bb274fe",
    "8993311eeb3ea2d5be6665b0947351859a2ba5e102a8db4a870d30d12d9fc9ef": _ENHANCED,
    "5957790858cf08095bcd081d7327e960d78ca389a8871d7f71eb3ebb151e56ac": _ENHANCED,
    "604696062dfbd62c86b17f6916ef9325ae15a63656ec320121085591a5f02f3f": _ENHANCED,
}


def variants(source):
    if not source:
        return [("installed", None)]
    found = {}
    for path in sorted(source.glob("*/scene.pkg")):
        with path.open("rb") as f:
            _, base, entries = index(f, path.stat().st_size)
            for key in entries:
                if not key.lower().endswith("/simple_audio_bars.frag"):
                    continue
                data = {}
                for ext in ("frag", "vert"):
                    start, count = entries[key[:-4]+ext]
                    require(0 < count < 128 * 1024, "unexpected shader size")
                    f.seek(base+start)
                    data[ext] = take(f, count)
                digest = sha256(data["frag"]).hexdigest()
                require(_EXPECTED.get(digest) == sha256(data["vert"]).hexdigest(), "unreviewed shader pair")
                found[digest] = data
    require(set(found) == set(_EXPECTED), "missing shader pair")
    return [(key[:8], found[key]) for key in _EXPECTED]


def swap_pair(api, name, pair):
    group = name+"-source"
    api("project_export", output=group, format="loose", preview=False)
    folder = api.root / group
    entries = json.loads((folder / "wpe-package.json").read_bytes())["entries"]
    for ext, data in pair.items():
        key = "shaders/wpe/Simple_Audio_Bars."+ext
        require(entries.count(key) == 1 and (folder/key).is_file(), "missing indexed shader")
        (folder/key).write_bytes(data)
    api("scene_open", input=group+"/project.json", discard=True)


def prepare(api, assets, bands, shape, variant="installed", pair=None):
    name = f"bars-{variant}-{bands}-{shape}"
    api("scene_new",title="Audio",width=640,height=580,background="#000000",discard=True)
    id_ = api("component_add",root=str(assets),name="audio-bars")["id"]
    api("canvas_transform",id=id_,x=320,y=400)
    if pair:
        swap_pair(api,name,pair)
    params={"Bar Count":bands,"Bar Spacing":.15,"Lower/Upper Bar Bounds":"0 1"}
    keys=api("effect_stack",id=id_)["effects"][0]["passes"][0]["combos"]
    options=dict(RESOLUTION=bands,SHAPE=shape,ANTIALIAS=0,CLIP_LOW=0,CLIP_HIGH=0)
    if "BAR_STYLE" in keys:
        options.update(BAR_STYLE=0,HOLLOW=0,SEGMENT=0,HID_BTM=0,V_REMAPPING=0)
        if "SOURCE" in keys:
            options.update(SOURCE=1)
    else:
        options["A_SMOOTH_CURVE"]=0
    api("effect_update",id=id_,index=0,parameters=params,combos=options)
    for i in range(bands):
        target=api("solid_create",name=f"Reference {i}",color="#ffffff",width=int(500/bands),height=32)["id"]
        api("canvas_transform",id=target,x=20+(i+.5)*600/bands,y=208)
        config=dict(bands=bands,channel="average",aggregate="peak",first=i,last=i,low=0,high=1,gain=1)
        api("audio_bind",id=target,path="/alpha",response=config)
    # Independently authored direct script, reading the same buffer without
    # WPE's mapping. Also record the shader-to-script skew separately: the
    # renderer and SceneScript do not necessarily read the same audio tick.
    for i in range(bands):
        tile=api("solid_create",name=f"Direct {i}",color="#ffffff",width=int(500/bands),height=22)["id"]
        api("canvas_transform",id=tile,x=20+(i+.5)*600/bands,y=172)
        code=(f"const b = engine.registerAudioBuffers(engine.AUDIO_RESOLUTION_{bands});\n"
              f"export function update(value) {{return Math.min(1,b.average[{i}]);}}")
        api("script_edit",id=tile,path="/alpha",source=code)
    # Probe whether combining the native channel arrays produces the same
    # values as the independently supplied average. No RGB data leaves the test.
    for i in range(bands):
        tile=api("solid_create",name=f"Stereo {i}",color="#ffffff",width=int(500/bands),height=22)["id"]
        api("canvas_transform",id=tile,x=20+(i+.5)*600/bands,y=138)
        code=(f"const b = engine.registerAudioBuffers(engine.AUDIO_RESOLUTION_{bands});\n"
              f"export function update(value) {{return Math.min(1,(b.left[{i}]+b.right[{i}])*.5);}}")
        api("script_edit",id=tile,path="/alpha",source=code)
    for i in range(bands):
        tile=api("solid_create",name=f"Stereo binding {i}",color="#ffffff",width=int(500/bands),height=22)["id"]
        api("canvas_transform",id=tile,x=20+(i+.5)*600/bands,y=104)
        config=dict(bands=bands,channel="stereo",aggregate="peak",first=i,last=i,low=0,high=1,gain=1)
        api("audio_bind",id=tile,path="/alpha",response=config)
    # Fixed black, mid-gray and white samples verify display transfer and geometry.
    for i,value in enumerate((0,.5,1)):
        tile=api("solid_create",color="#ffffff",opacity=value,width=80,height=26)["id"]
        api("canvas_transform",id=tile,x=160+i*160,y=30)
    api("project_export",output=name,format="packed",preview=False)
    pkg=api.root/name/"scene.pkg"
    metadata=json.loads((pkg.parent/"project.json").read_bytes())
    require(metadata["general"]["supportsaudioprocessing"] and "properties" in metadata["general"],"audio metadata")
    with pkg.open("rb") as f:
        _,base,table=index(f,pkg.stat().st_size)
        for ext in ["frag","vert"]:
            key="shaders/wpe/Simple_Audio_Bars."+ext
            pos,size=table[key]
            f.seek(base+pos)
            expected=pair[ext] if pair else (assets/("zcompat/scene/shaders/2084198056/Simple_Audio_Bars."+ext)).read_bytes()
            require(take(f,size)==expected,"shader bytes changed")
    scene=read_scene(pkg)[0]
    require(len(scene["objects"])==4*bands+4,"scene assembly")
    api("scene_open",input=name+"/project.json",discard=True)
    require(not api("scene_status")["dirty"],"expected a clean reopened project")
    checks=api("asset_check",root=str(assets))
    require(not checks["counts"]["blocked"] and not checks["counts"]["missing"],"unresolved dependency")
    data=api("audio_list",root=str(assets))
    rows=data["consumers"]
    require(not data["issues"] and len(rows)==4*bands+1 and rows[0]["barCount"]==bands and
            rows[0]["resolution"]==bands and rows[0]["shape"]==shape and
            all(item["kind"]=="script" and item["managed"] for item in rows[1:bands+1]) and
            all(not item["managed"] for item in rows[bands+1:3*bands+1]) and
            all(item["managed"] for item in rows[3*bands+1:]),"binding inventory")
    return sha256(pkg.read_bytes()).hexdigest()


def measure(im,bands,shape):
    require(im.size==(640,580),"unexpected client size")
    px=im.load()
    stable=[px[160+i*160,550][0] for i in range(3)]
    if stable[-1]<240:
        return None
    heights,reference,direct=[],[],[]
    for i in range(bands):
        x=20+int((i+.5)*600/bands)
        reference.append(px[x,372][0])
        direct.append(px[x,408][0])
        column=[px[x,y][0] for y in range(30,330)]
        if shape==0:
            column.reverse()
        count=sum(p>=128 for p in column)
        heights.append(count)
        require(all((p>=128)==(i<count) for i,p in enumerate(column)),"wrong bar direction or discontinuity")
    def strip(y):
        return [px[20+int((i+.5)*600/bands),y][0] for i in range(bands)]
    return stable,heights,reference,direct,strip(442),strip(476)


def validate(api,bands,shape,frames):
    samples=[]
    black=0
    try:
        api("native_start",width=640,height=580)
        for _ in range(frames+25):
            image=capture(api)
            row=measure(image,bands,shape)
            if row:
                black+=all(hi==0 for _,hi in image.crop((20,30,620,330)).getextrema())
                samples.append(row)
            if len(samples)>=frames:
                break
    finally:
        api("native_stop")
    require(len(samples)==frames,"player did not display reference tiles")
    levels=sorted(set(tuple(s[0]) for s in samples))
    native=[abs(a-b*300/255) for _,bars,values,_,_,_ in samples for a,b in zip(bars,values)]
    direct=[abs(a-b) for _,_,generated,plain,lr,combined in samples
            for pair in [(generated,plain),(lr,combined)] for a,b in zip(*pair)]
    errors=[abs(a-b*300/255) for _,bars,_,_,_,combined in samples for a,b in zip(bars,combined)]
    return dict(bands=bands,shape=shape,reference=levels,frames=frames,comparisons=len(errors),
                blackFrames=black,
                silentFrames=sum(all(max(strip)==0 for strip in frame[1:]) for frame in samples),
                highestBar=max(max(s[1]) for s in samples),
                highestReference=max(max(strip) for s in samples for strip in s[2:]),
                unique=len({tuple(x[1]) for x in samples}),active=sum(x>1 for s in samples for x in s[1]),
                medianError=median(errors),maxError=max(errors),over2=sum(d>2 for d in errors),
                scriptMaxDelta=max(direct),scriptMismatches=sum(v!=0 for v in direct),
                nativeAverageMax=max(native),nativeAverageOver2=sum(e>2 for e in native),
                within2=all(d<=2 for d in errors))


def run(args):
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    report=[]
    sources=variants(args.source)
    with tempfile.TemporaryDirectory() as d, ExitStack() as stack:
        root=Path(d)
        for flag in [False,True]:
            key="mcp" if flag else "cli"
            api=Session(stack,args.exe.resolve(),args.player.resolve() if args.player else None,args.assets.resolve(),root/key,flag)
            for (variant,pair),bands,shape in product(sources,args.bands,args.shapes):
                digest=prepare(api,args.assets.resolve(),bands,shape,variant,pair)
                row=dict(interface=key,variant=variant,sha256=digest,bands=bands,shape=shape)
                if args.player:
                    row.update(validate(api,bands,shape,args.frames))
                print(row,flush=True)
                report.append(row)
        half=len(report)//2
        require([r["sha256"] for r in report[:half]]==[r["sha256"] for r in report[half:]],"transport mismatch")
    return report


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bands",type=int,choices=[16,32,64],nargs="+",default=[16,32,64])
    parser.add_argument("--shapes",type=int,choices=[0,1],nargs="+",default=[0,1])
    parser.add_argument("--frames",type=int,choices=range(1,121),default=20)
    parser.add_argument("--source",type=Path,help="use the six reviewed pairs in local Scene packages")
    parser.add_argument("--player",type=Path)
    parser.add_argument("--listen",action="store_true")
    parser.add_argument("--expect-silence",action="store_true",
                        help="Require an all-black bar region and four zero reference rows on every native frame")
    for k in ["exe","assets","report"]:
        parser.add_argument("--"+k,required=True,type=Path)
    args=parser.parse_args()
    if args.expect_silence and not args.player:
        parser.error("the silence check requires native playback")
    if args.player and not args.listen:
        parser.error("only enable native measurement with permission to read spectrum data")
    result=run(args)
    args.report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    if args.player:
        require(all(not r["scriptMismatches"] for r in result),"mapped alpha differs from direct script")
        if args.expect_silence:
            require(all(r["blackFrames"]==r["silentFrames"]==r["frames"] and
                        all(bg<=1 and 124<=mid<=131 and white>=253 for bg,mid,white in r["reference"])
                        for r in result), "expected silence including all four rows and calibrated black background")
        else:
            require(all(r["within2"] and r["active"] and r["unique"]>1 for r in result),
                    "silent, static or shader-to-script delta exceeds two pixels")
