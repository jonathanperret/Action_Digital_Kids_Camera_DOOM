#!/usr/bin/env python3
"""Pack a DOOM build and its game data into one .APX file for the memory card (/APPS, started by appotech-sdk's examples/sd-boot).

    python3 tools/pack_apx.py firmware/build/vision-211646/doom.manifest.json --output DOOM.APX [--wad FILE]

Without --wad the data is downloaded (once, kept beside the output): the shareware E1M1 data in GBADoom's format, trimmed to fit, as
published in matu6968's repository; its SHA-256 is checked. Needs only Python: no compiler.

The data goes in compressed, as one more segment that ends at the end of the WAD buffer (linker/doom.ld, WAD_RAM). The program unpacks it
from there to the start of the same buffer (port/w_sd_wad.c, load_wad_from_image). The two overlap: this script checks that the unpacked
bytes never catch up with the compressed ones still to be read. Layout, little endian:
    CRC-32 of the unpacked data | raw deflate stream | zeros up to a multiple of 4 | footer: "DZIP", length before the footer, its
    complement, length unpacked
"""
import argparse
import hashlib
import json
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
LOWEST = 0x02080000          # apx_app_launch() loads nothing below this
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
    if out != len(raw) or gap < MARGIN or address < LOWEST:
        sys.exit(f'the data does not fit: smallest gap {gap} bytes (at least {MARGIN} needed), starts at {address:#x}')
    print(f'game data: {len(raw)} bytes, {len(stream)} compressed at {address:#x}; smallest gap while unpacking {gap} bytes')
    return address, blob + struct.pack('<4sIII', b'DZIP', len(blob), ~len(blob) & 0xffffffff, len(raw))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('manifest', type=Path)
    parser.add_argument('-o', '--output', type=Path, required=True)
    parser.add_argument('--wad', type=Path)
    parser.add_argument('--sdk', type=Path, default=ROOT.parent / 'appotech-sdk')
    args = parser.parse_args()
    sys.path.insert(0, str(args.sdk / 'tools'))
    from pack_app import pack
    address, data = compress((args.wad or download(args.output.parent)).read_bytes())
    manifest = json.loads(args.manifest.read_text())
    window = address & ~0xfff
    if any(base < BUFFER_END and base + length > window for base, length in manifest['reservations']):
        sys.exit('the image itself uses the memory the data needs')
    with tempfile.TemporaryDirectory() as folder:
        folder = Path(folder)
        for segment in manifest['segments']:
            (folder / segment['file']).write_bytes((args.manifest.parent / segment['file']).read_bytes())
        (folder / 'data.bin').write_bytes(data)
        manifest['reservations'].append([window, BUFFER_END - window])
        manifest['segments'].append({'file': 'data.bin', 'address': address, 'bytes': len(data), 'memory_bytes': len(data),
                                     'sha256': hashlib.sha256(data).hexdigest()})
        (folder / 'packed.manifest.json').write_text(json.dumps(manifest))
        result = pack(folder / 'packed.manifest.json', args.output)
    print(f"{args.output}: {result['bytes']} bytes, build {manifest['build_id']}")


if __name__ == '__main__':
    main()
