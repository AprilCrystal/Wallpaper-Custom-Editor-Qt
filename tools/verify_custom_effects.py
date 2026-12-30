# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check custom effects with an isolated project, with optional serial native RGB tests."""
import argparse
from contextlib import ExitStack
import ctypes
from hashlib import sha256
import json
import os
from pathlib import Path
import tempfile
import time
from PIL import Image

from probe_structure import index, take
from verify_component_pixels import capture
from verify_live import Session, require, read_scene


BASE=(28,112,204)
SECOND=(190,62,110)


def prepare(api,assets):
    api("scene_new",title="Custom",width=640,height=320,background="#000000",discard=True)
    for name,color in (("primary",BASE),("secondary",SECOND)):
        Image.new("RGB",(120,120),color).save(api.root/(name+".png"))
    recipe={}
    secondary=None
    for i in range(8):
        img=api("image_import",path=("secondary" if i==1 else "primary")+".png",name=f"Test {i}")
        layer=img["id"]
        api("canvas_transform",id=layer,x=80+160*(i%4),y=240-160*(i//4))
        if i==1:
            secondary=img["texture"]
        if i<=1:
            continue
        spec=api("effect_program",id=layer)
        presets=spec["presets"]
        gain,negative,mix=(presets[k] for k in ("gain","negative","mix"))
        # One read of the preceding pass, one explicit read of a different
        # pass. A second mix reads a project texture rather than a target.
        parts={2:[negative],3:[gain],4:[gain,negative],5:[gain,negative],
               6:[dict(gain,scale=2),negative,dict(mix,inputs=["last","gain"])],
               7:[dict(mix,inputs=["source","tex:"+secondary])]}[i]
        program=dict(name="Colour "+str(i),passes=parts)
        start=api("scene_status")
        draft=api("effect_build",id=layer,program=program,validateOnly=True)
        require(not draft["changed"] and not draft["compiledByPlayer"] and api("scene_status")==start,"draft mutation")
        result=api("effect_build",id=layer,program=program)
        require(draft["file"]==result["file"] and result["changed"],"draft mismatch")
        if i in (3,4,5,6):
            api("effect_update",id=layer,index=0,parameters={"gain":0.5})
        if i==5:
            # Reorder after changing the first parameter. Its value must move with its pass.
            previous=api("effect_program",id=layer,index=0)
            program["passes"]=list(reversed(parts))
            api("effect_build",id=layer,index=0,expected=previous["expected"],program=program)
            api("scene_undo")
            require(api("effect_program",id=layer,index=0)==previous,"edit undo")
            api("scene_redo")
            require(api("effect_stack",id=layer)["effects"][0]["passes"][1]["parameters"]["gain"]==0.5,
                    "lost moved override")
        if i in (6,7):
            api("effect_update",id=layer,index=0,parameters={"ratio":0.25},**{"pass":len(parts)-1})
        if i==7:
            inputs=api("effect_stack",id=layer)["sources"]
            require(any(x["effect"]==0 and x["slot"]==1 and x["entry"]==secondary and x["width"]==120
                        for x in inputs),"secondary TEX missing from the preview panel")
        recipe[layer]=api("effect_program",id=layer,index=0)
        require(recipe[layer]["program"]==program,"recipe round trip")
    # The texture catalog is project-wide and grows with each imported tile.
    for layer in recipe:
        recipe[layer]=api("effect_program",id=layer,index=0)
    api("project_export",output="probe",preview=False,format="packed")
    path=api.root/"probe"/"scene.pkg"
    manifest=json.loads((path.parent/"project.json").read_bytes())
    require(isinstance(manifest.get("general",{}).get("properties"),dict),"missing property map")
    scene=read_scene(path)[0]
    require(len(scene["objects"])==8,"missing tiles")
    with path.open("rb") as f:
        _,base,entries=index(f,path.stat().st_size)
        def read(key):
            offset,length=entries[key]
            f.seek(base+offset)
            return take(f,length)
        for obj in scene["objects"][2:]:
            fx,=obj["effects"]
            definition=json.loads(read(fx["file"]))
            source=recipe[obj["id"]]["program"]
            for key in definition["dependencies"]:
                require(key in entries,"unresolved dependency")
            require(len(definition["passes"])==len(fx["passes"])==len(source["passes"]),"incomplete passes")
            for record,step in zip(definition["passes"],source["passes"]):
                material,=json.loads(read(record["material"]))["passes"]
                for field,suffix in (("vertex",".vert"),("fragment",".frag")):
                    code=step[field]
                    if field=="vertex" and code=="auto":
                        code=spec["intermediateVertex" if "target" in record else "outputVertex"]
                    require(read("shaders/"+material["shader"]+suffix)==code.encode(),"altered shader")
    for output in ("loose","probe"):
        if output=="loose":
            api("project_export",output=output,preview=False,format="loose")
        api("scene_open",input=output+"/project.json",discard=True)
        state=api("asset_check",root=str(assets))
        require(not state["issues"] and not state["counts"]["missing"] and not state["counts"]["blocked"],
                "unresolved files")
        for layer,spec in recipe.items():
            actual=api("effect_program",id=layer,index=0)
            # Archive order is not stable when reopening loose files.
            for data in (spec,actual):
                data["textures"].sort()
            require(actual==spec,"reopened source mismatch")
    return sha256(path.read_bytes()).hexdigest()


def reference():
    return [BASE,SECOND,tuple(255-x for x in BASE),tuple(x/2 for x in BASE),
            tuple(255-x/2 for x in BASE),tuple((255-x)/2 for x in BASE),
            tuple(0.75*(255-x/2)+0.25*x/2 for x in BASE),
            tuple(0.75*x+0.25*y for x,y in zip(BASE,SECOND))]


def live(api):
    seen=[]
    expected=reference()
    try:
        api("native_start",width=640,height=320)
        due=time.perf_counter()+12
        while len(seen)<12 and time.perf_counter()<due:
            image=capture(api).convert("RGB")
            require(image.size==(640,320),"wrong frame size")
            data=[[image.getpixel((80+160*(i%4)+x,80+160*(i//4)+y)) for x in (-28,0,28) for y in (-28,0,28)]
                  for i in range(8)]
            if any(abs(a-b)>2 for sample,ref in zip(data[:2],expected) for a,b in zip(sample[4],ref)):
                continue
            seen.append(data)
    finally:
        api("native_stop")
    require(len(seen)==12,"not enough frames with visible control tiles")
    error=[max(abs(a-b) for frame in seen for point in frame[i] for a,b in zip(point,expected[i])) for i in range(8)]
    return dict(samples=len(seen)*8*9,colors=[tile[4] for tile in seen[-1]],maxError=error)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("assets","exe","report"):
        parser.add_argument("--"+key,type=Path,required=True)
    parser.add_argument("--player",type=Path)
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    os.environ["WPE_TEST_UNATTENDED"]="1"
    results={}
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        for mode in ("cli","mcp"):
            api=Session(stack,args.exe.resolve(),args.player.resolve() if args.player else None,
                        args.assets.resolve(),Path(folder)/mode,mode=="mcp")
            result=dict(sha256=prepare(api,args.assets.resolve()))
            if args.player:
                result.update(live(api))
            print(mode,result,flush=True)
            results[mode]=result
    args.report.write_text(json.dumps(results,indent=2)+"\n",encoding="utf-8")
    require(results["mcp"]==results["cli"],"CLI/MCP divergence")
    if args.player:
        require(max(results["cli"]["maxError"])<=2,"unexpected native RGB output")
