"""Build the CNFP01 game and the original setup GUI using the Windows release SDK."""
import concurrent.futures
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys

os.chdir(Path(__file__).resolve().parents[1])
title = "Paper Mario Color Splash Recompiled"
exe = title + ".exe"
# Use distinct Windows application names for the GUI and Vulkan process.
from installer import pmcs_setup
from pmcs_patches import patch_guest
game_exe = Path(pmcs_setup.EXE).name
out = Path("sdk/pmcs")
bin_dir = out / "bin"
build = Path("build/pmcs")
gen = Path("build/gen")
sdk = json.loads(Path("sdk/manifest.json").read_text())
game = next((p for p in Path(".").iterdir()
             if (p / "code/main.rpx").is_file() and (p / "meta/meta.xml").is_file()
             and (p / "content").is_dir() and p.name.startswith("Paper Mario Color Splash")), None)
if os.getenv("PMCS_GAME_DIR"):
    game = Path(os.environ["PMCS_GAME_DIR"])
if not game and Path("data-pmcs/install.json").is_file():
    game = Path("data-pmcs") / json.loads(Path("data-pmcs/install.json").read_text())["game_dir"]
if not game or not (game / "code/main.rpx").is_file():
    sys.exit("Set PMCS_GAME_DIR to the extracted game folder containing code/main.rpx, content and meta.")
toolchain = Path("data/toolchain") / (sdk["toolchain"]+"-ucrt-x86_64") / "bin"
os.environ["PATH"] = str(toolchain.resolve()) + os.pathsep + os.environ["PATH"]
cc = "x86_64-w64-mingw32-clang"
cxx = cc + "++"
headers = Path(os.environ.get("SDL3_INCLUDE", "sdk/include"))
vk_headers = Path(os.environ.get("VULKAN_INCLUDE", Path(os.environ.get("VULKAN_SDK","sdk")) / "Include"))
if not (vk_headers / "vulkan/vulkan.h").is_file():
    sys.exit("Set VULKAN_INCLUDE to the directory containing vulkan/vulkan.h")
if not (headers / "SDL3/SDL.h").exists():
    sys.exit("Set SDL3_INCLUDE to the directory containing SDL3/SDL.h")
for directory in (bin_dir, build, gen):
    directory.mkdir(parents=True,exist_ok=True)

def run(*cmd):
    sp.run(cmd,check=True)

def resource(kind):
    text = Path("cmake/windows/app.rc.in").read_text()
    text = text.replace("Wind Waker HD Recomp",title).replace(
        "Native PC port; contains no game files or game code.", "CNFP01 local build.")
    fields = dict(ORIGINAL=exe if kind == "gui" else game_exe, INTERNAL=title, DESCRIPTION=title,
                  VERSION_STRING=sdk["version"], VERSION_COMMAS="0,6,2,0",
                  MANIFEST_LINE=f'1 24 "cmake/windows/{kind}.manifest"')
    for key, value in fields.items():
        text = text.replace("@WWHD_RC_"+key+"@",value)
    rc = build / (kind+".rc")
    rc.write_text(text)
    obj = rc.with_suffix(".res")
    run("x86_64-w64-mingw32-windres","-I.",rc,"-O","coff","-o",obj)
    return obj.as_posix()

def compile_guest(src):
    # Two guest entry addresses also occur in the SDK's legacy references.
    run(cc,"-Df_0257E7C0=pmcs_0257E7C0","-Df_026E9BC4=pmcs_026E9BC4",
        "-Isdk/include","-Ibuild/gen","-O1","-DNDEBUG","-std=gnu11",
        "-ffp-contract=off","-fno-strict-aliasing","-fwrapv","-w","-c",src,
        "-o",Path("build")/(src.stem+".o"))

if "--runtime-only" not in sys.argv:
    run(sys.executable,"tools/recomp/recomp.py",game/"code/main.rpx",gen,"--preserve-registers")
    if "build: CNFP01 " not in (gen/"report.txt").read_text():
        sys.exit("Unexpected RPX build")
    patch_guest(gen)
    with concurrent.futures.ThreadPoolExecutor(min(14,os.cpu_count() or 2)) as pool:
        list(pool.map(compile_guest,gen.glob("*.c")))
else:
    for source in patch_guest(gen):
        compile_guest(source)

for name in ("object","piece"):
    run("cmake","-DDIR="+str(Path(f"runtime/assets/game_{name}s").resolve()),
        "-DOUT="+str((gen/f"game_{name}_recipes.inc").resolve()),"-P",
        f"cmake/EmbedGame{name.title()}Recipes.cmake")

