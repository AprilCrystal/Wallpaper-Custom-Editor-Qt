"""Dependency-free CLI/MCP contract check with a synthetic project."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def run(exe, *args, lines=()):
    payload = b"".join(json.dumps(x).encode() + b"\n" for x in lines)
    out = subprocess.run([exe, *args], input=payload, capture_output=True, timeout=30)
    if out.returncode:
        raise RuntimeError(out.stderr.decode(errors="replace") or str(out.returncode))
    return [json.loads(line) for line in out.stdout.splitlines()]


def request(name, **args):
    return {"name": name, "arguments": args}


def rpc(i, method, **params):
    msg = {"jsonrpc": "2.0", "method": method, "params": params}
    if i is not None:
        msg["id"] = i
    return msg


def exercise(exe, root, mcp):
    work = root / ("协议" if mcp else "命令")
    files = work / "start" / "files"
    files.mkdir(parents=True)
    raw = {"objects": [{"id": 7, "name": "云", "visible": True, "image": "models/util/solidlayer.json"}]}
    (files / "scene.json").write_bytes(json.dumps(raw).encode())
    (work / "project.json").write_text('{"general":{"properties":{"switch":{"type":"bool"}}}}')
    (files.parent / "wpe-package.json").write_text(
        '{"format":"wpe-pkg-1","version":"PKGV0021","entries":["scene.json"]}')
    calls = [
        request("pkg_pack", input="start", output="original.pkg"),
        request("pkg_list", input="original.pkg"),
        request("pkg_extract", input="original.pkg", entry="scene.json", output="copy.json"),
        request("pkg_unpack", input="original.pkg", output="unpacked"),
        request("scene_open", input="original.pkg"),
        request("scene_status"), request("scene_tree"), request("scene_resources", id=7),
        request("scene_controls"),
        request("scene_bind", id=7, path="/visible", user="switch"),
        request("scene_bindings"), request("scene_set", id=7, path="/visible", value=False),
        request("scene_undo"), request("scene_redo"),
        request("scene_get", id=7, path="/visible"),
        request("scene_close"),  # dirty
        request("scene_set", id=7, path="/visible", value="invalid"),
        request("scene_open", input="missing.pkg", discard=True),
        request("scene_save", output="original.pkg"),  # cannot overwrite
        request("scene_status"),
        request("scene_save", output="after.pkg"),
        request("scene_close"),
        request("scene_open", input="after.pkg"), request("scene_get", id=7, path="/visible"),
        request("scene_set", id=7, path="/id", value=22),
        request("scene_open", input="unpacked"), request("scene_status"),
        request("scene_get", id=7, unexpected=False), request("scene_close"),
    ]
    advertised = run(exe, "tools")[0]["tools"]
    assert {t["name"] for t in advertised} == {c["name"] for c in calls}
    before = Path.cwd()
    try:
        os.chdir(work)
        if mcp:
            operations = [rpc(0, "tools/list"),
                          rpc(1, "initialize", clientInfo=dict(name="check", version="1"),
                              capabilities={}, protocolVersion="2025-11-25"),
                          rpc(None, "notifications/initialized"), rpc(2, "tools/list"),
                          rpc(3, "ping"), rpc(4, "unknown")]
            limited = [request("pkg_list", input="../outside.pkg"),
                       request("scene_save", output="../outside.pkg"),
                       request("pkg_pack", input="start", output="../outside.pkg")]
            operations += [rpc(i + 5, "tools/call", **call) for i, call in enumerate(calls + limited)]
            replies = run(exe, "mcp", "--root", str(work), lines=operations)
            assert [r["id"] for r in replies] == list(range(len(operations) - 1))
            assert replies[0]["error"]["code"] == -32002
            assert replies[1]["result"]["protocolVersion"] == "2025-11-25"
            assert replies[2]["result"]["tools"] == advertised
            assert replies[3]["result"] == {} and replies[4]["error"]["code"] == -32601
            assert all(r["result"]["isError"] for r in replies[-len(limited):])
            assert not (root / "outside.pkg").exists()
            results = []
            for r in replies[5:-len(limited)]:
                body = r["result"]
                val = None if body["isError"] else body["structuredContent"]
                if val is not None:
                    assert json.loads(body["content"][0]["text"]) == val
                results.append(val)
        else:
            results = [r.get("result") for r in run(exe, "session", lines=calls)]
            assert run(exe, "--open", "original.pkg", "scene_tree")[0] == results[6]
            assert run(exe, "run", "-", lines=[[calls[4], calls[5]]]) == results[4:6]
            assert run(exe, "--open", "original.pkg", "scene_get", '{"id":7,"path":"/name"}') == [{"value": "云"}]
        assert [i for i, v in enumerate(results) if v is None] == [15, 16, 17, 18, 24, 27]
        assert results[11] == results[13] == results[19] and results[11]["dirty"]
        assert results[12]["canRedo"] and results[12]["undoCount"] == 1
        assert results[14] == results[23] == {"value": {"value": False, "user": "switch"}}
        assert not results[26]["hasProject"] and not results[26]["dirty"]
        assert json.loads((work / "copy.json").read_bytes()) == raw
        assert (work / "unpacked/files/scene.json").read_bytes() == (files / "scene.json").read_bytes()
        return results, (work / "after.pkg").read_bytes()
    finally:
        os.chdir(before)


if __name__ == "__main__":
    executable = Path(sys.argv[1]).resolve(strict=True)
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        cli = exercise(executable, root, False)
        server = exercise(executable, root, True)
        assert cli == server
        print("CLI and MCP matched for every tool, failure recovery and saved bytes.")
