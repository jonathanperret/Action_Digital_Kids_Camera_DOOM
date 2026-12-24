#!/usr/bin/env python3
"""Pack a DOOM build and its game data into one file, card/doom.elf, for the Vision Print Camera 211646: its card launcher and its USB launch.

    python3 tools/pack_elf.py firmware/build/vision-211646/doom.elf --build-id ID --output card/doom.elf --format program_file.py [--wad FILE]

The first doom.elf is the linker's, with its symbols; the one written is stripped and has a note and a checksum. program_file.py is
tools/program_file.py of github.com/jonathanperret/vision-print-cam: it describes the format and writes the file.

Without --wad the data is downloaded (once, kept beside the output): the shareware E1M1 data in GBADoom's format, trimmed to fit, as
published in matu6968's repository; its SHA-256 is checked. Needs only Python (with pyelftools): no compiler.

The data goes in compressed, as one more piece that ends at the end of the WAD buffer (linker/doom.ld, WAD_RAM). The program unpacks it
from there to the start of the same buffer (port/w_sd_wad.c, load_wad_from_image). The two overlap: this script checks that the unpacked
bytes never catch up with the compressed ones still to be read. Layout, little endian:
    CRC-32 of the unpacked data | raw deflate stream | zeros up to a multiple of 4 | footer: "DZIP", length before the footer, its
    complement, length unpacked
"""
import argparse
import hashlib
import struct
import sys
import tempfile
import urllib.request
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
URL = 'https://raw.githubusercontent.com/matu6968/Action_Digital_Kids_Camera_DOOM/c3c8668/wad/doom1_e1m1.wad'
SHA256 = 'ab57c72666bd3d98a88b0b7c3f0c46ed326753d7ebc1e894aa367dae47740869'
BUFFER, BUFFER_END, FOOTER = 0x02000000, 0x02180000, 16
MARGIN = 16384               # the decoder reads 4 KiB at a time; well above that


def download(folder):
    path = folder / 'doom1_e1m1.wad'
    if not path.exists() or hashlib.sha256(path.read_bytes()).hexdigest() != SHA256:
        print(f'downloading {URL}')
        with urllib.request.urlopen(URL, timeout=60) as reply:
            data = reply.read()
        if hashlib.sha256(data).hexdigest() != SHA256:
            sys.exit('the downloaded data is not the expected file (SHA-256 differs)')
        path.write_bytes(data)
    return path


def compress(raw):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    stream = c.compress(raw) + c.flush()
    blob = struct.pack('<I', zlib.crc32(raw)) + stream
    blob += bytes(-len(blob) % 4)
    address = BUFFER_END - FOOTER - len(blob)
    d, out, gap = zlib.decompressobj(-15), 0, address - BUFFER
    for at in range(0, len(stream), 1024):
        out += len(d.decompress(stream[at:at + 1024]))
        gap = min(gap, address + 4 + at - (BUFFER + out))
    if out != len(raw) or gap < MARGIN or address < BUFFER:
        sys.exit(f'the data does not fit: smallest gap {gap} bytes (at least {MARGIN} needed), starts at {address:#x}')
    print(f'game data: {len(raw)} bytes, {len(stream)} compressed at {address:#x}; smallest gap while unpacking {gap} bytes')
    return address, blob + struct.pack('<4sIII', b'DZIP', len(blob), ~len(blob) & 0xffffffff, len(raw))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('linked', type=Path, help='doom.elf, as linked')
    parser.add_argument('-o', '--output', type=Path, required=True)
    parser.add_argument('--build-id', required=True)
    parser.add_argument('--wad', type=Path)
    parser.add_argument('--format', type=Path, required=True, help='program_file.py')
    args = parser.parse_args()
    sys.path.insert(0, str(args.format.resolve().parent))
    import program_file
    address, data = compress((args.wad or download(args.output.parent)).read_bytes())
    with tempfile.TemporaryDirectory() as folder:
        packed = Path(folder) / 'data.bin'
        packed.write_bytes(data)
        try:                                                    # port/main.c clears .doom_bss
            program_file.pack(args.linked, args.output, args.build_id, free=['.doom_bss'], data=[f'{address:#x}:{packed}'])
        except program_file.Refused as why:
            sys.exit(f'{args.output} not written: {why}')
    program_file.show(args.output)


if __name__ == '__main__':
    main()
