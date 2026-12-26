/*
 * wad.c - the game data: id Software's shareware doom1.wad, version 1.9, as it was released, read from the memory card.
 *
 * GBADoom reaches lump data by pointer straight into a WAD that upstream's GbaWadUtil has converted (&doom_iwad[filepos]), which on the GBA is cartridge
 * ROM. Here it is a buffer that holds what one map needs, converted while it is loaded (wad_convert.c). What every map needs is read once, at the
 * start, and stays in place, since the engine keeps pointers into it; the rest is read by plat_load_map(), called by P_SetupLevel between two maps, when
 * nothing of the last map is in use any more.
 *
 * The engine sees an ordinary WAD, whose directory always has the same lumps in the same order: those that are not loaded have no bytes. Lumps that the
 * engine never asks for are not in it, nor are the vertexes (lines and segs have their coordinates) and the wall patches (the walls are composed here).
 */
#include <stdio.h>
#include <string.h>

#include <platform.h>

#include "doomtype.h"
#include "info.h"
#include "p_spec.h"
#include "sounds.h"

#include "plat.h"
#include "wad_convert.h"
#include "menu_pictures.inc"

#define WAD_ROOM    (2425u * 1024u)     /* E1M3 needs the most, 2424.3 KB */
#define WINDOW      (16u * 1024u)       /* read at once; between two reads USB, the watchdog and the speaker are served */
#define GAP         4096u               /* bytes that are not needed are read too rather than begin another read */
#ifndef WAD_FILE
#define WAD_FILE    "APPS/doom1.wad"
#endif

/* The file: its length, its directory's place and lumps, and the CRC-32 of the directory. With the right directory, all sizes and places are right. */
#define FILE_LENGTH     4196020u
#define DIRECTORY_AT    4175796u
#define FILE_LUMPS      1264u
#define DIRECTORY_CRC   0xb27a4c65u

#define MAPS        9
#define MAX_LUMPS   1000u
#define MAX_PATCHES 400u
#define COUNT(a)    (sizeof(a) / sizeof *(a))

enum kind { NOTHING, ALWAYS, PALETTES, SOUND, SPRITE, FLAT, MUSIC, OF_THE_END, THINGS, LINES, SIDES, SEGS, SUBSECTORS, NODES, SECTORS, REJECT, BLOCKMAP, SECTOR_LINES };
extern const animdef_t animdefs[];                  /* p_spec.c */
extern const switchlist_t alphSwitchList[];         /* p_switch.c */

struct lump  { uint32_t at, size; uint8_t kind, which, picture; };      /* in the file; which: the sprite's number, or the map */
struct patch { uint32_t at, size, loaded; };                            /* loaded: where in the buffer, 0: not there */
struct entry { int32_t position, size; char name[8]; };                 /* of an ordinary WAD */

/* Not cleared at the start: they are filled before they are read. */
static unsigned char wad[WAD_ROOM] __attribute__((section(".noinit"), aligned(32)));
static unsigned char window[WINDOW] __attribute__((section(".noinit"), aligned(32)));
static struct lump lump[MAX_LUMPS] __attribute__((section(".noinit")));
static struct patch patch[MAX_PATCHES] __attribute__((section(".noinit")));     /* in the order of PNAMES */
static uint8_t marked[MAX_LUMPS] __attribute__((section(".noinit")));           /* those to load */

static uint32_t window_at, window_filled, wanted_until;     /* a read goes on to there, if the window has room: what follows is needed too */
static uint32_t lumps, patches, vertexes_at[MAPS], vertexes_size[MAPS];
static uint32_t first_flat, after_flats;
static uint32_t playpal_at, columns_lump;                   /* TEXCOLS, COLPOOL and COLRUNS, one after the other */
static struct textures textures;
static uint32_t always_end;
static int loaded_map;
const unsigned char *const doom_iwad = wad;
const unsigned int doom_iwad_len = WAD_ROOM;

#define ENTRY   ((struct entry *)(wad + 16))

#ifdef OWN_MAP      /* make MAP=file.wad: its first map, with its nodes, instead of E1M1. Its lumps count as after the end of doom1.wad. */
__asm__(".section .rodata.own_map,\"a\"\n.balign 4\nown_map: .incbin \"" OWN_MAP "\"\nown_map_end:\n.previous");
extern const uint8_t own_map[], own_map_end[];
#define OWN_MAP_AT  0x1000000u
#endif

