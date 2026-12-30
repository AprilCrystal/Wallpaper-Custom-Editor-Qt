"""Check an unpacked WPE Windows release without a development PATH."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import filecmp
import ctypes
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

REPO = Path(__file__).resolve().parents[1]


def check(ok, message):
    if not ok:
        raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("release", type=Path, help="directory containing WPE.exe from a trusted build")
    parser.add_argument("--build", type=Path, required=True,
                        help="matching Release build, including tst_viewer.exe")
    parser.add_argument("--input", type=Path, required=True, help="local scene.pkg")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("Requires Windows")
    release = args.release.resolve(strict=True)
    build = args.build.resolve(strict=True)
    pkg = args.input.resolve(strict=True)
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    env = {k: v for k, v in os.environ.items() if not k.startswith(("QT_", "WPE_TEST_"))}
    system = Path(os.environ["SystemRoot"])
    env["PATH"] = os.pathsep.join(map(str, (system / "System32", system)))
    env["PYTHONUTF8"] = "1"
    for path in ("WPE.exe", "wpe-tools.exe", "wpe-pkg.exe", "Qt6Core.dll", "Qt6Gui.dll",
                 "Qt6Widgets.dll", "platforms/qwindows.dll", "platforms/qoffscreen.dll",
                 "imageformats/qjpeg.dll", "imageformats/qgif.dll", "liblz4.dll", "libjpeg-8.dll", "ffmpeg.exe",
                 "wpe-capture.exe", "native-preview.md", "authoring.md", "LICENSE", "export.md", "tools.md", "phase13.md", "phase14.md",
                 "standalone.md", "recovery.md", "verify_portable.ps1", "puppet.md", "particles.md", "effects.md", "audio.md",
                 "scenescript.md", "timeline.md", "blending.md", "fonts.md", "camera-paths.md", "licenses/tree-sitter/LICENSE", "licenses/tree-sitter/unicode/LICENSE",
                 "licenses/tree-sitter-javascript/LICENSE", "licenses/tree-sitter-html/LICENSE",
                 "licenses/tree-sitter-css/LICENSE", "licenses/ffmpeg/GPL-3.0-only.txt"):
        check((release / path).is_file(), f"Release missing {path}")
    check(not (release / "Qt6Test.dll").exists(), "Qt Test must not be shipped")
    for file in release.rglob("*"):
        check(file.suffix.lower() not in {".pkg", ".tex", ".mp4", ".mdmp", ".pdb"} and
              file.name.lower() not in {"scene.json", "project.json", "wpe-package.json"},
              f"Unexpected project or debug data in release: {file.name}")
    for doc in release.glob("*.md"):
        for href in re.findall(r"\]\(([^)]+)\)", doc.read_text(encoding="utf-8")):
            name = href.split("#", 1)[0]
            if not name or name.startswith(("https://", "http://", "mailto:")):
                continue
            check(not name.startswith(("/", "\\")) and ":" not in name, f"Local link in {doc.name}")
            target = (release / name).resolve()
            check(target.is_relative_to(release) and target.is_file(), f"Broken link in {doc.name}: {name}")
    print("Bundled document links and file exclusions OK", flush=True)
    with tempfile.TemporaryDirectory(dir=build) as directory:
        temp = Path(directory)
        cli = release / "wpe-tools.exe"

        def run(*cmd, **kw):
            return subprocess.run(cmd, cwd=temp, env=env, check=True, timeout=240,
                                  creationflags=subprocess.CREATE_NO_WINDOW, **kw)

        # Limit the DLL search to each plugin's location, the shipped binaries
        # and System32. A successful app startup alone misses lazy plugins.
        run(sys.executable, "-I", "-B", "-c", """
import ctypes,os,sys
from pathlib import Path
ctypes.windll.kernel32.SetErrorMode(0x8003)
root=Path(sys.argv[1])
with os.add_dll_directory(str(root)):
    libraries=[]
    for file in sorted(root.rglob("*.dll")):
        try:
            libraries.append(ctypes.WinDLL(str(file),winmode=0x100|0x400|0x800))
        except OSError as e:
            raise RuntimeError(f"Cannot load release DLL {file.relative_to(root)}") from e
    print("Loaded",len(libraries),"release DLLs",flush=True)
