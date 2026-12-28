from pathlib import Path as P
import os,subprocess as sp,sys,concurrent.futures as cf,shutil,json
b=P("build/linux-cross")
gen=b/"generated"
gen.mkdir(exist_ok=True)
obj=b/"obj";obj.mkdir(exist_ok=True)
def run(*a): sp.run(a,check=True)
if not (gen/"build_info.cpp").exists():
 for n,d in [('Npc','npc_catalogue'),('GameObject','game_objects'),('GamePiece','game_pieces')]:
    out={"Npc":"npc_recipes.cpp","GameObject":"game_object_recipes.inc","GamePiece":"game_piece_recipes.inc"}[n]
    run("cmake","-DDIR="+str(P("runtime/assets",d).resolve()),"-DOUT="+str((gen/out).resolve()),"-P",f"cmake/Embed{n}Recipes.cmake")
 run("cmake","-DIN="+str(P("runtime/assets/story_bag/StoryBag_00.json").resolve()),"-DOUT="+str((gen/"story_bag_layout.cpp").resolve()),"-DSYMBOL=wwhd_story_bag_layout","-P","cmake/EmbedBytes.cmake")
 run("cmake","-DSRC="+str(P.cwd()),"-DOUT="+str((gen/"build_info.cpp").resolve()),"-DVERSION=pmcs-android-v30","-P","cmake/BuildInfo.cmake")
src=P("runtime/src"); third=P("runtime/third_party"); img=third/"imgui"; cemu=third/"cemu"
gl=next(P("C:/Recomp Library/colosseum-launcher/Colosseum-Launcher-Portable/game.releases").glob("*/build/sms_gx/_vkdeps/glslang-15.*/glslang-15.0.0"))
includes=[gen,src,src/"gx2",src/"platform/pmcs_codec","runtime/include","build/pmcs-stub",img,img/"backends",third/"imguizmo",cemu,cemu/"Cafe",third/"metal-cpp/include",third/"fmt/include",third/"xxhash",third/"stb",b/"inc",gl,b/"glslang","sdk/include"]
flags=["-I"+str(i) for i in includes]+["-D"+i for i in ["NDEBUG","PMCS_CNFP01","IMGUI_DISABLE_OBSOLETE_FUNCTIONS","IMGUI_DISABLE_DEMO_WINDOWS","WWHD_SDL_HOST=1","WWHD_HAS_VULKAN=1","ENABLE_VULKAN=1","VK_NO_PROTOTYPES","WWHD_VK_SMOOTH=1","WWHD_EDITOR_MCP=0",'WWHD_PIPELINE_RUNTIME_ID="pmcs-android-v30"']]
def objectof(p):return obj/(p.as_posix().replace("/","_").replace(":","")+".o")
common=[img/(i+".cpp") for i in ("imgui","imgui_draw","imgui_widgets","imgui_tables")]
host=common+[third/"imguizmo/ImGuizmo.cpp"]+[p for p in gen.glob("*.cpp") if p.name!="build_info.cpp"]+[P("build/android-pmcs/build_info.cpp")]
for d in ". hle mods motion overlay editor remote_pad gx2 gfx/vulkan gcmodel".split():
 host.extend(p for p in (src/d).glob("*.cpp") if p.name not in ("mcp.cpp","mcp_server.cpp"))
host+=list(p for p in src.glob("*.c") if p.name!="guest_addr_identity.c")
host+=list(p for p in cemu.rglob("*.cpp") if not p.name.startswith("LatteDecompilerEmitMSL"))
host+=[src/"platform"/(i+".cpp") for i in "pmcs_title perf_hint core_choice thread_sampler touch_pad touch_options https_offline input_sdl window_focus steam_overlay mouse_sdl display_rate mic_sdl wayland_startup".split()]
host+=[src/"gfx"/(i+".cpp") for i in "renderer display_modes mod_wheel gamepad_ui_state".split()]

info=P("build/android-pmcs/build_info.cpp")
if not info.exists():
 run("cmake","-DSRC="+str(P.cwd()),"-DOUT="+str(info.resolve()),"-DVERSION=pmcs-android-v30","-P","cmake/BuildInfo.cmake")
