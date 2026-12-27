/*
 * What a ZDoom map does beyond Doom's own line types, for maps that tools/udmf_areas.py and tools/udmf_to_iwad.py took out of a PK3.
 *
 * ZMAPn, of map n, has the action of each line of type 309 (its tag is the number of the record), of the things that have one, and the sectors that have more than
 * one number. ZGLOBAL is for all maps: which keys open which lock, where the numbered places are, and how many things have the numbers that scripts count.
 * BEHAVIOR has the map's scripts, as compiled by ACC (its "ACSe" form); the instructions here are the ones that the scripts of our map use.
 *
 * One map is in memory at a time, and the scripts are for all of them. So what an action changes for good goes in a journal, and a map that is loaded gets all of it
 * again, in the same order.
 */
#pragma GCC optimize("Os")
#include <stdio.h>
#include <string.h>

#include "doomstat.h"
#include "p_setup.h"
#include "p_spec.h"
#include "p_tick.h"
#include "p_inter.h"
#include "p_mobj.h"
#include "p_map.h"
#include "p_maputl.h"
#include "r_main.h"
#include "r_data.h"
#include "m_random.h"
#include "s_sound.h"
#include "sounds.h"
#include "w_wad.h"
#include "z_zone.h"
#include "g_game.h"
#include "global_data.h"
#include "p_zdoom.h"

enum { CROSS = 1, USE = 2, REPEAT = 4 };
enum { ENTERS = 9998, LANDS = 9999 };       /* things whose action is for who enters their sector, or comes to stand on its floor */

typedef struct { unsigned short id; unsigned char special, lock; unsigned short how; short arg[5]; } zline_t;
typedef struct { unsigned short index, tid; unsigned char special, item; short arg[5]; } zthing_t;
typedef struct { unsigned short id, tag; } zalias_t;
typedef struct { unsigned short lines, things, aliases, zero; } zmap_t;
typedef struct { unsigned int lock, items; } zlock_t;
typedef struct { unsigned short tid; short map, x, y, angle, zero; } zspot_t;
typedef struct { unsigned short tid, count; } zcount_t;
typedef struct { unsigned short locks, spots, counts, said; } zglobal_t;       /* then `said` bytes: an item, what is said when one takes it, 0 */
static_assert(sizeof(zline_t) == 16 && sizeof(zthing_t) == 16 && sizeof(zspot_t) == 12, "as tools/udmf_to_iwad.py writes them");

static const zmap_t *here;
static const zline_t *lines;
static const zthing_t *things;
static const zalias_t *aliases;
static const zglobal_t *all;
static const zlock_t *locks;
static const zspot_t *spots;
static const zcount_t *counts;
static const unsigned char *code;

/* ---- the journal */

enum { J_ACTION, J_SPECIAL, J_TEXTURE, J_FLAT, J_SPAWN, J_USED };
typedef struct { unsigned char kind, special; short arg[6]; } entry_t;
#define JOURNAL 480
static entry_t journal[JOURNAL];
static int written;
static unsigned int items;                  /* a bit for each thing that a lock can ask for; the first six are Doom's keys */
static unsigned char taken[64];             /* of each number in counts */
static mobj_t *who;                         /* whose doing the action is */
static bool again;                          /* the journal is being done again: at once, without a sound */

static entry_t *note(int kind, int special, int a, int b, int c, int d, int e, int f)
{
    if (again) return NULL;
    if (written == JOURNAL)
    {
        printf("zdoom: the journal is full\n");
        return NULL;
    }
    journal[written] = (entry_t){ kind, special, { a, b, c, d, e, f } };
    return &journal[written++];
}

/* ---- sectors */

static bool numbered(const sector_t *s, int id)
{
    if (s->tag == id) return true;
    for (int i = 0; i < here->aliases; i++)
        if (aliases[i].id == id && aliases[i].tag == (unsigned short)s->tag) return true;
    return false;
}

typedef struct { thinker_t thinker; sector_t *sector; fixed_t to, speed; int what; } zmove_t;   /* what: 0 the floor, 1 the ceiling, 2 the light */

static void T_ZMove(zmove_t *m)
{
    sector_t *s = m->sector;
    if (m->what == 2)
    {
        const int left = (m->to >> FRACBITS) - s->lightlevel;
        if (--m->speed > 0) s->lightlevel += left / (m->speed + 1);
        else
        {
            s->lightlevel = m->to >> FRACBITS;
            P_RemoveThinker(&m->thinker);
        }
        return;
    }
    const fixed_t at = m->what ? s->ceilingheight : s->floorheight;
    if (at == m->to || T_MovePlane(s, m->speed, m->to, false, m->what, m->to > at ? 1 : -1) == pastdest)
    {
        if (m->what) s->ceilingdata = NULL;
        else s->floordata = NULL;
        P_RemoveThinker(&m->thinker);
    }
}

