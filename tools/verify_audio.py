# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline audio compatibility, lossless editing and interface parity. No audio I/O."""
import argparse
from collections import Counter
from contextlib import ExitStack
from copy import deepcopy
import ctypes
import json
import os
from pathlib import Path
import tempfile

from probe_structure import require
from verify_canvas import Pair, identical, read_scene
from verify_particles import unchanged, set_value


def override(table, key, value):
    if isinstance(table.get(key), dict):
        require("value" in table[key], "unknown parameter binding")
        table[key]["value"] = value
    else:
        table[key] = value


def effects(api, layer, rows, total):
    id_ = layer["id"]
    before = deepcopy(layer)
    stack = api("effect_stack", id=id_)["effects"]
    steps = []
    invalid = []
    for entry in rows:
        index, p = entry["index"], entry["pass"]
        current = stack[index]["passes"][p]
        base = layer["effects"][index]["passes"][p]
        params = current["parameters"]
        cmd = {"index":index, "pass":p}
        if "Bar Count" in params and "RESOLUTION" in current["combos"]:
            total["bars"] += 1
            total["fractionalCount"] += int(params["Bar Count"]) != params["Bar Count"]
            if "Bar Count" in (base.get("constantshadervalues") or {}):
                raw = base["constantshadervalues"]["Bar Count"]
                if isinstance(raw,dict):
                    raw = raw["value"]
                require(raw==params["Bar Count"], "lost original bar count")
            cmd["parameters"] = {"Bar Count": 31.375}
            cmd["combos"] = {"RESOLUTION":64}
            for key in ("Anti-alias blurring", "Minimum Height (Will be multiplied by the bar width)"):
                if key in params and key+" " in params:
                    total["keyPairs"] += 1
                    a,b = (".04 .05",".02 .01") if "blurring" in key else (.25,.75)
                    cmd["parameters"].update({key:a,key+" ":b})
            invalid.append({"index":index,"pass":p,"combos":{"RESOLUTION":42}})
        elif "AUDIOPROCESSING" in current["combos"]:
            total["audioOptions"] += 1
            require(current["combos"]["AUDIOPROCESSING"] == entry["mode"], "wrong audio mode")
            cmd["combos"] = {"AUDIOPROCESSING": 2 if entry["mode"]==3 else 1}
            cmd["parameters"] = dict(frequencymin=2,frequencymax=7,audiobounds=".08 .75")
            for bad in [dict(frequencymin=1.5),dict(frequencymin=8,frequencymax=6),
                        dict(audiobounds=".6 .6"),dict(audiobounds=".2 1.5")]:
                invalid.append({"index":index,"pass":p,"parameters":bad})
        else:
            continue
        for key, value in cmd["parameters"].items():
            if base.get("constantshadervalues") is None:
                base["constantshadervalues"]={}
            override(base["constantshadervalues"],key,value)
        for key,value in cmd["combos"].items():
            if base.get("combos") is None:
                base["combos"]={}
            override(base["combos"],key,value)
        steps.append(cmd)
    if not steps:
        return False
    locked = api("script_targets",id=id_)["locked"]
    if locked:
        api("effect_batch",id=id_,steps=steps,fail=True)
        api("layer_lock",id=id_,locked=False)
        total["lockedLayers"] += 1
    for command in invalid[:4]:
        api("effect_batch",id=id_,steps=steps[:1]+[command],fail=True)
    require(api("scene_get",id=id_)["value"]["effects"]==before["effects"],"failed edit changed layer")
    api("effect_batch",id=id_,steps=steps)
    require(api("scene_get",id=id_)["value"]["effects"]==layer["effects"],"unexpected effect changes")
    for row in rows:
        if "mode" not in row:
            continue
        path = f'/effects/{row["index"]}/passes/{row["pass"]}/constantshadervalues/'
        config = dict(bands=16,first=2,last=4,channel="stereo",aggregate="peak",gain=1,low=0,high=1)
        for key in ("frequencymin","frequencymax"):
            api("audio_bind",id=id_,path=path+key,response=config,fail=True)
        total["protectedBandPairs"] += 1
        break
    api("scene_undo")
    require(api("scene_get",id=id_)["value"]["effects"]==before["effects"],"effect undo")
    api("scene_redo")
    for entry in rows:
        if "audioInput" not in entry:
            continue
        source = entry["audioInput"]
        total["requestedExternal"] += source["mode"]=="external"
        require(source["binding"]=="unassigned" and source["editable"],
                "recheck the external input fixture before replacing a binding")
        address = {"id":id_, "index":entry["index"], "pass":entry["pass"]}
        catalog = api("effect_stack",id=id_)
        require(catalog["effects"][entry["index"]]["passes"][entry["pass"]]["audioInput"] == source,
                "an unrelated parameter edit changed the external input")
        # Reuse an indexed texture solely to test round-trip wiring. Do not
        # execute the workshop scene or claim it is actual signal data.
        texture = catalog["audioTextures"][0]
        api("effect_audio_source",**address,mode="external",fail=True)
        api("effect_audio_source",**address,mode="external",texture=texture)
        consumers = api("audio_list",id=id_)["consumers"]
        require(any(c.get("state")=="external-bound" and all(c.get(k)==v for k,v in address.items())
                    for c in consumers), "external binding")
        api("scene_undo")
        require(api("scene_get",id=id_)["value"]["effects"] == layer["effects"],"external undo")
        api("scene_redo")
        base = layer["effects"][entry["index"]]["passes"][entry["pass"]]
        inputs = base.get("textures") or []
        while len(inputs) < 2:
            inputs.append(None)
        inputs[1] = texture[10:-4]
        base["textures"] = inputs
        base["combos"]["SOURCE"] = 0
        base["combos"]["HasExternalAudioBuffer"] = 1
        total["externalSlots"] += 1
    if locked:
        api("layer_lock",id=id_,locked=True)
    require(api("scene_get",id=id_)["value"]==layer,"effect redo or lock")
    total["effectLayers"] += 1
    return True


