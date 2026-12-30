"""Build-time ISO 9660 index. Only offsets and names enter the runtime."""
from hashlib import sha256
from pathlib import Path
import struct
import sys

ISO_HASH = "3d779c1a72c76b0bd5b0fa7e7e40d666304e6923270995e0e918ef4f37b7c2ea"
DIRECTORIES = {"HD", "ANIMS", "PALS", "PICS", "MIDI", "RAWDIGI", "DRIVERS"}

def files(raw, start, size):
    cursor = start
    while cursor < start + size:
        length = raw[cursor]
        if not length:
            cursor = (cursor // 2048 + 1) * 2048
            continue
        record = raw[cursor:cursor + length]
        cursor += length
        name = record[33:33 + record[32]].split(b";")[0].decode("ascii").rstrip(".")
        offset = struct.unpack_from("<I", record, 2)[0] * 2048
        length = struct.unpack_from("<I", record, 10)[0]
        if name not in ("\x00", "\x01"):
            yield name, offset, length

def prepare(iso, folder):
    raw = Path(iso).read_bytes()
    if sha256(raw).hexdigest() != ISO_HASH:
        raise ValueError("This build requires the English HST.ISO, version 1.1")
    directory = 16 * 2048 + 156
    start = struct.unpack_from("<I", raw, directory + 2)[0] * 2048
    size = struct.unpack_from("<I", raw, directory + 10)[0]
    entries = []
    program = None
    for group, pos, count in files(raw, start, size):
        if group not in DIRECTORIES:
            continue
        for name, offset, length in files(raw, pos, count):
            if name == "HST.EXE":
                program = offset
                (folder / name).write_bytes(raw[offset:offset+length])
            if name.endswith((".EXE", ".BAK")):
                continue
            path = name if group == "HD" else group + "/" + name
            entries.append(f'    {{"{path}", {offset}, {length}}},')
    assert program is not None
    (folder / "media.inc").write_text(f"constexpr unsigned programOffset = {program};\n")
    (folder / "entries.inc").write_text("\n".join(entries) + "\n")
    print(f"Indexed {len(entries)} entries")

if __name__ == "__main__":
    prepare(sys.argv[1], Path(sys.argv[2]))