static void move(sector_t *s, int what, fixed_t to, int speed)
{
    if (again)
    {
        if (what == 2) s->lightlevel = to >> FRACBITS;
        else if (what) s->ceilingheight = to;
        else s->floorheight = to;
        return;
    }
    if (what < 2)
    {
        void **data = what ? &s->ceilingdata : &s->floordata;
        if (*data)
        {
            zmove_t *old = *data;
            if (old->thinker.function != (think_t)T_ZMove) return;      /* a door or a lift of the engine's: it comes back by itself */
            P_RemoveThinker(&old->thinker);
            *data = NULL;
        }
        if (!speed)
        {
            const fixed_t at = what ? s->ceilingheight : s->floorheight;
            if (at != to) T_MovePlane(s, D_abs(to - at), to, false, what, to > at ? 1 : -1);
            return;
        }
    }
    zmove_t *m = Z_Malloc(sizeof *m, PU_LEVSPEC, 0);
    memset(m, 0, sizeof *m);
    m->thinker.function = (think_t)T_ZMove;
    m->sector = s;
    m->to = to;
    m->speed = what == 2 ? speed : speed * (FRACUNIT / 8);
    m->what = what;
    P_AddThinker(&m->thinker);
    if (what == 1) s->ceilingdata = m;
    if (what == 0) s->floordata = m;
}

/* An action that moves floors, ceilings or light. False if it is another one. */
static bool planes(int special, const short *a)
{
    static const unsigned char known[] = { 20, 21, 22, 23, 35, 36, 37, 40, 41, 47, 66, 67, 113, 193, 194, 198, 238 };
    int found = 0;
    if (!memchr(known, special, sizeof known)) return false;        /* also when none of its sectors are in this map: it must not go in the journal */
    for (int i = 0; i < _g->numsectors; i++)
    {
        sector_t *s = &_g->sectors[i];
        if (!numbered(s, a[0])) continue;
        const fixed_t f = s->floorheight, c = s->ceilingheight, by = a[2] * FRACUNIT;
        found++;
        switch (special)
        {
        case 20: move(s, 0, f - by, a[1]); break;                       /* Floor_LowerByValue */
        case 21: move(s, 0, P_FindLowestFloorSurrounding(s), a[1]); break;
        case 22: move(s, 0, P_FindNextLowestFloor(s, f), a[1]); break;
        case 23: move(s, 0, f + by, a[1]); break;                       /* Floor_RaiseByValue */
        case 35: move(s, 0, f + by * 8, a[1]); break;                   /* Floor_RaiseByValueTimes8 */
        case 36: move(s, 0, f - by * 8, a[1]); break;                   /* Floor_LowerByValueTimes8 */
        case 37: move(s, 0, a[3] ? -by : by, a[1]); break;              /* Floor_MoveToValue */
        case 40: move(s, 1, c - by, a[1]); break;                       /* Ceiling_LowerByValue */
        case 41: move(s, 1, c + by, a[1]); break;                       /* Ceiling_RaiseByValue */
        case 47: move(s, 1, a[3] ? -by : by, a[1]); break;              /* Ceiling_MoveToValue */
        case 66: move(s, 0, f - by * 8, 0); break;                      /* Floor_LowerInstant */
        case 67: move(s, 0, f + by * 8, 0); break;                      /* Floor_RaiseInstant */
        case 113: move(s, 2, a[1] * FRACUNIT, a[2]); break;             /* Light_Fade */
        case 193: move(s, 1, c - by * 8, 0); break;                     /* Ceiling_LowerInstant */
        case 194: move(s, 1, c + by * 8, 0); break;                     /* Ceiling_RaiseInstant */
        case 198: move(s, 1, c + by * 8, a[1]); break;                  /* Ceiling_RaiseByValueTimes8 */
        case 238: move(s, 0, P_FindLowestCeilingSurrounding(s) < c ? P_FindLowestCeilingSurrounding(s) : c, a[1]); break;    /* Floor_RaiseToLowestCeiling */
        }
    }
    if (!again) printf("zdoom: action %d on sectors %d, %d here\n", special, a[0], found);
    return true;
}

/* ---- things */

static const zthing_t *record(const mobj_t *mo)
{
    if (!here || !mo->map_thing) return NULL;
    for (int i = 0; i < here->things; i++)
        if (things[i].index == mo->map_thing - 1) return &things[i];
    return NULL;
}

