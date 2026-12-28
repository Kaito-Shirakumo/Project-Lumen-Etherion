"""Stage only the native host, setup tools and redistributable dependencies."""
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile

import appimage

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools/recomp"))
import builds
import stubgen

NAME = "Paper-Mario-Color-Splash-Recompiled-Linux-x64"
BUILD = ROOT / "build/linux"
STUB = ROOT / "build/pmcs-stub"


def placeholder():
    stubgen.main(str(STUB))
    # Export legacy entry points for the host. Strong definitions in the
    # translated game replace only the overlapping, non-renamed entry points.
    header = (STUB / "funcs.h").read_text()
    guards = ['#include "ppc.h"']
    for name, addr in re.findall(r"void (f_([A-F0-9]{8})(?:_orig)?)\(", header):
        guards.append(f"__attribute__((weak)) void {name}(Cpu*c){{ppc_unimplemented(c,0x{addr},0);}}")
    (STUB / "code_000.c").write_text("\n".join(guards) + "\n")


def stage(app):
    sdk = app / "sdk"
    bin_dir = sdk / "pmcs/bin"
    bin_dir.mkdir(parents=True)
    (sdk / "runtime").mkdir()
    shutil.copy2(BUILD / "pmcs", app)
    shutil.copy2(BUILD / "pmcs-runtime", bin_dir)
    stage_common(app)
    for source, name in (("SDL3-3.4.18/LICENSE.txt", "SDL3.txt"),
                         ("ffmpeg/COPYING.LGPLv2.1", "FFmpeg-LGPL.txt")):
        shutil.copy2(BUILD / source, app / "third-party-licenses" / name)
    shutil.copy2(ROOT / "tools/release/build_pmcs_linux.sh", app / "third-party-licenses")
    shutil.copy2(ROOT / "LINUX.md", app)
    for name in ("python", "zig"):
        shutil.copytree(BUILD / name, app / name, symlinks=True)
    # Leave glibc and the Vulkan driver stack to the operating system.
    for exe, dest in [(app / "pmcs", sdk / "runtime"), (bin_dir / "pmcs-runtime", bin_dir)]:
        deps = sp.check_output(["ldd", exe], text=True)
        if "not found" in deps:
            raise RuntimeError(deps)
        for soname, path in re.findall(r"(\S+) => (/.*?) \(0x", deps):
            if re.fullmatch(r"lib(c|m|dl|rt|pthread|resolv|util|pmcs-guest|vulkan)\.so(\.\d+)*", soname):
                continue
            shutil.copy2(path, dest / soname)
            if soname.startswith("libav"):
                sp.run(["patchelf", "--set-rpath", "$ORIGIN", dest / soname], check=True)
        if not (dest / "libSDL3.so.0").is_file():
            raise RuntimeError("Missing SDL3 in " + str(dest))
    # Exercise the shipped compiler and loader without a dump or build-tree libraries.
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        clean = dict(os.environ, LD_BIND_NOW="1", LD_LIBRARY_PATH=str(bin_dir))
        guest = Path(tmp) / "libpmcs-guest.so"
        sp.run([app / "zig/zig", "cc", "-target", "x86_64-linux-gnu.2.35", "-shared",
                "-fPIC", "-O1", "-I", sdk / "include", "-I", STUB, sdk / "legacy.c",
                STUB / "table.c", ROOT / "runtime/src/guest_addr_identity.c", "-o", guest],
               env=clean, check=True)
        sp.run([bin_dir / "pmcs-runtime", "--build-identity"], cwd=tmp, check=True,
               env=dict(clean, LD_LIBRARY_PATH=tmp))
    appimage.add_runtime_licenses(str(app))
    (app / "AppRun").symlink_to("pmcs")


def stage_common(app):
    sdk = app / "sdk"
    bin_dir = sdk / "pmcs/bin"
    (bin_dir / "portable.txt").touch()
    shutil.copytree(ROOT / "runtime/assets/sci", sdk / "pmcs/runtime/assets/sci", dirs_exist_ok=True)
    shutil.copytree(ROOT / "runtime/include", sdk / "include", dirs_exist_ok=True)
    shutil.copy2(STUB / "code_000.c", sdk / "legacy.c")
    (sdk / "pmcs/rpx.sha256").write_text(builds.by_name("CNFP01").sha256)
    (sdk / "manifest.json").write_text(json.dumps({"version": os.environ["PMCS_VERSION"]}))
    shutil.copytree(ROOT / "third-party-licenses", app / "third-party-licenses", dirs_exist_ok=True)
    shutil.copy2(ROOT / "LICENSE", app)
    for name in ("installer/pmcs_setup.py", "installer/pmcs_linux.py", "pmcs_patches.py", "rpx.py"):
        target = app / "tools" / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(ROOT / "tools" / name, target)
    recomp = app / "tools/recomp"
    recomp.mkdir(exist_ok=True)
    for name in ("recomp.py", "analyze.py", "builds.py", "crlive.py", "leaflocal.py",
                 "ppc2c.py", "rawstore.py", "ppc_nan.h"):
        shutil.copy2(ROOT / "tools/recomp" / name, recomp)
    launcher = json.loads((ROOT / "recomplauncher.json").read_text(encoding="utf-8"))
    for action in ("prepare", "start"):
        launcher[action]["program"] = ["pmcs"]
    (app / "recomplauncher.json").write_text(json.dumps(launcher, indent=2))
    (app / "pmcs.desktop").write_text("""[Desktop Entry]
Type=Application
Name=Paper Mario: Color Splash Recompiled
Exec=pmcs
Icon=pmcs
Categories=Game;
Terminal=false
""")
    (app / "pmcs.svg").write_text('<svg xmlns="http://www.w3.org/2000/svg" width="128" height="128">'
        '<rect width="128" height="128" rx="26" fill="#204866"/>'
        '<path fill="#f46248" d="M64 12Q8 76 36 102Q64 128 92 102Q120 76 64 12"/>'
        '<circle cx="48" cy="79" r="11" fill="white"/></svg>')


def package():
    out = ROOT / "build/Release"
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        app = Path(tmp) / "pmcs.AppDir"
        stage(app)
        sp.run([appimage.ensure_appimagetool(None, "x86_64"), "--runtime-file",
                appimage.ensure_runtime(None, "x86_64"), app, out / (NAME + ".AppImage")],
               check=True, env=dict(os.environ, ARCH="x86_64", APPIMAGE_EXTRACT_AND_RUN="1"))


if __name__ == "__main__":
    {"stub": placeholder, "package": package}[sys.argv[1]]()
