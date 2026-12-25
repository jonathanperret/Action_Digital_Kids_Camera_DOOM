/*
 * wad_original.c - loads doom1.wad, the shareware game's data as id Software released it, one map at a time, the way the engine wants it.
 *
 * It does on the camera what GBADoom's converter and tools/pack_episode.py do on a computer:
 *   - finds out which of the nine maps need each lump (tools/wad_trim.py has the same rules): the sprites and sounds of the things on the map and of what they
 *     turn into, the walls and floors with their animations and switches;
 *   - puts four lumps of each map in the layout of the engine's own structures, which it reads in place;
 *   - brings the sounds down to 8 kHz;
 *   - adds the few lumps that only GBADoom has, which are in the program (tools/wad_extras.py).
 * make WAD_SUMS=1 and tools/wad_sums.py check that both ways load the same.
 *
 * The file is not trusted: every number that leads somewhere is checked. Numbers are read byte by byte, since this CPU skips unaligned loads.
 */
#include <string.h>

#include <platform.h>

#include "doomdef.h"
#include "doomdata.h"
#include "doomtype.h"
#include "info.h"
#include "m_bbox.h"
#include "p_spec.h"
#include "r_defs.h"
#include "sounds.h"

#include "plat.h"
#include "wad_original.h"

struct extra { char name[8]; const void *data; uint32_t size; };
#include "wad_extras.inc"

extern const animdef_t animdefs[];
extern const switchlist_t alphSwitchList[];

#define COUNT(a)    (sizeof(a) / sizeof *(a))
#define MAPS        9
#define ALL         ((1u << MAPS) - 1u)
#define MAX_LUMPS   1300u       /* doom1.wad has 1264 */
#define WINDOW      6144u
#define GAP         4096u       /* unwanted bytes read rather than skipped */
#define SOUND_RATE  8000u
#define NONE        0xffffu

enum kind { PLAIN, SPRITE, PATCH, FLAT, SOUND, NAMES, VERTEXES, LINES, SIDES, SEGS };
struct name  { uint32_t half[2]; };                         /* in capitals, then zeros */
struct lump  { uint32_t at, size; uint16_t maps; uint8_t kind, of_map; };       /* maps that need it: bit 0 = E1M1 */
struct entry { int32_t position, size; struct name name; }; /* of an ordinary WAD */
struct work  { uint8_t window[WINDOW]; struct lump lumps[MAX_LUMPS]; uint16_t order[MAX_LUMPS]; };    /* order: by place in the file */
typedef char work_fits[sizeof(struct work) <= WAD_ORIGINAL_WORK ? 1 : -1];

static uint8_t *room;
static uint32_t room_size, always_end, file_length;
static struct work *work;
static uint32_t window_at, window_filled, wanted_until;     /* nothing after wanted_until is needed for now */
static unsigned lumps;                                      /* of the file, without those left out */

#define ENTRY ((struct entry *)(room + 16))

static inline uint32_t get16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }
static inline uint32_t align4(uint32_t n) { return (n + 3u) & ~3u; }

static struct name name_of(const void *text)
{
    const uint8_t *p = text;
    struct name name = { { 0, 0 } };
    for (unsigned i = 0; i < 8u && p[i]; i++) name.half[i / 4u] |= (uint32_t)(p[i] >= 'a' && p[i] <= 'z' ? p[i] - 32 : p[i]) << (8u * (i % 4u));
    return name;
}
static inline int same(struct name a, struct name b) { return a.half[0] == b.half[0] && a.half[1] == b.half[1]; }
static int is(struct name name, const char *text) { return same(name, name_of(text)); }
/* E1M1 to E1M9: 0 to 8; or -1. */
static int map_of(struct name name)
{
    const uint32_t digit = name.half[0] >> 24;
    return (name.half[0] & 0xffffffu) == ('E' | '1' << 8 | 'M' << 16) && !name.half[1] && digit >= '1' && digit <= '9' ? (int)(digit - '1') : -1;
}

/* ------------------------------------------------------------------ the file, through a buffer: the lumps are small and many */