static inline uint32_t align4(uint32_t n) { return (n + 3u) & ~3u; }

/* ------------------------------------------------------------------ the file */

/* Through the window: the lumps are small and many, and not aligned. */
static int read_file(uint32_t at, void *to, uint32_t length)
{
    uint8_t *p = to;
#ifdef OWN_MAP
    if (at >= OWN_MAP_AT) {
        const uint32_t room = (uint32_t)(own_map_end - own_map);
        at -= OWN_MAP_AT;
        if (at > room || length > room - at) return WAD_DAMAGED;
        memcpy(p, own_map + at, length);
        return 0;
    }
#endif
    if (at > FILE_LENGTH || length > FILE_LENGTH - at) return WAD_DAMAGED;
    const uint32_t end = at + length;
    while (length) {
        if (at < window_at || at - window_at >= window_filled) {
            const uint32_t start = at & ~511u;
            uint32_t n = (wanted_until > end ? wanted_until : end) - start;
            n = n > WINDOW ? WINDOW : (n + 511u) & ~511u;
            if (n > FILE_LENGTH - start) n = FILE_LENGTH - start;
            window_filled = 0;
            plat_poll();
            const int e = platform_file_seek(start);
            if (e) return e;
            const int32_t got = platform_file_read(window, n);
            if (got < 0) return got;
            if ((uint32_t)got != n) return PLATFORM_CARD_FAILED;
            window_at = start;
            window_filled = n;
        }
        const uint32_t skip = at - window_at, n = window_filled - skip < length ? window_filled - skip : length;
        memcpy(p, window + skip, n);
        p += n;
        at += n;
        length -= n;
    }
    return 0;
}

static int open_file(void)
{
    window_filled = wanted_until = 0;
    int e = platform_card_mount();
    if (!e) e = platform_file_open(WAD_FILE);
    return e ? e : platform_file_length() == FILE_LENGTH ? 0 : WAD_OTHER;
}

static uint32_t crc32(const uint8_t *p, size_t n)
{
    uint32_t crc = ~0u, four[16];                       /* four bits at a time */
    for (uint32_t i = 0; i < 16u; i++) {
        four[i] = i;
        for (unsigned k = 0; k < 4u; k++) four[i] = (four[i] >> 1) ^ (four[i] & 1u ? 0xedb88320u : 0u);
    }
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ four[crc & 15u];
        crc = (crc >> 4) ^ four[crc & 15u];
    }
    return ~crc;
}

/* ------------------------------------------------------------------ the directory */

static int starts(struct name name, const char *text)
{
    const struct name t = name_of(text);
    const size_t n = strlen(text);
    const uint32_t a = n >= 4u ? ~0u : (1u << 8u * n) - 1u, b = n >= 8u ? ~0u : n <= 4u ? 0u : (1u << 8u * (n - 4u)) - 1u;
    return !((name.half[0] ^ t.half[0]) & a) && !((name.half[1] ^ t.half[1]) & b);
}
static int is(struct name name, const char *text) { return same(name, name_of(text)); }

/* E1M1 to E1M9: 0 to 8; or -1. */
static int map_of(struct name name)
{
    const uint32_t digit = name.half[0] >> 24;
    return starts(name, "E1M") && !name.half[1] && digit >= '1' && digit <= '9' ? (int)(digit - '1') : -1;
}

/* What the engine never asks for: other sounds, recorded games, texts for DOS, pictures of what it does not show or shows otherwise. */
static int never(struct name name)
{
    static const char all[][9] = { "DP", "DEMO", "ENDOOM", "GENMIDI", "DMXGUS", "HELP1", "CREDIT", "AMMNUM", "STGNUM0", "STGNUM1", "STGNUM8", "STGNUM9",
        "STTMINUS", "STDISK", "STCDROM", "STCFN121", "STFB", "STPB", "M_RDTHIS", "M_QUITG", "M_PAUSE", "M_DISP", "M_MSENS", "M_DISOPT", "M_SCRNSZ",
        "M_SGTTL", "M_LGTTL", "BRDR_", "WIA0", "WIOSTS", "WIOSTF", "WIMSTAR", "WIFRGS", "WIP1", "WIP2", "WIP3", "WIP4", "WIBP", "WIKILRS", "WIVCTMS" };
    for (unsigned i = 0; i < COUNT(all); i++) if (starts(name, all[i])) return 1;
    return 0;
}

