"""Stage 11. Paired CLI/MCP mask round trips on independent temporary copies."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
import json
from pathlib import Path
import tempfile

from PIL import Image
from probe_structure import index, require, same_bytes, SCENE
from verify_canvas import Pair, identical, read_scene


def compare(source, saved):
    with source.open("rb") as a, saved.open("rb") as b:
        _, base, original = index(a, source.stat().st_size)
        _, offset, changed = index(b, saved.stat().st_size)
        for name, (start, size) in original.items():
            if name == SCENE:
                continue
            pos, length = changed[name]
            require(size == length, "changed member size")
            a.seek(base+start)
            b.seek(offset+pos)
            same_bytes(a, b, size)
        return len(original)-1


def run(api, pkg, assets, label):
    api("scene_open", input=str(pkg))
    objects = {o["id"]:o for o in read_scene(pkg)[0]["objects"]}
    preview = api("scene_preview", root=str(assets), maxEdge=640, metadataOnly=True)
    require(preview["failed"] == preview["issueSummary"]["errors"] == 0, "preview errors")
    if label == "S24":
        require(preview["fontSources"] == dict(package=5,engine=3), "unexpected font fallback")
        require(267 in preview["issueSummary"]["info"]["off-canvas"], "missing off-canvas text")
        for oid, layer_data in objects.items():
            if "text" not in layer_data:
                continue
            meta = api("layer_preview", id=oid, root=str(assets), maxEdge=128, metadataOnly=True)
            require(meta["fontSource"] in ("package","engine"), "unresolved font")
        require(api("layer_preview",id=267,maxEdge=128,metadataOnly=True)["fontSource"]=="system",
                "unexpected library retained")
    targets = []
    for oid, obj in objects.items():
        if not obj.get("effects"):
            continue
        stack = api("effect_stack", id=oid)
        if label == "S05" and oid == 13:
            require([s["codec"] for s in stack["sources"]] == ["MP4"]*4, "missing videos")
            require(stack["effects"][0]["passes"][0]["bindings"] ==
                    dict.fromkeys(["multiply","multiply2","multiply3"],"script"), "script bindings")
        for effect in stack["effects"]:
            for i, channel in enumerate(effect["passes"]):
                for mask in channel["masks"]:
                    if mask["active"] and mask["mode"] in ("opacitymask", "flowmask"):
                        targets.append({"id":oid, "index":effect["index"], "pass":i, "slot":mask["slot"]})
    count = len(targets)
    if label == "S16":
        targets = [v for v in targets if v["id"] == 16]
        require(len(targets) == 8, "expected eight mask instances")
    elif targets:
        targets = targets[:1]
    else:
        oid = api("image_import", path="test.png")["id"]
        api("effect_add", id=oid, root=str(assets), name="opacity")
        targets = [dict(id=oid, index=0, slot=1)]
    oid = targets[0]["id"]
    key = oid
    while key in objects:
        if objects[key].get("locktransforms") is True:
            api("mask_open", **targets[0], fail=True)
            api("layer_lock", id=key, locked=False)
        key = objects[key].get("parent")
    def layer():
        return api("scene_get", id=oid)["value"]
    def digest():
        return api("mask_preview", metadataOnly=True)["rgbaSha256"]
    hashes = []
    for i, target in enumerate(targets):
        before = layer()
        state = api("mask_open", **target)
        old = digest()
        x,y = state["width"]*.5, state["height"]*.5
        params = dict(points=[dict(x=x,y=y)], radius=12+i, feather=.5)
        if state["mode"] == "flowmask":
            params["angle"] = i*37
        api("mask_stroke", **params)
        if old == digest():
            api("mask_stroke", **params, erase=True)
        new = digest()
        require(new != old and layer() == before, "unchanged stroke or draft leak")
        api("mask_undo")
        require(digest() == old, "undo stroke")
        api("mask_redo")
        require(digest() == new, "redo stroke")
        api("mask_apply")
        after = layer()
        require(after != before, "no document change")
        for j, sibling in enumerate(before["effects"]):
            if j != target["index"]:
                require(sibling == after["effects"][j], "changed sibling")
        api("scene_undo")
        require(layer() == before, "undo apply")
        api("scene_redo")
        require(layer() == after, "redo apply")
        hashes.append(new)
    api("scene_save", output="saved.pkg")
    left, right = (root/"saved.pkg" for root in (api.cli_root, api.mcp_root))
    identical(left, right)
    unchanged = compare(pkg, left)
    api("scene_open", input="saved.pkg")
    for target, expected in zip(targets,hashes):
        api("mask_open", **target)
        require(digest() == expected, "reopened mask")
        api("mask_cancel")
    api("scene_close")
    left.unlink()
    right.unlink()
    return dict(sample=label, activeSlots=count, painted=len(targets), addedFixture=not count,
                mode=state["mode"], unchangedAssets=unchanged, fontSources=preview["fontSources"],
                renderFailures=preview["failed"])


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    for name in ("exe","source","assets","report"):
        parser.add_argument("--"+name, type=Path, required=True)
    args=parser.parse_args()
    root=args.source.resolve(strict=True)
    assets=args.assets.resolve(strict=True)
    report=args.report.resolve()
    require(report.suffix==".json" and not args.report.is_symlink() and
            not any(report.is_relative_to(p) for p in (root,assets)), "use a separate report")
    packages=sorted(root.glob("*/scene.pkg"))
    require(len(packages)==31, "expected 31 packages")
    with ExitStack() as stack:
        work=Path(stack.enter_context(tempfile.TemporaryDirectory()))
        api=Pair(stack,args.exe.resolve(strict=True),work,root,assets)
        for folder in (api.cli_root,api.mcp_root):
            Image.new("RGB",(96,64),"white").save(folder/"test.png")
        rows=[]
        for i,pkg in enumerate(packages,1):
            row=run(api,pkg,assets,f"S{i:02d}")
            print(row,flush=True)
            rows.append(row)
        report.write_text(json.dumps(dict(packages=rows),indent=2)+"\n",encoding="utf-8")


if __name__=="__main__":
    main()