static int read_file(uint32_t at, uint8_t *to, uint32_t length)
{
    if (at > file_length || length > file_length - at) return PLATFORM_CARD_WRONG;
    const uint32_t end = at + length;
    while (length) {
        if (at < window_at || at - window_at >= window_filled) {
            const uint32_t start = at & ~511u;      /* whole sectors are the card's fastest */
            uint32_t n = (wanted_until > end ? wanted_until : end) - start;
            n = n > WINDOW ? WINDOW : (n + 511u) & ~511u;
            if (n > file_length - start) n = file_length - start;
            window_filled = 0;
            plat_poll();
            const int e = platform_file_seek(start);
            if (e) return e;
            const int32_t got = platform_file_read(work->window, n);
            if (got < 0) return got;
            if ((uint32_t)got != n) return PLATFORM_CARD_FAILED;
            window_at = start;
            window_filled = n;
        }
        const uint32_t skip = at - window_at;
        const uint32_t n = window_filled - skip < length ? window_filled - skip : length;
        memcpy(to, work->window + skip, n);
        to += n;
        at += n;
        length -= n;
    }
    return 0;
}

/* A lump as it is in the file. */
static int read_lump(unsigned i, uint8_t *to)
{
    wanted_until = 0;
    return read_file(work->lumps[i].at, to, work->lumps[i].size);
}

/* ------------------------------------------------------------------ the directory */

/* A map's lumps, after the one with its name: always these, in this order. */
static const struct { const char *name; enum kind kind; } MAP_LUMPS[] = {
    { "THINGS", PLAIN }, { "LINEDEFS", LINES }, { "SIDEDEFS", SIDES }, { "VERTEXES", VERTEXES }, { "SEGS", SEGS }, { "SSECTORS", PLAIN },
    { "NODES", PLAIN }, { "SECTORS", PLAIN }, { "REJECT", PLAIN }, { "BLOCKMAP", PLAIN },
};

/* The maps that need a lump, as far as its name tells. 0: the engine never asks for it (recorded games, help pages, what only DOS needs). */
static unsigned maps_by_name(struct name name)
{
    static const char never[][8] = { "HELP1", "CREDIT", "DEMO1", "DEMO2", "DEMO3", "ENDOOM", "DMXGUS", "GENMIDI", "D_INTRO" };
    for (unsigned i = 0; i < COUNT(never); i++) if (is(name, never[i])) return 0;
    if ((name.half[0] & 0xffffu) == ('D' | 'P' << 8)) return 0;                     /* sounds for the PC's own speaker */
    if (is(name, "D_VICTOR") || is(name, "HELP2")) return 1u << 7;                  /* the end of the episode */
    if ((name.half[0] & 0xffffu) == ('D' | '_' << 8)) {                             /* a map's music */
        const struct name rest = { { name.half[0] >> 16 | name.half[1] << 16, name.half[1] >> 16 } };
        const int map = map_of(rest);
        if (map >= 0) return 1u << map;
    }
    return ALL;
}

static int find(const char *text)
{
    const struct name name = name_of(text);
    for (unsigned i = 0; i < lumps; i++) if (same(ENTRY[i].name, name)) return (int)i;
    return -1;
}
/* The last of a name, as the engine finds it: SW18_7 is there twice. */
static unsigned find_kind(enum kind kind, struct name name)
{
    for (unsigned i = lumps; i--;) if (same(ENTRY[i].name, name) && work->lumps[i].kind == kind) return i;
    return NONE;
}