static struct lump *add(struct name name, struct lump l)
{
    ENTRY[lumps] = (struct entry){ 0, 0, "" };
    memcpy(ENTRY[lumps].name, &name, 8);
    lump[lumps] = l;
    return &lump[lumps++];
}

static int find(const char *text)
{
    const struct name name = name_of(text);
    for (unsigned i = 0; i < lumps; i++) if (!memcmp(ENTRY[i].name, &name, 8)) return (int)i;
    return -1;
}

static int find_flat(struct name name)
{
    for (uint32_t i = first_flat; i < after_flats; i++) if (!memcmp(ENTRY[i].name, &name, 8)) return (int)i;
    return -1;
}

/* `directory`: the file's, in the buffer's far end. */
static int make_directory(const uint8_t *directory)
{
    static const uint8_t of_a_map[] = { THINGS, LINES, SIDES, NOTHING /* VERTEXES */, SEGS, SUBSECTORS, NODES, SECTORS, REJECT, BLOCKMAP };
    enum { OUTSIDE, SPRITES, PATCHES, FLATS } region = OUTSIDE;
    int map = -1, e;
    unsigned next = COUNT(of_a_map);
    uint32_t pnames_at = 0, first_patch = 0, after_patches = 0, sprite = 0;
    lumps = patches = 0;

    for (uint32_t i = 0; i < FILE_LUMPS; i++) {
        const uint8_t *d = directory + 16u * i;
        const struct name name = name_of(d + 8);
        struct lump l = { get32(d), get32(d + 4), ALWAYS, 0, 0 };
        if (lumps + 8u > MAX_LUMPS) return WAD_OTHER;

        if (map_of(name) >= 0) { map = map_of(name); next = 0; l.kind = NOTHING; }
        else if (next < COUNT(of_a_map)) {
#ifdef OWN_MAP
            if (!map) {
                const uint8_t *const own = own_map + get32(own_map + 8) + 16u * (next + 1u);
                l.at = OWN_MAP_AT + get32(own);
                l.size = get32(own + 4);
            }
#endif
            l.kind = of_a_map[next++];
            l.which = map;
            if (l.kind == NOTHING) { vertexes_at[map] = l.at; vertexes_size[map] = l.size; continue; }
            if (l.kind == BLOCKMAP) { add(name, l); add(name_of("SECLINES"), (struct lump){ 0, 0, SECTOR_LINES, map, 0 }); continue; }
        }
        else if (is(name, "S_START")) { region = SPRITES; l.kind = NOTHING; }
        else if (is(name, "F_START")) { region = FLATS; l.kind = NOTHING; first_flat = lumps + 1u; }
        else if (is(name, "S_END")) { region = OUTSIDE; l.kind = NOTHING; }
        else if (is(name, "F_END")) { region = OUTSIDE; l.kind = NOTHING; after_flats = lumps; }
        else if (is(name, "P_START")) { region = PATCHES; first_patch = i + 1u; continue; }
        else if (is(name, "P_END")) { region = OUTSIDE; after_patches = i; continue; }
        else if (region == PATCHES) continue;
        else if (region == FLATS) { if (!l.size) continue; l.kind = FLAT; }
        else if (region == SPRITES) {
            l.kind = SPRITE;
            l.picture = 1;
            /* Those of one sprite are together. */
            if (name_of(sprnames[sprite]).half[0] != name.half[0]) for (sprite = 0; sprite < NUMSPRITES && name_of(sprnames[sprite]).half[0] != name.half[0]; sprite++) {}
            l.which = sprite;
            if (sprite == NUMSPRITES) sprite = 0;
        }
        else if (never(name)) continue;
        else if (is(name, "PLAYPAL")) { playpal_at = l.at; continue; }
        else if (is(name, "PNAMES")) { pnames_at = l.at; patches = (l.size - 4u) / 8u; continue; }
        else if (starts(name, "D_")) {
            const struct name rest = { { name.half[0] >> 16 | name.half[1] << 16, name.half[1] >> 16 } };
            if (map_of(rest) >= 0) { l.kind = MUSIC; l.which = map_of(rest); }
            else if (is(name, "D_VICTOR")) l.kind = OF_THE_END;
            else if (!is(name, "D_INTER") && !is(name, "D_INTROA")) continue;
        }
        else if (starts(name, "DS")) l.kind = SOUND;
        else {
            if (is(name, "HELP2")) l.kind = OF_THE_END;
            l.picture = !is(name, "COLORMAP") && !is(name, "TEXTURE1");
        }
        add(name, l);
    }
    if (patches > MAX_PATCHES) return WAD_OTHER;

    /* What this program adds. These two are outside the buffer, but the engine only adds. */
    static const struct { const char *name; const uint8_t *data; int32_t size; } own[] = { { "M_ARUN", m_arun, sizeof m_arun }, { "M_GAMMA", m_gamma, sizeof m_gamma } };
    for (unsigned i = 0; i < COUNT(own); i++) {
        add(name_of(own[i].name), (struct lump){ 0, 0, NOTHING, 0, 0 });
        ENTRY[lumps - 1u].position = (int32_t)((uintptr_t)own[i].data - (uintptr_t)wad);
        ENTRY[lumps - 1u].size = own[i].size;
    }
    add(name_of("GBAPAL"), (struct lump){ playpal_at, GBAPAL_SIZE, PALETTES, 0, 0 });
    columns_lump = lumps;
    add(name_of("TEXCOLS"), (struct lump){ 0, 0, NOTHING, 0, 0 });
    add(name_of("COLPOOL"), (struct lump){ 0, 0, NOTHING, 0, 0 });
    add(name_of("COLRUNS"), (struct lump){ 0, 0, NOTHING, 0, 0 });
    const uint32_t header[3] = { 0x44415749u /* IWAD */, lumps, 16u };
    memcpy(wad, header, sizeof header);

    /* The patches, found by the names that textures give them by number. The last of a name counts: SW18_7 is there twice. */
    struct name *const names = (struct name *)(wad + align4(16u + 16u * lumps));
    uint8_t *const pnames = (uint8_t *)(names + after_patches - first_patch);
    for (uint32_t k = first_patch; k < after_patches; k++) names[k - first_patch] = name_of(directory + 16u * k + 8u);
    if ((e = read_file(pnames_at + 4u, pnames, 8u * patches))) return e;
    for (uint32_t i = 0; i < patches; i++) {
        const struct name name = name_of(pnames + 8u * i);
        uint32_t k = after_patches;
        while (k > first_patch && !same(names[k - 1u - first_patch], name)) k--;
        const uint8_t *const d = directory + 16u * (k - 1u);
        patch[i] = k > first_patch ? (struct patch){ get32(d), get32(d + 4), 0 } : (struct patch){ 0, 0, 0 };
    }
    plat_poll();
    return 0;
}

