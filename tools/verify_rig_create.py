# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Convert the local ordinary image references in memory. Never open a sample in the player."""
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
from pathlib import Path
import struct
import tempfile

from verify_rigs import Pair, identical, unchanged, entries, index, take, require


def find(path):
    with path.open("rb") as f:
        _, base, table = index(f, path.stat().st_size)

        def fetch(key, size=None):
            pos, length = table[key]
            f.seek(base+pos)
            return take(f, length if size is None else size)

        for row, obj in enumerate(json.loads(fetch("scene.json"))["objects"]):
            image = obj.get("image")
            if not isinstance(image, str) or image not in table:
                continue
            model = json.loads(fetch(image))
            if "puppet" in model:
                yield row, "puppet", None
                continue
            if model.get("material") not in table:
                continue
            mat = json.loads(fetch(model["material"]))
            passes = mat.get("passes", [])
            if len(passes)!=1 or len(passes[0].get("textures", []))!=1:
                continue
            name = passes[0]["textures"][0]
            if not isinstance(name, str) or "materials/"+name+".tex" not in table:
                continue
            _, flags, w,h,cw,ch = struct.unpack_from("<6I",fetch("materials/"+name+".tex",42),18)
            kind = "video" if flags&32 else "atlas" if flags&4 else "image"
            yield row,kind,(w,h,cw,ch)


def corpus(api, source, assets):
    counter = Counter()
    for i,path in enumerate(sorted(source.glob("*/scene.pkg")),1):
        signature = path.stat()
        raw = entries(path)
        scene = json.loads(raw["scene.json"])
        api("scene_open",input=str(path),discard=True)
        checked, ranges, new_files = {},[],set()
        for idx, kind, dims in find(path):
            obj = scene["objects"][idx]
            oid = obj["id"]
            counter[kind]+=1
            if kind!="image":
                api("rig_source",id=oid,fail=True)
                api("rig_create",id=oid,recipe={"bones":[dict(x=0,y=0)]},fail=True)
                continue
            before = api("rig_source",id=oid)
            locked = obj.get("locktransforms") is True
            require(before["locked"]==locked,"unexpected lock state")
            if locked:
                api("rig_create",id=oid,recipe={"bones":[dict(x=0,y=0)]},fail=True)
                require(api("rig_source",id=oid)==before,"rejected edit changed layer")
                api("layer_lock",id=oid,locked=False)
                before=api("rig_source",id=oid)
                counter["locks"]+=1
            w,h,x,y = dims
            require(tuple(before[k] for k in ("storageWidth","storageHeight","width","height"))==dims,
                    f"S{i:02d} {oid} wrong size")
            counter["padded"] += int((w,h)!=(x,y))
            counter[before["shader"]]+=1
            recipe = dict(rows=3,columns=6,play=False,binding="rigid" if idx%2 else "smooth",
                          bones=[dict(name="Root",x=-x/4,y=0),dict(name="Child",x=x/4,y=0)],
                          motions=[dict(lastFrame=6,mode="single",fps=24)])
            step = dict(op="frame",clip=1,bone=1,frame=3,angle=idx+.25)
            result = api("rig_create",id=oid,recipe=recipe,steps=[step],expected=before["signature"])
            after = api("rig_get",id=oid)
            require(after["vertices"]==28 and after["triangles"]==36 and after["instanceCount"]==0
                    and after["sha256"]==result["sha256"],"incorrect model or automatic playback")
            api("scene_undo")
            require(api("rig_source",id=oid)==before,"undo modified source")
            api("scene_redo")
            require(api("rig_get",id=oid)==after,"redo changed model")
            if locked:
                api("layer_lock",id=oid,locked=True)
                after=api("rig_get",id=oid)
                require(after["locked"],"lock not restored on working copy")
            checked[oid]=(before,after)
            obj["image"]=after["image"]
            ranges.append(["objects", idx, "image"])
            new_files.update([after["file"],after["image"]])
        output = f"skin-{i}.pkg"
        api("scene_save",output=output)
        packed = api.cli_root/output
        identical(packed,api.mcp_root/output)
        counter["assetsPreserved"] += unchanged(path,packed,scene,ranges,new_files)
        new = entries(packed)
        api("scene_open",input=output)
        graph=api("asset_check",root=str(assets))["rigCheck"]
        require(graph["ready"] and graph["instances"]==len(checked),f"S{i:02d} {graph}")
        for oid, (before,after) in checked.items():
            old_model=json.loads(raw[before["image"]])
            old_model["puppet"]=after["file"]
            require(json.loads(new[after["image"]])==old_model,"image descriptor field changed")
            require(api("rig_get",id=oid)==after,"reopen changed model")
        counter["scenes"]+=1
        counter["withCreated"]+=int(bool(checked))
        api("scene_close")
        packed.unlink()
        (api.mcp_root/output).unlink()
        require((path.stat().st_size,path.stat().st_mtime_ns)==(signature.st_size,signature.st_mtime_ns),
                "original input changed")
        print(f"S{i:02d}: {len(checked)} images",flush=True)
    for k,n in dict(scenes=31,image=357,atlas=28,video=21,puppet=45,padded=291,locks=25).items():
        require(counter[k]==n,f"{k}: {counter[k]}, expected {n}")
    return counter


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for k in ("exe","assets","source","report"):
        parser.add_argument("--"+k,type=Path,required=True)
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    with ExitStack() as stack:
        root=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(stack,args.exe.resolve(),root,args.source.resolve(),args.assets.resolve())
        stats=corpus(api,args.source.resolve(),args.assets.resolve())
    args.report.write_text(json.dumps(stats,indent=2)+"\n",encoding="utf-8")
    print(dict(stats))
