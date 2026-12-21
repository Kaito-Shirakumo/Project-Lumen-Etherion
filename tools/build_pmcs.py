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

def patch_things():
    # CNFP01 script bindings, TwistShop update, effect creation and random RGB paths.
    hooks = {
        "052": [("c->r[7] = ld32(c->r[31] + 0x00000038u); /* 026299D4: 80FF0038 */",
                 "shop", "c->r[31]")],
        "045": [
            ("c->lr = 0x0254BAC4u; f_0226DC58(c);", "track", "c->r[3]"),
            ("c->lr = 0x0254A31Cu; f_0226DC58(c);", "delete", "c->r[3]"),
        ],
        "018": [("c->r[4] = ld32(c->r[28] + 0x00000010u); /* 0222A99C: 809C0010 */",
                 "effect", "ld32(ld32(c->r[28]+0x10))")],
        "057": [(f"c->r[9] = ld32(c->r[31] + 0x0000064Cu); /* {pc}: 813F064C */",
                 "drop", "c->r[31]") for pc in ("026BDE3C", "026BDEEC")],
    }
    files = []
    for index, edits in hooks.items():
        path = gen / f"code_{index}.c"
        body = path.read_text()
        for original, event, arg in edits:
            name = "pmcs_twist_" + event
            call = f"{{ extern void {name}(Cpu*, unsigned); {name}(c, {arg}); }} "
            if body.count(original)!=1:
                sys.exit("Unexpected CNFP01 Thing code at "+original)
            if call+original not in body:
                body = body.replace(original,call+original)
        path.write_text(body)
        files.append(path)
    return files