/* ------------------------------------------------------------------ loading */

static uint8_t *place(uint32_t i, uint32_t at, uint32_t size)
{
    ENTRY[i].position = (int32_t)at;
    ENTRY[i].size = (int32_t)size;
    return wad + at;
}

/* The lumps with a mark, from *at on, in one sweep through the file, which has them in order. */
static int load(uint32_t *at)
{
    wanted_until = 0;
    for (uint32_t i = 0; i < lumps; i++) {
        const struct lump *l = &lump[i];
        if (!marked[i] || !l->size) continue;
        if (l->kind == PALETTES) {
            uint8_t *playpal = wad + *at + GBAPAL_SIZE;
            const int e = read_file(playpal_at, playpal, 3u * GBAPAL_PALETTES * GBAPAL_COLOURS);
            if (e) return e;
            convert_palettes(playpal, (uint16_t *)place(i, *at, GBAPAL_SIZE));
            *at += GBAPAL_SIZE;
            continue;
        }
        if (wanted_until < l->at + l->size) {
            wanted_until = l->at + l->size;
            for (uint32_t k = i + 1u; k < lumps && wanted_until < l->at + WINDOW; k++) {
                if (!marked[k] || lump[k].at < l->at) continue;
                if (lump[k].at > wanted_until + GAP) break;
                wanted_until = lump[k].at + lump[k].size;
            }
        }
        if (l->size > WAD_ROOM - *at) return WAD_DAMAGED;
        uint8_t *const to = wad + *at;
        const int e = read_file(l->at, to, l->size);
        if (e) return e;
        if (l->picture && !picture_ok(to, l->size)) return WAD_DAMAGED;
        uint32_t size = l->size;
        int32_t skip = 0;
        if (l->kind == SOUND && (skip = convert_sound(to, &size)) < 0) return skip;
        place(i, *at + (uint32_t)skip, size);
        *at += align4((uint32_t)skip + size);
    }
    return 0;
}