static int tid_of(const mobj_t *mo)
{
    if (mo->map_thing > ZDOOM_SPAWNED) return journal[mo->map_thing - ZDOOM_SPAWNED - 1].arg[2];
    const zthing_t *t = record(mo);
    return t ? t->tid : 0;
}

static void remove_things(int tid)
{
    for (int i = 0; i < _g->numsectors; i++)
        for (mobj_t *m = _g->sectors[i].thinglist, *next; m; m = next)
        {
            next = m->snext;
            if (m == _g->player.mo || tid_of(m) != tid) continue;
            P_RemoveMobj(m);
        }
    for (int i = 0; i < written; i++)       /* those that wait in another map */
        if (journal[i].kind == J_SPAWN && journal[i].arg[2] == tid) journal[i].special = 1;
    if (!again)
        for (int i = 0; i < all->counts; i++)
            if (counts[i].tid == tid) taken[i] = counts[i].count;
}

static const zspot_t *spot(int tid)
{
    for (int i = 0; i < all->spots; i++)
        if (spots[i].tid == tid) return &spots[i];
    return NULL;
}

static const struct { const char *name; short type; } kinds[] = {
    { "Fatso", MT_FATSO }, { "Revenant", MT_UNDEAD }, { "ArchVile", MT_VILE }, { "MirrorArchVile", MT_VILE }, { "SpecialSpiderMastermind", MT_SPIDER },
    { "Cacodemon", MT_HEAD }, { "PainElemental", MT_PAIN }, { "Arachnotron", MT_BABY }, { "ShotgunGuy", MT_SHOTGUY }, { "ZombieMan", MT_POSSESSED },
    { "ChaingunGuy", MT_CHAINGUY }, { "Demon", MT_SERGEANT }, { "BaronOfHell", MT_BRUISER }, { "HellKnight", MT_KNIGHT }, { "DoomImp", MT_TROOP },
    { "CellPack", MT_MISC21 }, { "RocketBox", MT_MISC19 }, { "ShellBox", MT_MISC23 }, { "ClipBox", MT_MISC17 }, { "Shotgun", MT_SHOTGUN },
    { "Medikit", MT_MISC11 }, { "BlueArmor", MT_MISC1 }, { "Soulsphere", MT_MISC12 }, { "Berserk", MT_MISC13 },
};

static const char *string(int n);

static void spawn(int entry)
{
    entry_t *e = &journal[entry];
    const zspot_t *p = spot(e->arg[1]);
    if (e->special || !p || p->map != _g->gamemap) return;
    for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++)
        if (!strcasecmp(string(e->arg[0]), kinds[i].name))
        {
            mobj_t *mo = P_SpawnMobj(p->x << FRACBITS, p->y << FRACBITS, ONFLOORZ, kinds[i].type);
            mo->angle = ANG45 * (p->angle / 45);
            mo->map_thing = ZDOOM_SPAWNED + 1 + entry;
            return;
        }
    printf("zdoom: no thing named %s here\n", string(e->arg[0]));
}

static void place(int tid, int angle, int keep_height)
{
    const zspot_t *p = spot(tid);
    mobj_t *mo = _g->player.mo;
    if (!p)
    {
        printf("zdoom: place %d is not in these maps\n", tid);
        return;
    }
    if (p->map != _g->gamemap)
    {
        G_TravelTo(p->map, p->x, p->y, angle == 1 ? p->angle : -1);
        return;
    }
    const fixed_t above = keep_height ? mo->z - mo->floorz : 0, from = mo->z;
    if (!P_TeleportMove(mo, p->x << FRACBITS, p->y << FRACBITS, true)) return;
    mo->z = mo->floorz + above;
    _g->player.viewz += mo->z - from;
    if (angle == 1)
    {
        mo->angle = ANG45 / 45 * p->angle;
        mo->momx = mo->momy = 0;
    }
    printf("zdoom: to place %d\n", tid);
}

/* ---- lines */

/* The action of a line now: the scripts can give it another one, and most work once. */
static bool action_of(const line_t *l, zline_t *z)
{
    if (l->const_special != ZDOOM_LINE || !here || (unsigned short)l->tag > here->lines) return false;
    *z = lines[(unsigned short)l->tag - 1];
    for (int i = 0; i < written; i++)
    {
        const entry_t *e = &journal[i];
        if (e->kind == J_SPECIAL && z->id && e->arg[0] == z->id)
        {
            z->special = e->special;
            memcpy(z->arg, e->arg + 1, sizeof z->arg);
        }
        else if (e->kind == J_USED && e->arg[0] == _g->gamemap && e->arg[1] == l->tag) z->special = 0;
    }
    return z->special != 0;
}