imgui = "runtime/third_party/imgui"
flags = ["-std=c++20","-DNDEBUG","-DPMCS_CNFP01","-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS","-DIMGUI_DISABLE_DEMO_WINDOWS","-O1","-w","-I"+str(headers),"-I"+imgui,"-I"+imgui+"/backends"]
replacements = ["core","savestate","input_map","main","background_shaders","gfx/vulkan/pipeline_worker","gfx/vulkan/shaders","threads","hle/coreinit_mem","hle/fs","hle/ax","gfx/vulkan/draw","gfx/vulkan/backend","gfx/vulkan/surfaces","gfx/vulkan/overlay_sdl","gfx/vulkan/present","overlay/overlay"]
replacements += ["gx2/gx2_core","hle/system_stubs","gfx/vulkan/buffer_cache","gfx/renderer","report_header","remote_pad/remote_pad","platform/input_sdl"]
support_ui = ["editor/editor_game","mods/manager","mods/packages","mods/game_progress","mods/item_ring",
              "editor/demo_names","editor/model_import","editor/mcp"]
runtime = replacements + ["../third_party/cemu/Cafe/HW/Latte/LegacyShaderDecompiler/LatteDecompilerAnalyzer","hle/color_splash","hle/pmcs_movie","pmcs_controls","pmcs_manual","pmcs_things","pmcs_shop","pmcs_events","pmcs_unpack","platform/pmcs_title",
                          "../third_party/cemu/Cafe/HW/Latte/LegacyShaderDecompiler/LatteDecompilerEmitGLSL"]
gui = ["tools/installer/gui/setup_gui.cpp","tools/installer/gui/console_setup_win.cpp",
       imgui+"/backends/imgui_impl_sdl3.cpp",imgui+"/backends/imgui_impl_sdlrenderer3.cpp",
       "cmake/windows/utf8_startup.cpp"]

def compile_host(src):
    obj = build / (Path(src).stem+".o")
    extra = []
    if src.endswith("/pmcs_unpack.cpp"):
        extra = ["-O3"]
    if src.endswith("/mods/item_ring.cpp"):
        extra.append("-D_USE_MATH_DEFINES")
    if "/vulkan/" in src or src.endswith(("/gx2/gx2_core.cpp","/overlay/overlay.cpp","/pmcs_manual.cpp","/LatteDecompilerEmitGLSL.cpp","/LatteDecompilerAnalyzer.cpp")):
        extra = ["-O2","-I"+str(vk_headers),"-DVK_NO_PROTOTYPES","-DENABLE_VULKAN=1",
                 '-DWWHD_PIPELINE_RUNTIME_ID="pmcs-v3"',
                 "-DWWHD_VK_SMOOTH=1","-DWWHD_HDR_OUTPUT=1","-include","runtime/third_party/cemu/cemu_shim.h",
                 "-Iruntime/third_party/cemu","-Iruntime/third_party/cemu/Cafe",
                 "-Iruntime/third_party/fmt/include","-Iruntime/third_party/xxhash","-Iruntime/third_party/stb"]
    run(cxx,*flags,*extra,"-DWWHD_SDL_HOST=1","-DWWHD_HAS_VULKAN=1","-Iruntime/src",
        "-Iruntime/src/platform/pmcs_codec","-Isdk/include","-Iruntime/include","-Ibuild/gen","-c",src,"-o",obj)
    return obj.as_posix()

with concurrent.futures.ThreadPoolExecutor(8) as pool:
    objects = list(pool.map(compile_host,["runtime/src/"+n+".cpp" for n in runtime]+gui))
    support = dict(zip(("sdk/obj/runtime_src_"+n.replace("/","_")+".cpp.obj" for n in support_ui),
                       pool.map(compile_host,["runtime/src/"+n+".cpp" for n in support_ui])))

run(cxx,"-static","-mwindows",*objects[len(runtime):],resource("gui"),
    "sdk/lib/libimgui.a","sdk/lib/libSDL3.dll.a","-o",exe)
shutil.copy2("sdk/runtime/SDL3.dll","SDL3.dll")
link = [a.replace("{sdk}","sdk") for a in sdk["link"]]
for name,obj in zip(replacements,objects):
    link[link.index("sdk/obj/runtime_src_"+name.replace("/","_")+".cpp.obj")] = obj
link[link.index("sdk/obj/generated_wwhd.rc.res")] = resource("console")
# Old SDK features still reference WWHD-only functions. Never execute one
# at an unrelated CNFP01 address. Fail explicitly if a legacy hook is reached.
refs = sp.check_output(["llvm-nm","-u",*[x for x in link if x.endswith(".obj")]],text=True)
guards = build/"legacy.c"
symbols = sorted(set(re.findall(r"\bU (f_([0-9A-F]{8})(?:_orig)?)\b",refs)))
guards.write_text('#include "ppc.h"\n' + "".join(
    f"void {name}(Cpu*c){{ppc_unimplemented(c,0x{addr},0);}}\n" for name,addr in symbols))
