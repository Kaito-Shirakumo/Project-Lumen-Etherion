from pathlib import Path as P
import subprocess as sp, concurrent.futures as cf
b=P("build/android-pmcs")
(b/"obj").mkdir(parents=True,exist_ok=True)
ndk=P("C:/Program Files (x86)/Android/AndroidNDK/android-ndk-r23c/toolchains/llvm/prebuilt/windows-x86_64")
llvm=next(P("data/toolchain").glob("*/bin/clang++.exe")).parent
base=["--no-default-config","--target=aarch64-linux-android31","--sysroot="+str(ndk/"sysroot"),"-fPIC","-fsigned-char","-ffp-contract=off","-w","-O1","-DNDEBUG","-g0"]
def unit(src):
    obj=b/"obj"/("guest_"+src.stem+".o")
    if obj.exists() and obj.stat().st_mtime>max(src.stat().st_mtime,P("runtime/include/ppc.h").stat().st_mtime):return
    opts=[] if src.stem=="legacy" else ["-Df_0257E7C0=pmcs_0257E7C0","-Df_026E9BC4=pmcs_026E9BC4"]
    sp.run([llvm/"clang.exe",*base,"-std=gnu11","-Iruntime/include","-fno-strict-aliasing","-fwrapv",*opts,"-c",src,"-o",obj],check=True)
if __name__=="__main__":
    gen=P("build/pmcs-linux-check")
    assert "build: CNFP01" in (gen/"report.txt").read_text()
    with cf.ThreadPoolExecutor(10) as pool:list(pool.map(unit,sorted(gen.glob("*.c"))+[P("build/linux-cross/AppDir/sdk/legacy.c")]))