def response(api, layer, target, total):
    where = dict(id=target["id"],path=target["path"])
    original = deepcopy(layer)
    settings = dict(bands=64,first=3,last=12,channel="right",aggregate="mean",
                    gain=1.42,low=.08,high=.92)
    for value in [dict(channel="side"),dict(first=-1),dict(last=64),dict(first=17),dict(high=1.01)]:
        api("audio_bind",**where,response=settings | value,fail=True)
    require(api("audio_bind",**where,response=settings)["changed"],"no binding")
    after = api("script_get",**where)
    code = after["script"]
    require("engine.AUDIO_RESOLUTION_64" in code and "buffers.right" in code,"wrong script")
    if not isinstance(layer.get("alpha"),dict):
        layer["alpha"]={"value":layer.get("alpha",1)}
    layer["alpha"]["script"]=code
    require(api("scene_get",id=target["id"])["value"]==layer, "unrelated change")
    api("scene_undo")
    require(api("scene_get",id=target["id"])["value"]==original,"incomplete binding undo")
    api("scene_redo")
    api("audio_bind",**where,response=None,expectedHash=after["sha256"])
    api("scene_undo")
    require(api("scene_get",id=target["id"])["value"]==layer,"undo detach")
    total["bindings"] += 1


def particles(api, root):
    api("scene_new",discard=True,title="Audio",width=640,height=360,background="#000000")
    p = api("component_add",root=root,name="particle-basic")["id"]
    info = dict(root=root,id=p)
    start = api("particle_get",**info)
    for bad in [dict(audioprocessingmode=4),dict(audioprocessingmode=1.5),
                dict(audioprocessingfrequencystart=3,audioprocessingfrequencyend=1),
                dict(audioprocessingbounds=".75 .2"),dict(audioprocessingbounds=".1 1.2")]:
        api("particle_edit",**info,steps=[set_value("emitter",0,**bad)],fail=True)
    require(api("particle_get",**info)==start,"invalid particle write")
    changed = dict(audioprocessingmode=3,audioprocessingfrequencystart=0,
                   audioprocessingfrequencyend=3,audioprocessingbounds=".05 .96")
    api("particle_edit",**info,steps=[set_value("emitter",0,**changed)])
    active = api("audio_list",**info)
    row = active["consumers"][0]
    require(row["parameters"]==changed and row["state"]=="configured","particle audio")
    api("scene_undo")
    require(api("particle_get",**info)==start,"particle audio undo")
    api("scene_redo")
    api("project_export",output="particle",format="packed",preview=False)
    for d in [api.cli_root,api.mcp_root]:
        meta=json.loads((d/"particle/project.json").read_bytes())
        require(meta["general"]["supportsaudioprocessing"],"missing audio metadata")
    api("scene_open",input="particle",discard=True)
    require(api("audio_list",**info)==active,"particle audio round-trip")


def run(args):
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"expected 31 samples")
    total=Counter()
    root=str(args.assets.resolve())
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        api=Pair(stack,args.exe.resolve(),Path(folder),args.source.resolve(),args.assets.resolve())
        particles(api,root)
        for i,pkg in enumerate(paths,1):
            original=pkg.stat()
            doc=read_scene(pkg)[0]
            api("scene_open",input=str(pkg.resolve()),discard=True)
            inventory=api("audio_list",root=root)
            require(not inventory["issues"],"incomplete inventory")
            entries=inventory["consumers"]
            for entry in entries:
                total[entry["kind"]+"_"+entry["state"]]+=1
            edits=[]
            targets=[t for t in inventory["targets"] if t["path"]=="/alpha" and not t["reason"]]
            for idx,layer in enumerate(doc["objects"]):
                rows=[e for e in entries if e["kind"]=="effect" and e["id"]==layer["id"]]
                modified=rows and effects(api,layer,rows,total)
                if targets and targets[0]["id"]==layer["id"]:
                    response(api,layer,targets[0],total)
                    modified=True
                if modified:
                    edits.append(("objects",idx))
            final=api("audio_list",root=root)
            name=f"test{i}.pkg"
            api("scene_save",output=name)
            a,b=api.cli_root/name,api.mcp_root/name
            identical(a,b)
            total["preservedAssets"]+=unchanged(pkg,a,doc,edits,set())
            api("scene_open",input=name)
            require(api("audio_list",root=root)==final,"changed audio references after reopen")
            api("scene_close")
            a.unlink()
            b.unlink()
            require((original.st_size,original.st_mtime_ns)==(pkg.stat().st_size,pkg.stat().st_mtime_ns),"source changed")
            total["scenes"]+=1
            print(f"S{i:02d}  {len(entries)} declarations, {len(edits)} edited layers",flush=True)
    require(total["bars"]==34 and total["audioOptions"]==236 and total["keyPairs"]>0,"sample coverage")
    require(total["externalSlots"]==11 and total["requestedExternal"]==1,"unexpected external sampler population")
    return dict(total)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for k in ("exe","assets","source","report"):
        parser.add_argument("--"+k,required=True,type=Path)
    args=parser.parse_args()
    if os.name=="nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    result=run(args)
    args.report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print(result)
