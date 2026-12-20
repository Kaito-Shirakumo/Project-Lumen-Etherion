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

def patch_guest():
    # At EOF the AX callback releases both movie voices and sets state 4
    # (024355B8). No further callback can free an occupied PCM ring slot.
    # Let the producer use its normal stop path instead of polling forever.
    player = gen / "code_036.c"
    movie = player.read_text()
    # State 4 is also used during preroll, when both voices are allocated.
    test = "c->r[10] = ld8(c->r[30] + 0x000000B5u); /* 024350F0: 895E00B5 */"
    stop = ("{ uint32_t ax=ld32(c->r[30]+176); c->r[10] = ld8(c->r[30]+181) || "
            "(ld8(ax+64)==4 && !ld32(ax+44) && !ld32(ax+48)); } /* 024350F0: movie EOF */")
    if movie.count(test)+movie.count(stop)!=1:
        sys.exit("Unexpected CNFP01 movie audio wait")
    movie = movie.replace(test,stop)
    player.write_text(movie)
    # cf.bin holds three words. Default to buttons and upgrade the old
    # touch default in memory without editing the user's save file.
    config = gen / "code_016.c"
    cfg = config.read_text()
    for old,new in (
        ("st32(c->r[31] + 0x00000008u, c->r[0]); /* 021EF104: 901F0008 */",
         "st32(c->r[31] + 8, 1); /* 021EF104: default buttons */"),
        ("c->r[0] = ld32(c->r[12] + 0x00000008u); /* 021EF37C: 800C0008 */",
         "if (!ld32(c->r[12]+8)) st32(c->r[12]+8,1); c->r[0]=ld32(c->r[12]+8); /* 021EF37C: cf.bin */")):
        if cfg.count(old)+cfg.count(new)!=1:
            sys.exit("Unexpected CNFP01 cf.bin code")
        cfg=cfg.replace(old,new)
    config.write_text(cfg)
    # TN_YA_EVT_01_02 normally downgrades Advanced Touch (2) to Basic
    # (0). Select Basic + Buttons (1), the VPAD path at 02192480.
    battle = gen / "code_013.c"
    code = battle.read_text()
    reset = "st32(c->r[7] + 0x00000008u, c->r[29]); /* 02186950: 93A70008 */"
    keep = "(void)0; /* 02186950: CNFP01 keep button controls */"
    if code.count(reset) + code.count(keep) != 1 or "/* 02186944:" not in code:
        sys.exit("Unexpected CNFP01 tutorial code")
    load = "c->r[8] = ld32(c->r[5] + 0x00000008u); /* 02186940: 81050008 */"
    force = "st32(c->r[5]+8,1); c->r[8]=1; /* 02186940: TN_YA_EVT_01_02 buttons */"
    if code.count(load)+code.count(force)!=1:
        sys.exit("Unexpected CNFP01 tutorial mode")
    battle.write_text(code.replace(reset, keep).replace(load, force))
    # CNFP01 Setting.bfres: the first check locks the three input buttons,
    # the other two apply Disable to l_BtnOpe1 and l_BtnOpe2. Keep the
    # opening sequence flags and all story, inventory and tutorial checks.
    for path in gen.glob("code_*.c"):
        source = path.read_text()
        if "PPC_ENTER(0x02416A4Cu)" not in source:
            continue
        for lr in ("0241D5E8", "0241DBDC", "0241DC14"):
            call = f"c->lr = 0x{lr}u; f_02416A4C(c);"
            patch = f"c->lr = 0x{lr}u; c->r[3] = 0; /* CNFP01 control settings */"
            if source.count(call) + source.count(patch) != 1:
                sys.exit("Unexpected CNFP01 menu code at " + lr)
            source = source.replace(call, patch)
        # Keep the field state machine (including the menu availability
        # check and pause/resume) but replace the touch button trigger.
        field = gen / "code_023.c"
        trace = gen / "code_026.c"
        # Accept the previous runtime hook on incremental builds too.
        old_tick = " { extern void pmcs_trace_tick(void); pmcs_trace_tick(); }"
        body = trace.read_text()
        if old_tick in body:
            trace.write_text(body.replace(old_tick, ""))
        for file,old,new in (
            (field, "c->lr = 0x022B37CCu; f_022B26E4(c);",
             "{ extern int pmcs_menu_request(void); c->lr = 0x022B37CCu; c->r[3] = pmcs_menu_request(); }"),
            (trace, "PPC_ENTER(0x0231348Cu);",
             "PPC_ENTER(0x0231348Cu); { extern void pmcs_trace_tick(unsigned); pmcs_trace_tick(c->r[3]); }"),
        ):
            body = file.read_text()
            if body.count(new) != 1:
                if body.count(old) != 1:
                    sys.exit("Unexpected CNFP01 input code in " + file.name)
                file.write_text(body.replace(old,new))
        # BtnMenuDrc updates its pane on both branches of the slide animation.
        for addr in ("02416058", "024160B0"):
            old = "st32(ea, fw0); } /* " + addr + ":"
            new = "stf32(ea, -4096.0f); } /* " + addr + ":"
            if source.count(old) + source.count(new) != 1:
                sys.exit("Unexpected BtnMenuDrc code at " + addr)
            source = source.replace(old,new)
        path.write_text(source)
        return path, battle, config, player, field, trace
    sys.exit("CNFP01 control menu code missing")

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
    patch_guest()
    with concurrent.futures.ThreadPoolExecutor(min(14,os.cpu_count() or 2)) as pool:
        list(pool.map(compile_guest,gen.glob("*.c")))
