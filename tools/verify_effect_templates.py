# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline round trips for every named native template and every Scene package."""
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
from pathlib import Path
import tempfile

from PIL import Image

from probe_structure import index, take, require
from verify_canvas import Pair, identical, read_scene
from verify_particles import unchanged


def bundle(pkg, folder, name):
    with pkg.open("rb") as f:
        _,base,entries=index(f,pkg.stat().st_size)
        def get(key):
            pos,size=entries[key]
            f.seek(base+pos)
            return take(f,size)
        definition = "effects/"+name+"/effect.json"
        require(get(definition)==(folder/"effect.json").read_bytes(),"altered native effect")
        # Read the actual list as reported by the tool. Never use manifest
        # paths to choose arbitrary files outside the selected effect folder.
        expected = {k for k in entries if k.startswith(("materials/","shaders/")) and not k.endswith(".tex")}
        for path in expected:
            source = (folder/path).resolve(strict=True)
            require(source.is_relative_to(folder.resolve()) and get(path)==source.read_bytes(),"native dependency mismatch")
        for path in entries:
            if path.endswith(".tex"):
                require(path[:-4]+".png" in expected,"unpaired native image")
                require(get(path)[:9]==b"TEXV0005\0","missing texture")
        return len(expected)+1


def templates(api, assets, summary):
    root=str(assets)
    inventory=api("effect_list",root=root)["effects"]
    names={n["name"] for n in inventory}
    real={p.parent.name for p in (assets/"effects").glob("*/effect.json") if p.parent.name!="_empty"}
    require(names==real and len(names)==len(inventory)==47,"not all 47 named effects are available")
    for item in inventory:
        name=item["name"]
        location=assets/"effects"/name
        api("scene_new",title="Template",width=640,height=360,background="#000000",discard=True)
        ident=api("solid_create",color="#ffffff",width=256,height=256)["id"]
        base=api("scene_get",id=ident)
        params=dict(root=root,id=ident,name=name)
        first=api("effect_add",**params)
        state=api("scene_get",id=ident)
        api("scene_undo")
        require(api("scene_get",id=ident)==base,"incomplete undo")
        api("scene_redo")
        require(api("scene_get",id=ident)==state,"incomplete redo")
        require(api("effect_add",**params)["addedFiles"]==0,"redundant dependency")
        api("scene_undo")
        saved=api("effect_stack",id=ident)
        fx,=saved["effects"]
        require("routeIssue" not in fx and len(fx["routes"])==len(fx["passes"])==item.get("passCount",1),
                "invalid effect graph for "+name)
        settings=state["value"]["effects"][0]["passes"]
        ids=[x["id"] for x in settings]
        require(len(set(ids+[ident,first['effectId']]))==len(ids)+2,"ID collision")
        for i,route in enumerate(fx["routes"]):
            stage=fx["passes"][i]
            if route.get("command"):
                require("shader" not in stage,"command exposed as shader")
                summary["commands"]+=1
            elif not route.get("compose"):
                require(stage["material"]==route["material"] and stage["shader"],"missing shader")
            summary["historyReads"]+=sum(x["history"] for x in route["inputs"])
        check=api("asset_check",root=root)
        require(not check["issues"] and not check["counts"]["missing"] and not check["counts"]["blocked"],
                "unreadable template dependency "+name)
        for texture in api("tex_list")["entries"]:
            key=texture["entry"]
            ref=api("tex_preview",entry=key,metadataOnly=True,maxEdge=0)
            with Image.open(location/(key[:-4]+".png")) as img:
                expected=img.convert("RGBA")
            if name=="refraction":
                r,g,_,_=expected.split()
                expected=Image.merge("RGBA",(r,g,Image.new("L",img.size),Image.new("L",img.size,255)))
            require(sha256(expected.tobytes()).hexdigest()==ref["rgbaSha256"],"template TEX pixel mismatch")
            summary["tex"]+=1
        for kind in ("packed","loose"):
            dest=name+"-"+kind
            api("project_export",output=dest,format=kind,preview=False)
            a=api.cli_root/dest
            b=api.mcp_root/dest
            for file in a.rglob("*"):
                if file.is_file():
                    identical(file,b/file.relative_to(a))
            if kind=="packed":
                summary["nativeFiles"]+=bundle(a/"scene.pkg",location,name)
            api("scene_open",input=dest+"/project.json",discard=True)
            require(api("effect_stack",id=ident)==saved and api("scene_get",id=ident)==state,"effect round-trip")
            summary["exports"]+=1
        summary["templates"]+=1
        summary["passes"]+=len(settings)
        summary["multi"]+=len(settings)>1
        print(name,len(settings),flush=True)


