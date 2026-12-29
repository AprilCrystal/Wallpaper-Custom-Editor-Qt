"""Serial, opt-in phase 8 check on the trusted 31-scene corpus. No synthetic input."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
from contextlib import ExitStack
import json
from pathlib import Path
import tempfile
import time

from verify_live import Session, ROOT, digest, require, read_scene, close, TOLERANCE, check_snapshot


def aligned(api, zoom):
    deadline = time.monotonic() + 30
    while time.monotonic() < deadline:
        status = api("native_status")
        require(status["active"] and not status["stale"], f"preview stale or inactive: {status}")
        viewport = status["viewport"]
        if viewport["aligned"]:
            frame = api("native_frame", metadataOnly=True)
            require(frame["sourceMatch"] and frame["source"] == "Wallpaper Engine", "bad input frame")
            if all(viewport["client"][k] == frame[k] for k in ("width", "height")):
                close(viewport["zoom"], zoom, .0001)
                return frame, viewport
        time.sleep(.04)
    raise RuntimeError("No matching live frame")


def verify(api, pkg, reference, point, controls, ids):
    initial = api("scene_open", input=str(pkg))
    require(not initial["dirty"] and initial["hasProject"], "expected a clean project")
    original = api("canvas_select", id=reference["editedLayer"])
    start = api("native_start", width=640, height=360, interactive=True)
    try:
        fit, view = aligned(api, 1)
        require(view["mode"] == "interact", "wrong initial mode")
        for tool in ("native_click", "native_drag"):
            check = api(tool)
            require(type(check["observed"]) is bool and check["count"] >= 0, "bad input observation")
        client = view["client"]
        api("native_zoom", factor=1.2, x=client["x"]+client["width"]//2, y=client["y"]+client["height"]//2)
        larger, _ = aligned(api, 1.2)
        require(larger["width"]>fit["width"] and larger["timestamp100ns"]>fit["timestamp100ns"]
                and api("native_status")["windowName"] == start["windowName"], "zoom restarted playback")
        before = api("native_status")["viewport"]["client"]
        shifted = api("canvas_view",dx=15,dy=-12)
        require(shifted["client"]["x"]==before["x"]+15 and shifted["client"]["y"]==before["y"]-12,
                "viewport translation incorrect")
        api("canvas_view",dx=-15,dy=12)
        require(api("scene_status") == initial, "zoom or pan modified scene")
        mode = api("native_mode", mode="edit")
        require(mode["mode"]=="edit" and not mode["direct"], "edit must close native aperture")
        picked = api("native_click", x=point[0], y=point[1])
        require(api("canvas_select", x=point[0], y=point[1]) == picked, "live and static hit tests differ")
        api("canvas_select", id=reference["editedLayer"])
        options = api("canvas_guides", grid=True, thirds=True, spacing=64, smart=True, snap=False)
        require(options == api("canvas_guides") and options["grid"] and options["thirds"], "guide settings")
        hint = api("canvas_align", dx=reference["dx"], dy=0)
        require(hint["dx"]==reference["dx"] and hint["dy"]==0 and api("scene_status")==initial,
                "unsnapped guide preview changed the move or document")
        changed = api("native_drag", dx=reference["dx"], dy=0)
        close(changed["layer"]["canvasX"], original["canvasX"]+reference["dx"], TOLERANCE)
        close(changed["layer"]["canvasY"], original["canvasY"], TOLERANCE)
        require(changed["windowName"]!=start["windowName"], "missing refresh")
        moved, view = aligned(api, 1.2)
        require(view["mode"]=="edit" and api("scene_status")["undoCount"]==1, "wrong history")
        edited = api.root / "moved.pkg"
        if api.mcp:
            api("scene_save", output=edited.name)
            check_snapshot(api.root, controls, edited)
            edited.unlink()
        require(api("scene_undo")["undoCount"]==0 and api("canvas_state")==original
                and api("native_status")["stale"], "undo did not invalidate playback")
        api("native_refresh")
        _, view = aligned(api,1.2)
        require(view["mode"]=="edit", "lost edit mode")
        api("native_zoom")
        restored, _ = aligned(api,1)
        require(restored["width"]==fit["width"],"fit did not restore client")
        require(api("native_mode",mode="interact")["mode"]=="interact","mode switch failed")
        require(api("scene_redo")["undoCount"]==1 and api("canvas_state")==changed["layer"],"redo failed")
        api("native_stop")
        before = {i:api("canvas_state", id=i) for i in ids}
        for i in ids[1:]:
            api("canvas_select",id=i,toggle=True)
        require(api("canvas_selection")["ids"]==ids, "selection order")
        api("canvas_nudge",direction="right")
        for i in ids:
            state=api("canvas_state",id=i)
            close(state["canvasX"],before[i]["canvasX"]+1,TOLERANCE)
            close(state["canvasY"],before[i]["canvasY"],TOLERANCE)
        require(api("scene_undo")["undoCount"]==1 and
                all(api("canvas_state",id=i)==before[i] for i in ids), "group undo failed")
        return dict(selectionSize=len(ids),fit=[fit["width"],fit["height"]], zoom=[larger["width"],larger["height"]],
                    pick=picked.get("id"), layer=changed["layer"]["id"], matches=5,
                    axesMatched=sum(k in hint for k in ("horizontal","vertical")))
    finally:
        api("native_stop")
        require(not api("native_status")["active"] and not list(api.root.glob("wpe-native-*")), "cleanup failed")
        api("scene_close",discard=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--samples", nargs="+")
    args = parser.parse_args()
    source = args.source.resolve(strict=True)
    player = args.player.resolve(strict=True)
    exe = args.exe.resolve(strict=True)
    report = args.report.resolve()
    require(report.suffix==".json" and not report.is_relative_to(source) and
            not report.is_relative_to(player.parent) and not args.report.is_symlink(), "use a separate report")
    baseline = json.loads((ROOT/"docs/sample-summary.json").read_bytes())["packages"]
    refs = json.loads((ROOT/"docs/phase5-validation.json").read_bytes())["packages"]
    packages = sorted(source.glob("*/scene.pkg"))
    require(len(packages)==len(refs)==len(baseline)==31, "unexpected sample set")
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    records = {}
    signature = digest(exe).hex()
    helper = digest(exe.with_name("wpe-capture.exe")).hex()
    if report.exists():
        old = json.loads(report.read_bytes())
        require(old.get("phase")==8 and old.get("exeSha256")==signature and old.get("captureSha256")==helper, "different build or report")
        records.update(old["packages"])
    with ExitStack() as stack:
        tmp = Path(stack.enter_context(tempfile.TemporaryDirectory(dir=report.parent)))
        apis = [Session(stack, exe, player, source, tmp/name, name=="mcp") for name in ("cli","mcp")]
        for path, ref, base in zip(packages, refs, baseline):
            label = ref["sample"]
            if label in records or (args.samples and label not in args.samples):
                continue
            print(label, "checking", flush=True)
            require(path.stat().st_size == base["bytes"] and label==base["sample"], "sample mismatch")
            original = digest(path)
            meta = path.with_name("project.json")
            raw = meta.read_bytes()
            controls = json.loads(raw)["general"]["properties"]
            scene,images,texts=read_scene(path)
            projection = scene["general"]["orthogonalprojection"]
            ids=[ref["editedLayer"]]
            other=next((o["id"] for o in images+texts+scene["objects"] if o["id"] not in ids),None)
            if other is not None:
                ids.append(other)
            point = projection["width"]/2, projection["height"]/2
            cli, mcp = [verify(api,path,ref,point,controls,ids) for api in apis]
            require(cli==mcp and original==digest(path) and raw==meta.read_bytes(),"interface or source mismatch")
            records[label]=cli
            results = dict(phase=8, exeSha256=signature, captureSha256=helper, samples=len(records), interfaces=["cli","mcp"],
                           verifiedFrames=sum(r["matches"] for r in records.values())*2, packages=records)
            with tempfile.NamedTemporaryFile(dir=report.parent, delete=False) as f:
                f.write((json.dumps(results,indent=2)+"\n").encode())
            Path(f.name).replace(report)
            print(label, "CLI and MCP passed", flush=True)


if __name__=="__main__":
    main()