/* The sprites of a type of thing in all its states. */
#define ADD(set, n)     ((set)[(n) / 32u] |= 1u << ((n) % 32u))
#define HAS(set, n)     ((set)[(n) / 32u] >> ((n) % 32u) & 1u)
struct sprites { uint32_t set[NUMSPRITES / 32 + 1]; };

static void need_type(int type, struct sprites *n)
{
    const mobjinfo_t *t = &defaultMobjinfo[type];
    const int first[] = { t->spawnstate, t->seestate, t->painstate, t->meleestate, t->missilestate, t->deathstate, t->xdeathstate, t->raisestate };
    uint32_t seen[NUMSTATES / 32 + 1] = { 0 };
    for (unsigned i = 0; i < COUNT(first); i++)
        for (int s = first[i]; s != S_NULL && !HAS(seen, s); s = defaultStates[s].nextstate) {
            ADD(seen, s);
            ADD(n->set, defaultStates[s].sprite);
        }
}

/* What appears without being on the map, what the player can carry from one map of the episode to the next, and what is on all nine maps. */
static void need_always(struct sprites *n)
{
    static const uint8_t types[] = { MT_PLAYER, MT_PUFF, MT_BLOOD, MT_TFOG, MT_IFOG, MT_TELEPORTMAN, MT_CLIP, MT_SHOTGUN, MT_MISC10, MT_MISC11, MT_MISC12,
        MT_TROOPSHOT, MT_ROCKET, MT_SHOTGUY, MT_TROOP, MT_BARREL, MT_CHAINGUN, MT_MISC0, MT_MISC17, MT_MISC23 };
    static const uint8_t weapons[] = { SPR_PUNG, SPR_PISG, SPR_PISF, SPR_SHTG, SPR_SHTF, SPR_CHGG, SPR_CHGF, SPR_SAWG, SPR_MISG, SPR_MISF };
    for (unsigned i = 0; i < COUNT(types); i++) need_type(types[i], n);
    for (unsigned i = 0; i < COUNT(weapons); i++) ADD(n->set, weapons[i]);
}

/* Things are numbered on maps as in the editor. */
static void need_things(const uint8_t *things, uint32_t count, struct sprites *n)
{
    for (; count--; things += 10) {
        const int number = (int16_t)get16(things + 6);
        for (int type = 0; number > 0 && type < NUMMOBJTYPES; type++) {
            if (defaultMobjinfo[type].doomednum != number) continue;
            need_type(type, n);
            if (type == MT_BRUISER || type == MT_KNIGHT) need_type(MT_BRUISERSHOT, n);
        }
    }
}

/* If one of a[from..to] is set, all are. */
static void together(uint8_t *a, int from, int to)
{
    if (from < 0 || to < 0) return;
    if (from > to) { const int t = from; from = to; to = t; }
    if (memchr(a + from, 1, (size_t)(to - from) + 1u)) memset(a + from, 1, (size_t)(to - from) + 1u);
}

static int read_start(void)
{
    int e = open_file();
    if (e) return e;
    uint8_t *const directory = wad + WAD_ROOM - 16u * FILE_LUMPS;
    if ((e = read_file(0, directory, 12))) return e;
    if (memcmp(directory, "IWAD", 4) || get32(directory + 4) != FILE_LUMPS || get32(directory + 8) != DIRECTORY_AT) return WAD_OTHER;
    if ((e = read_file(DIRECTORY_AT, directory, 16u * FILE_LUMPS))) return e;
    if (crc32(directory, 16u * FILE_LUMPS) != DIRECTORY_CRC) return WAD_OTHER;
    if ((e = make_directory(directory))) return e;

    struct sprites sprites = { { 0 } };
    need_always(&sprites);
    for (uint32_t i = 0; i < lumps; i++)
        marked[i] = lump[i].kind == ALWAYS || lump[i].kind == PALETTES || lump[i].kind == SOUND || (lump[i].kind == SPRITE && HAS(sprites.set, lump[i].which));
    uint32_t at = (16u + 16u * lumps + 31u) & ~31u;
    if ((e = load(&at))) return e;
    /* A map does not load them again. */
    for (uint32_t i = 0; i < lumps; i++) if (marked[i]) lump[i].kind = NOTHING;
    const struct entry *t = &ENTRY[find("TEXTURE1")];
    if ((e = textures_open(&textures, wad + t->position, (uint32_t)t->size))) return e;
    always_end = at;
    return 0;
}

