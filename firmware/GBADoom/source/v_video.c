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
 *  Gamma correction LUT stuff.
 *  Color range translation support
 *  Functions to draw patches (by post) directly to screen.
 *  Functions to blit a block to the screen.
 *
 *-----------------------------------------------------------------------------
 */

#include "doomdef.h"
#include "w_wad.h"   /* needed for color translation lump lookup */
#include "v_video.h"
#include "i_video.h"
#include "lprintf.h"

#include "global_data.h"
#include "gba_functions.h"
#include "doom_iwad.h"

/*
 * V_DrawBackground tiles a 64x64 patch over the entire screen, providing the
 * background for the Help and Setup screens, and plot text betwen levels.
 * cphipps - used to have M_DrawBackground, but that was used the framebuffer
 * directly, so this is my code from the equivalent function in f_finale.c
 */
void V_DrawBackground(const char* flatname)
{
    /* erase the entire screen to a tiled background */
    const byte *src;
    int         lump;

    unsigned short *dest = _g->screens[0].data;

    // killough 4/17/98:
    src = W_CacheLumpNum(lump = _g->firstflat + R_FlatNumForName(flatname));

    for(unsigned int y = 0; y < SCREENHEIGHT; y++)
    {
        for(unsigned int x = 0; x < SCREENWIDTH*2; x+=64)
        {
            unsigned short* d = &dest[ ScreenYToOffset(y) + (x >> 1)];
            const byte* s = &src[((y&63) * 64) + (x&63)];

            unsigned int len = 64;

            if( (SCREENWIDTH*2-x) < 64)
                len = SCREENWIDTH*2-x;

            BlockCopy(d, s, len);
        }
    }
}



int v_top;

/* Changed for the JT5295 port: a dot of the patch is a dot of the picture. What falls outside of the picture is left out. */
void V_DrawPatch(int x, int y, int scrn, const patch_t* patch)
{
    y += v_top - patch->topoffset;
    x -= patch->leftoffset;

    byte* topleft = (byte*)_g->screens[scrn].data;

    const int first = x < 0 ? -x : 0;
    const int last = x + patch->width > SCREENWIDTH * 2 ? SCREENWIDTH * 2 - x : patch->width;

    for (int col = first; col < last; col++)
    {
        const column_t* column = (const column_t *)((const byte*)patch + patch->columnofs[col]);

        // step through the posts in a column
        while (column->topdelta != 0xff)
        {
            const byte* source = (const byte*)column + 3;
            int top = y + column->topdelta;
            int bottom = top + column->length;

            if (top < 0)
            {
                source -= top;
                top = 0;
            }
            if (bottom > SCREENHEIGHT)
                bottom = SCREENHEIGHT;

            byte* dest = topleft + top * (SCREENPITCH * 2) + x + col;

            for (; top < bottom; top++, dest += SCREENPITCH * 2)
                *dest = *source++;

            column = (const column_t *)((const byte *)column + column->length + 4 );
        }
    }
}


// CPhipps - some simple, useful wrappers for that function, for drawing patches from wads

// CPhipps - GNU C only suppresses generating a copy of a function if it is
// static inline; other compilers have different behaviour.
// This inline is _only_ for the function below

void V_DrawNumPatch(int x, int y, int scrn, int lump)
{
    V_DrawPatch(x, y, scrn, W_CacheLumpNum(lump));
}

/* The rows above and below a centred screen. */
void V_ClearBands(void)
{
    const int from = V_TOP_CENTRED + 200;

    V_FillRect(0, 0, SCREENWIDTH * 2, V_TOP_CENTRED, 0);
    V_FillRect(0, from, SCREENWIDTH * 2, SCREENHEIGHT - from, 0);
}

/* Changed for the JT5295 port: full-screen pictures are Doom's own patches of 320 x 200 (tools/pack_upstream.py), not GbaWadUtil's 240 x 160.
 * The rows above and below are black. */
void V_DrawRawPage(int lump)
{
    V_ClearBands();
    V_DrawNumPatch(0, 0, 0, lump);
}

//
// V_SetPalette
//
// CPhipps - New function to set the palette to palette number pal.
// Calls I_SetPalette with a palette of the current gamma level's GBAPAL

void V_SetPalette(int pal)
{
    I_SetPalette(pal);
}

//Select the GBAPAL palettes for a gamma level (Doom's gammatable,
//applied by GbaWadUtil).
void V_SetPalLump(int index)
{
    if(index < 0)
        index = 0;
    else if(index > GBAPAL_GAMMA_LEVELS-1)
        index = GBAPAL_GAMMA_LEVELS-1;

    const unsigned short* gbapal = (const unsigned short*)W_CacheLumpName("GBAPAL");

    _g->pallete_lump = gbapal + index * GBAPAL_PALETTES * GBAPAL_COLOURS;
}

//
// V_FillRect
//
// CPhipps - New function to fill a rectangle with a given colour
void V_FillRect(int x, int y, int width, int height, byte colour)
{
    byte* fb = (byte*)_g->screens[0].data;

    byte* dest = &fb[(ScreenYToOffset(y) << 1) + x];

    while (height--)
    {
        BlockSet(dest, colour, width);
        dest += (SCREENPITCH << 1);
    }
}

static inline void V_PlotPixel(byte* p, unsigned int color)
{
    *p = color;     /* Changed for the JT5295 port: its memory takes single bytes. */
}

//
// V_DrawLine()
//
// Draw a line in the frame buffer.
// Bresenham, stepping a pointer, with one loop for lines that are mostly
// horizontal and one for mostly vertical. Draws the same pixels as the
// general form (err = dx - dy, step x if 2err >= -dy, y if 2err <= dx),
// in which the major axis steps every pixel.
//
// Passed the frame coordinates of line, and the color to be drawn
// Returns nothing
//
void V_DrawLine(fline_t* fl, int color)
{
    const int dx = D_abs(fl->b.x - fl->a.x);
    const int dy = D_abs(fl->b.y - fl->a.y);

    const int sx = fl->a.x < fl->b.x ? 1 : -1;
    const int sy = fl->a.y < fl->b.y ? (SCREENPITCH*2) : -(SCREENPITCH*2);

    byte* p = (byte*)_g->screens[0].data + (ScreenYToOffset(fl->a.y) << 1) + fl->a.x;

    int err = dx - dy;

    color &= 0xff;

    if (dx >= dy)
    {
        // Two pixels in one halfword on the same row are one write with no
        // read: the first of a pair is even going right, odd going left.
        const unsigned int pair = color | (color << 8);
        const uintptr_t first = sx < 0;

        int n = dx;

        for (;;)
        {
            int e2 = 2*err;

            if (n && e2 > dx && ((uintptr_t)p & 1) == first)
            {
                *(volatile unsigned short*)((uintptr_t)p & ~1) = pair;

                p += sx;
                err -= dy;
                n--;

                e2 = 2*err;
            }
            else
                V_PlotPixel(p, color);

            if (!n)
                break;

            p += sx;
            err -= dy;
            n--;

            if (e2 <= dx)
            {
                err += dx;
                p += sy;
            }
        }
    }
    else
    {
        int n = dy;

        for (;;)
        {
            V_PlotPixel(p, color);

            if (!n)
                break;

            const int e2 = 2*err;

            p += sy;
            err += dx;
            n--;

            if (e2 >= -dy)
            {
                err -= dy;
                p += sx;
            }
        }
    }
}
