"""Opt-in native playback of edited copies of the 31 trusted test packages."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
from contextlib import ExitStack
import json
import os
from pathlib import Path
import tempfile
import time

from PIL import Image
from probe_structure import SCENE, index, same_bytes, take
from verify_interaction import aligned
from verify_live import Session, ROOT, digest, require, read_scene, check_snapshot


def fixture(api):
    # A binary step makes accidental channel changes or an inverted mask detectable.
    test = Image.new("RGB", (64, 32))
    test.paste("white", (32, 0, 64, 32))
    test.save(api.root/"mask.png")


def check_assets(pkg, saved, assets):
    with pkg.open("rb") as src, saved.open("rb") as out:
        _, first, before = index(src, pkg.stat().st_size)
        _, last, after = index(out, saved.stat().st_size)
        for key, (offset, size) in before.items():
            if key == SCENE:
                continue
            start, length = after[key]
            require(length == size, "changed asset size")
            src.seek(first + offset)
            out.seek(last + start)
            same_bytes(src, out, size)
        native = {"particles/examplecursorfollow.json": assets/"particles/examplecursorfollow.json"}
        for ext in ("vert","frag"):
            native["shaders/wpe/Simple_Audio_Bars."+ext] = assets/("zcompat/scene/shaders/2084198056/Simple_Audio_Bars."+ext)
        for group, variant in (("interactive",0),("snow",1)):
            folder = assets/"presets"/group
            deps = json.loads((folder/"preset.json").read_bytes())["variants"][variant]["dependencies"]
            native.update({key:folder/key for key in deps})
        for key, path in native.items():
            start, length = after[key]
            out.seek(last + start)
            require(take(out,length)==path.read_bytes(),"changed native asset")
        return len(before)-1, len(native)


def inspect(api, scene):
    # Inspect each original instance, including layers skipped during static rendering.
    totals = dict(layers=0,effects=0,passes=0,parameters=0,maskSlots=0,assignedMasks=0)
    for obj in scene["objects"]:
        if not (obj.get("effects") or "particle" in obj):
            continue
        stack=api("effect_stack",id=obj["id"])
        require(len(stack["effects"])==len(obj.get("effects") or []),"missing effects")
        totals["layers"]+=1
        for effect in stack["effects"]:
            totals["effects"]+=1
            for step in effect["passes"]:
                totals["passes"]+=1
                totals["parameters"]+=len(step["parameters"])
                totals["maskSlots"]+=len(step["masks"])
                totals["assignedMasks"]+=sum(mask["active"] for mask in step["masks"])
    return totals


def verify(api, pkg, assets, scene, controls, burst=False):
    api("scene_open",input=str(pkg))
    existing=inspect(api,scene)
    fixture(api)
    root = str(assets)
    ids = {}
    for name in ("snow/1","interactive/0","cursor-follow","audio-bars"):
        ids[name] = api("component_add",name=name,root=root)["id"]
    snow = ids["snow/1"]
    api("particle_update",id=snow,parameters=dict(rate=0.75,size=1.25,colorn="1 0.8 0.7"))
    require(api("effect_stack",id=snow)["particle"]["size"]==1.25,"instance override")
    api("component_follow",id=snow,enabled=True)
    require(api("effect_stack",id=snow)["follow"],"missing cursor script")
    api("component_follow",id=snow,enabled=False)
    audio = ids["audio-bars"]
    api("effect_add",id=audio,root=root,name="opacity")
    api("effect_add",id=audio,root=root,name="tint")
    api("effect_move",id=audio,index=1,to=2)
    api("effect_mask",id=audio,index=2,slot=1,path="mask.png")
    stack = api("effect_stack",id=audio)
    mask = stack["effects"][2]["passes"][0]["masks"][0]
    require(mask["active"] and mask["slot"]==1,"not masked")
    api("effect_mask",id=audio,index=2,slot=1,clear=True)
    api("effect_mask",id=audio,index=2,slot=1,texture=mask["texture"])
    api("effect_remove",id=audio,index=1)
    api("scene_undo")
    require(stack==api("effect_stack",id=audio),"lost stack or mask")
    outfile=api.root/"components.pkg"
    try:
        start=api("native_start",width=640,height=360,interactive=True)
        aligned(api,1)
        api("native_mode",mode="edit")
        begin=time.monotonic()
        if burst:
            edits=[dict(index=0,parameters={"Bar Count":n}) for n in [16,20,28,26,24]]
            edits.extend([dict(index=0,parameters={"Bar Color":"0.4 0.9 1"}),
                          dict(index=0,combos={"RESOLUTION":16,"SHAPE":1})])
            api("effect_batch",id=audio,steps=edits)
        else:
            api("effect_update",id=audio,index=0,parameters={"Bar Count":24,"Bar Color":"0.4 0.9 1"},
                combos={"RESOLUTION":16,"SHAPE":1})
        _,view=aligned(api,1)
        elapsed=round(1000*(time.monotonic()-begin))
        require(view["mode"]=="edit" and api("native_status")["windowName"]!=start["windowName"],"missing live refresh")
        api("scene_save",output=outfile.name)
        if api.mcp:
            check_snapshot(api.root,controls,outfile)
            meta=next(api.root.glob("wpe-native-*/project/project.json"))
            require(json.loads(meta.read_bytes())["general"]["supportsaudioprocessing"],"audio not enabled")
    finally:
        api("native_stop")
    require(not list(api.root.glob("wpe-native-*")),"preview leaked")
    edited=api("effect_stack",id=audio)
    first=edited["effects"][0]["passes"][0]
    require(first["parameters"]["Bar Count"]==24 and first["combos"]["RESOLUTION"]==16,"audio edit")
    api("scene_undo")
    require(stack==api("effect_stack",id=audio),"undo")
    api("scene_redo")
    require(edited==api("effect_stack",id=audio),"redo")
    api("scene_open",input=outfile.name)
    require(edited==api("effect_stack",id=audio),"reopen")
    before=scene["objects"]
    after=api("scene_get",path="/objects")["value"]
    require(after[:len(before)]==before and len(after)==len(before)+4,"changed source layers")
    api("scene_close")
    return dict(matchedFrames=2,addedLayers=4,effects=len(edited["effects"]),maskSlot=mask["slot"],existing=existing),elapsed


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--samples", nargs="+")
    parser.add_argument("--batch",action="store_true",help="Seven pass changes in one undoable update")
    parser.add_argument("--isolated",action="store_true",help="Keep the Qt host and native viewport outside the desktop")
    parser.add_argument("--assets", type=Path, required=True)
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    player = args.player.resolve(strict=True)
    exe = args.exe.resolve(strict=True)
    assets = args.assets.resolve(strict=True)
    report = args.report.resolve()
    require(report.suffix==".json" and not report.is_relative_to(source) and
            not report.is_relative_to(player.parent) and not args.report.is_symlink(), "use a separate report")
    baseline = json.loads((ROOT/"docs/sample-summary.json").read_bytes())["packages"]
    refs = json.loads((ROOT/"docs/phase5-validation.json").read_bytes())["packages"]
    packages = sorted(source.glob("*/scene.pkg"))
    require(len(packages)==len(refs)==len(baseline)==31, "unexpected sample set")
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    if args.isolated:os.environ['WPE_TEST_UNATTENDED']='1'
    phase=13 if args.batch or args.isolated else 10
    records = {}
    signature = digest(exe).hex()
    helper = digest(exe.with_name("wpe-capture.exe")).hex()
    if report.exists():
        old = json.loads(report.read_bytes())
        require(old.get("phase")==phase and old.get("burst",False)==args.batch and old.get("isolated",False)==args.isolated
                and old.get("exeSha256")==signature and old.get("captureSha256")==helper, "different build or report")
        records.update(old["packages"])
    with ExitStack() as stack:
        tmp = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=report.parent)))
        apis = [Session(stack, exe, player, source, tmp/name, name=="mcp",assets) for name in ("cli","mcp")]
        for path, ref, base in zip(packages, refs, baseline):
            label = ref["sample"]
            if label in records or (args.samples and label not in args.samples):
                continue
            print(label, "checking", flush=True)
            require(path.stat().st_size == base["bytes"] and label==base["sample"], "sample mismatch")
            original = digest(path)
            meta = path.with_name("project.json")
            raw = meta.read_bytes()
            controls = json.loads(raw)["general"]["properties"]
            scene,images,texts=read_scene(path)
            (cli,lat1),(mcp,lat2) = [verify(api,path,assets,scene,controls,args.batch) for api in apis]
            require(digest(apis[0].root/"components.pkg")==digest(apis[1].root/"components.pkg"), "different package bytes")
            unchanged,native=check_assets(path,apis[0].root/"components.pkg",assets)
            for api in apis: (api.root/"components.pkg").unlink()
            require(cli==mcp and original==digest(path) and raw==meta.read_bytes(),"interface or source mismatch")
            records[label]=dict(**cli,originalFiles=unchanged,nativeFiles=native,refreshMs=[lat1,lat2])
            results = dict(phase=phase, burst=args.batch, isolated=args.isolated, exeSha256=signature, captureSha256=helper, samples=len(records), interfaces=["cli","mcp"],
                           verifiedFrames=sum(r["matchedFrames"] for r in records.values())*2, packages=records)
            with tempfile.NamedTemporaryFile(dir=report.parent, delete=False) as f:
                f.write((json.dumps(results,indent=2)+"\n").encode())
            Path(f.name).replace(report)
            print(label, "CLI and MCP passed", flush=True)


if __name__=="__main__":
    main()