else:
    for source in patch_guest():
        compile_guest(source)

for name in ("object","piece"):
    run("cmake","-DDIR="+str(Path(f"runtime/assets/game_{name}s").resolve()),
        "-DOUT="+str((gen/f"game_{name}_recipes.inc").resolve()),"-P",
        f"cmake/EmbedGame{name.title()}Recipes.cmake")

imgui = "runtime/third_party/imgui"
flags = ["-std=c++20","-DNDEBUG","-DPMCS_CNFP01","-DIMGUI_DISABLE_OBSOLETE_FUNCTIONS","-DIMGUI_DISABLE_DEMO_WINDOWS","-O1","-w","-I"+str(headers),"-I"+imgui,"-I"+imgui+"/backends"]
replacements = ["main","threads","hle/coreinit_mem","hle/fs","hle/ax","gfx/vulkan/draw","gfx/vulkan/backend","gfx/vulkan/surfaces","gfx/vulkan/overlay_sdl","gfx/vulkan/present","overlay/overlay"]
runtime = replacements + ["hle/color_splash","hle/pmcs_movie","pmcs_controls","platform/pmcs_title",
                          "../third_party/cemu/Cafe/HW/Latte/LegacyShaderDecompiler/LatteDecompilerEmitGLSL"]
gui = ["tools/installer/gui/setup_gui.cpp","tools/installer/gui/console_setup_win.cpp",
       imgui+"/backends/imgui_impl_sdl3.cpp",imgui+"/backends/imgui_impl_sdlrenderer3.cpp",
       "cmake/windows/utf8_startup.cpp"]

def compile_host(src):
    obj = build / (Path(src).stem+".o")
    extra = []
    if "/vulkan/" in src or src.endswith(("/overlay/overlay.cpp","/LatteDecompilerEmitGLSL.cpp")):
        extra = ["-O2","-I"+str(vk_headers),"-DVK_NO_PROTOTYPES","-DENABLE_VULKAN=1",
                 '-DWWHD_PIPELINE_RUNTIME_ID="pmcs-v3"',
                 "-DWWHD_VK_SMOOTH=1","-DWWHD_HDR_OUTPUT=1","-include","runtime/third_party/cemu/cemu_shim.h",
                 "-Iruntime/third_party/cemu","-Iruntime/third_party/cemu/Cafe",
                 "-Iruntime/third_party/fmt/include","-Iruntime/third_party/xxhash","-Iruntime/third_party/stb"]
    run(cxx,*flags,*extra,"-DWWHD_SDL_HOST=1","-DWWHD_HAS_VULKAN=1","-Iruntime/src",
        "-Isdk/include","-Iruntime/include","-Ibuild/gen","-c",src,"-o",obj)
    return obj.as_posix()

with concurrent.futures.ThreadPoolExecutor(8) as pool:
    objects = list(pool.map(compile_host,["runtime/src/"+n+".cpp" for n in runtime]+gui))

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
    run("llvm-ar","rcs",archive,*optional)
    link = [a for a in link if a not in optional] + [archive.as_posix()]
guest = ["build/"+f.stem+".o" for f in sorted(gen.glob("*.c"))]
link[link.index("{gamecode}")] = " ".join(guest+objects[len(replacements):len(runtime)]+[(build/"legacy.o").as_posix()])
link[link.index("{out}")] = '"'+(bin_dir/game_exe).as_posix()+'"'
for name in ["imp_vpad_VPADRead","imp_gx2_GX2DrawEx","SDL_CreateWindow","SDL_SetWindowTitle"]:
    link.append("-Wl,--wrap="+name)
rsp = build/"link.rsp"
link.extend(["-lmfplat","-lmfuuid","-lole32"])
rsp.write_text(" ".join(link))
run(cxx,"@"+str(rsp))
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
