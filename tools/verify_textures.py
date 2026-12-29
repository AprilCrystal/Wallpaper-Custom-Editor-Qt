"""Compare Qt CLI and MCP against an independent, read-only TEX pixel reader."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from collections import Counter
from contextlib import ExitStack
from hashlib import sha256
import io
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile

import av
from PIL import Image
from probe_structure import BCN, index, lz4_reader, require, take


class Endpoint:
    def __init__(self, stack, exe, mcp, root, samples):
        self.mcp = mcp
        self.i = 0
        args = ["mcp", "--root", root, "--read-root", samples] if mcp else ["session"]
        env = os.environ.copy()
        if os.name == "nt":
            env["PATH"] = os.pathsep.join([os.environ["SystemRoot"] + r"\System32", os.environ["SystemRoot"]])
            for key in ["QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"]:
                env.pop(key, None)
        self.p = stack.enter_context(subprocess.Popen([exe, *args], cwd=root, env=env,
                                                      stdin=subprocess.PIPE, stdout=subprocess.PIPE))
        stack.callback(self.p.stdin.close)
        if mcp:
            self.rpc("initialize", protocolVersion="2025-11-25", capabilities={},
                     clientInfo=dict(name="texture-check", version="1"))
            self.send(dict(jsonrpc="2.0", method="notifications/initialized"))
            require(len(self.rpc("tools/list")["tools"]) >= 25, "missing MCP tools")

    def send(self, msg):
        self.p.stdin.write(json.dumps(msg).encode() + b"\n")
        self.p.stdin.flush()

    def rpc(self, method, **params):
        self.i += 1
        self.send(dict(jsonrpc="2.0", id=self.i, method=method, params=params))
        reply = json.loads(self.p.stdout.readline())
        require(reply["id"] == self.i and "result" in reply, "invalid RPC result")
        return reply["result"]

    def call(self, name, **args):
        if self.mcp:
            body = self.rpc("tools/call", name=name, arguments=args)
            require(not body["isError"], f"MCP {name} failed")
            result = body["structuredContent"]
            require(result == json.loads(body["content"][0]["text"]), "MCP result mismatch")
            return result
        self.send(dict(name=name, arguments=args))
        reply = json.loads(self.p.stdout.readline())
        require("result" in reply, f"CLI {name} failed: {reply.get('error', '')}")
        return reply["result"]


def reference(f, offset, unpack, frame=0):
    f.seek(offset)
    require(take(f, 18) == b"TEXV0005\0TEXI0001\0", "header")
    fmt, flags, tw, th, iw, ih, _ = struct.unpack("<7I", take(f, 28))
    layout = take(f, 9)
    count, kind = struct.unpack("<Ii", take(f, 8))
    if layout == b"TEXB0004\0":
        take(f, 4)
    pages = []
    for _ in range(count):
        levels, = struct.unpack("<I", take(f, 4))
        for i in range(levels):
            w, h, comp, expanded, n = struct.unpack("<5I", take(f, 20))
            if not i:
                pages.append((f.tell(), w, h, comp, expanded, n))
            f.seek(n, 1)
    x = y = page = frames = 0
    if flags & 4:
        tag, frames, iw, ih = struct.unpack("<9s3I", take(f, 21))
        require(tag == b"TEXS0003\0" and frame < frames, "atlas record")
        f.seek(32 * frame, 1)
        page, _, x, y, dx, dy, ex, ey = struct.unpack("<I7f", take(f, 32))
        require(dx == iw and ey == ih and dy == ex == 0, "atlas orientation")
        x, y = int(x), int(y)
    pos, w, h, comp, expanded, n = pages[page]
    f.seek(pos)
    data = take(f, n)
    if comp:
        data = unpack(data, expanded)
    if flags & 32:
        with av.open(io.BytesIO(data), format="mov", options={"protocol_whitelist": "pipe"}) as clip:
            codec = clip.streams.video[0].codec_context.name
            frame0 = next(clip.decode(video=0))
            require(not any(c.is_alpha for c in frame0.format.components), "unexpected video alpha")
            # These video tracks have no alpha. Avoid padded SIMD tail bytes
            # from direct RGBA conversion of non-aligned YUV rows.
            im = Image.fromarray(frame0.to_ndarray(format="rgb24")).convert("RGBA")
    elif kind in (2, 13):
        codec = "PNG" if kind == 13 else "JPEG"
        with Image.open(io.BytesIO(data), formats=(codec,)) as source:
            im = source.convert("RGBA")
    elif fmt in BCN:
        codec = "BC" + str(BCN[fmt])
        im = Image.frombytes("RGBA", (w, h), data, "bcn", (BCN[fmt],))
    elif fmt == 8:
        codec = "RG8"
        r, g = Image.frombytes("LA", (w, h), data).split()
        im = Image.merge("RGBA", (r, g, Image.new("L", (w, h)), Image.new("L", (w, h), 255)))
    else:
        codec = "RGBA8" if fmt == 0 else "R8"
        im = Image.frombytes("RGBA" if fmt == 0 else "L", (w, h), data).convert("RGBA")
    require(im.size == (w, h), "source extent")
    if (x, y, iw, ih) != (0, 0, w, h):
        im = im.crop((x, y, x + iw, y + ih))
    return im, codec, frames, count, (tw, th)


def compare(actual, image, codec, stats):
    require(image.size == (actual["renderWidth"], actual["renderHeight"]), "wrong pixel dimensions")
    require(actual["codec"] == ("MP4" if codec in ("h264", "hevc") else codec), "codec mismatch")
    if sha256(image.tobytes()).hexdigest() == actual["rgbaSha256"]:
        stats["exact"] += 1
    else:
        print(f"  {codec} {image.size} pixel mismatch", flush=True)
        stats["mismatch"] += 1


def check_package(path, cli, mcp, unpack, stats):
    def both(tool, **args):
        a = cli.call(tool, **args)
        b = mcp.call(tool, **args)
        require(a == b, "CLI/MCP discrepancy: " + tool)
        return a

    both("scene_open", input=str(path))
    require(both("cache_status")["usedBytes"] == 0, "nonempty cache on open")
    entries = both("tex_list")["entries"]
    with path.open("rb") as f:
        _, base, table = index(f, path.stat().st_size)
        require([(e["entry"], e["bytes"]) for e in entries] ==
                [(k, n) for k, (_, n) in table.items() if k.lower().endswith(".tex")], "TEX inventory")
        for item in entries:
            both("tex_info", entry=item["entry"])
        require(both("cache_status")["misses"] == 0, "eager decoding")
        both("cache_set", limitMiB=64)
        counts = Counter()
        for item in entries:
            name = item["entry"]
            offset = base + table[name][0]
            image, codec, frames, pages, storage = reference(f, offset, unpack)
            actual = both("tex_preview", entry=name, metadataOnly=True, maxEdge=0)
            require(actual["frames"] == frames and len(actual["pages"]) == pages, "page/frame count")
            require(storage == (actual["storageWidth"], actual["storageHeight"]), "storage mismatch")
            compare(actual, image, codec, stats["pixels"])
            del image
            stats["formats"][codec] += 1
            counts["atlas" if frames else "video" if actual["codec"] == "MP4" else "static"] += 1
            if frames > 1:
                last = frames - 1
                other = both("tex_preview", entry=name, metadataOnly=True, maxEdge=0, frame=last)
                image = reference(f, offset, unpack, last)[0]
                compare(other, image, codec, stats["lastFrames"])
                del image
            if actual["codec"] == "MP4":
                both("tex_preview", entry=name, timeMs=100, maxEdge=160, metadataOnly=True)
                stats["checks"]["videoSeeks"] += 1
            state = both("cache_status")
            require(state["usedBytes"] <= state["limitBytes"] == 64 * 1024**2, "cache exceeded budget")
        # Resolve every local base-image chain independently of visibility and the renderer.
        def doc(k):
            if k not in table:
                return {}
            pos, n = table[k]
            f.seek(base + pos)
            return json.loads(take(f, n))
        layers = 0
        for obj in doc("scene.json")["objects"]:
            model = doc(obj.get("image"))
            material = doc(model.get("material"))
            if not material:
                continue
            name = "materials/" + material["passes"][0]["textures"][0] + ".tex"
            result = both("layer_preview", id=obj["id"], maxEdge=240, metadataOnly=True)
            require(result["entry"] == name and result["material"] == model["material"], "layer lookup")
            layers += 1
        rendered = both("scene_preview", metadataOnly=True, maxEdge=1600)
        require(rendered["textures"] > 0 and rendered["failed"] == 0, "incomplete composite")
        stats["diagnostics"].update(v["code"] for v in rendered["issues"])
        stats["checks"].update(counts)
        stats["checks"].update(tex=len(entries), layerChains=layers, scenes=1,
                              texturesDrawn=rendered["textures"])
        state = both("cache_clear")
        require(state["usedBytes"] == state["images"] == state["headers"] == 0, "cache not cleared")
    both("scene_close")
    return dict(tex=len(entries), atlas=counts["atlas"], video=counts["video"],
                chains=layers, drawnTextures=rendered["textures"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("workshop", type=Path)
    parser.add_argument("lz4", type=Path)
    parser.add_argument("--report", type=Path)
    args = parser.parse_args()
    unpack = lz4_reader(args.lz4)
    stats = {key: Counter() for key in ("pixels", "lastFrames", "formats", "checks", "diagnostics")}
    stats["samples"] = {}
    with ExitStack() as stack:
        root = Path(stack.enter_context(tempfile.TemporaryDirectory())).resolve()
        cli, mcp = [Endpoint(stack, args.exe.resolve(), mode, root, args.workshop.resolve()) for mode in (False, True)]
        for i, pkg in enumerate(sorted(args.workshop.rglob("scene.pkg")), 1):
            key = f"S{i:02d}"
            row = check_package(pkg.resolve(), cli, mcp, unpack, stats)
            stats["samples"][key] = row
            print(key, row, flush=True)
    print({k: v for k, v in stats.items() if k != "samples"})
    require(stats["checks"]["tex"] == 686 and stats["checks"]["scenes"] == 31 and
            stats["checks"]["layerChains"] == 451, "different sample set")
    require(not (stats["pixels"]["mismatch"] or stats["lastFrames"]["mismatch"]), "pixel mismatch")
    if args.report:
        args.report.write_text(json.dumps(stats, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
