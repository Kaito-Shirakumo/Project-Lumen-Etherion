from guest import *
import sys,re,os,shutil
import sources as x
obj=b/"obj"
lib=b/"lib/arm64-v8a"
lib.mkdir(parents=True,exist_ok=True)
sdl=P(os.environ["APPDATA"])/"CT-MKWII/Recomp/Install/BuildWorkspace/Dependencies/SDL"
cxx=P("C:/Recomp Library/mp7-recomp/zig/lib/libcxx")
cxxopts=["-nostdinc++","-isystem",cxx/"include","-D_LIBCPP_ABI_NAMESPACE=__ndk1","-D_LIBCPP_ABI_VERSION=1","-D_LIBCPP_ENABLE_EXPERIMENTAL","-D_LIBCPP_HAS_NO_VENDOR_AVAILABILITY_ANNOTATIONS","-D_LIBCPP_HARDENING_MODE_DEFAULT=_LIBCPP_HARDENING_MODE_NONE","-D_LIBCPP_PSTL_BACKEND_SERIAL","-std=c++20"]
ext=P.home()/"MarathonRecomp/tools/XenosRecomp/thirdparty"
host=x.host+[x.src/"platform"/(i+".cpp") for i in ("android_code_mods","android_documents","pmcs_android")]
flags=x.flags
jobs=[]
def add(p,name,opts):
 o=obj/(name+".o")
 if not o.exists() or o.stat().st_mtime<max(p.stat().st_mtime, P("runtime/include/ppc.h").stat().st_mtime if p in host else 0):jobs.append((p,o,opts))
def compile(job):
 p,o,opts=job
 cpp=p.suffix!=".c"
 cmd=[llvm/("clang++.exe" if cpp else "clang.exe"),*base,*(cxxopts if cpp else ["-std=gnu11"]),"-fdata-sections","-ffunction-sections",*opts,"-c",p,"-o",o]
 err=o.with_suffix(".err")
 with err.open("w") as f:r=sp.run(cmd,stdout=f,stderr=f)
 if r.returncode:raise RuntimeError(str(err))
 else:err.unlink()
def sources():
 for p in host:
    extra=[]
    if x.cemu in p.parents or p.parent.name in ("gfx","gcmodel","gx2","vulkan") or p.stem in ("pmcs_manual","picture_packer","player_model_packages","game_glyph","button_glyph_font"):
        if p.stem not in "pipeline_recipe pass_cache pipeline_demand shader_translation shader_compiler compile_journal deferred_commands pod_commands record_worker handoff_trace".split():extra=["-include",x.cemu/"cemu_shim.h"]
    add(p,x.objectof(p).stem,flags+extra)
 gl=x.gl
 glsrc=[gl/"glslang/OSDependent/Unix/ossource.cpp"]
 for folder in ("glslang","SPIRV"):
    lines=(gl/folder/"CMakeLists.txt").read_text().splitlines()
    for line in lines:
        m=re.match(r"^\s+(?:\$\{CMAKE_CURRENT_SOURCE_DIR\}/)?([A-Za-z0-9_/.]+\.cpp)\)?$",line)
        if not m or m[1].startswith(("stub","HLSL","SPVRemapper")):continue
        p=gl/folder/m[1]
        if p.is_file() and p not in glsrc:glsrc.append(p)
 for p in glsrc:add(p,"gl_"+p.name,["-DENABLE_OPT=0","-DENABLE_SPIRV","-I",gl,"-I",x.b/"inc"])
 for folder in ["common","compress","decompress"]:
    for p in (ext/"zstd/lib"/folder).glob("*.c"):add(p,"zstd_"+p.name,["-DZSTD_DISABLE_ASM","-DZSTD_LEGACY_SUPPORT=0"])
 add(ext/"smol-v/testing/external/lz4/lz4.c","lz4",[])
 for folder in ["","filesystem","ryu"]:
    for p in (cxx/"src"/folder).glob("*.cpp"):
        if p.stem in ("expected","new","new_handler","legacy_pointer_safety","random_shuffle"):continue
        add(p,"cxx_"+p.name,["-I",cxx/"src","-I",cxx/"src/include","-I",cxx.parent/"libcxxabi/include","-D_LIBCPP_BUILDING_LIBRARY","-DLIBCXX_BUILDING_LIBCXXABI","-D_LIBCPP_ABI_MICROSOFT=0"][:-1])
 abi=cxx.parent/"libcxxabi"
 for p in (abi/"src").glob("*.cpp"):
    if p.stem=="cxa_noexception":continue
    add(p,"abi_"+p.name,["-I",abi/"include","-I",abi/"src","-I",cxx/"src","-I",cxx/"src/include","-D_LIBCXXABI_BUILDING_LIBRARY","-D_LIBCXXABI_USE_LLVM_UNWINDER","-DHAVE___CXA_THREAD_ATEXIT_IMPL","-D_LIBCPP_BUILDING_LIBRARY"])
 mk=(sdl/"Android.mk").read_text().split("LOCAL_CFLAGS")[0]
 for pat in re.findall(r'\$\(LOCAL_PATH\)/(src/[^\s)]+)',mk):
    for p in sdl.glob(pat.removesuffix(".arm")):
        add(p,"sdl_"+str(p.relative_to(sdl)).replace("\\","_"),["-I",sdl/"include","-I",sdl/"include/build_config","-I",sdl/"src","-DGL_GLEXT_PROTOTYPES"])
if __name__=="__main__":
 sources()
 if "check" in sys.argv:jobs=[j for j in jobs if j[0].name in ["pmcs_unpack.cpp","iostream.cpp","SDL.c","main.cpp"]]
 print(len(jobs),flush=True)
 with cf.ThreadPoolExecutor(12) as pool:list(pool.map(compile,jobs))