static int read_directory(void)
{
    uint8_t head[16];
    if (read_file(0, head, 12)) return PLATFORM_CARD_WRONG;
    const uint32_t count = get32(head + 4), directory = get32(head + 8);
    if (memcmp(head, "IWAD", 4)) return PLATFORM_CARD_WRONG;
    if (count > MAX_LUMPS) return WAD_OTHER_GAME;
    if (directory > file_length || count * 16u > file_length - directory) return PLATFORM_CARD_WRONG;
    if (16u * (1u + count + COUNT(extras)) > room_size) return WAD_TOO_LARGE;

    enum kind region = PLAIN;
    int map = -1;
    unsigned next = COUNT(MAP_LUMPS), maps_seen = 0;
    lumps = 0;
    wanted_until = directory + count * 16u;
    for (uint32_t i = 0; i < count; i++) {
        const int e = read_file(directory + i * 16u, head, 16);
        if (e) return e;
        const struct name name = name_of(head + 8);
        struct lump lump = { get32(head), get32(head + 4), ALL, PLAIN, 0 };
        if (lump.size && (lump.at > file_length || lump.size > file_length - lump.at)) return PLATFORM_CARD_WRONG;

        if (map_of(name) >= 0) {
            if (next < COUNT(MAP_LUMPS)) return WAD_OTHER_GAME;
            map = map_of(name);
            maps_seen |= 1u << map;
            next = 0;
        } else if (next < COUNT(MAP_LUMPS)) {
            if (!is(name, MAP_LUMPS[next].name)) return WAD_OTHER_GAME;
            lump.maps = 1u << map;
            lump.kind = MAP_LUMPS[next++].kind;
            lump.of_map = 1;
        } else if (is(name, "S_START")) region = SPRITE;
        else if (is(name, "P1_START")) region = PATCH;
        else if (is(name, "F1_START")) region = FLAT;
        else if (is(name, "S_END") || is(name, "P1_END") || is(name, "F1_END")) region = PLAIN;
        else if (region != PLAIN) {
            lump.kind = region;
            lump.maps = 0;                              /* find_needs says */
        } else if ((name.half[0] & 0xffffu) == ('D' | 'S' << 8)) {
            lump.kind = SOUND;
            lump.maps = 0;
        } else {
            lump.maps = maps_by_name(name);
            if (!lump.maps) continue;                   /* not in the directory either */
            if (is(name, "PNAMES")) lump.kind = NAMES;
            /* Another game, whose other maps this one could not show, or a file that GBADoom's converter made. */
            if (is(name, "E2M1") || is(name, "MAP01") || is(name, "M_GAMMA")) return WAD_OTHER_GAME;
        }
        work->lumps[lumps] = lump;
        ENTRY[lumps++] = (struct entry){ 0, 0, name };
    }
    if (maps_seen != ALL || next < COUNT(MAP_LUMPS) || find("TEXTURE1") < 0 || find("PNAMES") < 0) return WAD_OTHER_GAME;

    const uint32_t header[3] = { 0x44415749u /* IWAD */, lumps + COUNT(extras), 16u };
    memcpy(room, header, sizeof header);
    for (unsigned i = 0; i < COUNT(extras); i++)        /* where they are: outside the room, but the engine only adds */
        ENTRY[lumps + i] = (struct entry){ (int32_t)((uintptr_t)extras[i].data - (uintptr_t)room), (int32_t)extras[i].size, name_of(extras[i].name) };

    /* The file is nearly in order. */
    for (unsigned i = 0; i < lumps; i++) {
        unsigned k = i;
        for (; k && work->lumps[work->order[k - 1u]].at > work->lumps[i].at; k--) work->order[k] = work->order[k - 1u];
        work->order[k] = i;
    }
    return 0;
}

/* ------------------------------------------------------------------ TEXTURE1: the walls, each made of patches */

#define MAX_WALLS 512u       /* doom1.wad has 125 */
struct walls { const uint8_t *data; uint32_t count; struct name names[MAX_WALLS]; };

static int walls_at(struct walls *w, const uint8_t *data, uint32_t size)
{
    w->data = data;
    w->count = size < 4u ? 0 : get32(data);
    if (!w->count || w->count > MAX_WALLS || w->count > size / 4u - 1u) return PLATFORM_CARD_WRONG;
    for (uint32_t i = 0; i < w->count; i++) {
        const uint32_t at = get32(data + 4u + 4u * i);
        if (at > size || size - at < 22u || get16(data + at + 20) * 10u > size - at - 22u) return PLATFORM_CARD_WRONG;
        w->names[i] = name_of(data + at);
    }
    return 0;
}
static const uint8_t *wall(const struct walls *w, uint32_t i) { return w->data + get32(w->data + 4u + 4u * i); }