run(cc,"-Isdk/include","-c",guards,"-o",build/"legacy.o")
# SDK objects include the upstream editor, randomizer and gameplay mods.
# Link these as a library so only dependencies of the PMCS host are pulled in.
optional = [a for a in link if a.endswith(".cpp.obj") and
            a.startswith(("sdk/obj/runtime_src_mods_", "sdk/obj/runtime_src_editor_",
                          "sdk/obj/runtime_src_overlay_editor_", "sdk/obj/runtime_src_overlay_randomizer_"))]
if optional:
    archive = build / "sdk_support.a"
    archive.unlink(missing_ok=True)
    run("llvm-ar","rcs",archive,*(support.get(a,a) for a in optional))
    link = [a for a in link if a not in optional] + [archive.as_posix()]
guest = ["build/"+f.stem+".o" for f in sorted(gen.glob("*.c"))]
link[link.index("{gamecode}")] = " ".join(guest+objects[len(replacements):len(runtime)]+[(build/"legacy.o").as_posix()])
link[link.index("{out}")] = '"'+(bin_dir/game_exe).as_posix()+'"'
for name in ["imp_vpad_VPADRead","imp_gx2_GX2DrawEx","SDL_CreateWindow","SDL_SetWindowTitle"]:
    link.append("-Wl,--wrap="+name)
rsp = build/"link.rsp"
link.extend(["-ldxgi","-lmfplat","-lmfuuid","-lole32"])
rsp.write_text(" ".join(link))
run(cxx,"@"+str(rsp))
# The release SDK ships precompiled host objects. Migrate their string
# literals too, without modifying SDK files, offsets or exported symbols.
def migrate_sdk_strings(path):
    import struct
    data = bytearray(path.read_bytes())
    pe, = struct.unpack_from("<I", data, 60)
    count, = struct.unpack_from("<H", data, pe+6)
    optional, = struct.unpack_from("<H", data, pe+20)
    for i in range(count):
        off = pe+24+optional+i*40
        if data[off:off+6] != b".rdata":
            continue
        size, start = struct.unpack_from("<II", data, off+16)
        strings = data[start:start+size]
        for encoding in ("ascii", "utf-16le"):
            strings = strings.replace("WWHD_".encode(encoding), "PMCS_".encode(encoding))
        data[start:start+size] = strings
    path.write_bytes(data)
migrate_sdk_strings(Path(exe))
migrate_sdk_strings(bin_dir/game_exe)
for f in sdk["runtime_files"]:
    shutil.copy2(Path("sdk/runtime")/f,bin_dir/f)
shutil.copy2("portable.txt",bin_dir/"portable.txt")
shutil.copytree("runtime/assets/sci",out/"runtime/assets/sci",dirs_exist_ok=True)
# Keep the locally learned complete pipeline states for fresh profiles.
# Only the recipe archive is portable across profiles, never driver blobs.
cache_source = Path(os.environ.get("PMCS_CACHE_SOURCE", "data-pmcs/user/shader-prebuild/live"))
for recipe in cache_source.glob("vk-*.bin.recipes"):
    with recipe.open("rb") as stream:
        if stream.read(8) != b"WWVKPR02":
            continue
    seed = out/"runtime/assets/pmcs"/recipe.name
    seed.parent.mkdir(parents=True,exist_ok=True)
    if not seed.exists() or seed.stat().st_size < recipe.stat().st_size:
        shutil.copy2(recipe, seed)
# SPIR-V is keyed by the complete translated source and compiler version.
modules = cache_source / "vulkan-shaders/spirv.bin"
if modules.is_file():
    seed = out / "runtime/assets/pmcs/spirv.bin"
    seed.parent.mkdir(parents=True,exist_ok=True)
    # A fresh profile can contain fewer entries than the trained bundle.
    if not seed.exists() or seed.stat().st_size <= modules.stat().st_size:
        shutil.copy2(modules,seed)
guest_config = Path("data/guest-sdk.json")
if guest_config.is_file():
    config = json.loads(guest_config.read_text())
    config["compiler"] = ["../"+toolchain.as_posix()+"/"+cc+".exe"]
    (out/"guest-sdk.json").write_text(json.dumps(config,indent=2))
run(bin_dir/game_exe,"--build-identity")
digest = re.search(r'g_guest_build_rpx_sha256\[\] = "([0-9a-f]{64})"', (gen/"table.c").read_text()).group(1)
game, tid = pmcs_setup.validate(game, digest)
(out/"rpx.sha256").write_text(digest)
pmcs_setup.install(out, Path("data-pmcs"), game, tid, sdk["version"])
