/* Emacs style mode select   -*- C++ -*-
 *-----------------------------------------------------------------------------
 *
 *
 *  PrBoom: a Doom port merged with LxDoom and LSDLDoom
 *  based on BOOM, a modified and improved DOOM engine
 *  Copyright (C) 1999 by
 *  id Software, Chi Hoang, Lee Killough, Jim Flynn, Rand Phares, Ty Halderman
 *  Copyright (C) 1999-2000 by
 *  Jess Haas, Nicolas Kalkhof, Colin Phipps, Florian Schulze
 *  Copyright 2005, 2006 by
 *  Florian Schulze, Colin Phipps, Neil Stevens, Andrey Budko
 *
 *  This program is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU General Public License
 *  as published by the Free Software Foundation; either version 2
 *  of the License, or (at your option) any later version.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program; if not, write to the Free Software
 *  Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 *  02111-1307, USA.
 *
 * DESCRIPTION:
 *      Mission begin melt/wipe screen special effect.
 *
 *-----------------------------------------------------------------------------
 */

//Most of this code is backported from https://github.com/next-hack/nRF52840Doom


#ifdef HAVE_CONFIG_H
#include "config.h"
#endif

#include "doomdef.h"

#include "m_random.h"
#include "f_wipe.h"
#include "i_system_e32.h"

#include "vram_spare.h"


#ifdef GBA
    #include <gba.h>
#endif

//
// SCREEN WIPE PACKAGE
//

int wipe_StartScreen(void)
{
    return 0;
}

int wipe_EndScreen(void)
{
    return 0;
}

/* Changed for the JT5295 port: the columns only move here. I_FinishMelt() puts the picture together: the new one from the engine's buffer, and the old
 * one, moved down, from what is on the screen. So the engine needs no second buffer. */
static bool wipe_doMelt(int ticks)
{
    bool done = true;

    short* const wipe_y_lookup = vram1_spare->wipe_y_lookup;

    while (ticks--)
    {
        for (int i = 0; i < SCREENWIDTH; i++)
        {
            if (wipe_y_lookup[i] < 0)
            {
                wipe_y_lookup[i]++;
                done = false;
            }
            else if (wipe_y_lookup[i] < SCREENHEIGHT)
            {
                /* cph 2001/07/29 -
                 *  The original melt rate was 8 pixels/sec, i.e. 25 frames to melt
                 *  the whole screen, so make the melt rate depend on SCREENHEIGHT
                 *  so it takes no longer in high res
                 */
                const int dy = (wipe_y_lookup[i] < 16) ? wipe_y_lookup[i] + 1 : SCREENHEIGHT / 25;

                wipe_y_lookup[i] = MIN(wipe_y_lookup[i] + dy, SCREENHEIGHT);
                done = false;
            }
        }
    }

    return !I_FinishMelt(wipe_y_lookup) || done;
}

void wipe_initMelt()
{
    short* const wipe_y_lookup = vram1_spare->wipe_y_lookup;

    // setup initial column positions (y<0 => not ready to scroll yet)
    wipe_y_lookup[0] = -(M_Random() % 16);
    for (int i = 1; i < SCREENWIDTH; i++)
    {
        int r = (M_Random() % 3) - 1;

        wipe_y_lookup[i] = wipe_y_lookup[i - 1] + r;

        if (wipe_y_lookup[i] > 0)
            wipe_y_lookup[i] = 0;
        else if (wipe_y_lookup[i] == -16)
            wipe_y_lookup[i] = -15;
    }

    I_StartMelt();
}


int wipe_ScreenWipe(int ticks)
{
    // do a piece of wipe-in
    return wipe_doMelt(ticks);
}
