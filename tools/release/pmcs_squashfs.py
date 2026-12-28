"""Write a Type 2 AppImage on Windows from a staged PMCS AppDir and a type2 runtime.

SquashFS 4, little endian, deflate blocks, no fragments or xattrs. Directory
and inode metadata are stored uncompressed so their block offsets are known
before the directory entries referring to them are written.
"""
from pathlib import Path
import hashlib
import os
import struct
import zlib

BLOCK = 131072
META = 8192
INVALID = (1 << 64) - 1
EXECUTABLE = {"pmcs", "AppRun", "python/bin/python3", "zig/zig", "sdk/pmcs/bin/pmcs-runtime"}


def metadata(data):
    for pos in range(0, len(data), META):
        chunk = data[pos:pos + META]
        yield struct.pack("<H", len(chunk) | 0x8000)
        yield chunk


def ref(offset):
    block, inner = divmod(offset, META)
    return block * (META + 2), inner


def runtime_info(data):
    if data[:6] != b"\x7fELF\x02\x01" or data[8:11] != b"AI\x02" or data[18:20] != b"\x3e\x00":
        raise ValueError("Expected a Linux x86_64 Type 2 runtime")
    start, = struct.unpack_from("<Q", data, 40)
    size, count, strings = struct.unpack_from("<HHH", data, 58)
    if start + size * count != len(data):
        raise ValueError("Runtime must end at the section table")
    headers = [struct.unpack_from("<IIQQQQIIQQ", data, start + size*i) for i in range(count)]
    for header in headers:
        off = headers[strings][4] + header[0]
        if data[off:off+12] == b".digest_md5\0" and header[5] == 16:
            return header[4]
    raise ValueError("Runtime has no AppImage digest field")


def build(app, runtime, output):
    app, output = Path(app), Path(output)
    prefix = bytearray(Path(runtime).read_bytes())
    digest_offset = runtime_info(prefix)
    prefix[digest_offset:digest_offset+16] = bytes(16)
    paths = [app] + sorted(app.rglob("*"), key=lambda p: p.relative_to(app).as_posix().encode())
    numbers = {p: i+1 for i, p in enumerate(paths)}
    children = {p: [] for p in paths if p.is_dir()}
    for p in paths[1:]:
        if p.is_symlink() or not (p.is_dir() or p.is_file()):
            raise ValueError(f"Unexpected special file {p}")
        children[p.parent].append(p)

    # Basic inodes have a 16-byte header and a 16-byte body. Regular files
    # also carry a four-byte size for each block (including the partial tail).
    offsets = {}
    pos = 0
    for p in paths:
        offsets[p] = ref(pos)
        pos += 32
        if p not in children:
            pos += 4*((p.stat().st_size + BLOCK-1)//BLOCK)

    tmp = output.with_suffix(".AppImage.part")
    with tmp.open("w+b") as out:
        out.write(prefix)
        out.write(bytes(96))
        def tell():
            return out.tell() - len(prefix)

        inodes = bytearray()
        dirs = bytearray()
        for p in paths:
            directory = p in children
            mode = 0o755 if directory or p.relative_to(app).as_posix() in EXECUTABLE else 0o644
            assert ref(len(inodes)) == offsets[p]
            inodes.extend(struct.pack("<HHHHII", 1 if directory else 2, mode, 0, 0, 1704067200, numbers[p]))
            if directory:
                start = len(dirs)
                block, off = ref(start)
                links = 2
                entries = children[p]
                i = 0
                while i < len(entries):
                    base = numbers[entries[i]]
                    iblock = offsets[entries[i]][0]
                    j = i + 1
                    while j < min(i+256,len(entries)) and offsets[entries[j]][0] == iblock:
                        j += 1
                    dirs.extend(struct.pack("<III", j-i-1, iblock, base))
                    for child in entries[i:j]:
                        name = child.name.encode("utf-8")
                        kind = 1 if child in children else 2
                        links += kind == 1
                        dirs.extend(struct.pack("<HhHH", offsets[child][1], numbers[child]-base, kind, len(name)-1))
                        dirs.extend(name)
                    i = j
                inodes.extend(struct.pack("<IIHHI", block, links, len(dirs)-start+3, off, numbers.get(p.parent, len(paths)+1)))
            else:
                inodes.extend(struct.pack("<IIII", tell(), 0xffffffff, 0, p.stat().st_size))
                with p.open("rb") as src:
                    while raw := src.read(BLOCK):
                        packed = zlib.compress(raw, 6)
                        if len(packed) < len(raw):
                            out.write(packed)
                            inodes.extend(struct.pack("<I", len(packed)))
                        else:
                            out.write(raw)
                            inodes.extend(struct.pack("<I", len(raw) | 0x1000000))
        inode_start = tell()
        out.writelines(metadata(inodes))
        directory_start = tell()
        out.writelines(metadata(dirs))
        # With zero fragments the empty fragment table ends at the ID data.
        # Readers still use its start to delimit the directory table.
        id_data = tell()
        out.writelines(metadata(bytes(4)))
        id_index = tell()
        out.write(struct.pack("<Q", id_data))
        used = tell()
        out.write(bytes((-used) % 4096))
        out.seek(len(prefix))
        out.write(struct.pack("<5I6H8Q", 0x73717368, len(paths), 1704067200, BLOCK, 0,
                              1, 17, 0xA11, 1, 4, 0, 0, used, id_index, INVALID,
                              inode_start, directory_start, id_data, INVALID))
        out.seek(0)
        digest = hashlib.file_digest(out, "md5").digest()
        out.seek(digest_offset)
        out.write(digest)
    os.replace(tmp, output)
    return len(paths)
