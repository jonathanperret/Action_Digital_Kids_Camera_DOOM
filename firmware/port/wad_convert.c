/* wad_convert.c - see wad_convert.h. */
#include <stdlib.h>
#include <string.h>

#include "m_bbox.h"
#include "wad_convert.h"

struct name name_of(const void *text)
{
    const uint8_t *p = text;
    struct name name = { { 0, 0 } };
    for (unsigned i = 0; i < 8u && p[i]; i++) name.half[i / 4u] |= (uint32_t)(p[i] >= 'a' && p[i] <= 'z' ? p[i] - 32 : p[i]) << (8u * (i % 4u));
    return name;
}

int textures_open(struct textures *t, const uint8_t *data, uint32_t size)
{
    t->data = data;
    t->count = size < 4u ? 0 : get32(data);
    if (!t->count || t->count > MAX_TEXTURES || t->count > size / 4u - 1u) return WAD_DAMAGED;
    for (uint32_t i = 0; i < t->count; i++) {
        const uint32_t at = get32(data + 4u + 4u * i);
        if (at % 2u || at > size || size - at < 22u || TEXTURE_PATCHES(data + at) * 10u > size - at - 22u) return WAD_DAMAGED;
        if (!TEXTURE_WIDTH(data + at) || TEXTURE_WIDTH(data + at) > 1024u || !TEXTURE_HEIGHT(data + at) || TEXTURE_HEIGHT(data + at) > 1024u) return WAD_DAMAGED;
        t->names[i] = name_of(data + at);
    }
    return 0;
}

int texture_number(const struct textures *t, struct name name)
{
    for (uint32_t i = 0; i < t->count; i++) if (same(t->names[i], name)) return (int)i;
    return -1;
}