def corpus(api,source,assets,summary):
    paths=sorted(source.glob("*/scene.pkg"))
    require(len(paths)==31,"expected the original Scene set")
    root=str(assets)
    for seq,path in enumerate(paths,1):
        original=path.stat()
        doc=read_scene(path)[0]
        api("scene_open",input=str(path),discard=True)
        for layer in doc["objects"]:
            if not layer.get("effects"):
                continue
            fx=api("effect_stack",id=layer["id"])["effects"]
            require(len(fx)==len(layer["effects"]),"lost effect")
            for entry in fx:
                require("routeIssue" not in entry and len(entry.get("routes",[]))==len(entry["passes"])>0,
                        f"unresolved S{seq} / {entry.get('file')} {entry.get('routeIssue')}")
                summary["effects"]+=1
                summary["multipass"]+=len(entry["passes"])>1
        # Add an independent layer so locked, hidden or scripted objects and
        # their original order are unaffected. Compare all original resources.
        ident=api("solid_create",color="#317fc0",width=64,height=64)["id"]
        _,_,before=table(path)
        candidates=("blur","blurprecise","glitter","shine")
        name=next(n for n in candidates if "effects/"+n+"/effect.json" not in before)
        params=dict(root=root,id=ident,name=name)
        api("effect_add",**params)
        saved=api("effect_stack",id=ident)
        require(len(saved["effects"][0]["passes"])>1,"expected multiple native passes")
        if name in ("blur","blurprecise"):
            pass_no=2 if name=="blur" else 1
            controls=dict(id=ident,index=0,parameters={"scale":"1.1 0.9"})
            api("effect_update",**controls,**{"pass":pass_no})
            edited=api("effect_stack",id=ident)
            require(edited!=saved,"missing override")
            api("scene_undo")
            require(api("effect_stack",id=ident)==saved,"pass undo")
            api("scene_redo")
            require(api("effect_stack",id=ident)==edited,"pass redo")
            saved=edited
            summary["passEdits"]+=1
        # Chain a new, independent graph after the stock template. Cover
        # stable keys, non-adjacent reads, masked lower layers, and no-op edits.
        source_info=api("effect_program",id=ident)
        presets=source_info["presets"]
        graph=dict(name="Stack",passes=[dict(presets["gain"],scale=2),presets["negative"],
                                        dict(presets["mix"],inputs=["last","gain"])])
        built=api("effect_build",id=ident,program=graph)
        require(built["index"]==1 and built["newFiles"]==11,"custom effect import")
        api("scene_undo")
        require(api("effect_stack",id=ident)==saved,"custom undo")
        api("scene_redo")
        api("effect_update",id=ident,index=1,parameters={"ratio":0.375},**{"pass":2})
        recipe=api("effect_program",id=ident,index=1)
        same=api("effect_build",id=ident,index=1,expected=recipe["expected"],program=graph)
        require(not same["changed"] and not same["newFiles"],"no-op edit mutated the graph")
        saved=api("effect_stack",id=ident)
        doc["objects"].append(api("scene_get",id=ident)["value"])
        output=f"edited{seq}.pkg"
        api("scene_save",output=output)
        file=api.cli_root/output
        identical(file,api.mcp_root/output)
        added=set(table(file)[2])-set(before)
        expected=json.loads((assets/"effects"/name/"effect.json").read_bytes())["dependencies"]
        stem=built["file"].rsplit("/",1)[0]
        private={built["file"],stem+"/source.json"}
        for stage in graph["passes"]:
            shader=stem+"_"+stage["key"]
            private.update(["materials/"+shader+".json","shaders/"+shader+".frag","shaders/"+shader+".vert"])
        require(added==({*expected,"effects/"+name+"/effect.json"}-set(before)) | private,
                "unexpected dependencies")
        summary["preservedAssets"]+=unchanged(path,file,doc,[],added)
        api("scene_open",input=output)
        require(api("effect_stack",id=ident)==saved,"scene reopen")
        require(api("effect_program",id=ident,index=1)==recipe,"custom program lost on reopen")
        summary["customGraphs"]+=1
        api("scene_close")
        file.unlink()
        (api.mcp_root/output).unlink()
        require((original.st_size,original.st_mtime_ns)==(path.stat().st_size,path.stat().st_mtime_ns),"source modified")
        summary["scenes"]+=1
        print(f"S{seq:02}: {name}",flush=True)


def table(path):
    with path.open("rb") as f:
        return index(f,path.stat().st_size)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ["exe","source","assets","report"]:
        parser.add_argument("--"+key,type=Path,required=True)
    parser.add_argument("--scope",choices=["templates","corpus","all"],default="all")
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    summary=Counter()
    with tempfile.TemporaryDirectory() as d, ExitStack() as stack:
        api=Pair(stack,args.exe.resolve(),Path(d),args.source.resolve(),args.assets.resolve())
        if args.scope!="corpus":
            templates(api,args.assets.resolve(),summary)
        if args.scope!="templates":
            corpus(api,args.source.resolve(),args.assets.resolve(),summary)
    print(dict(summary))
    args.report.write_text(json.dumps(summary,indent=2)+"\n",encoding="utf-8")
