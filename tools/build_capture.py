"""Build the private x64 Windows.Graphics.Capture helper with MSVC and C++/WinRT."""
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
import argparse
import os
from pathlib import Path
import subprocess
import tempfile


SOURCE = Path(__file__).resolve().parents[1] / "src" / "native" / "capture.cpp"


def msvc(program_files):
    vswhere = program_files / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    if not vswhere.is_file():
        raise RuntimeError("Install Visual Studio with the x64 C++ build tools (vswhere.exe missing)")
    location = subprocess.check_output([
        vswhere, "-latest", "-products", "*", "-requires",
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
        "-property", "installationPath", "-utf8",
    ], encoding="utf-8-sig").strip()
    if not location:
        raise RuntimeError("No Visual Studio installation with x64 C++ tools found")
    vc = Path(location) / "VC"
    version = (vc / "Auxiliary/Build/Microsoft.VCToolsVersion.default.txt").read_text(
        encoding="utf-8-sig").strip()
    tools = vc / "Tools" / "MSVC" / version
    compiler = tools / "bin/Hostx64/x64/cl.exe"
    if not compiler.is_file():
        raise RuntimeError(f"Missing x64 compiler: {compiler}")
    return tools, compiler


def windows_sdk(program_files):
    import winreg
    kit = program_files / "Windows Kits" / "10"
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,
                            r"SOFTWARE\Microsoft\Windows Kits\Installed Roots") as key:
            kit = Path(winreg.QueryValueEx(key, "KitsRoot10")[0])
    except OSError:
        pass
    versions = [path for path in (kit / "Include").glob("10.*")
                if all(part.isdigit() for part in path.name.split("."))]
    for inc in sorted(versions, key=lambda p: tuple(map(int, p.name.split("."))), reverse=True):
        libs = kit / "Lib" / inc.name
        if all(p.is_file() for p in (
            inc / "cppwinrt/winrt/Windows.Graphics.Capture.h",
            inc / "um/windows.graphics.capture.interop.h",
            inc / "ucrt/stdio.h", libs / "um/x64/windowsapp.lib", libs / "ucrt/x64/libucrt.lib",
        )):
            return inc, libs
    raise RuntimeError("Install the Windows 10/11 SDK with C++/WinRT headers and x64 libraries")


def build(output):
    program_files = Path(os.environ["ProgramFiles(x86)"])
    tools, compiler = msvc(program_files)
    inc, libs = windows_sdk(program_files)
    print(f"MSVC {tools.name}, Windows SDK {inc.name}", flush=True)
    output.parent.mkdir(parents=True, exist_ok=True)
    # Isolate objects and the linker output. Publish only a complete executable.
    with tempfile.TemporaryDirectory(prefix=".wpe-capture-", dir=output.parent) as tmp:
        exe = Path(tmp) / "wpe-capture.exe"
        includes = [tools / "include", *(inc / name for name in ("ucrt", "shared", "um", "winrt", "cppwinrt"))]
        libraries = [tools / "lib/x64", libs / "ucrt/x64", libs / "um/x64"]
        env = dict(os.environ, TEMP=tmp, TMP=tmp)
        for variable in ("CL", "_CL_", "LINK", "_LINK_", "LIB", "LIBPATH"):
            env.pop(variable, None)
        subprocess.run([
            compiler, "/nologo", "/std:c++20", "/permissive-", "/EHsc", "/O2", "/MT", "/W4",
            "/utf-8", "/DNDEBUG", "/DUNICODE", "/D_UNICODE", "/D_WIN32_WINNT=0x0A00",
            "/X", "/external:W0", *(f"/external:I{path}" for path in includes),
            SOURCE, f"/Fe{exe}", "/link", "/INCREMENTAL:NO", "/MACHINE:X64",
            *(f"/LIBPATH:{path}" for path in libraries),
            "windowsapp.lib", "user32.lib", "dwmapi.lib", "d3d11.lib", "dxgi.lib",
        ], check=True, cwd=tmp, env=env)
        exe.replace(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", type=Path, required=True, help="Absolute path to the output .exe")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("This helper requires a Windows host")
    if not args.output.is_absolute() or args.output.suffix.lower() != ".exe":
        parser.error("--output must be an absolute .exe path")
    try:
        build(args.output)
    except (OSError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"Capture build failed: {exc}\n")


if __name__ == "__main__":
    main()
