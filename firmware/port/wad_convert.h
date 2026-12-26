/*
 * wad_convert.h - from the layouts of id Software's WAD to those the engine reads in place: what upstream's GbaWadUtil does on a computer
 * (tools/GbaWadUtil/wadprocessor.cpp in github.com/doomhack/GBADoom). Memory to memory; nothing here reads the card.
 *
 * Every number of the file that leads somewhere is checked. A function that returns int32_t returns the bytes it wrote, or WAD_DAMAGED.
 */
#ifndef WAD_CONVERT_H
#define WAD_CONVERT_H

#include <stdint.h>

#include "doomdata.h"
#include "doom_iwad.h"
#include "r_defs.h"

enum { WAD_DAMAGED = -20, WAD_OTHER = -21 };        /* beside the PLATFORM_CARD_... errors */

/* A lump's name: eight characters, in capitals, zeros after its end. */
struct name { uint32_t half[2]; };
struct name name_of(const void *text);
static inline int same(struct name a, struct name b) { return a.half[0] == b.half[0] && a.half[1] == b.half[1]; }

static inline uint32_t get16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static inline uint32_t get32(const uint8_t *p) { return get16(p) | get16(p + 2) << 16; }

/* TEXTURE1, whose textures the engine numbers in order. */
#define MAX_TEXTURES 128u
struct textures { const uint8_t *data; uint32_t count; struct name names[MAX_TEXTURES]; };
int textures_open(struct textures *t, const uint8_t *data, uint32_t size);
int texture_number(const struct textures *t, struct name name);        /* the first of a name; -1: none */
static inline const uint8_t *texture_at(const struct textures *t, uint32_t i) { return t->data + get32(t->data + 4u + 4u * i); }
#define TEXTURE_WIDTH(t)        get16((t) + 12)
#define TEXTURE_HEIGHT(t)       get16((t) + 14)
#define TEXTURE_PATCHES(t)      get16((t) + 20)
#define TEXTURE_PATCH(t, i)     ((t) + 22 + 10u * (i))          /* x, y, number in PNAMES */

/* A picture (sprite, patch, menu) whose columns all end inside it. */
int picture_ok(const uint8_t *p, uint32_t size);

/* The five lumps of a map that depend on each other. The first five pointers are what the file has, the others where the engine's go. */
struct map {
    const uint8_t *vertexes, *linedefs, *sidedefs, *segs, *blockmap;
    uint32_t vertex_count, line_count, side_count, seg_count, blockmap_size, sector_count;
    line_t *lines;
    seg_t *new_segs;
};
int convert_lines(struct map *m);
/* `work`: SIDES_WORK(side_count) bytes. After convert_lines; it numbers the sides of m->lines again, and gives m->new_segs theirs. */
#define SIDES_WORK(sides)       (2u * (sides) + 2u * 8192u)
int32_t convert_sides_and_segs(struct map *m, const struct textures *t, side_t *to, void *work);
/* `work`: BLOCKMAP_WORK(blockmap_size) bytes. */
#define BLOCKMAP_WORK(size)     (3u * (size) + 2u * 16384u)
int32_t convert_blockmap(const struct map *m, uint16_t *to, void *work);
/* After convert_sides_and_segs, whose sides `sides` are. */
int32_t sector_lines(const struct map *m, const side_t *sides, uint32_t *to);
int subsectors_and_nodes_ok(const struct map *m, const uint8_t *subsectors, uint32_t subsectors_size, const uint8_t *nodes, uint32_t nodes_size);

/* PLAYPAL as GBAPAL (doom_iwad.h). */
#define GBAPAL_SIZE (2u * GBAPAL_GAMMA_LEVELS * GBAPAL_PALETTES * GBAPAL_COLOURS)
void convert_palettes(const uint8_t *playpal, uint16_t *to);

/* A sound of the file, from unsigned to signed and without the 16 samples of padding on either side, in place: the offset of its new header. *size: its size, then the new one. */
int32_t convert_sound(uint8_t *lump, uint32_t *size);

/* The columns of the textures, 128 bytes each, every different one once. */
#define COLUMN          128u
#define COLUMN_SLOTS    8192u
#define RUNS_ROOM       4096u
struct columns {
    uint8_t *pool;                      /* the columns so far */
    uint32_t count;
    uint32_t runs_size;
    uint8_t runs[RUNS_ROOM];            /* for masked drawing: (first row, rows) of what the patches cover, then ff ff */
    uint16_t slot[COLUMN_SLOTS];        /* a hash table: number of the column + 1 */
};
/* A texture made of its patches, patches[i] being the i-th's picture, or none. ids: the columns' numbers, then the runs'. There is room for all its columns. */
int compose_texture(struct columns *c, const uint8_t *texture, const uint8_t *const *patches, uint16_t *ids);
#endif
