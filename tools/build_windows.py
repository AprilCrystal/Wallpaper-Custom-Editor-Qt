"""Run CMake with an isolated UCRT64 build environment. No global PATH edits."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import ctypes
import os
from pathlib import Path
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--prefix", type=Path, default=Path("C:/msys64/ucrt64"))
    parser.add_argument("--build", type=Path, default=Path("build/release"))
    parser.add_argument("--ffmpeg", type=Path, help="standalone ffmpeg.exe")
    parser.add_argument("--jobs", type=int, default=4)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--probe", action="store_true", help="only check and run the compiler")
    mode.add_argument("--gxx", nargs=argparse.REMAINDER, metavar="ARG",
                      help="pass all remaining arguments to UCRT64 g++ for a standalone helper")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("Use this helper on Windows with MSYS2 UCRT64")
    prefix = args.prefix.resolve()
    bin_dir = prefix / "bin"
    for file in ("cmake.exe", "ninja.exe", "gcc.exe", "g++.exe", "libgmp-10.dll", "libmpfr-6.dll",
                 "libmpc-3.dll", "libisl-23.dll", "libwinpthread-1.dll", "libz-1.dll", "libzstd.dll"):
        if not (bin_dir / file).is_file():
            parser.error(f"Missing {bin_dir / file}. Check the MSYS2 UCRT64 installation.")
    # Let the command report a failing exit code, even if its loader cannot
    # start cc1plus. Children inherit this process-local Windows error mode.
    ctypes.windll.kernel32.SetErrorMode(0x8003)
    env = os.environ.copy()
    env["PATH"] = str(bin_dir) + os.pathsep + env.get("PATH", "")

    def run(tool, *argv, **kwargs):
        subprocess.run([bin_dir / (tool + ".exe"), *argv], env=env, check=True, **kwargs)

    if args.gxx is not None:
        if not args.gxx:
            parser.error("--gxx expects compiler arguments")
        run("g++", *args.gxx)
        return
    args.build.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.build) as directory:
        probe = Path(directory).resolve() / "probe.exe"
        for compiler, language in (("gcc", "c"), ("g++", "c++")):
            run(compiler, "-x", language, "-", "-o", probe, input=b"int main(void) {return 0;}\n")
            subprocess.run([probe], env=env, check=True)
    if args.probe:
        print(f"Compiler, linker and executable OK: {bin_dir / 'g++.exe'}")
        return
    media = [f"-DWPE_FFMPEG:FILEPATH={args.ffmpeg.resolve()}"] if args.ffmpeg else []
    run("cmake", "-S", Path(__file__).resolve().parents[1], "-B", args.build, "-G", "Ninja",
        "-DCMAKE_BUILD_TYPE=Release", f"-DCMAKE_PREFIX_PATH={prefix.as_posix()}",
        f"-DCMAKE_C_COMPILER={bin_dir.as_posix()}/gcc.exe", f"-DCMAKE_CXX_COMPILER={bin_dir.as_posix()}/g++.exe", *media)
    run("cmake", "--build", args.build, "--parallel", str(args.jobs))
    run("ctest", "--test-dir", args.build, "--output-on-failure")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        sys.exit(f"Build step failed ({error.returncode:#x}): {error.cmd}")