int picture_ok(const uint8_t *p, uint32_t size)
{
    if (size < 8u) return 0;
    const uint32_t width = get16(p);
    if (!width || width > 1024u || !get16(p + 2) || get16(p + 2) > 1024u || size - 8u < 4u * width) return 0;
    for (uint32_t c = 0; c < width; c++) {
        uint32_t post = get32(p + 8u + 4u * c);
        for (;;) {
            if (post >= size) return 0;
            if (p[post] == 0xffu) break;
            if (size - post < 4u || p[post + 1u] > size - post - 4u) return 0;
            post += p[post + 1u] + 4u;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ maps */

static segvertex_t vertex(const struct map *m, uint32_t i)
{
    return (segvertex_t){ (short)get16(m->vertexes + 4u * i), (short)get16(m->vertexes + 4u * i + 2u) };
}

int convert_lines(struct map *m)
{
    const uint8_t *from = m->linedefs;
    for (uint32_t i = 0; i < m->line_count; i++, from += 14) {
        line_t *to = &m->lines[i];
        const uint32_t a = get16(from), b = get16(from + 2), front = get16(from + 10), back = get16(from + 12);
        if (a >= m->vertex_count || b >= m->vertex_count || front >= m->side_count || (back != NO_INDEX && back >= m->side_count)) return WAD_DAMAGED;
        const segvertex_t v1 = vertex(m, a), v2 = vertex(m, b);
        const int dx = v2.x - v1.x, dy = v2.y - v1.y;
        if (dx != (short)dx || dy != (short)dy) return WAD_DAMAGED;
        to->v1 = v1;
        to->v2 = v2;
        to->dx = dx;
        to->dy = dy;
        to->bbox[BOXTOP] = v1.y < v2.y ? v2.y : v1.y;
        to->bbox[BOXBOTTOM] = v1.y < v2.y ? v1.y : v2.y;
        to->bbox[BOXLEFT] = v1.x < v2.x ? v1.x : v2.x;
        to->bbox[BOXRIGHT] = v1.x < v2.x ? v2.x : v1.x;
        to->sidenum[0] = front;
        to->sidenum[1] = back;
        to->flags = get16(from + 4);
        if (back == NO_INDEX) to->flags &= ~ML_TWOSIDED;        /* the engine reads the back sector of every two-sided line */
        to->const_special = (short)get16(from + 6);
        to->tag = (short)get16(from + 8);
        to->lineno = i;
    }
    return 0;
}

/* The game can change side 0 of a line with a special (switches, scrolling), so those come first, each with an entry of its own, and the engine copies them;
 * the others are only read, and equal ones are merged. */
int32_t convert_sides_and_segs(struct map *m, const struct textures *t, side_t *to, void *work)
{
    uint16_t *const number = work, *const slot = number + m->side_count;
    uint32_t count = 0;
    struct { struct name name; int number; } last[3] = { { { { 0, 0 } }, 0 } };

    /* Sector of each side, for the segs, before the sides are numbered again. */
    const uint8_t *from = m->segs;
    for (uint32_t i = 0; i < m->seg_count; i++, from += 12) {
        const uint32_t a = get16(from), b = get16(from + 2), l = get16(from + 6), side = get16(from + 8);
        if (a >= m->vertex_count || b >= m->vertex_count || l >= m->line_count || side > 1u) return WAD_DAMAGED;
        const line_t *line = &m->lines[l];
        const uint32_t front = line->sidenum[side], back = line->flags & ML_TWOSIDED ? line->sidenum[side ^ 1u] : NO_INDEX;
        if (front == NO_INDEX) return WAD_DAMAGED;
        seg_t *s = &m->new_segs[i];
        s->v1 = vertex(m, a);
        s->v2 = vertex(m, b);
        s->angle = get16(from + 4);
        s->offset = (short)get16(from + 10);
        s->linenum = l;
        s->sidenum = front;
        s->frontsectornum = get16(m->sidedefs + 30u * front + 28u);
        s->backsectornum = back == NO_INDEX ? NO_INDEX : get16(m->sidedefs + 30u * back + 28u);
    }

    if (m->side_count > 6000u) return WAD_DAMAGED;          /* `slot` always has free places */
    memset(number, 0xff, 2u * m->side_count);
    memset(slot, 0xff, 2u * 8192u);
    for (uint32_t n = 0; n < m->line_count + m->side_count; n++) {
        const int own = n < m->line_count;
        uint32_t i = n - m->line_count;
        if (own) {
            if (!m->lines[n].const_special) continue;
            i = m->lines[n].sidenum[0];
        }
        if (number[i] != NO_INDEX) continue;
        const uint8_t *side = m->sidedefs + 30u * i;
        uint16_t texture[3];
        for (unsigned k = 0; k < 3u; k++) {
            const struct name name = name_of(side + 4u + 8u * k);
            if (!same(name, last[k].name)) {            /* neighbours often have the same */
                last[k].name = name;
                last[k].number = texture_number(t, name);
                if (last[k].number < 0) last[k].number = 0;
            }
            texture[k] = last[k].number;
        }
        const side_t new = { .textureoffset = (short)get16(side), .rowoffset = (short)get16(side + 2), .toptexture = texture[0], .bottomtexture = texture[1],
                             .midtexture = texture[2], .sectornum = get16(side + 28) };
        if (new.sectornum >= m->sector_count) return WAD_DAMAGED;
        uint32_t at = 0;
        if (!own) {
            uint32_t words[3];
            memcpy(words, &new, 12);
            at = (words[0] * 31u + words[1]) * 31u + words[2];
            for (at = (at * 2654435761u) >> 19; slot[at] != NO_INDEX && memcmp(&to[slot[at]], &new, sizeof new); at = (at + 1u) % 8192u) {}
            if (slot[at] != NO_INDEX) { number[i] = slot[at]; continue; }
            slot[at] = count;
        }
        number[i] = count;
        to[count++] = new;
    }

    for (uint32_t i = 0; i < m->line_count; i++)
        for (unsigned k = 0; k < 2u; k++) if (m->lines[i].sidenum[k] != NO_INDEX) m->lines[i].sidenum[k] = number[m->lines[i].sidenum[k]];
    for (uint32_t i = 0; i < m->seg_count; i++) m->new_segs[i].sidenum = number[m->new_segs[i].sidenum];
    return (int32_t)(count * sizeof *to);
}

/* Without the 0 at the head of each cell's list; each different list once, and a list that is the end of a longer one inside that. */
static const uint16_t *sorting;         /* the lists: start, length, of the words of the file */
static const uint16_t *sorted_words;
static int longer_first(const void *a, const void *b)
{
    const uint16_t *x = sorting + 2u * *(const uint16_t *)a, *y = sorting + 2u * *(const uint16_t *)b;
    if (x[1] != y[1]) return (int)y[1] - (int)x[1];
    for (uint32_t i = 0; i < x[1]; i++) {
        const int d = (int)sorted_words[x[0] + i] - (int)sorted_words[y[0] + i];
        if (d) return d;
    }
    return 0;
}

/* The stored list equal to these words, or where to note it. */
static uint32_t find_list(const uint16_t *slot, const uint16_t *map, const uint16_t *list, uint32_t length, uint32_t hash)
{
    uint32_t at = (hash * 2654435761u) >> 18;
    for (; slot[at]; at = (at + 1u) % 16384u)
        if (!memcmp(map + slot[at], list, 2u * length) && map[slot[at] + length] == 0xffffu) break;
    return at;
}

int32_t convert_blockmap(const struct map *m, uint16_t *to, void *work)
{
    const uint16_t *const from = (const uint16_t *)m->blockmap;
    const uint32_t words = m->blockmap_size / 2u;
    if (words < 4u || words > 12000u) return WAD_DAMAGED;
    const uint32_t cells = (uint32_t)from[2] * from[3];
    if (!cells || cells > words - 4u) return WAD_DAMAGED;
    uint16_t *const list = work, *const order = list + 2u * cells, *const slot = order + cells;
    for (uint32_t c = 0; c < cells; c++) {
        uint32_t at = from[4u + c];
        if (at < 4u + cells || at >= words) return WAD_DAMAGED;
        if (from[at] != 0xffffu) at++;                  /* the 0 */
        uint32_t end = at;
        while (end < words && from[end] != 0xffffu) if (from[end++] >= m->line_count) return WAD_DAMAGED;
        if (end == words) return WAD_DAMAGED;
        list[2u * c] = at;
        list[2u * c + 1u] = end - at;
        order[c] = c;
    }
    sorting = list;
    sorted_words = from;
    qsort(order, cells, sizeof *order, longer_first);

    memset(slot, 0, 2u * 16384u);
    memcpy(to, from, 8);
    uint32_t size = 4u + cells;
    for (uint32_t n = 0; n < cells; n++) {
        const uint32_t c = order[n], length = list[2u * c + 1u];
        const uint16_t *const l = from + list[2u * c];
        uint32_t hash = 1;
        for (uint32_t i = length; i--;) hash = hash * 31u + l[i];
        uint32_t at = find_list(slot, to, l, length, hash);
        if (!slot[at]) {
            if (size + length + 1u > words) return WAD_DAMAGED;         /* never longer than what it is made from */
            memcpy(to + size, l, 2u * length);
            to[size + length] = 0xffff;
            /* The list, and each of its ends that is not there yet. */
            hash = 1;
            for (uint32_t i = length + 1u; i--;) {
                if (i < length) hash = hash * 31u + l[i];
                at = find_list(slot, to, l + i, length - i, hash);
                if (!slot[at]) slot[at] = size + i;
            }
            size += length + 1u;
        }
        to[4u + c] = slot[at];
    }
    return (int32_t)(2u * size);
}

/* A line belongs to its front sector, and to its back sector if that is another. */
int32_t sector_lines(const struct map *m, const side_t *sides, uint32_t *to)
{
    uint16_t *const lines = (uint16_t *)(to + m->sector_count + 1u);
    memset(to, 0, 4u * (m->sector_count + 1u));
    uint32_t total = 0;
    for (int pass = 0; pass < 2; pass++) {
        for (uint32_t i = 0; i < m->line_count; i++) {
            const line_t *l = &m->lines[i];
            const uint32_t front = sides[l->sidenum[0]].sectornum;
            const uint32_t back = l->sidenum[1] == NO_INDEX ? front : sides[l->sidenum[1]].sectornum;
            /* First how many; then to[s] goes from the start of s to its end, which is the start of the next. */
            if (pass) lines[to[front]++] = i; else to[front]++;
            if (back != front) { if (pass) lines[to[back]++] = i; else to[back]++; }
        }
        if (pass) break;
        for (uint32_t s = 0; s < m->sector_count; s++) { const uint32_t n = to[s]; to[s] = total; total += n; }
    }
    for (uint32_t s = m->sector_count; s; s--) to[s] = to[s - 1u];
    to[0] = 0;
    return (int32_t)(4u * (m->sector_count + 1u) + 2u * total);
}

int subsectors_and_nodes_ok(const struct map *m, const uint8_t *subsectors, uint32_t subsectors_size, const uint8_t *nodes, uint32_t nodes_size)
{
    const uint32_t count = subsectors_size / 4u, node_count = nodes_size / 28u;
    if (!count || !node_count) return 0;
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t segs = get16(subsectors + 4u * i), first = get16(subsectors + 4u * i + 2u);
        if (!segs || first + segs > m->seg_count) return 0;
    }
    /* A node comes after those it is divided into, so the way down ends. */
    for (uint32_t i = 0; i < node_count; i++)
        for (unsigned k = 0; k < 2u; k++) {
            const uint32_t child = get16(nodes + 28u * i + 24u + 2u * k);
            if (child & NF_SUBSECTOR ? (child & ~NF_SUBSECTOR) >= count : child >= i) return 0;
        }
    return 1;
}

/* ------------------------------------------------------------------ colours and sounds */

/* DOOM's own: gammatable in v_video.c. */
#include "gamma_tables.inc"

void convert_palettes(const uint8_t *playpal, uint16_t *to)
{
    /* The 5 bits whose eight, the top ones repeated, are closest. */
    uint8_t five[256];
    for (unsigned v = 0; v < 256u; v++) {
        unsigned best = 0, error = 256;
        for (unsigned c = 0; c < 32u; c++) {
            const unsigned shown = c << 3 | c >> 2, e = shown > v ? shown - v : v - shown;
            if (e < error) { best = c; error = e; }
        }
        five[v] = best;
    }
    for (unsigned level = 0; level < GBAPAL_GAMMA_LEVELS; level++) {
        const uint8_t *p = playpal;
        for (unsigned i = 0; i < GBAPAL_PALETTES * GBAPAL_COLOURS; i++, p += 3)
            *to++ = five[gammatable[level][p[0]]] | five[gammatable[level][p[1]]] << 5 | five[gammatable[level][p[2]]] << 10;
    }
}

int32_t convert_sound(uint8_t *lump, uint32_t *size)
{
    if (*size < 8u + 33u || get16(lump) != 3u || get16(lump + 2) < 4000u || get16(lump + 2) > 48000u) return WAD_DAMAGED;
    uint32_t count = get32(lump + 4);
    if (count > *size - 8u || count < 33u) return WAD_DAMAGED;
    count -= 32u;
    uint8_t *const new = lump + 16;                     /* the header in the padding */
    memcpy(new, lump, 4);
    memcpy(new + 4, &count, 4);
    for (uint32_t i = 0; i < count; i++) new[8u + i] ^= 0x80u;
    *size = 8u + count;
    return 16;
}

/* ------------------------------------------------------------------ textures */

static int add_runs(struct columns *c, const uint8_t *runs, uint32_t size)
{
    for (uint32_t at = 0; at < c->runs_size;) {
        uint32_t n = 2;
        while (c->runs[at + n - 2u] != 0xffu) n += 2u;
        if (n == size && !memcmp(c->runs + at, runs, n)) return (int)(at / 2u);
        at += n;
    }
    if (size > RUNS_ROOM - c->runs_size) return WAD_DAMAGED;
    memcpy(c->runs + c->runs_size, runs, size);
    c->runs_size += size;
    return (int)((c->runs_size - size) / 2u);
}

static uint32_t add_column(struct columns *c)
{
    const uint32_t *const new = (const uint32_t *)(c->pool + c->count * COLUMN);
    uint32_t hash = 0;
    for (unsigned i = 0; i < COLUMN / 4u; i++) hash = (hash << 5 | hash >> 27) ^ (new[i] * 2654435761u);
    uint32_t at = (hash * 2654435761u) >> 19;
    for (; c->slot[at]; at = (at + 1u) % COLUMN_SLOTS)
        if (!memcmp(c->pool + (c->slot[at] - 1u) * COLUMN, new, COLUMN)) return c->slot[at] - 1u;
    c->slot[at] = ++c->count;
    return c->count - 1u;
}

int compose_texture(struct columns *c, const uint8_t *texture, const uint8_t *const *patches, uint16_t *ids)
{
    const uint32_t width = TEXTURE_WIDTH(texture), height = TEXTURE_HEIGHT(texture) < COLUMN ? TEXTURE_HEIGHT(texture) : COLUMN, count = TEXTURE_PATCHES(texture);
    if (c->count + width >= COLUMN_SLOTS) return WAD_DAMAGED;
    int last_runs = -1;
    uint8_t last[2 * COLUMN + 4], runs[2 * COLUMN + 4], covered[COLUMN];
    uint32_t last_size = 0;
    for (uint32_t x = 0; x < width; x++) {
        uint8_t *const to = c->pool + c->count * COLUMN;
        memset(to, 0, COLUMN);
        memset(covered, 0, sizeof covered);
        for (uint32_t i = 0; i < count; i++) {
            const uint8_t *const p = patches[i], *const place = TEXTURE_PATCH(texture, i);
            if (!p) continue;
            const int32_t px = (int32_t)x - (int16_t)get16(place);
            if (px < 0 || px >= (int32_t)get16(p)) continue;
            for (const uint8_t *post = p + get32(p + 8 + 4 * px); post[0] != 0xffu; post += post[1] + 4) {
                int32_t from = (int16_t)get16(place + 2) + post[0], rows = post[1];
                const uint8_t *pixels = post + 3;
                if (from < 0) { pixels -= from; rows += from; from = 0; }
                if (rows > (int32_t)height - from) rows = (int32_t)height - from;
                if (rows <= 0) continue;
                memcpy(to + from, pixels, rows);
                memset(covered + from, 1, rows);
            }
        }

        /* What is covered; and the rows between, which the engine may touch at the edges, get the nearest covered pixel, the upper of two as near. */
        uint32_t size = 0;
        for (uint32_t y = 0; y < height;) {
            const uint32_t start = y, is = covered[y];
            while (y < height && covered[y] == is) y++;
            if (is) { runs[size++] = start; runs[size++] = y - start; }
            else for (uint32_t k = start; k < y; k++) {
                if (start && (y == height || k - (start - 1u) <= y - k)) to[k] = to[start - 1u];
                else if (y < height) to[k] = to[y];
            }
        }
        runs[size++] = 0xff;
        runs[size++] = 0xff;
        for (uint32_t y = height; y < COLUMN; y++) to[y] = to[y - height];      /* short ones are repeated */

        if (size != last_size || memcmp(runs, last, size)) {
            if ((last_runs = add_runs(c, runs, size)) < 0) return last_runs;
            memcpy(last, runs, size);
            last_size = size;
        }
        ids[x] = add_column(c);
        ids[width + x] = last_runs;
    }
    return 0;
}
