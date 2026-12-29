"""Opt-in Windows integration test using Wallpaper Engine's named pop-out control."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes as ct
from ctypes import wintypes as wt
import json
from itertools import combinations
from pathlib import Path
import statistics
import subprocess
import time
import uuid

from PIL import Image

user = ct.WinDLL("user32", use_last_error=True)
user.FindWindowW.argtypes = (wt.LPCWSTR, wt.LPCWSTR)
user.FindWindowW.restype = wt.HWND
user.PostMessageW.argtypes = (wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
user.GetWindowThreadProcessId.argtypes = (wt.HWND, ct.POINTER(wt.DWORD))


def exists(name):
    return bool(user.FindWindowW(None, name))


def wait_window(name, expected, timeout):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if exists(name) == expected:
            return True
        time.sleep(.08)
    return False


def close_test_window(exe, token, captured):
    # The native helper validated the exact executable and unique caption.
    # Recheck the window and PID before asking that pop-out to close.
    window = user.FindWindowW(None, token)
    pid = wt.DWORD()
    if window:
        user.GetWindowThreadProcessId(window, ct.byref(pid))
    if captured and captured == (window, pid.value):
        user.PostMessageW(window, 0x0010, 0, 0)  # WM_CLOSE, never the main player
        if wait_window(token, False, 5):
            return
    control(exe, "closeWallpaper", "-location", token)
    if not wait_window(token, False, 60):
        raise RuntimeError(f"Close test window manually: {token}")


def distance(a, b):
    return round(statistics.mean(abs(x-y) for x, y in zip(a, b, strict=True)), 2)


def contrast(frame):
    return round(statistics.mean(statistics.pstdev(frame[i::3]) for i in range(3)), 2)


def reference(path):
    with Image.open(path) as image:
        w, h = image.size
        bounds = (w/8, h/8, 7*w/8, 7*h/8)
        reduced = image.convert("RGB").resize((20,12), Image.Resampling.BOX, box=bounds)
        return list(reduced.tobytes())


def control(exe, *args):
    result = subprocess.run([exe, "-control", *args], cwd=exe.parent, timeout=45,
                            creationflags=subprocess.CREATE_NO_WINDOW)
    result.check_returncode()


def sample(exe, helper, project, delay, series=None):
    token = "WPE-Verify-" + uuid.uuid4().hex[:12]
    if exists(token):
        raise RuntimeError("Test window name collision")
    captured = None
    # No global commands. Only a window with this run's unique name is closed.
    try:
        control(exe, "openWallpaper", "-file", project, "-playInWindow", token,
                "-width", "640", "-height", "360", "-x", "60", "-y", "60")
        if not wait_window(token, True, 50):
            raise RuntimeError("The named test window did not open")
        time.sleep(delay)
        measured = []
        for _ in range(3):
            window = user.FindWindowW(None, token)
            pid = wt.DWORD()
            user.GetWindowThreadProcessId(window, ct.byref(pid))
            command = [helper, exe, token]
            if series is not None:
                command.append("--series")
            p = subprocess.run(command, capture_output=True, timeout=30,
                               creationflags=subprocess.CREATE_NO_WINDOW)
            if p.returncode:
                raise RuntimeError(f"Capture failed {p.returncode}: {p.stderr.decode(errors='replace')[:140]}")
            captured = (window, pid.value)
            frames = [list(map(int, line.split())) for line in p.stdout.splitlines()]
            if not frames or not all(len(f) == 722 for f in frames):
                raise RuntimeError("Invalid frame measurements")
            measured.extend(frames)
            if series is not None or contrast(measured[-1][2:]) > 3:
                break
            time.sleep(1)
        last = measured[-1]
        if series is not None:
            if len(measured) < 8:
                raise RuntimeError("Insufficient frames for series comparison")
            series.extend(frame[2:] for frame in measured)
        return dict(window=True, size=last[:2], frames=len(measured),
                    contrast=contrast(last[2:]), variation=distance(measured[0][2:], last[2:])), last[2:]
    finally:
        close_test_window(exe, token, captured)


def compare_series(a, b):
    # Independent starts need not align. Report differences, never infer a
    # successful edit or effect match from a single pair of similar frames.
    delta = [[distance(x, y) for y in b] for x in a]
    nearest_a = [min(row) for row in delta]
    nearest_b = [min(column) for column in zip(*delta)]
    same = [delta[i][i] for i in range(min(len(a), len(b)))]

    def aligned(shift):
        return [row[i + shift] for i, row in enumerate(delta) if 0 <= i + shift < len(b)]

    # Fit one constant offset, with at least 75% of the shorter run retained.
    limit = min(len(a), len(b)) // 4
    offset = min(range(-limit, limit + 1), key=lambda n: statistics.median(aligned(n)))
    shifted = aligned(offset)

    def summary(values):
        return dict(min=min(values), median=round(statistics.median(values), 2), max=max(values))

    return dict(sameIndex=summary(same), closestLoose=summary(nearest_a),
                closestPacked=summary(nearest_b), looseOffset=offset,
                overlap=len(shifted), shifted=summary(shifted))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exports", type=Path, help="verified local projects created by verify_exports.py --retain")
    parser.add_argument("--player", required=True, type=Path, help="explicit path to the running wallpaper64.exe or wallpaper32.exe")
    parser.add_argument("--helper", type=Path, default=Path("build/phase5/player_frame.exe"))
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--samples", nargs="+", choices=[f"S{i:02}" for i in range(1,32)])
    parser.add_argument("--delay", type=float, default=1.6)
    parser.add_argument("--compare-control", action="store_true",
                        help="also play Sxx/control/project.json from before the edit")
    parser.add_argument("--repeats", type=int, default=1, choices=range(1, 6),
                        help="replay both formats to measure differences between separate runs")
    parser.add_argument("--series", action="store_true",
                        help="compare up to 80 consecutive samples from both formats")
    args = parser.parse_args()
    if args.report.suffix.lower() != ".json" or not args.report.parent.is_dir():
        parser.error("Specify a new JSON report in an existing directory")
    if args.report.exists() or args.report.is_symlink():
        parser.error("Report already exists")
    exe, helper = args.player.resolve(strict=True), args.helper.resolve(strict=True)
    if exe.name.lower() not in {"wallpaper64.exe", "wallpaper32.exe"}:
        parser.error("Expected a Wallpaper Engine executable")
    running = subprocess.check_output(["tasklist.exe", "/FI", f"IMAGENAME eq {exe.name}", "/FO", "CSV", "/NH"],
                                      creationflags=subprocess.CREATE_NO_WINDOW)
    if exe.name.lower().encode() not in running.lower():
        parser.error("Start Wallpaper Engine first")
    report = dict(method="named-playInWindow-Windows.Graphics.Capture", delaySeconds=args.delay,
                  packages=[], windows=0, nonuniform=0)
    samples = sorted(set(args.samples)) if args.samples else [f"S{i:02}" for i in range(1, 32)]
    for label in samples:
        folder = args.exports / label
        row = dict(sample=folder.name)
        frames = {}
        series = {"packed": [], "loose": []} if args.series else {}
        formats = ["packed", "loose"]
        if args.compare_control:
            formats.insert(0, "control")
        for kind in formats:
            project = (folder / kind / "project.json").resolve(strict=True)
            meta = json.loads(project.read_bytes())
            if meta["file"] != "scene.json" or meta["type"].lower() != "scene" or "workshopid" in meta:
                raise RuntimeError("Expected an independent scene export")
            stats, pixels = sample(exe, helper, project, args.delay, series.get(kind))
            frames[kind] = pixels
            stats["coverMae"] = distance(pixels, reference(project.with_name("preview.png")))
            row[kind] = stats
            report["windows"] += 1
            report["nonuniform"] += stats["contrast"] > 3
        row["pairMae"] = distance(frames["packed"], frames["loose"])
        if args.series:
            row["seriesMae"] = compare_series(series["packed"], series["loose"])
        if args.repeats > 1:
            runs = {kind: [frames[kind]] for kind in ("packed", "loose")}
            row["additionalRuns"] = []
            for _ in range(args.repeats - 1):
                replay = {}
                for kind in runs:
                    project = (folder / kind / "project.json").resolve(strict=True)
                    stats, pixels = sample(exe, helper, project, args.delay)
                    runs[kind].append(pixels)
                    replay[kind] = stats
                    report["windows"] += 1
                    report["nonuniform"] += stats["contrast"] > 3
                row["additionalRuns"].append(replay)
            row["withinMae"] = {kind: [distance(a, b) for a, b in combinations(series, 2)]
                                for kind, series in runs.items()}
            row["crossMae"] = [distance(a, b) for a in runs["packed"] for b in runs["loose"]]
        if args.compare_control:
            row["controlMae"] = {kind: distance(frames["control"], frames[kind])
                                 for kind in ("packed", "loose")}
        report["packages"].append(row)
        print(folder.name, row["packed"]["contrast"], row["loose"]["contrast"], row["pairMae"], flush=True)
        args.report.write_bytes((json.dumps(report, indent=2) + "\n").encode())
    if report["nonuniform"] != report["windows"]:
        raise RuntimeError("One or more windows appeared uniform. Inspect the report and retry.")


if __name__ == "__main__":
    ct.windll.kernel32.SetErrorMode(0x8003)
    main()