/* The walls of the textures that are on the map. The patches are kept in the buffer's far end, which is still free, as long as there is room. */
static int load_walls(const uint8_t *on_map, uint32_t *at)
{
    uint32_t far = (WAD_ROOM - sizeof(struct columns)) & ~3u;
    struct columns *const c = (struct columns *)(wad + far);
    uint32_t ids = 4u + 4u * textures.count, size = ids;
    for (uint32_t t = 0; t < textures.count; t++) if (on_map[t]) size += 4u * TEXTURE_WIDTH(texture_at(&textures, t));
    if (size > far - *at) return WAD_DAMAGED;
    uint8_t *const texcols = place(columns_lump, *at, size);
    uint32_t *const offsets = (uint32_t *)texcols;
    *at = (*at + size + 31u) & ~31u;                    /* each column in as few cache lines as can be */
    memset(c, 0, sizeof *c);
    c->pool = wad + *at;
    for (uint32_t i = 0; i < patches; i++) patch[i].loaded = 0;
    wanted_until = 0;

    offsets[0] = textures.count;
    for (uint32_t t = 0; t < textures.count; t++) {
        offsets[1u + t] = on_map[t] ? ids : 4u + 4u * textures.count;       /* one that is not on this map is not drawn */
        if (!on_map[t]) continue;
        const uint8_t *const texture = texture_at(&textures, t);
        const uint32_t width = TEXTURE_WIDTH(texture), count = TEXTURE_PATCHES(texture);
        const uint8_t *pictures[64];
        if (count > COUNT(pictures)) return WAD_DAMAGED;
        const uint32_t pool_end = *at + (c->count + width) * COLUMN;
        for (uint32_t k = 0, again = 0; k < count; k++) {
            const uint32_t n = get16(TEXTURE_PATCH(texture, k) + 4);
            pictures[k] = NULL;
            if (n >= patches || !patch[n].size) continue;
            struct patch *const p = &patch[n];
            if (!p->loaded) {
                if (far < pool_end || align4(p->size) > far - pool_end) {
                    /* Full: begins again with this texture's. */
                    if (again++) return WAD_DAMAGED;
                    far = (uint32_t)((uint8_t *)c - wad);
                    for (uint32_t i = 0; i < patches; i++) patch[i].loaded = 0;
                    k = ~0u;
                    continue;
                }
                far -= align4(p->size);
                const int e = read_file(p->at, wad + far, p->size);
                if (e) return e;
                if (!picture_ok(wad + far, p->size)) return WAD_DAMAGED;
                p->loaded = far;
            }
            pictures[k] = wad + p->loaded;
        }
        if (far < pool_end) return WAD_DAMAGED;
        const int e = compose_texture(c, texture, pictures, (uint16_t *)(texcols + ids));
        if (e) return e;
        ids += 4u * width;
        plat_poll();
    }
    const uint32_t pool = *at;
    place(columns_lump + 1u, pool, c->count * COLUMN);
    *at += c->count * COLUMN;
    if (align4(c->runs_size) > WAD_ROOM - *at) return WAD_DAMAGED;
    const uint32_t runs = c->runs_size;
    memmove(place(columns_lump + 2u, *at, runs), c->runs, runs);
    *at += align4(runs);
    return 0;
}