/* The first of a name, as the engine numbers them; NONE without one. */
static unsigned wall_number(const struct walls *w, struct name name)
{
    for (uint32_t i = 0; i < w->count; i++) if (same(w->names[i], name)) return i;
    return NONE;
}

/* ------------------------------------------------------------------ what each map needs */

#define ADD(set, n)     ((set)[(n) / 32u] |= 1u << ((n) % 32u))
#define HAS(set, n)     ((set)[(n) / 32u] >> ((n) % 32u) & 1u)
struct needs { uint32_t sprites[NUMSPRITES / 32 + 1], sounds[NUMSFX / 32 + 1]; };

static void need_type(int type, struct needs *n)
{
    const mobjinfo_t *t = &mobjinfo[type];
    const int first[] = { t->spawnstate, t->seestate, t->painstate, t->meleestate, t->missilestate, t->deathstate, t->xdeathstate, t->raisestate };
    const int heard[] = { t->seesound, t->attacksound, t->painsound, t->deathsound, t->activesound };
    uint32_t seen[NUMSTATES / 32 + 1] = { 0 };
    for (unsigned i = 0; i < COUNT(first); i++)
        for (int s = first[i]; s != S_NULL && !HAS(seen, s); s = states[s].nextstate) {
            ADD(seen, s);
            ADD(n->sprites, states[s].sprite);
        }
    for (unsigned i = 0; i < COUNT(heard); i++) if (heard[i] != sfx_None) ADD(n->sounds, heard[i]);
}

/* What appears without being on the map, and what the player can carry from one map of the shareware episode to the next. */
static void need_always(struct needs *n)
{
    static const short types[] = { MT_PLAYER, MT_PUFF, MT_BLOOD, MT_TFOG, MT_IFOG, MT_TELEPORTMAN, MT_CLIP, MT_SHOTGUN, MT_MISC10, MT_MISC11, MT_MISC12,
        MT_TROOPSHOT, MT_ROCKET };
    static const short shown[] = { SPR_PUNG, SPR_PISG, SPR_PISF, SPR_SHTG, SPR_SHTF, SPR_CHGG, SPR_CHGF, SPR_SAWG, SPR_MISG, SPR_MISF,
        SPR_PLAY, SPR_PUFF, SPR_BLUD, SPR_TFOG, SPR_IFOG, SPR_BAL1, SPR_BEXP, SPR_BAR1 };
    static const short heard[] = { sfx_pistol, sfx_shotgn, sfx_sgcock, sfx_punch, sfx_chgun, sfx_firsht, sfx_firxpl, sfx_itemup, sfx_wpnup, sfx_getpow, sfx_oof,
        sfx_noway, sfx_plpain, sfx_pldeth, sfx_telept, sfx_swtchn, sfx_swtchx, sfx_doropn, sfx_dorcls, sfx_bdopn, sfx_bdcls, sfx_stnmov, sfx_pstart,
        sfx_pstop, sfx_barexp, sfx_tink, sfx_rlaunc, sfx_sawup, sfx_sawidl, sfx_sawful, sfx_sawhit, sfx_slop };
    for (unsigned i = 0; i < COUNT(types); i++) need_type(types[i], n);
    for (unsigned i = 0; i < COUNT(shown); i++) ADD(n->sprites, shown[i]);
    for (unsigned i = 0; i < COUNT(heard); i++) ADD(n->sounds, heard[i]);
}

/* Things are numbered on maps as in the editor. */
static void need_thing(int number, struct needs *n)
{
    for (int type = 0; number > 0 && type < NUMMOBJTYPES; type++) {
        if (mobjinfo[type].doomednum != number) continue;
        need_type(type, n);
        if (type == MT_BRUISER || type == MT_KNIGHT) need_type(MT_BRUISERSHOT, n);
    }
}

/* If one of a[from..to] is set, all are. */
static void together(uint8_t *a, unsigned from, unsigned to)
{
    if (from > to) { const unsigned t = from; from = to; to = t; }
    if (memchr(a + from, 1, to - from + 1u)) memset(a + from, 1, to - from + 1u);
}

