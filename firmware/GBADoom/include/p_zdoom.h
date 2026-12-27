#ifndef P_ZDOOM_H
#define P_ZDOOM_H
/* The actions, keys and scripts of a ZDoom map (p_zdoom.c). */
#include "doomdef.h"
#include "r_defs.h"

#define ZDOOM_LINE      309         /* the type of a line whose action is in ZMAPn; its tag is the number of the record, from 1 */
#define ZDOOM_SPAWNED   0x4000      /* mobj_t.map_thing of what a script put there: this, and 1 more than its place in the journal */

void Z_NewGame(void);
void Z_MapLoaded(void);
void Z_ThingsLoaded(void);
void Z_Ticker(void);
void Z_Line(const line_t *line, int side, mobj_t *thing, bool use);
bool Z_LineUsable(const line_t *line);
void Z_ThingTaken(mobj_t *mo);
bool Z_ItemTouched(mobj_t *mo);
#endif
