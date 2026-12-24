/*
 * wad.c - the game data, in RAM.
 *
 * GBADoom reaches lump data by pointer straight into the WAD (&doom_iwad[filepos]), which on the GBA is cartridge ROM. Here it is a buffer
 * that this file fills at the start from a compressed copy in the program (tools/pack_wad.py, port/wad_data.S). The WAD must be a
 * GBADoom-processed one (4-byte aligned lumps, converted graphics): see wad/README.md.
 */
#include <stdio.h>

#include "inflate.h"
#include "plat.h"
#include "wad_size.h"               /* WAD_SIZE, WAD_CRC: made with the compressed copy */

extern const uint8_t wad_packed[], wad_packed_end[];

/* Not cleared at the start: it is filled before it is read. */
static unsigned char wad[WAD_SIZE] __attribute__((section(".noinit"), aligned(32)));
const unsigned char *const doom_iwad = wad;
const unsigned int doom_iwad_len = WAD_SIZE;

static uint32_t crc32(const uint8_t *p, size_t n)
{
    static const uint32_t nib[16] = { 0x00000000,0x1db71064,0x3b6e20c8,0x26d930ac,0x76dc4190,0x6b6b51f4,0x4db26158,0x5005713c,
                                      0xedb88320,0xf00f9344,0xd6d6a3e8,0xcb61b38c,0x9b64c2b0,0x86d3d2d4,0xa00ae278,0xbdbdf21c };
    uint32_t crc = ~0u;
    while (n--) { crc ^= *p++; crc = nib[crc & 15] ^ (crc >> 4); crc = nib[crc & 15] ^ (crc >> 4); }
    return ~crc;
}

/* 4 KiB at a time, so that USB and the watchdog stay served. */
static int refill(void *ctx, const uint8_t **b, const uint8_t **e)
{
    const uint8_t **next = ctx;
    const size_t left = (size_t)(wad_packed_end - *next);
    if (!left) return 1;
    *b = *next;
    *next += left > 4096u ? 4096u : left;
    *e = *next;
    plat_poll();
    return 0;
}

int plat_load_wad(void)
{
    plat_status("DOOM", "UNPACKING DATA", "", 0);
    const uint8_t *next = wad_packed;
    const uint32_t t0 = plat_ms();
    const long n = inflate_raw(wad, WAD_SIZE, refill, &next);
    if (n != (long)WAD_SIZE || crc32(wad, WAD_SIZE) != WAD_CRC) {
        printf("WAD damaged: inflate returned %ld\n", n);
        plat_status("DOOM", "GAME DATA DAMAGED", "COPY DOOM.ELF AGAIN", 1);
        return -1;
    }
    printf("WAD unpacked: %u bytes in %u ms\n", (unsigned)WAD_SIZE, (unsigned)(plat_ms() - t0));
    return 0;
}