/* Lump `which` of map `map`, 0 to 8, at `to`, where there is room up to the end. Its length, or an error. */
static int32_t read_of_map(int map, unsigned which, uint8_t *to)
{
    const char text[] = { 'E', '1', 'M', '1' + map, 0 };
    const unsigned i = (unsigned)find(text) + 1u + which;
    if (work->lumps[i].size > (uint32_t)(room + room_size - to)) return WAD_TOO_LARGE;
    const int e = read_lump(i, to);
    return e ? e : (int32_t)work->lumps[i].size;
}

/* For each sprite, wall, floor and sound, the maps that need it. The room is still free, but for the directory. */
static int find_needs(void)
{
    uint8_t *p = room + 16u * (1u + lumps + COUNT(extras)), *const end = room + room_size;
#define TAKE(what, bytes) do { if ((uint32_t)(bytes) > (uint32_t)(end - p)) return WAD_TOO_LARGE; (what) = (void *)p; p += align4(bytes); } while (0)
    const unsigned t = (unsigned)find("TEXTURE1"), n = (unsigned)find("PNAMES");
    uint8_t *texture1, *pnames, *is_wall, *is_lump;
    uint16_t *patch, *number;       /* the lump of each name of a patch; the engine's number of each sprite and sound */
    int e;
    TAKE(texture1, work->lumps[t].size);
    TAKE(pnames, work->lumps[n].size);
    if ((e = read_lump(t, texture1)) || (e = read_lump(n, pnames))) return e;
    struct walls walls;
    if ((e = walls_at(&walls, texture1, work->lumps[t].size))) return e;
    const uint32_t patches = work->lumps[n].size < 4u ? 0 : get32(pnames);
    if (patches > (work->lumps[n].size - 4u) / 8u) return PLATFORM_CARD_WRONG;

    TAKE(patch, patches * 2u);
    for (uint32_t i = 0; i < patches; i++) patch[i] = find_kind(PATCH, name_of(pnames + 4u + 8u * i));
    TAKE(number, lumps * 2u);
    for (unsigned i = 0; i < lumps; i++) {
        const struct name name = ENTRY[i].name;
        number[i] = NONE;
        if (work->lumps[i].kind == SPRITE) {
            for (unsigned k = 0; k < NUMSPRITES && number[i] == NONE; k++) if (name_of(sprnames[k]).half[0] == name.half[0]) number[i] = k;
        } else if (work->lumps[i].kind == SOUND) {
            const struct name rest = { { name.half[0] >> 16 | name.half[1] << 16, name.half[1] >> 16 } };
            for (unsigned k = 0; k < NUMSFX && number[i] == NONE; k++) if (is(rest, S_sfx[k].name)) number[i] = k;
        }
    }
    TAKE(is_wall, walls.count);
    TAKE(is_lump, lumps);
    if (p > end) return WAD_TOO_LARGE;

    const unsigned sky_wall = wall_number(&walls, name_of("SKY1")), sky_floor = find_kind(FLAT, name_of("F_SKY1"));
    for (int map = 0; map < MAPS; map++) {
        struct needs needs = { { 0 }, { 0 } };
        need_always(&needs);
        int32_t length = read_of_map(map, 0, p);                /* THINGS */
        if (length < 0) return length;
        for (int32_t i = 0; i + 10 <= length; i += 10) need_thing((int16_t)get16(p + i + 6), &needs);

        memset(is_wall, 0, walls.count);
        if ((length = read_of_map(map, 2, p)) < 0) return length;       /* SIDEDEFS */
        struct name last = { { 0, 0 } };
        for (int32_t i = 0; i + 30 <= length; i += 30)
            for (unsigned k = 4; k <= 20u; k += 8u) {
                const struct name name = name_of(p + i + k);
                if (same(name, last)) continue;
                last = name;
                const unsigned w = wall_number(&walls, name);
                is_wall[w == NONE ? 0 : w] = 1;                 /* "-", none, is wall 0 for the engine */
            }
        if (sky_wall != NONE) is_wall[sky_wall] = 1;

        memset(is_lump, 0, lumps);
        if ((length = read_of_map(map, 7, p)) < 0) return length;       /* SECTORS */
        for (int32_t i = 0; i + 26 <= length; i += 26)
            for (unsigned k = 4; k <= 12u; k += 8u) {
                const unsigned f = find_kind(FLAT, name_of(p + i + k));
                if (f != NONE) is_lump[f] = 1;
            }
        if (sky_floor != NONE) is_lump[sky_floor] = 1;

        for (const animdef_t *a = animdefs; a->istexture != -1; a++) {
            const struct name first = name_of(a->startname), final = name_of(a->endname);
            const unsigned from = a->istexture ? wall_number(&walls, first) : find_kind(FLAT, first);
            const unsigned to = a->istexture ? wall_number(&walls, final) : find_kind(FLAT, final);
            if (from != NONE && to != NONE) together(a->istexture ? is_wall : is_lump, from, to);
        }
        for (const switchlist_t *s = alphSwitchList; s->episode; s++) {
            const unsigned one = wall_number(&walls, name_of(s->name1)), other = wall_number(&walls, name_of(s->name2));
            if (one != NONE && other != NONE) is_wall[one] = is_wall[other] = is_wall[one] | is_wall[other];
        }

        for (uint32_t i = 0; i < walls.count; i++) {
            if (!is_wall[i]) continue;
            const uint8_t *w = wall(&walls, i);
            for (unsigned k = 0; k < get16(w + 20); k++) {
                const uint32_t which = get16(w + 22 + 10u * k + 4u);
                if (which < patches && patch[which] != NONE) is_lump[patch[which]] = 1;
            }
        }
        for (unsigned i = 0; i < lumps; i++)
            if (is_lump[i] || (number[i] != NONE && (work->lumps[i].kind == SPRITE ? HAS(needs.sprites, number[i]) : HAS(needs.sounds, number[i])))
                || (map == 7 && work->lumps[i].kind == FLAT && is(ENTRY[i].name, "FLOOR4_8")))     /* under the text at the end */
                work->lumps[i].maps |= 1u << map;
        plat_poll();
    }
    return 0;
}

