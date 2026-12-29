"""Offline CLI/MCP regression on a selected local library and three known sample layers."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
import ctypes
import json
from pathlib import Path
import tempfile

from verify_canvas import Pair, identical, require


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--assets", type=Path, required=True)
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    paths = sorted(source.glob("*/scene.pkg"))
    assets = args.assets.resolve(strict=True)
    root = str(assets)
    require(len(paths)==31,"expected reference corpus")
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    with ExitStack() as stack:
        tmp = Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api = Pair(stack,args.exe.resolve(strict=True),tmp,source,assets)
        items=api("component_list",root=root)["components"]
        effects=api("effect_list",root=root)["effects"]
        api("scene_new",title="Library",width=1920,height=1080,background="#112233")
        for item in items:
            added=api("component_add",root=root,name=item["name"])
            if item["name"]=="audio-bars":
                audio=added["id"]
        require(api("scene_status")["objects"]==len(items),"missing layer")
        for effect in effects:
            api("effect_add",id=audio,name=effect["name"],root=root)
        expected=api("effect_stack",id=audio)
        require(len(expected["effects"])==len(effects)+1,"missing effect")
        for fmt in ("packed","loose"):
            api("project_export",format=fmt,output=fmt,preview=False)
            for directory in (api.cli_root,api.mcp_root):
                general=json.loads((directory/fmt/"project.json").read_bytes())["general"]
                require(general["supportsaudioprocessing"],"audio disabled")
        identical(api.cli_root/"packed/scene.pkg",api.mcp_root/"packed/scene.pkg")
        for fmt in ("packed","loose"):
            api("scene_open",input=fmt+"/project.json",discard=True)
            require(api("effect_stack",id=audio)==expected,"stack differs on reopen")

        def layer():
            return api("scene_get",id=target)["value"]

        api("scene_open",input=str(paths[15]))
        target=16
        api("layer_lock",id=target,locked=False)
        original=layer()
        masks=[e["passes"][0]["masks"][0]["texture"] for e in api("effect_stack",id=target)["effects"]]
        require(len(set(masks))==8,"expected eight masks")
        api("effect_mask",id=target,index=0,slot=1,texture=masks[1])
        selected=layer()["effects"]
        require(selected[1:]==original["effects"][1:] and selected[0]["passes"][0]["textures"][1]==masks[1],
                "different instance modified")
        api("scene_undo")
        require(layer()==original,"mask undo failed")

        api("scene_open",input=str(paths[7]),discard=True)
        target=127
        original=layer()
        if original.get("locktransforms"):
            api("layer_lock",id=target,locked=False)
        api("effect_update",id=target,index=0,parameters={"Bar Count":31,"Bar Color":"0.5 1 0"})
        constants=original["effects"][0]["passes"][0]["constantshadervalues"]
        constants["Bar Count"]=31
        constants["Bar Color"]["value"]="0.5 1 0"
        require(layer()["effects"]==original["effects"],"script or sibling changed")

        api("scene_open",input=str(paths[1]),discard=True)
        target=62
        original=layer()
        if original.get("locktransforms"):
            api("layer_lock",id=target,locked=False)
        api("particle_update",id=target,parameters={"alpha":0.6})
        require(layer()["instanceoverride"]==dict(original["instanceoverride"],alpha=0.6),"lost override")
        print(len(items),"components,",len(effects),"effects, two export formats, eight masks, script and override verified")


if __name__=="__main__":
    main()