static bool may(int lock)
{
    if (!lock) return true;
    unsigned int have = items;
    for (int i = 0; i < NUMCARDS; i++) have |= (unsigned int)_g->player.cards[i] << i;
    for (int i = 0; i < all->locks; i++)
        if (locks[i].lock == (unsigned int)lock && (locks[i].items & have) == locks[i].items) return true;
    static const char *const say[] = { "You need a red card", "You need a blue card", "You need a yellow card",
                                       "You need a red skull", "You need a blue skull", "You need a yellow skull", "You need a key" };
    if (lock < 8)
    {
        _g->player.message = say[lock - 1];
        S_StartSound(_g->player.mo, sfx_oof);
    }
    printf("zdoom: locked, %d\n", lock);
    return false;
}

static void start_script(int number, int a, int b, int c);

/* With line: who used it. The engine's own doors and lifts take the number of their sectors from a line. */
static bool act(int special, const short *a, const line_t *line)
{
    static line_t with;
    if (special == 12 || special == 62)
    {
        memset(&with, 0, sizeof with);
        if (line) with = *line;
        bool done = false;
        for (int i = -1; i < here->aliases; i++)
        {
            if (i >= 0 && aliases[i].id != a[0]) continue;
            with.tag = i < 0 ? a[0] : aliases[i].tag;
            done |= special == 12 ? EV_DoDoor(&with, blazeRaise) : EV_DoPlat(&with, blazeDWUS, 0);
        }
        printf("zdoom: %s %d %s\n", special == 12 ? "door" : "lift", a[0], done ? "moves" : "does not move");
        return done;
    }
    switch (special)
    {
    case 80:    /* ACS_Execute */
        start_script(a[0], a[2], a[3], a[4]);
        return true;
    case 243:   /* Exit_Normal */
        printf("zdoom: the exit\n");
        G_ExitLevel();
        return true;
    case 71:    /* Teleport_NoFog */
        place(a[0], a[1], a[3]);
        return true;
    case 132:   /* Thing_Remove */
    case 127:   /* Thing_SetSpecial */
        note(J_ACTION, special, a[0], a[1], a[2], a[3], a[4], 0);
        if (special == 132) remove_things(a[0]);
        return true;
    }
    if (planes(special, a))
    {
        note(J_ACTION, special, a[0], a[1], a[2], a[3], a[4], 0);
        return true;
    }
    if (!again) printf("zdoom: action %d (%d, %d, %d) is not done\n", special, a[0], a[1], a[2]);
    return false;
}

bool Z_LineUsable(const line_t *line)
{
    zline_t z;
    return line->const_special != ZDOOM_LINE || (action_of(line, &z) && z.how & USE);
}

void Z_Line(const line_t *line, int side, mobj_t *thing, bool use)
{
    zline_t z;
    if (!P_MobjIsPlayer(thing) || (use && side) || !action_of(line, &z) || !(z.how & (use ? USE : CROSS)) || !may(z.lock)) return;
    who = thing;
    if (act(z.special, z.arg, line) && !(z.how & REPEAT)) note(J_USED, 0, _g->gamemap, line->tag, 0, 0, 0, 0);
}

/* A thing that was killed or picked up. */
void Z_ThingTaken(mobj_t *mo)
{
    if (!all) return;
    const int tid = tid_of(mo);
    for (int i = 0; tid && i < all->counts; i++)
        if (counts[i].tid == tid && taken[i] < counts[i].count) taken[i]++;
    if (mo->map_thing > ZDOOM_SPAWNED) journal[mo->map_thing - ZDOOM_SPAWNED - 1].special = 1;
    const zthing_t *t = record(mo);
    if (!t || !t->special) return;
    int special = t->special;
    short arg[5];
    memcpy(arg, t->arg, sizeof arg);
    for (int i = 0; tid && i < written; i++)
        if (journal[i].kind == J_ACTION && journal[i].special == 127 && journal[i].arg[0] == tid)
        {
            special = journal[i].arg[1];
            memcpy(arg, journal[i].arg + 2, 3 * sizeof *arg);
        }
    who = _g->player.mo;
    act(special, arg, NULL);
}