/* ------------------------------------------------------------------ the layouts of the engine */

static void convert_vertexes(const uint8_t *from, unsigned count, vertex_t *to)
{
    for (; count--; from += 4, to++) *to = (vertex_t){ get16(from) << FRACBITS, get16(from + 2) << FRACBITS };
}

static int convert_lines(const uint8_t *from, unsigned count, const vertex_t *vertexes, unsigned vertex_count, line_t *to)
{
    for (unsigned i = 0; i < count; i++, from += 14, to++) {
        const unsigned a = get16(from), b = get16(from + 2);
        if (a >= vertex_count || b >= vertex_count) return PLATFORM_CARD_WRONG;
        const vertex_t v1 = vertexes[a], v2 = vertexes[b];
        const fixed_t dx = (uint32_t)v2.x - v1.x, dy = (uint32_t)v2.y - v1.y;
        to->v1 = v1;
        to->v2 = v2;
        to->lineno = i;
        to->dx = dx;
        to->dy = dy;
        to->sidenum[0] = get16(from + 10);
        to->sidenum[1] = get16(from + 12);
        to->bbox[BOXTOP] = v1.y < v2.y ? v2.y : v1.y;
        to->bbox[BOXBOTTOM] = v1.y < v2.y ? v1.y : v2.y;
        to->bbox[BOXLEFT] = v1.x < v2.x ? v1.x : v2.x;
        to->bbox[BOXRIGHT] = v1.x < v2.x ? v2.x : v1.x;
        to->flags = get16(from + 4);
        to->const_special = get16(from + 6);
        to->tag = get16(from + 8);
        /* Whole numbers, below 65536: their quotient is never too small for fixed point, so the sign tells. */
        to->slopetype = !dx ? ST_VERTICAL : !dy ? ST_HORIZONTAL : (dx ^ dy) >= 0 ? ST_POSITIVE : ST_NEGATIVE;
    }
    return 0;
}

