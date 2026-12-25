/*
 * wad.c - the game data, from the memory card.
 *
 * GBADoom reaches lump data by pointer straight into the WAD (&doom_iwad[filepos]), which on the GBA is cartridge ROM. Here it is a buffer that holds
 * what one map needs. APPS/doom.wad has all nine maps of the shareware episode (tools/pack_episode.py describes the file). What every map needs is
 * read once, at the start, and stays in place, since the engine keeps pointers into it; the rest is read by plat_load_map(), called by P_SetupLevel
 * between two maps, when nothing of the last map is in use any more.
 *
 * The file may also be the original doom1.wad, exactly as id Software released it, under either name: wad_original.c then works out the same things here.
 *
 * The engine sees an ordinary WAD, whose directory always has every lump, in the same order: those that are not loaded have no bytes.
 */
#include <stdio.h>
#include <string.h>

#include <platform.h>

#include "plat.h"
#include "wad_original.h"

#define SECTOR      512u
#define WAD_ROOM    (2232u * 1024u)     /* the largest map (E1M3) needs 2228 KB, directory included */
#define TABLE_ROOM  (24u * 1024u)
#define PIECE       (32u * 1024u)       /* between two pieces USB, the watchdog and the speaker are served */
#define WAD_FILE    "APPS/doom.wad"
#define WAD_FILE_2  "APPS/doom1.wad"    /* if the first is not there: the original's own name */

struct head  { char magic[8]; uint32_t lumps, groups, tables, crc, room, length; };
struct group { uint32_t sector, sectors, maps, crc; };
struct lump  { char name[8]; uint32_t size, place; };       /* place: group << 24 | offset */
struct entry { int32_t position, size; char name[8]; };     /* of an ordinary WAD */

/* None of it is cleared at the start: it is filled before it is read. */
static unsigned char wad[WAD_ROOM] __attribute__((section(".noinit"), aligned(32)));
static unsigned char tables[TABLE_ROOM] __attribute__((section(".noinit"), aligned(32)));
typedef char work_fits[TABLE_ROOM >= WAD_ORIGINAL_WORK ? 1 : -1];     /* the tables of the one kind of file, or the work of the other */
static uint32_t first_sector[SECTOR / 4u] __attribute__((aligned(32)));
static uint32_t group_at[256];                              /* where each group is in the buffer, 0: not there */
static uint32_t always_end;
static int loaded_map;
static int original;                                        /* the file is id Software's own */
const unsigned char *const doom_iwad = wad;
const unsigned int doom_iwad_len = WAD_ROOM;

#define HEAD    ((const struct head *)first_sector)
#define GROUPS  ((const struct group *)tables)
#define LUMPS   ((const struct lump *)(tables + HEAD->groups * sizeof(struct group)))

static uint32_t crc32(const uint8_t *p, size_t n)
{
    static uint32_t table[256];
    if (!table[1])
        for (uint32_t i = 0; i < 256u; i++) {
            uint32_t c = i;
            for (unsigned k = 0; k < 8u; k++) c = (c >> 1) ^ (c & 1u ? 0xedb88320u : 0u);
            table[i] = c;
        }
    uint32_t crc = ~0u;
    while (n--) crc = (crc >> 8) ^ table[(crc ^ *p++) & 255u];
    return ~crc;
}

static int read_at(uint32_t from, uint8_t *to, uint32_t length, uint32_t crc)
{
    int e = platform_file_seek(from);
    if (e) return e;
    const uint8_t *start = to;
    uint32_t c = length;
    while (c) {
        const uint32_t n = c < PIECE ? c : PIECE;
        const int32_t got = platform_file_read(to, n);
        if (got < 0) return got;
        if ((uint32_t)got != n) return PLATFORM_CARD_FAILED;
        to += n;
        c -= n;
        plat_poll();
    }
    return crc32(start, length) == crc ? 0 : PLATFORM_CARD_FAILED;
}

/* The groups that `maps` need, from `at` on. Returns the end, or an error. */
static int32_t read_groups(uint32_t maps, int always, uint32_t at, uint32_t *bytes)
{
    for (uint32_t g = 0; g < HEAD->groups; g++) {
        const struct group *group = &GROUPS[g];
        if ((g == 0) != always) continue;
        group_at[g] = 0;
        if (!(group->maps & maps)) continue;
        const uint32_t length = group->sectors * SECTOR;
        if (length > WAD_ROOM - at) return PLATFORM_CARD_WRONG;
        const int e = read_at(group->sector * SECTOR, wad + at, length, group->crc);
        if (e) return e;
        group_at[g] = at;
        at += length;
        *bytes += length;
        plat_poll();
    }
    return (int32_t)at;
}

/* The directory of what is in the buffer. */
static void write_directory(void)
{
    if (original) return;       /* done already */
    struct entry *entry = (struct entry *)(wad + 16);
    const uint32_t header[3] = { 0x44415749u /* IWAD */, HEAD->lumps, 16u };
    memcpy(wad, header, sizeof header);
    for (uint32_t i = 0; i < HEAD->lumps; i++) {
        const uint32_t at = group_at[LUMPS[i].place >> 24];
        entry[i].position = at ? (int32_t)(at + (LUMPS[i].place & 0xffffffu)) : 0;
        entry[i].size = at ? (int32_t)LUMPS[i].size : 0;
        memcpy(entry[i].name, LUMPS[i].name, 8);
    }
}