/* A key of the map's own. True if it was one. */
bool Z_ItemTouched(mobj_t *mo)
{
    const zthing_t *t = record(mo);
    if (!t || !t->item) return false;
    items |= 1u << (t->item - 1);
    for (const char *s = (const char *)(counts + all->counts), *end = s + all->said; s < end; s += strlen(s) + 1)
        if (*s == t->item) _g->player.message = s + 1;
    printf("zdoom: item %d\n", t->item);
    S_StartSound(_g->player.mo, sfx_itemup);
    _g->player.bonuscount += 6;
    Z_ThingTaken(mo);
    P_RemoveMobj(mo);
    return true;
}

/* ---- the scripts */

typedef struct { short number; unsigned short wait; unsigned int at, start; int var[4]; } script_t;
#define SCRIPTS 24
static script_t running[SCRIPTS];
static int stack[40], map_var[4], world_array[4];
static const unsigned char *strings, *names;
static const struct { short number; unsigned char type, args; unsigned int at; } *pointers;
static int scripts;

static unsigned int word(const unsigned char *p) { return p[0] | p[1] << 8 | p[2] << 16 | (unsigned int)p[3] << 24; }

static const char *string(int n)
{
    return strings && n >= 0 && n < (int)word(strings + 4) ? (const char *)strings + word(strings + 12 + 4 * n) : "";
}

static void find_scripts(void)
{
    const unsigned int directory = word(code + 4);
    strings = names = NULL;
    scripts = 0;
    for (unsigned int p = word(code + directory - 8); p < directory - 8; p += 8 + word(code + p + 4))
        if (!memcmp(code + p, "SPTR", 4)) pointers = (const void *)(code + p + 8), scripts = word(code + p + 4) / 8;
        else if (!memcmp(code + p, "STRL", 4)) strings = code + p + 8;
        else if (!memcmp(code + p, "SNAM", 4)) names = code + p + 8;
}

static void start_script(int number, int a, int b, int c)
{
    for (int i = 0; i < SCRIPTS; i++)
        if (running[i].start && running[i].number == number) return;    /* one of each */
    for (int i = 0; i < scripts; i++)
        if (pointers[i].number == number)
            for (int k = 0; k < SCRIPTS; k++)
                if (!running[k].start)
                {
                    running[k] = (script_t){ number, 0, pointers[i].at, pointers[i].at, { a, b, c } };
                    printf("zdoom: script %d\n", number);
                    return;
                }
    printf("zdoom: script %d cannot start\n", number);
}

static void give(const char *name, int amount)
{
    player_t *p = &_g->player;
    if (!strcasecmp(name, "Soulsphere"))
    {
        p->health = p->health + 100 > 200 ? 200 : p->health + 100;
        p->mo->health = p->health;
    }
    else if (!strcasecmp(name, "GreenArmor") && p->armorpoints < 100) p->armortype = 1, p->armorpoints = 100;
    else if (!strcasecmp(name, "BlueArmor") && p->armorpoints < 200) p->armortype = 2, p->armorpoints = 200;
    else return;
    p->bonuscount += 6;
}

/* The scripts say which side (0 the front) and which part of it (0 top, 1 middle, 2 bottom). Only the front has a copy that can change. */
static void line_texture(int id, int side, int part, int name)
{
    for (int i = 0; i < _g->numlines; i++)
    {
        const line_t *l = &_g->lines[i];
        if (l->const_special != ZDOOM_LINE || lines[(unsigned short)l->tag - 1].id != id || l->sidenum[side] == NO_INDEX) continue;
        if (l->sidenum[side] >= _g->nummutablesides)
        {
            if (!again) printf("zdoom: side %d of line %d cannot change\n", side, id);
            continue;
        }
        side_t *s = &_g->mutablesides[l->sidenum[side]];
        const int t = !strcmp(string(name), "-") ? 0 : R_CheckTextureNumForName(string(name));
        if (t < 0)
        {
            if (!again) printf("zdoom: no wall %s here\n", string(name));
            continue;
        }
        *(part == 0 ? &s->toptexture : part == 1 ? &s->midtexture : &s->bottomtexture) = t;
    }
}

static void plane_flat(int id, int name, int ceiling)
{
    const int lump = W_CheckNumForName(string(name));
    if (lump < 0) return;
    const int flat = R_FlatNumForName(string(name));
    for (int i = 0; i < _g->numsectors; i++)
        if (numbered(&_g->sectors[i], id)) *(ceiling ? &_g->sectors[i].ceilingpic : &_g->sectors[i].floorpic) = flat;
}

static int count_things(int tid)
{
    for (int i = 0; i < all->counts; i++)
        if (counts[i].tid == tid) return counts[i].count - taken[i];
    return 0;
}

static const char *script_name(int number)
{
    return names && -number <= (int)word(names) ? (const char *)names + word(names - 4 * number) : "";
}