def patch_events():
    # Insert before the indicated CNFP01 instruction, including on incremental builds.
    hooks = {
        "010": {
            "0212E89C": "battle_start(c, c->r[31])",
            "0212DA80": "battle_end(c, c->r[31])",
            "0212FBD8": "perfect(c, c->r[3])",
            "0212FBFC": "perfect(c, c->r[3])",
            "0212FFF0": "bonus_begin(c, c->r[4])",
            "0212FFF4": "bonus_end(c, c->r[31])",
        },
        "028": {},
        "053": {"0262FF84": "manual_resource(c, c->r[3])"},
        "017": {"022122B8": "wallet_change(c, c->r[11])", "0221231C": "wallet_change(c, c->r[8])",
                "02211E94": "wallet_snapshot(c, c->r[30])", "022120D4": "wallet_snapshot(c, c->r[31])"},
        "054": {"0265D938": "world_request(c, c->r[29])", "0265D980": "world_open(c, c->r[3])"},
        "043": {},
        "023": {"022C4668": "card_step(c, c->r[31])", "022C4014": "item(c, c->r[30])", "022B4198": "field_return(c, 0)"},
        "050": {"025E3194": "frame_delta(c, c->r[29])"},
        "051": {"0260A064": "field_hud(c, c->r[31])"},
        "040": {"024BB3D4": "door_animation(c, c->r[3])"},
        "041": {"024BC5A4": "door_material(c, c->r[29])"},
        "030": {"02384BA0": "door_swap(c, 0)", "02382C88": "swap_interval(c, c->r[3])",
                "0238583C": "swap_interval(c, c->r[3])"}, "031": {}, "032": {}, "036": {},
        "048": {"025A2F88": "twist_jingle(c, c->r[3])"},
        "035": {
            "0241D518": "manual_tick(c, c->r[30])",
            "0241DE2C": "hint(c, c->r[6])", "0241DEB0": "hint(c, c->r[8])",
            "0241DF68": "controls(c, c->r[6])", "0241E01C": "controls(c, c->r[7])",
            "0241E0D4": "controls(c, c->r[0])",
        },
        "045": {"0254BAC4": "twist_resolved(c, c->r[3])", "0254BAD0": "twist_model(c, c->r[3])"},
        "020": {"02261C1C": "twist_hidden(c, c->r[3])"},
    }
    files=[]
    for index, edits in hooks.items():
        path=gen/f"code_{index}.c"
        body=path.read_text()
        replacements=[]
        if index=="010":
            # The normal victory callback exits before IsPerfectBonus when
            # Run(..., escape_to_end=true) set +3D. Allow only a perfect win
            # through that gate. Use the existing amount, effects and wallet.
            replacements=[
                ("if (!c->cr[2]) { goto L_02130004; } /* 0212FBCC: 40820438 */",
                 "{ extern int pmcs_bonus_paid(unsigned); if (pmcs_bonus_paid(c->r[30])) goto L_02130004; } /* 0212FBCC: once */"),
                ("if (!c->cr[2]) { goto L_0212FBF0; } /* 0212FBDC: 40820014 */",
                 "if (!c->cr[2]) { goto L_0212FBF0; } if (ld8(c->r[30]+0x3D)) goto L_02130004; /* 0212FBDC: perfect only */")]
        if index=="028":
            old="c->r[10] = 0u + 0x100B0000u; /* 0233C76C: 3D40100B */"
            injected="{ extern int pmcs_unpack(unsigned,unsigned,unsigned,unsigned); if (pmcs_unpack(c->r[4],c->r[7],c->r[29],c->r[31])) goto L_0233CB44; }"
            if injected not in body:
                replacements=[(old,injected+"\n    "+old)]
        if index=="043":
            # The script GetPos wrapper zero-initializes its vector before resolving
            # the item. A coin can expire between script updates. Keep the normal
            # vector return and script completion path even with an expired handle.
            replacements=[("c->lr = 0x0251686Cu; f_02262F24(c); /* 02516868: 4BD4C6BD */",
                           "if (c->r[3]) { c->lr = 0x0251686Cu; f_02262F24(c); } else { extern void pmcs_expired_item(Cpu*, unsigned); pmcs_expired_item(c,c->r[1]+0x18); } /* 02516868: checked handle */")]
        # Skip only the tracked model, even in passes that ignore the hidden flag.
        for unit,pc,reg,end in [("030","0238D230",31,"0238D364"),("030","0238A4E4",31,"0238A5BC"),
                                ("031","0239A1EC",31,"0239A370"),("032","023BA328",26,"023BA540")]:
            if index!=unit: continue
            guard=f"    {{ extern int pmcs_twist_cull(unsigned); if (pmcs_twist_cull(c->r[{reg}])) goto L_{end}; }}"
            if guard not in body:
                lines=re.findall(r"^    [^\n]+/\* "+pc+r": [A-F0-9]{8} \*/$",body,re.M)
                if len(lines)!=1 or "L_"+end+":" not in body:
                    sys.exit("Unexpected CNFP01 renderer at "+pc)
                body=body.replace(lines[0],guard+"\n"+lines[0])
        if index=="035":
            # Ignore both footer actions after processing tab changes and Back.
            replacements=[("if (c->cr[2]) { goto L_0241D924; } /* 0241D8A4: 41820080 */",
                           "goto L_0241D924; /* 0241D8A4: skip Config for all input sources */"),
                          ("c->r[0] = c->r[0] & 0x00000002u; cr0_rc(c, c->r[0]); /* 0241D924: 540007BD */",
                           "goto L_0241E228; /* 0241D924: no electronic manual */"),
                          ("c->r[8] = c->r[0] & 0x00000004u; cr0_rc(c, c->r[8]); /* 0241DDE0: 5408077B */",
                           "goto L_0241DF1C; /* 0241DDE0: fixed display */")]
        if index=="036":
            # Keep IconTvDrc hidden from initialization. Bypass its touch and Minus handler.
            replacements=[
                ("{ uint32_t ea = c->r[1] + 0xFFFFFFD8u; st32(ea, c->r[1]); c->r[1] = ea; } /* 0243F9DC: 9421FFD8 */",
                 "return; /* 0243F9DC: no IconTvDrc */"),
                ("c->r[9] = ld32(c->r[30] + 0x0000012Cu); /* 0243FF44: 813E012C */",
                 "goto L_02440064; /* 0243FF44: no screen toggle */"),
                ("c->r[11] = ld8(c->r[12] + 0x00000004u); /* 024404F8: 896C0004 */",
                 "st8(c->r[12]+4,1); c->r[11]=1; /* 024404F8: GamePad */")]
        for old,new in replacements:
            if body.count(old)+body.count(new)!=1:
                sys.exit("Unexpected CNFP01 instruction: "+old)
            body=body.replace(old,new)
        for pc, expr in edits.items():
            name="pmcs_"+expr.split("(")[0]
            check=name=="pmcs_twist_hidden"
            call=f"pmcs_{expr}"
            stmt=f"if ({call}) return;" if check else call+";"
            hook=f"    {{ extern {'int' if check else 'void'} {name}(Cpu*, unsigned); {stmt} }} /* event {pc} */\n"
            matches=re.findall(r"^    [^\n]+/\* "+pc+r": [A-F0-9]{8} \*/$",body,re.M)
            if len(matches)!=1:
                sys.exit("Unexpected CNFP01 event code at "+pc)
            if hook+matches[0] not in body:
                body=body.replace(matches[0],hook+matches[0])
        path.write_text(body)
        files.append(path)
    return files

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
    # Paperyze state 2 calls the battle hand update with layout 4.
    # Admit only that caller to the native repeat, navigation and A checks.
    # On a successful A, pass the accepted index (+58) to the same state
    # transition used for a dragged card (+138). Leave touch and B intact.
    for old, new in (
        ("c->r[0] = ld32(c->r[29] + 0x00000068u); /* 0242C1E0: 801D0068 */",
         "c->r[0] = ld32(c->r[29]+0x68); if (c->lr==0x02430310u && c->r[0]==4) c->r[0]=1; /* 0242C1E0: Paperyze */"),
        ("c->r[0] = ld32(c->r[31] + 0x00000150u); /* 024304BC: 801F0150 */",
         """{ /* 024304BC: Paperyze */
        uint32_t hand = c->r[31]+0x18, accepted = ld32(hand+0x58);
        uint32_t begin = ld32(hand+4), end = ld32(hand+8);
        c->r[0] = ld32(hand+0x138);
        if (c->r[0]==0xffffffffu && (c->r[27]&0x300u)==0x100u &&
            begin && end>begin && accepted<(end-begin)/4 && accepted==ld32(hand+0x5c)) {
            // Mirror the successful drop at 0242A6A0. The layout at
            // 0242890C moves the placed card, and B clears it at 02429658.
            st8(ld32(begin+4*accepted)+0x11f,1);
            st32(hand+0x138,accepted);
            c->r[0]=accepted;
        }
    }"""),
    ):
        if movie.count(old)+movie.count(new)!=1:
            sys.exit("Unexpected CNFP01 Paperyze hand code")
        movie = movie.replace(old,new)
    # State 6 paints the placed card. Keep the pad trigger even during a
    # mouse click, ignore touch Back and clear the contact on each entry.
    for old,new in (
        ("if (c->cr[2]) { goto L_02430164; } /* 0243015C: 41820008 */",
         "if (c->cr[2] || ld32(c->r[31])==6) { goto L_02430164; } /* 0243015C: pad */"),
        ("c->r[0] = 0u + 0x00000006u; /* 024308F4: 38000006 */",
         "st8(c->r[31]+0x990,0); c->r[0]=6; /* 024308F4: paint entry */"),
        ("c->r[0] = c->r[5] & 0x00000001u; cr0_rc(c, c->r[0]); /* 0243092C: 54A007FF */",
         "c->r[0]=0; cr0_rc(c,0); /* 0243092C: ignore touch Back */"),
    ):
        if movie.count(old)+movie.count(new)!=1:
            sys.exit("Unexpected CNFP01 paint input")
        movie=movie.replace(old,new)
    # Replace the two touch hit tests. A new A edge starts one continuous
    # stroke. Keep the game's paint costs, low-paint handling and completion.
    start = "L_02430AAC: ;"
    end = "    c->r[5] = ld32(c->r[27] + 0x00000000u); /* 02430BB4: 80BB0000 */"
    if movie.count(start)!=1 or movie.count(end)!=1:
        sys.exit("Unexpected CNFP01 paint block")
    first = movie.index(start)+len(start)
    last = movie.index(end)
    stroke = """
    { /* Paperyze paint stroke */
        uint32_t panel=c->r[31], pressed=c->r[27];
        c->r[27]=panel+0x980;
        if (!ld8(panel+0x990)) {
            if (!(pressed & 0x100u)) goto L_024311E8;
            st8(panel+0x990,1);
        }
    }
"""
    if movie[first:last]!=stroke and "/* 02430BB0: 41820638 */" not in movie[first:last]:
        sys.exit("Unexpected CNFP01 paint touch tests")
    movie=movie[:first]+stroke+movie[last:]
    # Anchor both paint effects at the layout's drop target instead of
    # sampling the inactive pointer. The guest subtracts the screen origin.
    for addr,axis in (("02430CC0","x"),("02430CD4","y"),("02431098","x"),("024310AC","y")):
        getter = "0243BF68" if axis=="x" else "0243BF70"
        old = f"c->lr = 0x{addr}u; f_{getter}(c);"
        pos = ("ldf32(0x10046990u)+ldf32(c->r[31]+0x290)" if axis=="x" else
               "ldf32(0x10046994u)-ldf32(c->r[31]+0x294)")
        new = f"c->lr = 0x{addr}u; c->f[1].ps0 = {pos};"
        if movie.count(old)+movie.count(new)!=1:
            sys.exit("Unexpected CNFP01 paint effect at "+addr)
        movie=movie.replace(old,new)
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
        # Only the interactive inventory tab reaches this call. Use the
        # game's clamped selection and layout update before its name lookup.
        call = "c->lr = 0x0241F58Cu; f_0242C198(c); /* 0241F588: 4800CC11 */"
        scroll = """c->lr = 0x0241F58Cu; f_0242C198(c); /* 0241F588: menu cards */
    { extern int pmcs_menu_scroll(void);
      int step = pmcs_menu_scroll();
      uint32_t hand = c->r[31]+0x18, begin = ld32(hand+4);
      if (step && begin && ld32(hand+8)>begin && ld32(hand+0x130)==0 &&
          ld32(hand+0x138)==0xffffffffu && ld32(hand+0x134)==0xffffffffu) {
          c->r[3]=hand; c->r[4]=ld32(hand+0x5c)+step; c->r[5]=1;
          c->lr=0x0241F58Cu; f_024274C0(c);
      }
    }"""
        if source.count(call)+source.count(scroll)!=1:
            sys.exit("Unexpected CNFP01 inventory hand code")
        source = source.replace(call,scroll)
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
        return tuple(dict.fromkeys((path, battle, config, player, field, trace, *patch_things(), *patch_events())))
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
replacements = ["main","background_shaders","gfx/vulkan/pipeline_worker","gfx/vulkan/shaders","threads","hle/coreinit_mem","hle/fs","hle/ax","gfx/vulkan/draw","gfx/vulkan/backend","gfx/vulkan/surfaces","gfx/vulkan/overlay_sdl","gfx/vulkan/present","overlay/overlay"]
replacements += ["gx2/gx2_core","hle/system_stubs","gfx/vulkan/buffer_cache","gfx/renderer","report_header","remote_pad/remote_pad","platform/input_sdl"]
support_ui = ["mods/manager","mods/packages","mods/game_progress","mods/item_ring",
              "editor/demo_names","editor/model_import","editor/mcp"]
runtime = replacements + ["hle/color_splash","hle/pmcs_movie","pmcs_controls","pmcs_manual","pmcs_things","pmcs_shop","pmcs_events","pmcs_unpack","platform/pmcs_title",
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
    if "/vulkan/" in src or src.endswith(("/gx2/gx2_core.cpp","/overlay/overlay.cpp","/pmcs_manual.cpp","/LatteDecompilerEmitGLSL.cpp")):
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
