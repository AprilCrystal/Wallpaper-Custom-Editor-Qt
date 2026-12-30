"""Isolated mask and video probes against the selected running native player."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
import json
from contextlib import ExitStack
from pathlib import Path
import tempfile
import time

from PIL import Image
from verify_live import Session, require
from verify_component_pixels import capture, ready
from verify_interaction import aligned


def verify(api, root, flow):
    api("scene_new", title="Mask check",width=640,height=360,background="#000000",discard=True)
    fixture=Image.new("RGB",(640,360),"white")
    if flow:
        fixture.paste("black",(0,0,320,360))
    fixture.save(api.root/"base.png")
    layer=api("image_import",path="base.png")["id"]
    api("effect_add",id=layer,root=str(root),name="shake" if flow else "opacity",
        parameters={"strength":.25,"speed":4} if flow else {})
    try:
        start=api("native_start",interactive=True,width=640,height=360)
        aligned(api,1)
        api("native_mode",mode="edit")
        def draw(angle):
            api("mask_open",id=layer,index=0,slot=1)
            api("mask_stroke",points=[dict(x=320 if flow else 480,y=180)],
                radius=480 if flow else 100,feather=0 if flow else .4,**({"angle":angle} if flow else {}))
            api("mask_apply")
            frame=ready(api)
            require(start["windowName"]!=api("native_status")["windowName"],"refresh missing")
            return frame
        frame=draw(0)
        if not flow:
            w,h=frame.size
            samples=[frame.getpixel((round(w*x/640),h//2))[0] for x in (160,400,480)]
            print("opacity",samples,flush=True)
            require(samples[0]<10 and 90<samples[1]<170 and samples[2]>245,"opacity or feather mismatch")
            return dict(outsideEdgeCenter=samples)
        def edges(frame):
            xs=[]
            for i in range(12):
                w,h=frame.size
                xs.append(sum(frame.getpixel((x,h//2))[0]<128 for x in range(w)))
                if i<11:
                    time.sleep(.09)
                    frame=capture(api)
            print("edge",xs,flush=True)
            return max(xs)-min(xs)
        horizontal=edges(frame)
        vertical=edges(draw(90))
        require(horizontal>8 and vertical<=2,"direction mismatch")
        return dict(horizontalSpan=horizontal,verticalSpan=vertical)
    finally:
        api("native_stop")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("exe","player","assets","report"):
        parser.add_argument("--"+name,type=Path,required=True)
    args=parser.parse_args()
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    player=args.player.resolve(strict=True)
    assets=args.assets.resolve(strict=True)
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and not report.is_relative_to(player.parent),
            "choose a separate report")
    results={}
    with ExitStack() as stack:
        work=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        for name in ("cli","mcp"):
            api=Session(stack,args.exe.resolve(strict=True),player,assets,work/name,name=="mcp")
            results[name]=verify(api,assets,name=="mcp")
    report.write_text(json.dumps(results,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