static void empty_hands(void)
{
    player_t *p = &_g->player;
    items = 0;
    memset(p->cards, 0, sizeof p->cards);
    memset(p->ammo, 0, sizeof p->ammo);
    for (int i = 0; i < NUMWEAPONS; i++) p->weaponowned[i] = i == wp_fist;
    p->armorpoints = p->armortype = 0;
    p->pendingweapon = wp_fist;
}

/* The instructions, by the names and numbers of ZDoom (p_acs.h). */
enum
{
    P_NOP = 0, P_TERMINATE = 1, P_PUSHNUMBER = 3, P_LSPEC1 = 4, P_LSPEC2 = 5, P_LSPEC3 = 6, P_LSPEC4 = 7, P_LSPEC5 = 8, P_MULTIPLY = 16, P_EQ = 19, P_LT = 21,
    P_GT = 22, P_LE = 23, P_GE = 24, P_ASSIGNSCRIPTVAR = 25, P_ASSIGNMAPVAR = 26, P_PUSHSCRIPTVAR = 28, P_PUSHMAPVAR = 29, P_ADDMAPVAR = 32, P_SUBMAPVAR = 35,
    P_GOTO = 52, P_DROP = 54, P_DELAY = 55, P_RANDOM = 57, P_THINGCOUNT = 59, P_CHANGEFLOOR = 65, P_CHANGECEILING = 67, P_RESTART = 69, P_ORBITWISE = 73,
    P_IFNOTGOTO = 79, P_GAMESKILL = 92, P_SETLINETEXTURE = 97, P_SETLINESPECIAL = 99, P_CLEARINVENTORY = 142, P_GIVEINVENTORY = 143, P_TAKEINVENTORY = 145,
    P_SETMUSIC = 153, P_PUSHBYTE = 167, P_PUSHBYTES = 175, P_PUSH2BYTES = 176, P_PUSH3BYTES = 177, P_PUSH4BYTES = 178, P_PUSH5BYTES = 179, P_FADETO = 190,
    P_PUSHWORLDARRAY = 226, P_INCWORLDARRAY = 233, P_SETACTORPROPERTY = 245, P_CASEGOTOSORTED = 256, P_SETCAMERATOTEXTURE = 269, P_SPAWNSPOTFACING = 289,
    P_SECTORDAMAGE = 328, P_CALLFUNC = 351,
};