static int read_map(int map, uint32_t *end)
{
    int e = open_file();
    if (e) return e;
    uint32_t at = always_end;

    /* The map: what the engine reads as it is, then the rest from the buffer's far end. */
    uint32_t of[SECTOR_LINES + 1] = { 0 };
    for (uint32_t i = 0; i < lumps; i++) {
        const unsigned kind = lump[i].kind;
        marked[i] = 0;
        if (kind != NOTHING) ENTRY[i].position = ENTRY[i].size = 0;
        if (kind < THINGS || lump[i].which != map) continue;
        of[kind] = i;
        marked[i] = kind == THINGS || kind == SUBSECTORS || kind == NODES || kind == SECTORS || kind == REJECT;
    }
    if ((e = load(&at))) return e;

    uint32_t far = WAD_ROOM;
    const uint8_t *raw[SECTOR_LINES + 1] = { NULL };
    static const uint8_t from_afar[] = { LINES, SIDES, SEGS, BLOCKMAP };
    for (unsigned k = 0; k <= COUNT(from_afar); k++) {
        const int vertexes = k == COUNT(from_afar);
        const uint32_t from = vertexes ? vertexes_at[map] : lump[of[from_afar[k]]].at, size = vertexes ? vertexes_size[map] : lump[of[from_afar[k]]].size;
        far -= align4(size);
        if ((e = read_file(from, wad + far, size))) return e;
        raw[vertexes ? NOTHING : from_afar[k]] = wad + far;
    }
    if (far < at || far - at < 3u * (WAD_ROOM - far) + 64u * 1024u) return WAD_DAMAGED;       /* room for all that follows, up to the walls */
#define SIZE(kind)  (lump[of[kind]].size)
#define LOADED(kind) (wad + ENTRY[of[kind]].position)
    struct map m = { .vertexes = raw[NOTHING], .linedefs = raw[LINES], .sidedefs = raw[SIDES], .segs = raw[SEGS], .blockmap = raw[BLOCKMAP],
        .vertex_count = vertexes_size[map] / 4u, .line_count = SIZE(LINES) / 14u, .side_count = SIZE(SIDES) / 30u, .seg_count = SIZE(SEGS) / 12u,
        .blockmap_size = SIZE(BLOCKMAP), .sector_count = SIZE(SECTORS) / 26u };
    m.lines = (line_t *)place(of[LINES], at, m.line_count * sizeof(line_t));
    at += m.line_count * sizeof(line_t);
    m.new_segs = (seg_t *)place(of[SEGS], at, m.seg_count * sizeof(seg_t));
    at += m.seg_count * sizeof(seg_t);
    if ((e = convert_lines(&m))) return e;
    if (!subsectors_and_nodes_ok(&m, LOADED(SUBSECTORS), SIZE(SUBSECTORS), LOADED(NODES), SIZE(NODES))) return WAD_DAMAGED;
    plat_poll();
    side_t *const sides = (side_t *)(wad + at);
    int32_t size = convert_sides_and_segs(&m, &textures, sides, wad + ((far - SIDES_WORK(m.side_count)) & ~3u));
    if (size < 0) return size;
    place(of[SIDES], at, (uint32_t)size);
    const uint32_t side_count = (uint32_t)size / sizeof(side_t);
    at += (uint32_t)size;
    plat_poll();
    if ((size = convert_blockmap(&m, (uint16_t *)(wad + at), wad + ((far - BLOCKMAP_WORK(m.blockmap_size)) & ~3u))) < 0) return size;
    place(of[BLOCKMAP], at, (uint32_t)size);
    at += align4((uint32_t)size);
    size = sector_lines(&m, sides, (uint32_t *)(wad + at));
    place(of[SECTOR_LINES], at, (uint32_t)size);
    at += align4((uint32_t)size);
    plat_poll();
    /* One that rejects nothing is left out: the engine then asks nothing. */
    const uint8_t *const reject = LOADED(REJECT);
    uint32_t n = 0;
    if (SIZE(REJECT) < (m.sector_count * m.sector_count + 7u) / 8u) return WAD_DAMAGED;
    while (n < SIZE(REJECT) && !reject[n]) n++;
    if (n == SIZE(REJECT)) ENTRY[of[REJECT]].size = 0;

    /* Its walls, with those that they change to. */
    uint8_t on_map[MAX_TEXTURES] = { 0 };
    for (uint32_t i = 0; i < side_count; i++) on_map[sides[i].toptexture] = on_map[sides[i].midtexture] = on_map[sides[i].bottomtexture] = 1;
    on_map[0] = 0;                                      /* no texture */
    const int sky = texture_number(&textures, name_of("SKY1"));
    if (sky >= 0) on_map[sky] = 1;
    memset(marked, 0, lumps);
    const uint8_t *sector = LOADED(SECTORS);
    for (uint32_t i = 0; i < m.sector_count; i++, sector += 26)
        for (unsigned k = 4; k <= 12u; k += 8u) {
            const int f = find_flat(name_of(sector + k));
            if (f < 0) return WAD_DAMAGED;
            marked[f] = 1;
        }
    for (const animdef_t *a = animdefs; a->istexture != -1; a++) {
        const struct name first = name_of(a->startname), last = name_of(a->endname);
        if (a->istexture) together(on_map, texture_number(&textures, first), texture_number(&textures, last));
        else together(marked, find_flat(first), find_flat(last));
    }
    for (const switchlist_t *s = alphSwitchList; s->episode; s++) {
        const int one = texture_number(&textures, name_of(s->name1)), other = texture_number(&textures, name_of(s->name2));
        if (one >= 0 && other >= 0) on_map[one] = on_map[other] = on_map[one] | on_map[other];
    }
    plat_poll();
    if ((e = load_walls(on_map, &at))) return e;

    /* Sprites, flats, music. */
    struct sprites sprites = { { 0 } };
    need_things(LOADED(THINGS), SIZE(THINGS) / 10u, &sprites);
    for (uint32_t i = 0; i < lumps; i++) {
        const struct lump *l = &lump[i];
        if ((l->kind == SPRITE && HAS(sprites.set, l->which)) || (l->kind == MUSIC && l->which == map) || (l->kind == OF_THE_END && map == 7)) marked[i] = 1;
    }
    if (map == 7) marked[find("FLOOR4_8")] = 1;         /* under the text at the end */
    if ((e = load(&at))) return e;
    *end = at;
    return 0;
}

