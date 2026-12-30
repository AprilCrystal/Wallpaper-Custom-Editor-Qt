"""Verify MP4 and Video-to-Scene conversion, with optional isolated native checks."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes as ct
from contextlib import ExitStack
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time

from PIL import Image
from probe_structure import index, require, same_bytes, take
from verify_canvas import Pair, identical
from verify_masks import compare
from verify_live import Session
from verify_component_pixels import capture


def peak(process):
    if os.name!="nt":
        return None

    class Counters(ct.Structure):
        _fields_=[("cb",ct.c_uint32),("faults",ct.c_uint32),("high",ct.c_size_t),("rest",ct.c_size_t*7)]
    counters=Counters()
    counters.cb=ct.sizeof(counters)
    ok=ct.windll.psapi.GetProcessMemoryInfo(ct.c_void_p(int(process._handle)),ct.byref(counters),counters.cb)
    require(ok,"process working set unavailable")
    return round(counters.high/1048576,1)


def make_clip(exe,folder):
    movie=folder/"test.mp4"
    raw=b"".join(bytes(rgb)*640*360*12 for rgb in ((230,12,14),(14,18,230)))
    encoder=exe.with_name("ffmpeg.exe" if os.name=="nt" else "ffmpeg")
    subprocess.run([encoder,"-v","error","-nostdin","-f","rawvideo","-pix_fmt","rgb24","-s","640x360",
                    "-framerate","24","-i","pipe:0","-an","-c:v","libx264","-pix_fmt","yuv420p",
                    "-threads","2",movie],input=raw,timeout=30,check=True,
                   creationflags=getattr(subprocess,"CREATE_NO_WINDOW",0))
    return movie


def check_stream(movie,package,info):
    with movie.open("rb") as incoming,package.open("rb") as f:
        _,base,entries=index(f,package.stat().st_size)
        offset,size=entries[info["texture"]]
        f.seek(base+offset)
        n=movie.stat().st_size
        w,h=info["width"],info["height"]
        header=struct.unpack("<18s7I9s8I",take(f,87))
        expected=(b"TEXV0005\0TEXI0001\0",0,34,w,h,w,h,0,b"TEXB0003\0",1,0xffffffff,1,w,h,0,0,n)
        require(n+87==size and header==expected,"TEX envelope or size mismatch")
        same_bytes(incoming,f,n)


def verify_video(exe,base,assets,project):
    movie=project.parent/json.loads(project.read_bytes())["file"]
    original=[(p.stat().st_size,p.stat().st_mtime_ns) for p in (project,movie)]
    with ExitStack() as stack:
        work=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(stack,exe,work,base,assets)
        state=api("scene_open",input=str(project))
        info=state["videoLayer"]
        require(state["objects"]==1 and state["dirty"] and info["sourceType"]=="video" and
                info["scale"]==1 and not info["transcoded"],"not an editable Scene")
        first=api("layer_preview",id=info["id"],metadataOnly=True,maxEdge=320)
        require(first["codec"]=="MP4","texture not recognized")
        second=api("layer_preview",id=info["id"],metadataOnly=True,maxEdge=320,timeMs=250)
        require(api("scene_undo")["objects"]==0 and api("scene_redo")["objects"]==1,"undo failed")
        api("canvas_transform",id=info["id"],scaleX=.85,scaleY=.85,rotation=7)
        api("effect_add",id=info["id"],root=str(assets),name="opacity")
        api("component_add",root=str(assets),name="audio-bars")
        api("project_export",output="result",preview=False)
        for root in (api.cli_root,api.mcp_root):
            result=root/"result"
            doc=json.loads((result/"project.json").read_bytes())
            require(doc["type"]=="scene" and doc["general"]["supportsvideo"] and
                    doc["general"]["supportsvideoflags"] & 1 and "workshopid" not in doc,"Video metadata leak")
            check_stream(movie,result/"scene.pkg",info)
        identical(api.cli_root/"result/scene.pkg",api.mcp_root/"result/scene.pkg")
        reopened=api("scene_open",input="result/project.json",discard=True)
        require(reopened["objects"]==2,"component missing")
        obj=api("scene_get",id=info["id"])["value"]
        require(len(obj["effects"])==1 and float(obj["scale"].split()[0])==.85,"lost effect or transform")
        after=api("layer_preview",id=info["id"],metadataOnly=True,maxEdge=320,timeMs=250)
        require(after["rgbaSha256"]==second["rgbaSha256"],"seek changed")
        direct=api("scene_open",input=str(movie))["videoLayer"]
        require(direct["sourceType"]=="mp4" and direct["bytes"]==info["bytes"],"direct MP4")
        require([(p.stat().st_size,p.stat().st_mtime_ns) for p in (project,movie)]==original,"source changed")
        return dict(bytes=info["bytes"],width=info["width"],height=info["height"],
                    seekChanged=second["rgbaSha256"]!=first["rgbaSha256"],
                    peakMiB=[peak(api.cli),peak(api.mcp)])


def verify_scene(exe,base,movie,package):
    with ExitStack() as stack:
        work=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(stack,exe,work,base,movie.parent)
        before=api("scene_open",input=str(package))
        info=api("video_import",path=str(movie),name="Test")
        require(api("scene_undo")["objects"]==before["objects"],"undo lost object")
        require(api("scene_redo")["objects"]==before["objects"]+1,"redo lost video")
        api("scene_save",output="saved.pkg")
        copy=api.cli_root/"saved.pkg"
        identical(copy,api.mcp_root/"saved.pkg")
        check_stream(movie,copy,info)
        preserved=compare(package,copy)
        api("scene_open",input="saved.pkg")
        require(api("layer_preview",id=info["id"],metadataOnly=True)["codec"]=="MP4","saved MP4 unreadable")
        return preserved


def negative_tests(exe,work,movie):
    with ExitStack() as stack:
        api=Pair(stack,exe,work,movie.parent)
        original=api("scene_new",title="Atomic",width=320,height=180,background="#000000")
        for folder in (api.cli_root,api.mcp_root):
            (folder/"bad.mp4").write_bytes(movie.read_bytes()[:-1])
            (folder/"fake.mp4").write_bytes(b"\0\0\0\x10ftypisom\0\0\0\0\0\0\0\x09mdatx\0\0\0\x09moovx")
            (folder/"source").mkdir()
            (folder/"safe.mp4").write_bytes(movie.read_bytes())
        for file in ("bad.mp4","fake.mp4"):
            api("scene_open",input=file,fail=True)
            api("video_import",path=file,fail=True)
        for file in ("../safe.mp4",r"..\safe.mp4","unknown.mp4","NUL.mp4","safe.mp4:stream.mp4","https://example.com/x.mp4"):
            for folder in (api.cli_root,api.mcp_root):
                (folder/"source/project.json").write_text(json.dumps(dict(type="video",file=file)),encoding="utf8")
            api("scene_open",input="source",fail=True)
            api("video_import",path="source/project.json",fail=True)
        require(api("scene_status")==original,"invalid input replaced state")
        info=api("video_import",path="safe.mp4")
        require(info["scale"]==.5,"fit to new canvas")
        for folder in (api.cli_root,api.mcp_root):
            (folder/"safe.mp4").write_bytes(b"changed")
        api("scene_undo")
        api("scene_redo")
        api("scene_open",input="bad.mp4",discard=True,fail=True)
        api("project_export",format="loose",output="loose",preview=False)
        api("scene_open",input="loose",discard=True)
        api("scene_save",output="repacked.pkg")
        for root in (api.cli_root,api.mcp_root):
            check_stream(movie,root/"repacked.pkg",info)


def overlays(api,assets):
    base=api("scene_open",input="test.mp4")["videoLayer"]["id"]
    mask=Image.new("RGB",(640,360),"white")
    mask.paste("black",(320,0,640,360))
    mask.save(api.root/"mask.png")
    api("effect_add",id=base,root=str(assets),name="opacity")
    api("effect_mask",id=base,index=0,slot=1,path="mask.png")
    bars=api("component_add",root=str(assets),name="audio-bars")["id"]
    api("effect_update",id=bars,index=0,parameters={"Lower/Upper Bar Bounds":"0.4 0.45",
         "Bar Spacing":.25,"Bar Count":12})
    Image.new("RGB",(48,48),(5,240,80)).save(api.root/"foreground.png")
    api("image_import",path="foreground.png")
    api("project_export",output="export",preview=False)
    api("scene_open",input="export/project.json",discard=True)


def native(exe,player,assets):
    os.environ["WPE_TEST_UNATTENDED"]="1"
    rows=[]
    with ExitStack() as stack:
        work=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        for mcp in (False,True):
            api=Session(stack,exe,player,assets,work/("mcp" if mcp else "cli"),mcp)
            make_clip(exe,api.root)
            overlays(api,assets)
            try:
                api("native_start",width=640,height=360)
                end=time.monotonic()+8
                seen=[]
                good=0
                while time.monotonic()<end and len(seen)<4:
                    im=capture(api)
                    w,h=im.size
                    left=im.getpixel((w//4,h//4))
                    right=im.getpixel((3*w//4,h//4))
                    center=im.getpixel((w//2,h//2))
                    row=[min(im.getpixel((x,h*3//4)))>150 for x in range(w)]
                    count=sum(on and not prior for on,prior in zip(row,[False]+row))
                    color="red" if left[0]>180 and left[2]<50 else "blue" if left[2]>180 and left[0]<50 else ""
                    if color and max(right)<20 and center[1]>200 and center[0]<50 and count==12:
                        good+=1
                        if not seen or seen[-1]!=color:
                            seen.append(color)
                    time.sleep(.08)
                print("native",mcp,seen,good,left,right,center,count,flush=True)
                require(len(seen)==4,"expected alternating decoded colors, masked right half, foreground and twelve bars")
                rows.append(dict(mcp=mcp,states=seen,checked=good,bars=count))
            finally:
                api("native_stop")
    return rows


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("exe","assets","report"):
        parser.add_argument("--"+name,type=Path,required=True)
    parser.add_argument("--source",type=Path)
    parser.add_argument("--player",type=Path)
    parser.add_argument("--scope",choices=["all","video","scene","small"],default="all")
    args=parser.parse_args()
    if os.name=="nt":
        ct.windll.kernel32.SetErrorMode(0x8003)
    exe=args.exe.resolve(strict=True)
    assets=args.assets.resolve(strict=True)
    report=args.report.resolve()
    require(not args.report.is_symlink() and report.suffix==".json" and not report.is_relative_to(assets.parent)
            and (not args.source or not report.is_relative_to(args.source.resolve())),"choose an independent report")
    if args.player:
        results=native(exe,args.player.resolve(strict=True),assets)
    else:
        base=args.source.resolve(strict=True)
        results=dict(videos=[],scenes=0,unchanged=0)
        with tempfile.TemporaryDirectory() as temp:
            work=Path(temp)
            clip=make_clip(exe,work)
            negative_tests(exe,work,clip)
            if args.scope in ("all","video"):
                projects=[p for p in sorted(base.glob("*/project.json"))
                          if json.loads(p.read_bytes()).get("type","").lower()=="video"]
                require(len(projects)==15,"Video sample count")
                for i,project in enumerate(projects,1):
                    row=verify_video(exe,base,assets,project)
                    print(f"V{i:02}",row,flush=True)
                    results["videos"].append(row)
            if args.scope in ("all","scene"):
                scenes=sorted(base.glob("*/scene.pkg"))
                require(len(scenes)==31,"Scene sample count")
                for i,package in enumerate(scenes,1):
                    count=verify_scene(exe,base,clip,package)
                    print(f"S{i:02} preserved {count}",flush=True)
                    results["scenes"]+=1
                    results["unchanged"]+=count
    report.write_text(json.dumps(results,indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
