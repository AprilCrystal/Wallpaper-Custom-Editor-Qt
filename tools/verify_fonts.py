# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Audit original stored strings against Qt glyph runs in all 31 local scenes."""
import argparse
from collections import Counter
from contextlib import ExitStack
import ctypes
import json
import os
from pathlib import Path
import tempfile

from probe_structure import require
from verify_canvas import Pair, read_scene


def inspect(data,expected,api,root,stats,backs):
    rows=data["layers"]
    require(data["total"]==len(expected)==len(rows),"lost text")
    require(data["counts"]==Counter(x["state"] for x in rows),"state counts")
    require(data["sources"]==Counter(x["details"]["fontSource"] for x in rows),"source counts")
    require(data["requestedFonts"]==len(set(x["font"] for x in rows)),"reference counts")
    keys=("fontStatus","fontSource","drawFamilies","unresolvedGlyphCount","unresolvedGlyphs",
          "missingGlyphCount","missingGlyphs","fallbackFamilies","rows","top","left")
    for obj,item in zip(expected,rows):
        oid=obj["id"]
        meta=item["details"]
        require(item["id"]==oid and meta["fontStatus"]=="resolved","unresolved source")
        require(set(meta["fallbackFamilies"])<=set(meta["drawFamilies"]),"unrecorded fallback")
        require(meta["primaryFamily"] not in meta["fallbackFamilies"],"primary counted as fallback")
        preview=api("layer_preview",id=oid,root=root,maxEdge=240,metadataOnly=True)
        require(all(meta[k]==preview[k] for k in keys),"layout and audit disagree")
        bindings=[key+"."+kind for key in ("text","font","pointsize","visible")
                  if isinstance(obj.get(key),dict) for kind in ("script","user","animation")
                  if kind in obj[key]]
        require(item["bindings"]==bindings,"missing bindings")
        stats["withBindings"]+=int(bool(bindings))
        stats["missingFromPrimary"]+=int(bool(meta["missingGlyphCount"]))
        stats["missingAfterShaping"]+=int(bool(meta["unresolvedGlyphCount"]))
        backs.update(meta["fallbackFamilies"])
        if meta["missingGlyphCount"]:
            single=api("font_check",root=root,id=oid)
            require(single["total"]==1 and single["layers"]==[item],"single text differs")
            stats["singleChecks"]+=1
    return rows


def run(args):
    paths=sorted(args.source.glob("*/scene.pkg"))
    require(len(paths)==31,"expected 31 samples")
    stats=Counter()
    sources=Counter()
    states=Counter()
    backs=Counter()
    entries=[]
    root=str(args.assets.resolve())
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        api=Pair(stack,args.exe.resolve(),Path(folder),args.source.resolve(),args.assets.resolve())
        for i,pkg in enumerate(paths,1):
            before=pkg.stat()
            original=read_scene(pkg)[0]
            expected=[x for x in original["objects"] if "text" in x]
            api("scene_open",input=str(pkg.resolve()),discard=True)
            data=api("font_check",root=root)
            rows=inspect(data,expected,api,root,stats,backs)
            require(api("scene_get",path="/objects")["value"]==original["objects"],"audit edited scene")
            states.update(data["counts"])
            sources.update(data["sources"])
            if i==24:
                fps=next(x for x in rows if x["id"]==1293)
                require(fps["details"]["missingGlyphs"]==["U+FF1A"] and
                        fps["details"]["fontSource"]=="engine","S24 punctuation changed")
                off=api("font_check",id=1293)["layers"][0]
                require(off["state"]=="library-unset","wrong unset status")
                require(api("font_check",root=root,id=1293)["layers"]==[fps],"cache lost provenance")
            require((before.st_size,before.st_mtime_ns)==(pkg.stat().st_size,pkg.stat().st_mtime_ns),"source changed")
            entries.append(dict(sample=f"S{i:02d}",states=data["counts"],sources=data["sources"]))
            print(f"S{i:02d} {len(rows)} layers",flush=True)
    require(sources=={"package":165,"engine":147,"installed":5},"unexpected sources")
    require(stats["missingFromPrimary"]==17,"primary font coverage changed")
    return dict(scenes=len(entries),texts=sum(states.values()),states=states,sources=sources,
                fallbackUse=backs,checks=stats,samples=entries)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    for k in ("exe","assets","source","report"):
        parser.add_argument("--"+k,required=True,type=Path)
    args=parser.parse_args()
    if os.name=="nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and
            not report.is_relative_to(args.source.resolve()) and
            not report.is_relative_to(args.assets.resolve().parent),"separate report required")
    result=run(args)
    args.report.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
    print({k:v for k,v in result.items() if k!="samples"})