/* After an error: says so, and gives time to put a card in. POWER goes on working. */
static void wait_for_card(int e)
{
    static const struct { int error; const char *what, *line2, *line3; } texts[] = {
        { PLATFORM_CARD_NONE, "NO MEMORY CARD", "COPY DOOM1.WAD TO", "APPS ON THE CARD" },
        { PLATFORM_CARD_UNREADABLE, "CARD NOT READABLE", "COPY DOOM1.WAD TO", "APPS ON THE CARD" },
        { PLATFORM_CARD_NOT_FOUND, "DOOM1.WAD MISSING", "COPY DOOM1.WAD TO", "APPS ON THE CARD" },
        { WAD_OTHER, "WRONG DOOM1.WAD", "PUT THE SHAREWARE 1.9", "DOOM1.WAD IN APPS" },
        { WAD_DAMAGED, "DAMAGED DOOM1.WAD", "COPY DOOM1.WAD AGAIN", "TO APPS ON THE CARD" },
        { 0, "CARD READ ERROR", "COPY DOOM1.WAD TO", "APPS ON THE CARD" },
    };
    unsigned i = 0;
    while (texts[i].error && texts[i].error != e) i++;
    printf("%s: %s (%d)\n", WAD_FILE, texts[i].what, e);
    platform_card_unmount();
    const uint32_t t0 = plat_ms();
    int shown = 0, held;
    /* The picture again while the gauge moves, and once after it. */
    while ((held = plat_input_wait()) || plat_ms() - t0 < 2000u) {
        if (!shown || held) plat_status(texts[i].what, texts[i].line2, texts[i].line3, 1);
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
    printf(WAD_FILE ": %u lumps; %u bytes always loaded, in %u ms\n", (unsigned)lumps, (unsigned)always_end, (unsigned)(plat_ms() - t0));
}

void plat_load_map(int map)
{
    if (map == loaded_map) return;
    loaded_map = 0;
    const uint32_t t0 = plat_ms();
    uint32_t end = 0;
    int e, failed = 0;
    /* One more try at once: a card may fail a single read. */
    while ((e = read_map(map - 1, &end)) != 0) if (failed++) wait_for_card(e);
    if (failed > 1) plat_display_clear();
    platform_file_close();
    loaded_map = map;
    printf("E1M%d: loaded in %u ms, %u bytes in use\n", map, (unsigned)(plat_ms() - t0), (unsigned)end);
}
