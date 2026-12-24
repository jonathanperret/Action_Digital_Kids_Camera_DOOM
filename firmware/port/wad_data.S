/* The game data, compressed by tools/pack_wad.py. */
    .nodelay
    .section .rodata.wad_packed, "a"
    .balign 4
    .global wad_packed, wad_packed_end
wad_packed:
    .incbin "wad.deflate"
wad_packed_end:
