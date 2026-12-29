"""Prepare the private, opt-in S14 drag probe. Does not launch a player or move a pointer."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from hashlib import sha256
import json
from pathlib import Path

from probe_structure import index, require, take


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("samples", type=Path, help="trusted local 31-scene sample set")
    parser.add_argument("output", type=Path, help="new private directory outside samples")
    args = parser.parse_args()
    samples = args.samples.resolve(strict=True)
    paths = sorted(samples.glob("*/scene.pkg"))
    require(len(paths)==31 and not args.output.resolve().is_relative_to(samples), "wrong source or destination")
    package = paths[13]
    with package.open("rb") as f:
        version, base, entries = index(f, package.stat().st_size)
        pos, size = entries["scene.json"]
        require(0<size<16*1024*1024, "scene size")
        f.seek(base+pos)
        scene = json.loads(take(f,size))
    layer = next(item for item in scene["objects"] if item["id"]==393)
    require(sha256(json.dumps(layer,sort_keys=True).encode()).hexdigest() ==
            "e2a7dd1dda80d536f6994a2778d6fe03e7218d68b7a8b3e9169ab24cc012e910", "unexpected layer")
    layer.update(name="Drag",image="models/util/solidlayer.json",color="0 0.65 1")
    layer["origin"]["value"]="2600 1080 0"
    # The original origin script stays local. A second, independent solid
    # reports native clicks through an easily measurable red/green transition.
    signal = """'use strict';
let clicks = 0;
export function cursorClick(event) { ++clicks; }
export function update(value) {
    return clicks % 2 ? new Vec3(0,1,0) : new Vec3(1,0,0);
}
"""
    lamp = dict(id=101,name="Click",image="models/util/solidlayer.json",origin="1000 1080 0",
                size="700 700",scale="1 1 1",color=dict(value="1 0 0",script=signal))
    scene.update(objects=[lamp,layer],camera=dict(eye="0 0 0",center="0 0 -1",up="0 1 0"),
                 general=dict(orthogonalprojection=dict(width=3840,height=2160),bloom=False,
                              camerashake=False,cameraparallax=False,clearenabled=True,
                              clearcolor="0.015 0.03 0.06",ambientcolor="0.3 0.3 0.3",skylightcolor="0.3 0.3 0.3"))
    output = args.output.resolve()
    output.mkdir()
    files = {"scene.json":scene,
             "project.json":dict(title="WPE input test",file="scene.json",type="scene",general=dict(properties={})),
             "wpe-package.json":dict(format="wpe-scene-1",version=version,entries=["scene.json"])}
    for name, data in files.items():
        (output/name).write_text(json.dumps(data,ensure_ascii=False),encoding="utf-8")
    print(output/"project.json")


if __name__=="__main__":
    main()