static void convert_sides(const uint8_t *from, unsigned count, const struct walls *walls, mapsidedef_t *to)
{
    struct { struct name name; unsigned number; } last[3] = { { { { 0, 0 } }, 0 } };
    for (; count--; from += 30, to++) {
        for (unsigned k = 0; k < 3u; k++) {
            const struct name name = name_of(from + 4 + 8u * k);
            if (same(name, last[k].name)) continue;             /* neighbours often have the same */
            last[k].name = name;
            const unsigned w = wall_number(walls, name);
            last[k].number = w == NONE ? 0 : w;
        }
        to->textureoffset = get16(from);
        to->rowoffset = get16(from + 2);
        to->toptexture = last[0].number;
        to->bottomtexture = last[1].number;
        to->midtexture = last[2].number;
        to->sector = get16(from + 28);
    }
}

static int convert_segs(const uint8_t *from, unsigned count, const vertex_t *vertexes, unsigned vertex_count, const line_t *lines, unsigned line_count,
                        const mapsidedef_t *sides, unsigned side_count, seg_t *to)
{
    for (; count--; from += 12, to++) {
        const unsigned a = get16(from), b = get16(from + 2), l = get16(from + 6), side = get16(from + 8);
        if (a >= vertex_count || b >= vertex_count || l >= line_count || side > 1u) return PLATFORM_CARD_WRONG;
        const unsigned front = lines[l].sidenum[side], back = lines[l].flags & ML_TWOSIDED ? lines[l].sidenum[side ^ 1u] : NO_INDEX;
        if ((front != NO_INDEX && front >= side_count) || (back != NO_INDEX && back >= side_count)) return PLATFORM_CARD_WRONG;
        to->v1 = vertexes[a];
        to->v2 = vertexes[b];
        to->offset = get16(from + 10) << FRACBITS;
        to->angle = get16(from + 4) << FRACBITS;
        to->sidenum = front;
        to->linenum = l;
        to->frontsectornum = front == NO_INDEX ? NO_INDEX : sides[front].sector;
        to->backsectornum = back == NO_INDEX ? NO_INDEX : sides[back].sector;
    }
    return 0;
}

/* A sound (format 3, rate, count, then bytes) at 8 kHz, in its place: what is written is never ahead of what is read. Returns its new length. */
static uint32_t convert_sound(uint8_t *lump, uint32_t size)
{
    if (size < 10u || get16(lump) != 3u || get16(lump + 2) <= SOUND_RATE) return size;
    uint32_t old = get32(lump + 4);
    if (old > size - 8u) old = size - 8u;
    if (old < 2u || old > 0x7ffffu) return size;
    uint32_t count = old * SOUND_RATE / get16(lump + 2);
    if (count < 2u) count = 2;
    /* Sample i is at i * (old - 1) / (count - 1), between two of the old ones: `at`, and `part` / all. */
    uint8_t *s = lump + 8;
    const uint32_t all = count - 1u, step = (old - 1u) / all, over = (old - 1u) % all;
    uint32_t at = 0, part = 0;
    for (uint32_t i = 0; i < count; i++) {
        const int32_t a = s[at], b = s[at + 1u < old ? at + 1u : at];
        s[i] = (uint32_t)(2 * a * (int32_t)all + 2 * (b - a) * (int32_t)part + (int32_t)all) / (2u * all);
        at += step;
        part += over;
        if (part >= all) { part -= all; at++; }
    }
    lump[2] = SOUND_RATE & 255u;
    lump[3] = SOUND_RATE >> 8;
    memcpy(lump + 4, &count, 4);
    return 8u + count;
}

/* ------------------------------------------------------------------ loading */

static int wanted(const struct lump *l, unsigned bit)
{
    return l->size && (bit == ALL ? l->maps == ALL : l->maps != ALL && l->maps & bit);
}

