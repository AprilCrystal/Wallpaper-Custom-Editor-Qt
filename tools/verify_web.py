"""Read-only Web wallpaper round trips. Never run a page or talk to the player."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
from contextlib import ExitStack
import copy
import ctypes
import hashlib
import json
import os
from pathlib import Path
import tempfile

from verify_canvas import Pair, identical, require


def snapshot(folder):
    return {p.relative_to(folder).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in folder.rglob("*") if p.is_file()}


def check(api, path, index):
    root = path.parent
    original = snapshot(root)
    meta = json.loads(path.read_bytes())
    w = api("wallpaper_open", input=str(path), type="web")
    require(w["file"] == meta["file"] and w["properties"] == meta["general"]["properties"], "Web open")
    listing = api("web_files")
    rows = {f["path"]: f for f in listing["files"]}
    require(set(original) == set(rows) | {"project.json"} and listing["omitted"] == 0, "incomplete folder")
    pages = texts = 0
    for filename, row in rows.items():
        require(row["sha256"] == original[filename], "wrong resource digest")
        if not row["editable"]:
            continue
        texts += 1
        offset, parts = 0, []
        while True:
            part = api("web_source", path=filename, start=offset, length=262144)
            pages += 1
            require(part["sha256"] == original[filename] and part["start"] == offset, "page digest")
            require(part["length"] == len(part["text"].encode("utf-16-le"))//2, "page length")
            offset += part["length"]
            parts.append(part["text"])
            if offset == part["units"]:
                break
            require(part["length"] > 0 and offset < part["units"], "invalid page")
        require("".join(parts) == (root/filename).read_text(encoding="utf-8-sig"), "page mismatch")
    links = api("web_check")
    c = links["counts"]
    require(not links["limited"] and not links["syntaxErrors"] and not links["blocked"], "unexpected error")
    require(c["local"] == 3 and c["runtime"] == 2 and c["external"] == c["missing"] == 0, "link graph")
    require(links["issues"] == [{"code": "size-limit", "severity": "note", "source": "assets.js"}], "size limit")
    require(api("wallpaper_preview", view="cover", metadataOnly=True)["width"] > 0, "cover")
    output = f"unchanged-{index}"
    export = api("wallpaper_save", output=output)
    detached = {k for k in meta if k.lower() in {"workshopid", "workshopurl", "publishedfileid"}}
    require(set(export["detached"]) == detached, "publication metadata")
    expected = {k: v for k, v in meta.items() if k not in detached}
    for folder in (api.cli_root/output, api.mcp_root/output):
        require(json.loads((folder/"project.json").read_bytes()) == expected, "changed fields")
        for filename in rows:
            identical(root/filename, folder/filename)
    edits = {}
    for filename in ("main.js", "style.css"):
        row = rows[filename]
        suffix = "\n/* 检查 🌕 */"
        api("web_edit", path=filename, start=row["units"], length=0, text=suffix, expectedHash=row["sha256"])
        edits[filename] = (root/filename).read_bytes() + suffix.replace(
            "\n", {"CRLF": "\r\n", "LF": "\n", "CR": "\r"}[row["lineEnding"]]).encode()
        api("web_edit", path=filename, start=0, length=0, text="stale", expectedHash=row["sha256"], fail=True)
        api("wallpaper_undo")
        require(api("web_source", path=filename, length=10)["sha256"] == row["sha256"], "undo")
        api("wallpaper_redo")
    edited = copy.deepcopy(expected)
    edited["title"] = "本机校验"
    value = not w["properties"]["glitch"]["value"]
    edited["general"]["properties"]["glitch"]["value"] = value
    api("wallpaper_update", title=edited["title"], values={"glitch": value})
    saved = f"edited-{index}"
    api("wallpaper_save", output=saved)
    for folder in (api.cli_root/saved, api.mcp_root/saved):
        require(json.loads((folder/"project.json").read_bytes()) == edited, "metadata preservation")
        for filename in rows:
            if filename in edits:
                require((folder/filename).read_bytes() == edits[filename], "source preservation")
            else:
                identical(root/filename, folder/filename)
    require(snapshot(api.cli_root/saved) == snapshot(api.mcp_root/saved), "different outputs")
    result = api("wallpaper_open", input=saved, type="web")
    require(not result["dirty"] and result["properties"]["glitch"]["value"] == value, "reopen")
    require(api("web_check")["counts"] == c, "reopened links")
    api("wallpaper_close")
    require(original == snapshot(root), "changed original")
    return {"assets": len(rows), "bytes": listing["bytes"], "sources": texts, "pages": pages,
            "properties": len(result["properties"]), "links": c, "skipped": links["skipped"]}


def limits(api):
    for folder in (api.cli_root, api.mcp_root):
        d = folder/"local"
        d.mkdir()
        (d/"project.json").write_text('{"type":"web","file":"index.html"}', encoding="utf-8")
        (d/"index.html").write_bytes(b'<img src="%2e%2e/out.png"><img src="test.png">')
        (d/"sample.env").write_bytes(b"not an asset")
        (d/".hidden.txt").write_bytes(b"hidden file")
        (d/"node_modules").mkdir()
        (d/"node_modules/example.js").write_bytes(b"bad")
        (folder/"local.txt").write_bytes(b"no sharing")
        os.link(folder/"local.txt", d/"test.txt")
    api("wallpaper_open", input="local", type="web", fail=True)
    for folder in (api.cli_root, api.mcp_root):
        (folder/"local/test.txt").unlink()
    w = api("wallpaper_open", input="local", type="web")
    require(w["resources"] == 1 and w["omitted"] == 3, "hidden or private files")
    links = api("web_check")
    require(links["blocked"] == 1 and links["counts"]["missing"] == 1, "path classification")
    api("web_add", path="nested/../file.js", text="no", fail=True)
    api("wallpaper_close")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--exe", type=Path, required=True)
    p.add_argument("--source", type=Path, required=True)
    p.add_argument("--assets", type=Path)
    p.add_argument("--report", type=Path)
    args = p.parse_args()
    if os.name == "nt":
        ctypes.windll.kernel32.SetErrorMode(0x8003)
    projects = sorted(f for f in args.source.resolve().glob("*/project.json")
                      if json.loads(f.read_bytes()).get("type", "").lower() == "web")
    require(len(projects) == 1, "expected one Web sample")
    with tempfile.TemporaryDirectory() as d, ExitStack() as stack:
        api = Pair(stack, args.exe.resolve(), Path(d), args.source.resolve())
        limits(api)
        data = [check(api, f, n) for n, f in enumerate(projects, 1)]
    print(data)
    if args.report:
        args.report.write_text(json.dumps(data, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    main()
