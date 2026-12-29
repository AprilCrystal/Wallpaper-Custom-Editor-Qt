"""Opt-in isolated component checks on a running Windows Wallpaper Engine installation."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
import json
import tempfile
import time
from contextlib import ExitStack
from pathlib import Path

from PIL import Image
from verify_live import Session, require, verify_png
from verify_components import fixture
from verify_interaction import aligned


def capture(api):
    name = api.root/"sample.png"
    frame = api("native_frame",output=name.name,timeoutMs=15000)
    require(frame["sourceMatch"],"source mismatch")
    verify_png(name,frame)
    with Image.open(name) as im:
        pixels = im.convert("RGB")
    name.unlink()
    return pixels


def ready(api):
    aligned(api,1)
    time.sleep(.35)
    return capture(api)


def verify(api, assets):
    root = str(assets)
    stats = {}

    def blank():
        api("scene_new",title="Component test",width=640,height=360,background="#000000",discard=True)

    def play():
        api("native_start",interactive=True,width=640,height=360)
        aligned(api,1)
        api("native_mode",mode="edit")

    blank()
    Image.new("RGB",(640,360),"white").save(api.root/"white.png")
    fixture(api)
    layer=api("image_import",path="white.png")["id"]
    api("effect_add",root=root,id=layer,name="opacity")
    api("effect_mask",id=layer,index=0,slot=1,path="mask.png")

    def sides():
        frame=ready(api)
        w,h=frame.size
        return [frame.getpixel((x,h//2))[0] for x in (w//4,3*w//4)]

    try:
        play()
        a=stats["mask"]=sides()
        api("effect_mask",id=layer,index=0,slot=1,clear=True)
        b=stats["cleared"]=sides()
        print("mask",a,b,flush=True)
        require(a[0]<8 and a[1]>245 and min(b)>245,"incorrect mask")
    finally:
        api("native_stop")

    blank()
    layer=api("component_add",root=root,name="audio-bars")["id"]
    api("effect_update",id=layer,index=0,parameters={"Lower/Upper Bar Bounds":"0.5 0.9","Bar Spacing":.25,"Bar Count":24})
    try:
        play()
        for n in (24,12):
            if n==12:
                api("effect_update",id=layer,index=0,parameters={"Bar Count":12})
            frame=ready(api)
            w,h=frame.size
            row=[frame.getpixel((x,h*3//4))[0]>160 for x in range(w)]
            count=sum(a and not b for a,b in zip(row,[False]+row))
            print("bars requested, observed",n,count,flush=True)
            require(count==n,"incorrect bar count")
            stats.setdefault("bars",[]).append(count)
    finally:
        api("native_stop")

    blank()
    api("component_add",root=root,name="snow/1")
    try:
        play()
        time.sleep(1.0)
        frames=set()
        for _ in range(12):
            im=capture(api)
            if im.getbbox():
                frames.add(im.tobytes())
            time.sleep(.08)
        print("distinct non-black particle frames",len(frames),flush=True)
        require(len(frames)>1,"no moving particles")
        stats["particleFrames"]=len(frames)
    finally:
        api("native_stop")
    return stats


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for key in ("exe","player","assets"):
        parser.add_argument("--"+key,type=Path,required=True)
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    assets=args.assets.resolve(strict=True)
    with ExitStack() as stack:
        tmp=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        result={}
        for name in ("cli","mcp"):
            api=Session(stack,args.exe.resolve(strict=True),args.player.resolve(strict=True),assets,tmp/name,name=="mcp")
            result[name]=verify(api,assets)
        print(json.dumps(result))


if __name__=="__main__":
    main()
