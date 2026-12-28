"""Package the local ARM64 build with Android SDK 35 and JDK 17. No Gradle downloads."""
from pathlib import Path
import hashlib, os, shutil, subprocess as sp, zipfile, uuid, struct

os.chdir(Path(__file__).resolve().parents[1])
base=Path("C:/Program Files (x86)/Android")
sdk=Path(os.getenv("PMCS_ANDROID_SDK",base/"android-sdk"))
jdk=Path(os.getenv("PMCS_JDK",base/"openjdk/jdk-17.0.14"))/"bin"
tools=sdk/"build-tools/35.0.0"
api=sdk/"platforms/android-35/android.jar"
src=Path("android/app/src/pmcs")
out=Path("build/android-pmcs")
key=out/"debug.keystore"
apk=Path("Paper-Mario-Color-Splash-Recompiled-Android.apk")
def run(*args):
    sp.run(args,check=True)
def sign(*args):
    run(jdk/"java.exe","-jar",tools/"lib/apksigner.jar",*args)

t=out/uuid.uuid4().hex
t.mkdir()
try:
    for d in ["gen","classes","dex"]: (t/d).mkdir()
    manifest=t/"AndroidManifest.xml"
    manifest.write_text((src/manifest.name).read_text(encoding="utf8").replace("<manifest ",
        '<manifest package="org.pmcsrecomp.colorsplash" '),encoding="utf8")
    run(tools/"aapt2.exe","compile","--dir",src/"res","-o",t/"res.zip")
    run(tools/"aapt2.exe","link","-I",api,"--manifest",manifest,"--java",t/"gen","-o",t/"raw.apk",t/"res.zip")
    run(jdk/"javac.exe","-encoding","UTF-8","--release","8","-classpath",api,
        "-d",t/"classes",*(src/"java").rglob("*.java"),*(t/"gen").rglob("*.java"))
    with zipfile.ZipFile(t/"classes.jar","w") as z:
        for f in (t/"classes").rglob("*.class"): z.write(f,f.relative_to(t/"classes"))
    run(jdk/"java.exe","-cp",tools/"lib/d8.jar","com.android.tools.r8.D8","--min-api","33",
        "--lib",api,"--output",t/"dex",t/"classes.jar")
    allowed={"AndroidManifest.xml","resources.arsc","res/drawable/pmcs_icon.xml"}
    with zipfile.ZipFile(t/"raw.apk","a",compression=zipfile.ZIP_DEFLATED,compresslevel=5) as z:
        def add(f,name):
            allowed.add(name)
            z.write(f,name)
        add(t/"dex/classes.dex","classes.dex")
        add(Path("runtime/assets/sci/language.txt"),"assets/sci/language.txt")
        for lib in ["libSDL3.so","libpmcs_recompiled.so"]:
            name="lib/arm64-v8a/"+lib
            with (out/name).open("rb") as f: header=f.read(20)
            if header[:6]!=b"\x7fELF\x02\x01" or struct.unpack_from("<HH",header,16)!=(3,183):
                raise ValueError(name)
            add(out/name,name)
        add("LICENSE","licenses/LICENSE")
        for f in Path("third-party-licenses").glob("*.txt"):
            if f.stem not in ("README","TWWHD-Randomizer","Python","metal-cpp"):
                add(f,"licenses/"+f.name)
        for lib in ["libcxx","libcxxabi","libunwind"]:
            add(Path(os.getenv("PMCS_ZIG_LIB","C:/Recomp Library/mp7-recomp/zig/lib"))/lib/"LICENSE.TXT",
                "licenses/"+lib+".txt")
    run(tools/"zipalign.exe","-P","16","-f","4",t/"raw.apk",t/"aligned.apk")
    if not key.exists():
        run(jdk/"keytool.exe","-genkeypair","-alias","androiddebugkey","-keystore",key,"-storepass","android",
            "-keypass","android","-keyalg","RSA","-keysize","2048","-validity","10000",
            "-dname","CN=Android Debug,O=Android,C=US")
    result=t/"signed.apk"
    sign("sign","--ks",key,"--ks-key-alias","androiddebugkey","--ks-pass","pass:android",
        "--key-pass","pass:android","--v1-signing-enabled","false","--v4-signing-enabled","false","--out",result,t/"aligned.apk")
    sign("verify","--verbose","--print-certs",result)
    run(tools/"zipalign.exe","-c","-P","16","4",result)
    with zipfile.ZipFile(result) as z:
        if z.testzip() or set(z.namelist())!=allowed or len(z.namelist())!=len(allowed):
            raise ValueError(set(z.namelist())^allowed)
        if z.read("assets/sci/language.txt") != Path("runtime/assets/sci/language.txt").read_bytes():
            raise ValueError("Missing or damaged SCI language table")
        hashes={}
        for entry in z.infolist():
            data=z.read(entry)
            hashes.setdefault(len(data),set()).add(hashlib.sha256(data).digest())
            if entry.filename.endswith(".so"):
                offset=struct.unpack_from("<Q",data,32)[0]
                size,count=struct.unpack_from("<HH",data,54)
                for pos in range(offset,offset+size*count,size):
                    if struct.unpack_from("<I",data,pos)[0]==1 and struct.unpack_from("<Q",data,pos+48)[0]<16384:
                        raise ValueError("Invalid ELF segment alignment")
        checked=0
        for f in Path("Paper Mario Color Splash").rglob("*"):
            if not f.is_file(): continue
            checked+=1
            candidates=hashes.get(f.stat().st_size)
            if candidates and hashlib.sha256(f.read_bytes()).digest() in candidates:
                raise ValueError("Identical game file in package")
        print("Local game files compared:",checked)
    result.replace(apk)
    print(apk,apk.stat().st_size)
finally:
    shutil.rmtree(t)
