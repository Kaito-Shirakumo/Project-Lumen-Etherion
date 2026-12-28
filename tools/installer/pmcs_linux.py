"""Translate a validated local RPX and link it to the native host ABI."""
from concurrent.futures import ThreadPoolExecutor
import os
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile


def build_guest(pkg, data, game, say, rebuild):
    bindir = data / "bin"
    with (data / "pmcs-build.log").open("w") as log, tempfile.TemporaryDirectory(dir=data) as tmp:
        def run(*cmd, **kwargs):
            result = subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, **kwargs)
            if result.returncode:
                raise ValueError(f"{cmd[0]} failed. See {log.name}")

        gen = Path(tmp)
        if rebuild:
            say("progress 0.95 Translating main.rpx")
            run(sys.executable, "-B", pkg / "tools/recomp/recomp.py", game / "code/main.rpx",
                gen, "--preserve-registers")
            if "build: CNFP01 " not in (gen / "report.txt").read_text():
                raise ValueError("Unexpected RPX build")
            run(sys.executable, "-B", pkg / "tools/pmcs_patches.py", gen)
            cc = [pkg / "zig/zig", "cc", "-target", "x86_64-linux-gnu.2.35"]
            env = dict(os.environ, ZIG_LOCAL_CACHE_DIR=str(gen / "cache"),
                       ZIG_GLOBAL_CACHE_DIR=str(gen / "global"))

            def compile_unit(src):
                obj = gen / (src.stem + ".o")
                flags = []
                if src.name != "legacy.c":
                    flags = ["-Df_0257E7C0=pmcs_0257E7C0", "-Df_026E9BC4=pmcs_026E9BC4",
                             "-Dimp_vpad_VPADRead=__wrap_imp_vpad_VPADRead",
                             "-Dimp_gx2_GX2DrawEx=__wrap_imp_gx2_GX2DrawEx"]
                run(*cc, "-fPIC", "-O1", "-g0", "-DNDEBUG", "-std=gnu11", "-ffp-contract=off",
                    "-fno-strict-aliasing", "-fwrapv", "-w", "-I", pkg / "sdk/include",
                    *flags, "-c", src, "-o", obj, env=env)
                return obj

            sources = sorted(gen.glob("*.c")) + [pkg / "sdk/legacy.c"]
            objects = []
            with ThreadPoolExecutor(min(3, os.cpu_count() or 1)) as pool:
                for i, obj in enumerate(pool.map(compile_unit, sources), 1):
                    objects.append(obj)
                    say(f"progress {0.95 + 0.04*i/len(sources):.4f} Compiling {i}/{len(sources)}")
            run(*cc, "-shared", "-Wl,-soname,libpmcs-guest.so", *objects, "-o",
                gen / "libpmcs-guest.so", "-lm", env=env)
        # Resolve all imports against the installed host before publishing install.json.
        probe = bindir / "pmcs-runtime"
        if rebuild:
            # DT_RPATH precedes LD_LIBRARY_PATH. Resolve the new guest first,
            # even if the previous release is still installed in bin.
            probe = gen / "pmcs-runtime"
            shutil.copy(bindir / "pmcs-runtime", probe)
        run(probe, "--build-identity", cwd=data,
            env=dict(os.environ, LD_BIND_NOW="1", LD_LIBRARY_PATH=os.pathsep.join([tmp, str(bindir)])))
        if rebuild:
            (gen / "libpmcs-guest.so").replace(bindir / "libpmcs-guest.so")
