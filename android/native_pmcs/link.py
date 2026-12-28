from native import *
def link(name,objects,flags):
 rsp=b/(name+".rsp")
 a=["--target=aarch64-linux-android31","-shared","-nostdlib++","-Wl,-z,max-page-size=16384","-Wl,--no-undefined","-Wl,--gc-sections","-Wl,-soname,"+name,"-Wl,--build-id=sha1","-Wl,-s",*objects,*flags,"-llog","-landroid","-ldl","-lm","-lz","-o",lib/name]
 rsp.write_text("\n".join('"'+str(f).replace("\\","/")+'"' for f in a))
 with (b/(name+".log")).open("w") as f:r=sp.run([ndk/"bin/clang++.exe","@"+str(rsp)],stdout=f,stderr=f)
 r.check_returncode()
 print(name,r.returncode)
link("libSDL3.so",list(obj.glob("sdl_*.o")),["-lGLESv1_CM","-lGLESv2","-lOpenSLES","-lc++_static","-lc++abi","-Wl,--version-script="+str(sdl/"src/dynapi/SDL_dynapi.sym")])
if (lib/"libSDL3.so").exists():
 link("libpmcs_recompiled.so",[p for p in obj.glob("*.o") if not p.name.startswith(("sdl_","test","build_linux-cross_generated_build_info."))],
    ["-Wl,--wrap="+n for n in ("imp_vpad_VPADRead","imp_gx2_GX2DrawEx","SDL_CreateWindow","SDL_SetWindowTitle")]+["-Wl,-Bsymbolic-functions","-Wl,--exclude-libs,ALL",lib/"libSDL3.so","-lnativewindow","-lmediandk","-latomic"])
