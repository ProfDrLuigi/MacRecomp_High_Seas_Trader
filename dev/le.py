"""Read the two flat objects of the verified DOS/4GW LE executable."""
from pathlib import Path
import struct
from hashlib import sha256

PROGRAM = "39ec7388ae029a2d82cb0765ceda1fdfff1826ff7351559dec20291d96262088"
BIAS = 0x100000
LOAD = BIAS + 0x10000

def image(raw):
    if sha256(raw).hexdigest() != PROGRAM:
        raise ValueError("Unsupported HST.EXE")
    header = raw.index(b'LE\0\0')
    h = struct.unpack_from('<44I', raw, header)
    page_size = h[10]
    # The second MZ is the bound loader. The data offset is relative to it.
    start = raw.index(b'MZ', 0x26000) + h[32]
    assert start + (h[5] - 1) * page_size + h[11] == len(raw)
    objects = [struct.unpack_from('<6I', raw, header+h[16]+24*n) for n in range(h[17])]
    objects = [(size, base+BIAS, flags, first, count, res) for size, base, flags, first, count, res in objects]
    mem = bytearray(objects[-1][0] + objects[-1][1])
    pages = []
    for size, base, flags, first, count, _ in objects:
        for index in range(first-1, first-1+count):
            offset = header+h[18]+index*4
            page = int.from_bytes(raw[offset:offset+3], 'big')
            assert raw[offset+3] == 0 and page == index+1
            at = base+(index-first+1)*page_size
            pages.append(at)
            length = h[11] if page==h[5] else page_size
            pos = start+index*page_size
            mem[at:at+length] = raw[pos:pos+length]
    records = header + h[27]
    table = struct.unpack_from('<%dI' % (h[5]+1),raw,header+h[26])
    assert records+table[-1] == header+h[28]
    fixes = {}
    for page, base in enumerate(pages):
        pos, end = records+table[page], records+table[page+1]
        while pos<end:
            kind, flags, off, obj = struct.unpack_from('<BBhB',raw,pos)
            pos += 5
            assert flags in (0,0x10) and kind in (7,8), (hex(pos),kind,flags)
            width = 4 if flags else 2
            target = objects[obj-1][1]+int.from_bytes(raw[pos:pos+width], 'little')
            pos += width
            addr = base+off
            value = target if kind==7 else target-addr-4
            struct.pack_into('<I',mem,addr,value&0xffffffff)
            fixes[addr] = target
        assert pos==end
    return mem, fixes, objects[0][1]+h[7], objects[1][1]+h[9], objects[0][1]+objects[0][0]
