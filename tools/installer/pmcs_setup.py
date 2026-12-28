"""Loadiine validation and installation for the PMCS builds."""
import argparse
import filecmp
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import sys
import uuid
import xml.etree.ElementTree as ET

TITLE_IDS = {"000500001F600B00", "00050000101F6000", "00050000101F5F00"}
LINUX = sys.platform.startswith("linux")
EXE = "bin/pmcs-runtime" if LINUX else "bin/pmcs-v30.exe"


def validate(path, digest):
    if not path:
        raise ValueError("Choose the extracted Paper Mario: Color Splash folder.")
    root = Path(path).resolve()
    if root.name.lower() == "main.rpx" and root.is_file():
        root = root.parent
    if root.name.lower() == "code" and not (root / "code").is_dir():
        root = root.parent
    rpx = root / "code/main.rpx"
    if not rpx.is_file():
        raise ValueError("Missing code/main.rpx. Choose your Paper Mario: Color Splash folder.")
    for name in ("content", "meta"):
        if not (root / name).is_dir() or not any((root / name).iterdir()):
            raise ValueError(f"Missing or empty {name} folder.")
    ids = set()
    for name in ("meta/meta.xml", "code/app.xml"):
        xml = root / name
        if not xml.exists() and name == "code/app.xml":
            continue
        tree = ET.parse(xml)
        values = {(e.text or "").strip().upper().replace("-", "") for e in tree.iter()
                  if e.tag.split("}")[-1] == "title_id"}
        if not values or not values <= TITLE_IDS:
            raise ValueError(f"Missing or unsupported Paper Mario: Color Splash title ID in {name}.")
        ids.update(values)
    if len(ids) != 1:
        raise ValueError("The title IDs in code/app.xml and meta/meta.xml do not match.")
    if hashlib.sha256(rpx.read_bytes()).hexdigest() != digest:
        raise ValueError("This main.rpx differs from the CNFP01 build. Use the matching dump for this executable.")
    return root, ids.pop()


def publish(dest, source=None, state=None):
    stage = dest.with_name(uuid.uuid4().hex + ".tmp")
    try:
        if source is not None:
            shutil.copy(source, stage)
        else:
            stage.write_text(json.dumps(state, indent=2), encoding="utf-8")
        stage.replace(dest)
    finally:
        stage.unlink(missing_ok=True)


def pending(package, data):
    """The release files that data does not have yet, as (source, destination)."""
    for source in package.rglob("*"):
        if not source.is_file() or source == package / "rpx.sha256":
            continue
        # A local rebuild can leave previous versioned runtimes in bin.
        # Publish only the selected game binary and leave older installs alone.
        if source.match("pmcs-v*.exe") and source != package / EXE:
            continue
        dest = data / source.relative_to(package)
        if dest.exists() and (dest.samefile(source) or filecmp.cmp(dest, source, shallow=False)):
            continue
        if dest.exists() and dest.name.endswith(".recipes") and dest.stat().st_size >= source.stat().st_size:
            continue
        yield source, dest


def install(package, data, game, title_id, version):
    # Publish install.json last. Leave saves, settings and live shader caches alone.
    for source, dest in pending(package, data):
        dest.parent.mkdir(parents=True, exist_ok=True)
        publish(dest, source=source)
    state = dict(version=version, exe=EXE, game_dir=str(game), title_id=title_id)
    publish(data / "install.json", state=state)
    return dict(state, exe=str(data / EXE))


def wizard(pkg, data, emit):
    pkg, data = Path(pkg), Path(data).resolve()
    package = pkg / "sdk/pmcs"
    try:
        version = json.loads((pkg / "sdk/manifest.json").read_text(encoding="utf-8"))["version"]
        digest = (package / "rpx.sha256").read_text().strip()
        if not (package / EXE).is_file():
            raise ValueError("Missing PMCS runtime in sdk/pmcs. Rebuild the package.")
    except (OSError, ValueError, KeyError) as error:
        emit(dict(event="fatal", message=str(error)))
        return 1
    installed = None
    try:
        state = json.loads((data / "install.json").read_text(encoding="utf-8"))
        game, _ = validate(data / state["game_dir"], digest)
        if (state["exe"] == EXE and (data / EXE).is_file()
                and (not LINUX or (state["version"] == version and (data / "bin/libpmcs-guest.so").is_file()))):
            installed = dict(state, exe=str(data / EXE), game_dir=str(game))
    except (OSError, ValueError, KeyError, TypeError, ET.ParseError):
        pass
    emit(dict(event="hello", version=version, platform="linux" if LINUX else "windows", portable=not LINUX,
              package=str(pkg), data_dir=str(data), installed=installed,
              game_files=bool(installed), game_dir=installed["game_dir"] if installed else ""))
    for line in sys.stdin:
        req = json.loads(line)
        cmd = req.get("cmd")
        if cmd == "quit":
            break
        reply = dict(event="reply", cmd=cmd, id=req.get("id"), ok=True)
        try:
            path = req.get("path")
            if cmd == "install" and req.get("source") == "installed" and installed:
                path = installed["game_dir"]
            game, tid = validate(path, digest)
            if cmd == "probe":
                reply.update(kind="folder", path=str(game), title="Paper Mario: Color Splash", in_place=True)
            elif cmd == "install":
                emit(dict(event="plan", steps=[dict(id="runtime", title="Install Paper Mario: Color Splash Recompiled")]))
                if LINUX:
                    emit(dict(event="step", id="runtime"))
                    def progress(line):
                        if line.startswith("progress "):
                            _, fraction, detail = line.split(" ", 2)
                            emit(dict(event="progress", done=float(fraction), total=1, detail=detail))
                    if prepare(pkg, data, game, progress):
                        raise ValueError("Linux compilation failed. See pmcs-build.log in " + str(data))
                    installed = dict(exe=str(data / EXE), game_dir=str(data / "game"))
                else:
                    installed = install(package, data, game, tid, version)
                reply.update(installed, data_dir=str(data))
            else:
                raise ValueError("Unsupported setup request.")
        except (OSError, ValueError, ET.ParseError) as error:
            reply.update(ok=False, problem="invalid", message=str(error))
        emit(reply)
    return 0