static int open_file(void)
{
    int e = platform_card_mount();
    if (e) return e;
    e = platform_file_open(WAD_FILE);
    return e == PLATFORM_CARD_NOT_FOUND ? platform_file_open(WAD_FILE_2) : e;
}

static int read_start(void)
{
    int e = open_file();
    if (e) return e;
    if (platform_file_read(first_sector, SECTOR) != (int32_t)SECTOR) return PLATFORM_CARD_WRONG;
    original = !memcmp(first_sector, "IWAD", 4);
    if (original) {
        e = wad_original_open(wad, WAD_ROOM, tables);
        always_end = e < 0 ? 0 : (uint32_t)e;
        return e < 0 ? e : 0;
    }
    if (memcmp(HEAD->magic, "DOOMEP1", 8)) return PLATFORM_CARD_WRONG;
    if (HEAD->room + SECTOR * 2u + HEAD->lumps * sizeof(struct entry) > WAD_ROOM || HEAD->tables > TABLE_ROOM || HEAD->groups > 254u
        || HEAD->length != platform_file_length()) return PLATFORM_CARD_WRONG;
    e = read_at(SECTOR, tables, HEAD->tables, HEAD->crc);
    if (e) return e;
    uint32_t bytes = 0;
    const uint32_t from = (16u + HEAD->lumps * sizeof(struct entry) + SECTOR - 1u) / SECTOR * SECTOR;
    const int32_t end = read_groups(~0u, 1, from, &bytes);
    if (end < 0) return end;
    always_end = (uint32_t)end;
    return 0;
}

static int read_map(int map, uint32_t *bytes)
{
    int e = open_file();
    if (e) return e;
    if (original) {
        e = wad_original_load(map);
        *bytes = e < 0 ? 0 : (uint32_t)e - always_end;
        return e < 0 ? e : 0;
    }
    const int32_t end = read_groups(1u << (map - 1), 0, always_end, bytes);
    return end < 0 ? end : 0;
}

/* After an error: says so, and gives time to put a card in. POWER goes on working. */
static void wait_for_card(int e)
{
    const char *what = e == PLATFORM_CARD_NONE ? "NO MEMORY CARD" : e == PLATFORM_CARD_UNREADABLE ? "CARD NOT READABLE"
                     : e == PLATFORM_CARD_NOT_FOUND ? "DOOM.WAD MISSING" : e == PLATFORM_CARD_WRONG ? "WRONG DOOM.WAD"
                     : e == WAD_OTHER_GAME ? "NOT SHAREWARE DOOM" : e == WAD_TOO_LARGE ? "DOOM.WAD TOO LARGE" : "CARD READ ERROR";
    printf("%s: %s (%d)\n", WAD_FILE, what, e);
    platform_card_unmount();
    const uint32_t t0 = plat_ms();
    int shown = 0, held;
    /* The picture again while the gauge moves, and once after it. */
    while ((held = plat_input_wait()) || plat_ms() - t0 < 2000u) {
        if (!shown || held) plat_status(what, "COPY DOOM.WAD TO", "APPS ON THE CARD", 1);
        shown = 1;
        plat_poll();
    }
}

void plat_load_wad(void)
{
    plat_status("DOOM", "LOADING", "", 0);
    const uint32_t t0 = plat_ms();
    int e;
    while ((e = read_start()) != 0) wait_for_card(e);
    write_directory();
    printf("%s: %u lumps; %u bytes always loaded, in %u ms\n", original ? "original WAD" : "converted WAD", (unsigned)((const uint32_t *)wad)[1],
           (unsigned)always_end, (unsigned)(plat_ms() - t0));
}

void plat_load_map(int map)
{
    if (map == loaded_map) return;
    loaded_map = 0;
    const uint32_t t0 = plat_ms();
    uint32_t bytes = 0;
    int e, failed = 0;
    while ((e = read_map(map, &bytes)) != 0) {
        /* One more try at once: a card may fail a single read. */
        if (failed++) wait_for_card(e);
        bytes = 0;
    }
    if (failed > 1) plat_display_clear();
    write_directory();
    platform_file_close();
    loaded_map = map;
    printf("E1M%d: %u bytes read in %u ms\n", map, (unsigned)bytes, (unsigned)(plat_ms() - t0));
}

#if DOOM_WAD_SUMS
/* For tests (make WAD_SUMS=1): what is loaded for each map. tools/wad_sums.py compares it with the same of another file. */
void plat_wad_sums(void)
{
    for (int map = 1; map <= 9; map++) {
        plat_load_map(map);
        const struct entry *entry = (const struct entry *)(wad + 16);
        for (uint32_t i = 0; i < ((const uint32_t *)wad)[1]; i++) {
            if (!entry[i].size) continue;
            printf("SUM %d %.8s %d %08x\n", map, entry[i].name, (int)entry[i].size, (unsigned)crc32(&wad[entry[i].position], entry[i].size));
            plat_poll();
        }
    }
    printf("SUM end\n");
}
#endif