static void run(script_t *s)
{
    int sp = 0;
#define TOP(n) stack[sp - (n)]
    for (int steps = 0; steps < 2000; steps++)
    {
        int op = code[s->at++];
        if (sp > 32 || sp < 0) { printf("zdoom: script %d is lost at %u\n", s->number, s->at); s->start = 0; return; }
        if (op >= 240) op = 240 + ((op - 240) << 8) + code[s->at++];
        switch (op)
        {
        case P_NOP: break;
        case P_TERMINATE: s->start = 0; return;
        case P_PUSHNUMBER: stack[sp++] = word(code + s->at); s->at += 4; break;
        case P_LSPEC1: case P_LSPEC2: case P_LSPEC3: case P_LSPEC4: case P_LSPEC5:
        {
            const int n = op - P_LSPEC1 + 1, special = code[s->at++];
            short a[5] = { 0 };
            for (int i = 0; i < n; i++) a[i] = TOP(n - i);
            sp -= n;
            act(special, a, NULL);
            break;
        }
        case P_MULTIPLY: TOP(2) = TOP(2) * TOP(1); sp--; break;
        case P_EQ: TOP(2) = TOP(2) == TOP(1); sp--; break;
        case P_LT: TOP(2) = TOP(2) < TOP(1); sp--; break;
        case P_GT: TOP(2) = TOP(2) > TOP(1); sp--; break;
        case P_LE: TOP(2) = TOP(2) <= TOP(1); sp--; break;
        case P_GE: TOP(2) = TOP(2) >= TOP(1); sp--; break;
        case P_ASSIGNSCRIPTVAR: s->var[code[s->at++] & 3] = TOP(1); sp--; break;
        case P_ASSIGNMAPVAR: map_var[code[s->at++] & 3] = TOP(1); sp--; break;
        case P_PUSHSCRIPTVAR: stack[sp++] = s->var[code[s->at++] & 3]; break;
        case P_PUSHMAPVAR: stack[sp++] = map_var[code[s->at++] & 3]; break;
        case P_ADDMAPVAR: map_var[code[s->at++] & 3] += TOP(1); sp--; break;
        case P_SUBMAPVAR: map_var[code[s->at++] & 3] -= TOP(1); sp--; break;
        case P_GOTO: s->at = word(code + s->at); break;
        case P_DROP: sp--; break;
        case P_DELAY: s->wait = TOP(1) < 1 ? 1 : TOP(1); return;
        case P_RANDOM: TOP(2) = TOP(2) + P_Random() % (TOP(1) - TOP(2) + 1); sp--; break;
        case P_THINGCOUNT: TOP(2) = count_things(TOP(1)); sp--; break;
        case P_CHANGEFLOOR: case P_CHANGECEILING:
            plane_flat(TOP(2), TOP(1), op == P_CHANGECEILING);
            note(J_FLAT, op == P_CHANGECEILING, TOP(2), TOP(1), 0, 0, 0, 0);
            sp -= 2;
            break;
        case P_RESTART: s->at = s->start; break;
        case P_ORBITWISE: TOP(2) |= TOP(1); sp--; break;
        case P_IFNOTGOTO: if (!stack[--sp]) s->at = word(code + s->at); else s->at += 4; break;
        case P_GAMESKILL: stack[sp++] = _g->gameskill; break;
        case P_SECTORDAMAGE: sp -= 5; break;
        case P_SETLINETEXTURE:
            line_texture(TOP(4), TOP(3), TOP(2), TOP(1));
            note(J_TEXTURE, 0, TOP(4), TOP(3), TOP(2), TOP(1), 0, 0);
            sp -= 4;
            break;
        case P_SETLINESPECIAL:
            note(J_SPECIAL, TOP(6), TOP(7), TOP(5), TOP(4), TOP(3), TOP(2), TOP(1));
            sp -= 7;
            break;
        case P_PUSHBYTE: stack[sp++] = code[s->at++]; break;
        case P_PUSH2BYTES: case P_PUSH3BYTES: case P_PUSH4BYTES: case P_PUSH5BYTES: case P_PUSHBYTES:
            for (int n = op == P_PUSHBYTES ? code[s->at++] : op - P_PUSH2BYTES + 2; n; n--) stack[sp++] = code[s->at++];
            break;
        case P_SPAWNSPOTFACING:
        {
            entry_t *e = note(J_SPAWN, 0, TOP(3), TOP(2), TOP(1), 0, 0, 0);
            if (e) spawn(e - journal);
            sp -= 2;
            break;
        }
        case P_SETMUSIC: printf("zdoom: music %s\n", string(TOP(3))); sp -= 3; break;
        case P_CALLFUNC:
        {
            const int n = code[s->at], f = code[s->at + 1] | code[s->at + 2] << 8;
            s->at += 3;
            if (f == 41)                /* ACS_NamedTerminate */
                for (int i = 0; i < SCRIPTS; i++)
                    if (running[i].start && running[i].number < 0 && !strcasecmp(script_name(running[i].number), string(TOP(n)))) running[i].start = 0;
            sp -= n - 1;
            TOP(1) = 0;
            break;
        }
        case P_GIVEINVENTORY: give(string(TOP(2)), TOP(1)); sp -= 2; break;
        case P_TAKEINVENTORY: sp -= 2; break;
        case P_CLEARINVENTORY: empty_hands(); break;
        case P_FADETO: sp -= 5; break;
        case P_SETACTORPROPERTY: case P_SETCAMERATOTEXTURE: sp -= 3; break;
        case P_CASEGOTOSORTED:
        {
            s->at = (s->at + 3) & ~3;
            const int n = word(code + s->at);
            s->at += 4;
            int i = 0;
            while (i < n && (int)word(code + s->at + 8 * i) != TOP(1)) i++;
            if (i < n) s->at = word(code + s->at + 8 * i + 4), sp--;
            else s->at += 8 * n;
            break;
        }
        case P_PUSHWORLDARRAY: s->at++; TOP(1) = world_array[TOP(1) & 3]; break;
        case P_INCWORLDARRAY: s->at++; world_array[TOP(1) & 3]++; sp--; break;
        default:
            printf("zdoom: script %d has instruction %d at %u\n", s->number, op, s->at);
            s->start = 0;
            return;
        }
    }
    s->wait = 1;    /* it does not end: the rest of the game goes on */
}
#undef TOP

/* ---- the game */

static struct { unsigned short sector, thing; } watch[96];      /* the sectors that do something to who enters or lands */
static int watched, stood, landed;