""", release)
        run(system / "System32/WindowsPowerShell/v1.0/powershell.exe", "-NoLogo", "-NoProfile", "-NonInteractive",
            "-File", release / "verify_portable.ps1", "-Work", temp)
        specs = json.loads(run(cli, "tools", capture_output=True).stdout)["tools"]
        required = {"project_export", "native_start", "native_status", "native_frame", "native_focus", "native_stop",
                    "layer_duplicate", "layer_delete", "layer_group", "layer_lock", "layer_order", "native_pick", "native_transform",
                    "canvas_selection", "camera_path_get", "camera_path_edit", "camera_path_sample", "font_check", "canvas_blend", "canvas_blend_modes", "canvas_nudge", "canvas_view", "canvas_hits", "effect_batch",
                    "script_list", "script_targets", "script_get", "script_edit", "script_check", "script_find",
                    "script_complete", "script_templates", "script_watchpoints", "script_watch", "native_spectrum", "audio_list", "audio_bind",
                    "wallpaper_open", "wallpaper_status", "wallpaper_update", "wallpaper_cover", "wallpaper_replace",
                    "wallpaper_trim", "wallpaper_preview", "wallpaper_undo", "wallpaper_redo", "wallpaper_save",
                    "wallpaper_close", "wallpaper_play", "web_new", "web_files", "web_source", "web_edit",
                    "web_add", "web_replace", "web_remove", "web_entry", "web_check", "web_syntax",
                    "recovery_configure", "recovery_status", "recovery_save", "recovery_check", "recovery_list",
                    "recovery_restore", "recovery_remove", "recent_list", "recent_open", "recent_forget",
                    "rig_list", "rig_get", "rig_pose", "rig_mesh", "rig_edit", "rig_preview", "rig_source", "rig_create",
                    "timeline_list", "timeline_targets", "timeline_get", "timeline_sample", "timeline_edit", "timeline_seek",
                    "property_list", "property_values", "property_targets", "property_bind",
                    "property_condition", "property_plan", "property_design", "camera_edit", "scene_projection", "video_import",
                    "text_create", "text_style", "solid_create", "compose_create", "asset_restore", "media_replace",
                    "canvas_guides", "canvas_align", "native_mode", "native_zoom", "native_click", "native_drag", "native_refresh",
                    "scene_new", "image_import", "effect_list", "effect_add", "component_list", "component_add",
                    "particle_templates", "particle_get", "particle_fields", "particle_edit",
                    "component_follow", "particle_update", "effect_stack", "effect_update", "effect_move",
                    "effect_program", "effect_build", "effect_remove", "effect_audio_source", "effect_mask", "mask_open", "mask_stroke", "mask_preview",
                    "mask_undo", "mask_redo", "mask_apply", "mask_cancel", "native_check"}
        check(required <= {t["name"] for t in specs}, "Missing project or native preview tools")
        rejected = subprocess.run([release / "wpe-capture.exe"], capture_output=True, env=env, cwd=temp,
                                  timeout=10, creationflags=subprocess.CREATE_NO_WINDOW)
        check(rejected.returncode != 0 and b"Usage:" in rejected.stderr and not rejected.stdout,
              "Capture helper could not start or accepted missing arguments")
        run(sys.executable, "-B", REPO / "tests/check_tools.py", cli)
        print(f"Verified {len(specs)} shared tools", flush=True)
        # Exercise the shipped binaries against an original input, creating only local copies.
        tree = json.loads(run(cli, "--open", pkg, "scene_tree", capture_output=True).stdout)
        target = next(o["id"] for o in tree["nodes"] if o["kind"] == "image")
        calls = [
            ("scene_open", dict(input=str(pkg))),
            ("canvas_drag", dict(id=target, dx=24, dy=0)),
            ("project_export", dict(output="packed")),
            ("project_export", dict(output="loose", format="loose")),
            ("scene_save", dict(output="edited.pkg")),
            ("scene_open", dict(input="packed/project.json")),
            ("canvas_state", dict(id=target)),
            ("scene_open", dict(input="loose")),
            ("canvas_state", dict(id=target))
        ]
        payload = b"".join(json.dumps(dict(name=name, arguments=kw)).encode() + b"\n" for name, kw in calls)
        responses = run(cli, "session", input=payload, capture_output=True).stdout.splitlines()
        results = [json.loads(line)["result"] for line in responses]
        check(results[1] == results[6] == results[8], "Saved layer changed on reopen")
        run(release / "wpe-pkg.exe", "pack", "loose", "rebuilt.pkg", capture_output=True)
        for file in ("packed/scene.pkg", "rebuilt.pkg"):
            check(filecmp.cmp(temp / "edited.pkg", temp / file, shallow=False), "Different package bytes")
        print("Clean PATH edit, exports and reopens OK", flush=True)

        for layout, theme, src in [("studio", "dark", "packed/project.json"),
                                   ("classic", "light", "loose/project.json"),
                                   ("studio", "system", "edited.pkg")]:
            cmd = [release / "WPE.exe", "-platform", "offscreen", "--layout", layout, "--theme", theme, "--state-dir", str(temp), src]
            with subprocess.Popen(cmd, cwd=temp, env=env, creationflags=subprocess.CREATE_NO_WINDOW) as proc:
                try:
                    time.sleep(3)
                    check(proc.poll() is None, f"{layout}/{theme} exited on startup: {proc.returncode}")
                finally:
                    if proc.poll() is None:
                        proc.terminate()
                    proc.wait(timeout=15)
            print("WPE.exe startup OK", layout, theme, flush=True)

        # The UI harness links the same widget code as WPE. Supply only the
        # test executable and Qt Test in addition to a private release copy.
        tools = temp / "ui-test"
        shutil.copytree(release, tools)
        for filename in ("tst_viewer.exe", "Qt6Test.dll"):
            shutil.copyfile(build / filename, tools / filename)
        env["WPE_TEST_WALLPAPER_THEMES"] = "1"
        log = temp / "viewer.txt"
        try:
            run(tools / "tst_viewer.exe", "-platform", "windows", "edit", "projectExport", "badPlayer", "blockBrokenParticles",
                "imageInputs", "authoring", "pickList", "propertyDialog", "controlDesign", "scriptEditor", "timelineEditor", "particleEditor", "audioEditor", "audioInput", "cameraPaths", "fontReview", "fontCoverage", "textSurfaceMetrics", "layerBlend", "blendCoverage", "textBlendAndBindings", "programEditor", "rigEditor", "rigBuilder", "directVideo", "directWeb", "wallpaperRecovery", "recovery", "refreshEffectProxies",
                "-o", str(log) + ",txt")
        finally:
            if log.exists():
                print(log.read_text(encoding="utf-8", errors="replace"))


if __name__ == "__main__":
    main()
