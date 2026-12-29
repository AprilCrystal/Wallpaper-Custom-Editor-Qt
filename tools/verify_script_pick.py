"""Verify live translation picking on a private copy of a WPE landscape export."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
from contextlib import ExitStack
from pathlib import Path
import argparse
import ctypes
import json
import shutil
import tempfile
import time

from verify_live import Session, require
from verify_interaction import aligned


def test(api, project, target):
    api("scene_open",input=str(project))
    try:
        api("native_start",interactive=True,width=800,height=450)
        aligned(api,1)
        api("native_mode",mode="edit")
        found={}
        deadline=time.monotonic()+12
        while time.monotonic()<deadline and len(found)<2:
            for x in (248,1032):
                if x in found:
                    continue
                probe=api("native_pick",x=x,y=360)
                if probe.get("id")!=target or probe["source"]!="frame":
                    continue
                require(abs(probe["dx"]-(x-640))<6 and abs(probe["dy"])<6,"wrong shift")
                layer=api("native_click",x=x,y=360)
                if layer.get("id")!=target:
                    continue
                require(layer["canvasX"]==640 and layer["canvasY"]==360,"runtime pose persisted")
                found[x]=probe
                print("MCP" if api.mcp else "CLI",x,probe,flush=True)
            time.sleep(.07)
        require(len(found)==2 and not api("scene_status")["dirty"],"missing scripted position")
    finally:
        api("native_stop")
        api("scene_close",discard=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for opt in ("exe","player","loose","build"):
        parser.add_argument("--"+opt,required=True,type=Path)
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    with ExitStack() as stack:
        tmp=Path(stack.enter_context(tempfile.TemporaryDirectory(dir=args.build))).resolve()
        source=tmp/"sample"
        shutil.copytree(args.loose,source)
        path=source/"scene.json"
        scene=json.loads(path.read_bytes())
        require(len(scene["objects"])==1,"expected one original landscape")
        obj=scene["objects"][0]
        obj.pop("effects",None)
        obj["scale"]="0.25 0.25 1"
        obj["origin"]=dict(value="640 360 0",script="""'use strict';
export function update(value) {
    value.x = (Math.floor(engine.runtime) % 2 === 0) ? 248 : 1032;
    return value;
}
""")
        path.write_text(json.dumps(scene),encoding="utf-8")
        for i in range(2):
            api=Session(stack,args.exe.resolve(),args.player.resolve(),source,tmp/str(i),i==1)
            test(api,source/"project.json",obj["id"])


if __name__=="__main__":
    main()