void Z_NewGame(void)
{
    written = 0;
    items = 0;
    memset(taken, 0, sizeof taken);
    memset(running, 0, sizeof running);
    memset(world_array, 0, sizeof world_array);
    map_var[0] = FRACUNIT;
    here = NULL;
    all = NULL;
    const int g = W_CheckNumForName("ZGLOBAL"), b = W_CheckNumForName("BEHAVIOR");
    if (g < 0 || b < 0 || !W_LumpLength(b)) return;
    all = W_CacheLumpNum(g);
    locks = (const zlock_t *)(all + 1);
    spots = (const zspot_t *)(locks + all->locks);
    counts = (const zcount_t *)(spots + all->spots);
    code = W_CacheLumpNum(b);
    find_scripts();
    if (_g->gamemap == LAST_MAP) return;    /* they are for the other map */
    for (int i = 0; i < scripts; i++)
        if (pointers[i].type == 1) start_script(pointers[i].number, 0, 0, 0);       /* OPEN */
}

/* The map is loaded, without its things: what has changed in it. */
void Z_MapLoaded(void)
{
    char name[9];
    snprintf(name, sizeof name, "ZMAP%d", _g->gamemap);
    const int lump = W_CheckNumForName(name);
    here = NULL;
    if (!all || lump < 0) return;
    here = W_CacheLumpNum(lump);
    lines = (const zline_t *)(here + 1);
    things = (const zthing_t *)(lines + here->lines);
    aliases = (const zalias_t *)(things + here->things);
    again = true;
    for (int i = 0; i < written; i++)
    {
        const entry_t *e = &journal[i];
        if (e->kind == J_ACTION && e->special != 132 && e->special != 127) planes(e->special, e->arg);
        else if (e->kind == J_TEXTURE) line_texture(e->arg[0], e->arg[1], e->arg[2], e->arg[3]);
        else if (e->kind == J_FLAT) plane_flat(e->arg[0], e->arg[1], e->special);
    }
    again = false;
}

/* Its things are there too. */
void Z_ThingsLoaded(void)
{
    extern const mapthing_t *p_map_things;
    watched = 0;
    if (!here) return;
    again = true;
    for (int i = 0; i < written; i++)
        if (journal[i].kind == J_ACTION && journal[i].special == 132)
        {
            for (int k = 0; k < _g->numsectors; k++)
                for (mobj_t *m = _g->sectors[k].thinglist, *next; m; m = next)
                {
                    next = m->snext;
                    if (m != _g->player.mo && tid_of(m) == journal[i].arg[0]) P_RemoveMobj(m);
                }
        }
        else if (journal[i].kind == J_SPAWN) spawn(i);
    again = false;
    for (int i = 0; i < here->things; i++)
    {
        const mapthing_t *t = &p_map_things[things[i].index];
        if ((t->type == ENTERS || t->type == LANDS) && watched < (int)(sizeof watch / sizeof *watch))
        {
            watch[watched].sector = R_PointInSector(t->x << FRACBITS, t->y << FRACBITS) - _g->sectors;
            watch[watched++].thing = i;
        }
    }
    for (int k = 0; k < _g->numsectors; k++)        /* the map's own keys can be picked up, whatever thing of the engine shows them */
        for (mobj_t *m = _g->sectors[k].thinglist; m; m = m->snext)
        {
            const zthing_t *t = record(m);
            if (t && t->item) m->flags = (m->flags & ~(MF_SOLID | MF_SHOOTABLE)) | MF_SPECIAL;
        }
    stood = landed = -1;
    printf("zdoom: map %d, %d lines, %d things and %d sectors with an action, %d changes so far\n", _g->gamemap, here->lines, here->things, watched, written);
}

void Z_Ticker(void)
{
    extern const mapthing_t *p_map_things;
    if (!all) return;
    for (int i = 0; i < SCRIPTS; i++)
        if (running[i].start && (!running[i].wait || !--running[i].wait)) run(&running[i]);
    mobj_t *mo = _g->player.mo;
    if (!here || !mo || _g->player.playerstate != PST_LIVE) return;
    const int now = mo->sector - _g->sectors, before = stood, floor = mo->z <= mo->sector->floorheight ? now : -1;     /* over a gap: on no floor */
    const bool enters = now != before, lands = floor >= 0 && floor != landed;
    if (!enters && !lands) return;
    stood = now;
    if (lands) landed = floor;
    if (before < 0)         /* has just arrived: that is no way in */
    {
        landed = now;
        return;
    }
    for (int i = 0; i < watched; i++)
    {
        const zthing_t *t = &things[watch[i].thing];
        if (watch[i].sector != now || !(p_map_things[t->index].type == ENTERS ? enters : lands)) continue;
        who = mo;
        act(t->special, t->arg, NULL);
        if (_g->gameaction != ga_nothing) return;
    }
}