def lock(path):
    """Hold path until this process ends, however it ends. None: another setup has it."""
    file = open(path, "a+b")
    try:
        if os.name == "nt":
            import msvcrt
            file.seek(0)
            msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(file, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except OSError:
        file.close()
        return None
    return file


def remove_leftovers(package, data):
    """The unfinished copies of a setup that was stopped (publish)."""
    folders = {data} | {data / p.relative_to(package) for p in package.rglob("*") if p.is_dir()}
    for folder in folders:
        for path in folder.glob("*.tmp"):
            if re.fullmatch(r"[0-9a-f]{32}\.tmp", path.name):
                path.unlink()


def prepare(pkg, data, path, say=print):
    """The setup without a window (recomplauncher.json): "progress <0-1> <text>" lines, 0 when the game is ready."""
    pkg, data = Path(pkg), Path(data).resolve()
    package = pkg / "sdk/pmcs"
    held = None
    try:
        version = json.loads((pkg / "sdk/manifest.json").read_text(encoding="utf-8"))["version"]
        digest = (package / "rpx.sha256").read_text().strip()
        if not (package / EXE).is_file():
            raise ValueError(f"Missing {EXE} in sdk/pmcs. Unzip the release again.")
        say("progress 0.05 Checking your game")
        try:
            game, title_id = validate(path, digest)
        except ET.ParseError:
            say("wrong-input game The game's meta.xml or app.xml cannot be read. Dump the game again.")
            return 1
        except (OSError, ValueError) as error:
            say(f"wrong-input game {error} You need the European release (CNFP01).")
            return 1
        data.mkdir(parents=True, exist_ok=True)
        held = lock(data / "prepare.lock")
        if held is None:
            say("The setup is already running.")
            return 1
        if LINUX:
            dest = data / "game"
            for sub in ("states", "save"):
                (data / sub).mkdir(exist_ok=True)
            (data / "config.ini").touch(exist_ok=True)
            if dest.resolve() != game:
                if dest.exists() and any(dest.iterdir()):
                    raise ValueError(f"{dest} already contains files. Select that folder or move it first.")
                if game in data.parents or data == game:
                    raise ValueError("Choose a source outside the setup directory.")
                stage = data / ("game-" + uuid.uuid4().hex)
                say("progress 0.08 Copying your game")
                try:
                    for part in ("code", "content", "meta"):
                        shutil.copytree(game / part, stage / part)
                    validate(stage, digest)
                    stage.replace(dest)
                finally:
                    if stage.exists():
                        shutil.rmtree(stage)
                game = dest
        remove_leftovers(package, data)
        todo = list(pending(package, data))
        state = dict(version=version, exe=EXE, game_dir=str(game), title_id=title_id)
        try:
            current = json.loads((data / "install.json").read_text(encoding="utf-8"))
        except (OSError, ValueError):
            current = None
        guest = data / "bin/libpmcs-guest.so"
        rebuild = LINUX and (not guest.is_file() or not isinstance(current, dict) or current.get("version") != version)
        if not rebuild and not todo and current == state:
            say("progress 1 Already set up")
            return 0
        # without install.json a setup that is stopped from here on never looks finished
        (data / "install.json").unlink(missing_ok=True)
        for i, (source, dest) in enumerate(todo):
            say(f"progress {0.1 + 0.85 * i / len(todo):.2f} Copying {dest.name}")
            dest.parent.mkdir(parents=True, exist_ok=True)
            publish(dest, source=source)
        if LINUX:
            from pmcs_linux import build_guest
            build_guest(pkg, data, game, say, rebuild)
        publish(data / "install.json", state=state)
        say("progress 1 Ready to play")
        return 0
    except PermissionError as error:
        say(f"Cannot write {error.filename2 or error.filename}. Close the game if it is running, then set it up again.")
        return 1
    except (OSError, ValueError, KeyError) as error:
        say(f"Setup stopped: {error}")
        return 1
    finally:
        if held:
            held.close()


def main():
    parser = argparse.ArgumentParser(allow_abbrev=False)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--prepare", action="store_true")
    mode.add_argument("--gui-protocol", action="store_true")
    parser.add_argument("--game", help="the extracted game folder (code, content, meta)")
    parser.add_argument("--data-dir", required=True)
    args = parser.parse_args()
    if args.gui_protocol:
        return wizard(Path(__file__).resolve().parents[2], args.data_dir,
                      lambda event: print(json.dumps(event), flush=True))
    if not args.game:
        parser.error("--prepare requires --game")
    return prepare(Path(__file__).resolve().parents[2], args.data_dir, args.game,
                   lambda line: print(line, flush=True))


if __name__ == "__main__":
    sys.exit(main())
