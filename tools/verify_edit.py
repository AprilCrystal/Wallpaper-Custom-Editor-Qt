"""Opt-in serial phase 9 tests. Runs the trusted 31 scenes on the real player."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
from contextlib import ExitStack
import json
from pathlib import Path
import tempfile

from verify_interaction import aligned
from verify_live import Session, ROOT, digest, require, read_scene, close, check_snapshot


def reject(api, name, **params):
    before=api("scene_status")
    try:
        api(name, **params)
    except ValueError as e:
        require("lock" in str(e).lower() and before==api("scene_status"), "unexpected lock failure")
    else:
        raise ValueError("lock was ignored")


def verify(api, pkg, target, scene, controls):
    status=api("scene_open",input=str(pkg))
    lookup={o["id"]:o for o in scene["objects"]}
    chain=[target]
    while "parent" in lookup[chain[-1]]:
        chain.append(lookup[chain[-1]]["parent"])
    locks=[i for i in reversed(chain) if lookup[i].get("locktransforms")]
    if locks:
        reject(api,"canvas_transform",id=target,rotation=25)
        for i in locks:
            api("layer_lock",id=i,locked=False)
    original=api("canvas_select",id=target)
    params=dict(scaleX=original["scaleX"]*.91,scaleY=original["scaleY"]*.91,rotation=original["rotation"]+7)
    outfile=api.root/"transformed.pkg"
    try:
        start=api("native_start",width=640,height=360,interactive=True)
        aligned(api,1)
        api("native_mode",mode="edit")
        view=scene["general"]["orthogonalprojection"]
        hit=api("native_pick",x=view["width"]/2,y=view["height"]/2)
        require(hit["source"] in ("frame","document","none"),"unknown hit basis")
        require(api("canvas_selection")["ids"]==[target],"probe changed selection")
        state=api("native_transform",**params)
        require(state["windowName"]!=start["windowName"],"no native refresh")
        _,viewport=aligned(api,1)
        require(viewport["mode"]=="edit" and api("scene_status")["undoCount"]==len(locks)+1,"history")
        for k,v in params.items(): close(state["layer"][k],v)
        for k in ("x","y","canvasX","canvasY"): close(state["layer"][k],original[k])
        api("scene_save",output=outfile.name)
        if api.mcp: check_snapshot(api.root,controls,outfile)
    finally:
        api("native_stop")
    require(not list(api.root.glob("wpe-native-*")), "snapshot leaked")
    api("scene_undo")
    require(api("canvas_state")==original,"transform undo")
    api("scene_redo")
    require(api("canvas_state")==state["layer"],"transform redo")
    api("scene_open",input=outfile.name)
    require(api("canvas_select",id=target)==state["layer"],"transform reopen")

    copy,=api("layer_duplicate")["ids"]
    require(copy not in lookup and copy!=target,"copy ID collision")
    for key in ("image","origin","angles","scale","visible"):
        if key in lookup[target]:
            require(api("scene_get",id=copy,path="/"+key)==api("scene_get",id=target,path="/"+key),"copy changed "+key)
    api("canvas_select",id=target,toggle=True)
    group,=api("layer_group",name="WPE test")["ids"]
    require(api("scene_get",id=copy,path="/parent")=={"value":group},"wrong copy parent")
    require(api("scene_get",id=target,path="/parent")=={"value":group},"wrong source parent")
    for k in ("canvasX","canvasY"): close(api("canvas_state",id=target)[k],original[k])
    for direction in ("back","up","front","down","front"):
        api("layer_order",direction=direction)
        nodes=api("scene_tree")["nodes"]
        if direction in ("back","front"):
            require(nodes[0 if direction=="back" else -1]["id"] in (target,copy,group),"wrong draw order")
    api("layer_lock",locked=True)
    reject(api,"layer_delete")
    reject(api,"canvas_drag",id=copy,dx=1,dy=1)
    api("scene_save",output="arranged.pkg")
    api("scene_open",input="arranged.pkg")
    require(api("canvas_state",id=copy)["locked"],"lock did not survive reopen")
    api("layer_lock",id=group,locked=False)
    api("layer_delete")
    require(api("scene_status")["objects"]==status["objects"]-1,"wrong delete size")
    api("scene_undo")
    require(api("scene_status")["objects"]==status["objects"]+2,"wrong group restore")
    api("scene_redo")
    api("scene_close",discard=True)
    outfile.unlink()
    return dict(layer=target,unlocked=len(locks),copy=copy,group=group,matchedFrames=2)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--samples", nargs="+")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    player = args.player.resolve(strict=True)
    exe = args.exe.resolve(strict=True)
    report = args.report.resolve()
    require(report.suffix==".json" and not report.is_relative_to(source) and
            not report.is_relative_to(player.parent) and not args.report.is_symlink(), "use a separate report")
    baseline = json.loads((ROOT/"docs/sample-summary.json").read_bytes())["packages"]
    refs = json.loads((ROOT/"docs/phase5-validation.json").read_bytes())["packages"]
    packages = sorted(source.glob("*/scene.pkg"))
    require(len(packages)==len(refs)==len(baseline)==31, "unexpected sample set")
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    records = {}
    signature = digest(exe).hex()
    helper = digest(exe.with_name("wpe-capture.exe")).hex()
    if report.exists():
        old = json.loads(report.read_bytes())
        require(old.get("phase")==9 and old.get("exeSha256")==signature and old.get("captureSha256")==helper, "different build or report")
        records.update(old["packages"])
    with ExitStack() as stack:
        tmp = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=report.parent)))
        apis = [Session(stack, exe, player, source, tmp/name, name=="mcp") for name in ("cli","mcp")]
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
            parents={o["parent"] for o in scene["objects"] if "parent" in o}
            lookup={o["id"]:o for o in scene["objects"]}
            def locked(o):
                return o.get("locktransforms", False) or ("parent" in o and locked(lookup[o["parent"]]))
            target=min((o for o in images if o["id"] not in parents),key=locked)["id"]
            cli, mcp = [verify(api,path,target,scene,controls) for api in apis]
            require(digest(apis[0].root/"arranged.pkg")==digest(apis[1].root/"arranged.pkg"), "different package bytes")
            for api in apis: (api.root/"arranged.pkg").unlink()
            require(cli==mcp and original==digest(path) and raw==meta.read_bytes(),"interface or source mismatch")
            records[label]=cli
            results = dict(phase=9, exeSha256=signature, captureSha256=helper, samples=len(records), interfaces=["cli","mcp"],
                           verifiedFrames=sum(r["matchedFrames"] for r in records.values())*2, packages=records)
            with tempfile.NamedTemporaryFile(dir=report.parent, delete=False) as f:
                f.write((json.dumps(results,indent=2)+"\n").encode())
            Path(f.name).replace(report)
            print(label, "CLI and MCP passed", flush=True)


if __name__=="__main__":
    main()