/* The four lumps of a map that change, first of all: each is read to the end of the room, not in use yet, and converted from there. */
static int32_t load_converted(unsigned bit, uint32_t at)
{
    static const enum kind kinds[] = { VERTEXES, LINES, SIDES, SEGS };
    static const uint8_t sizes[][2] = { { 4, sizeof(vertex_t) }, { 14, sizeof(line_t) }, { 30, sizeof(mapsidedef_t) }, { 12, sizeof(seg_t) } };
    const int t = find("TEXTURE1");
    struct walls walls;
    int e = walls_at(&walls, room + ENTRY[t].position, ENTRY[t].size);
    if (e) return e;
    void *done[4];
    unsigned count[4];
    for (unsigned k = 0; k < 4u; k++) {
        unsigned i = 0;
        while (i < lumps && !(work->lumps[i].kind == kinds[k] && work->lumps[i].maps == bit)) i++;
        if (i == lumps) return PLATFORM_CARD_WRONG;
        count[k] = work->lumps[i].size / sizes[k][0];
        const uint32_t size = count[k] * sizes[k][1];
        if (work->lumps[i].size > room_size || size > room_size - at || room_size - at - size < work->lumps[i].size) return WAD_TOO_LARGE;
        uint8_t *from = room + room_size - work->lumps[i].size;
        if ((e = read_lump(i, from))) return e;
        done[k] = room + at;
        switch (k) {
        case 0: convert_vertexes(from, count[0], done[0]); break;
        case 1: e = convert_lines(from, count[1], done[0], count[0], done[1]); break;
        case 2: convert_sides(from, count[2], &walls, done[2]); break;
        default: e = convert_segs(from, count[3], done[0], count[0], done[1], count[1], done[2], count[2], done[3]);
        }
        if (e) return e;
        ENTRY[i].position = at;
        ENTRY[i].size = size;
        at += align4(size);
    }
    return at;
}

/* The lumps of one kind of need, from `at` on. Returns the end. */
static int32_t load(unsigned bit, uint32_t at)
{
    if (bit != ALL) {
        const int32_t end = load_converted(bit, at);
        if (end < 0) return end;
        at = end;
    }
    /* The sounds, which take more room for a moment, then the rest; each in one sweep through the file. */
    for (int sounds = 1; sounds >= 0; sounds--) {
        wanted_until = 0;
        for (unsigned n = 0; n < lumps; n++) {
            const unsigned i = work->order[n];
            const struct lump *l = &work->lumps[i];
            if (l->kind >= VERTEXES || (l->kind == SOUND) != sounds || !wanted(l, bit)) continue;
            if (wanted_until < l->at + l->size) {
                wanted_until = l->at + l->size;
                for (unsigned k = n + 1u; k < lumps && wanted_until - l->at < WINDOW; k++) {
                    const struct lump *next = &work->lumps[work->order[k]];
                    if (next->at > wanted_until + GAP) break;
                    if (next->kind < VERTEXES && (next->kind == SOUND) == sounds && wanted(next, bit) && next->at + next->size > wanted_until)
                        wanted_until = next->at + next->size;
                }
            }
            if (at > room_size || l->size > room_size - at) return WAD_TOO_LARGE;
            const int e = read_file(l->at, room + at, l->size);
            if (e) return e;
            uint32_t size = l->size;
            if (l->kind == SOUND) size = convert_sound(room + at, size);
            if (l->kind == NAMES)       /* in capitals, as the engine compares them */
                for (uint32_t k = 4; k + 8u <= size; k += 8u) { const struct name name = name_of(room + at + k); memcpy(room + at + k, &name, 8); }
            ENTRY[i].position = at;
            ENTRY[i].size = size;
            at += align4(size);
        }
    }
    return at;
}

int32_t wad_original_open(uint8_t *to, uint32_t size, void *with)
{
    room = to;
    room_size = size;
    work = with;
    file_length = platform_file_length();
    window_filled = always_end = 0;
    int32_t e = read_directory();
    if (!e) e = find_needs();
    if (!e) e = load(ALL, (16u * (1u + lumps + COUNT(extras)) + 31u) & ~31u);
    if (e > 0) always_end = e;
    return e;
}

int32_t wad_original_load(int map)
{
    if (!always_end || map < 1 || map > MAPS) return PLATFORM_CARD_WRONG;
    for (unsigned i = 0; i < lumps; i++) if (work->lumps[i].maps != ALL) ENTRY[i].position = ENTRY[i].size = 0;
    window_filled = 0;                                              /* the card may have been changed: it has to be the same file */
    if (platform_file_length() != file_length) return PLATFORM_CARD_WRONG;
    return load(1u << (map - 1), always_end);
}
