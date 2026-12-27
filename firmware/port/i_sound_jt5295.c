/*
 * i_sound_jt5295.c - software mixer and DOOM's sound hooks.
 *
 * This replaces GBADoom's i_audio.c, which is entirely inside #ifdef GBA and calls Maxmod. The mixer is the classic
 * DOOM one: eight channels, nearest-neighbour resampling, summed into signed 16-bit mono.
 *
 * Output: the platform library's gapless DAC streaming (platform_speaker_*). Two blocks of MIX_BLOCK samples are
 * kept in flight: one playing, one queued. plat_audio_poll() is called by the library's service, so from plat_poll() (about every millisecond while the
 * engine is in its tic loop, and once per frame otherwise) and refills whichever block just finished. A block lasts
 * MIX_BLOCK / 16000 s = 64 ms, which is also the longest the engine may go without polling before the DAC runs dry
 * (it is then started again, and that is counted; the stats line prints it).
 *
 * The speaker's own level is that of the camera's settings, which the platform library reads when the card is mounted. The two levels of the game's
 * sound menu apply here, in the mixer.
 *
 * Sample data is not copied: DOOM's DS* lumps are read straight out of the WAD in RAM. The game data has the sounds
 * at the rate of the converted file (tools/pack_upstream.py), mixed here at 16 kHz.
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>

#include <platform.h>

#include "doomtype.h"
#include "sounds.h"
#include "i_sound.h"
#include "w_wad.h"
#include "lprintf.h"

#include "plat.h"
#include "music_fm.h"
#include "music_data.inc"

const int snd_samplerate = 16000;

#define MIX_RATE       16000u
#define MIX_BLOCK      1024u                       /* samples per DMA block: 64 ms */
#define NUM_CHANNELS   MAX_CHANNELS

typedef struct {
    const uint8_t *data;      /* signed 8-bit PCM inside the WAD (GbaWadUtil) */
    uint32_t       len;       /* samples */
    uint32_t       pos;       /* 16.16 */
    uint32_t       step;      /* 16.16 increment per output sample */
    int            vol;       /* 0..127 as DOOM hands it over */
    int            active;
} chan_t;

static chan_t   chans[NUM_CHANNELS];
static int      sound_ready;
static int16_t  mixbuf[2][MIX_BLOCK] DOOM_BUFFER;
static unsigned next_block;
static int      lump_cache[NUMSFX];
static int32_t  musbuf[MIX_BLOCK] DOOM_BUFFER;   /* the music of one block, summed with the effects in mix_block() */

/* A DOOM sound lump: 8-byte header, then unsigned 8-bit PCM.
 *   +0 u16 format (3)   +2 u16 sample rate   +4 u32 sample count */
static int lump_of(int sfxid)
{
    if (lump_cache[sfxid] != -2) return lump_cache[sfxid];

    char name[9];
    const char *n = S_sfx[sfxid].name;
    int lump = -1;
    if (n) {
        name[0] = 'D'; name[1] = 'S';
        unsigned i = 0;
        for (; i < 6 && n[i]; i++) {
            char c = n[i];
            if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
            name[2 + i] = c;
        }
        name[2 + i] = 0;
        lump = W_CheckNumForName(name);
    }
    lump_cache[sfxid] = lump;
    return lump;
}

void plat_sound_stop(void)
{
    for (unsigned i = 0; i < NUM_CHANNELS; i++) chans[i].active = 0;
}

int I_StartSound(int id, int channel, int vol, int sep)
{
    (void)sep;                                 /* mono, no panning */
    if (!sound_ready) return -1;
    if (channel < 0 || channel >= NUM_CHANNELS) return -1;
    if (id <= 0 || id >= NUMSFX) return -1;

    const int lump = lump_of(id);
    if (lump < 0) return -1;

    const int32_t avail = W_LumpLength(lump) - 8;
    if (avail <= 0) return -1;                 /* not in this map */
    const uint8_t *p = (const uint8_t *)W_CacheLumpNum(lump);
    if (!p) return -1;

    const unsigned rate = (unsigned)p[2] | ((unsigned)p[3] << 8);
    uint32_t count = (uint32_t)p[4] | ((uint32_t)p[5] << 8) | ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
    if (!rate) return -1;
    if (count > (uint32_t)avail) count = (uint32_t)avail;

    chan_t *c = &chans[channel];
    c->active = 0;                             /* stop before rewriting the fields */
    c->data = p + 8;
    c->len  = count;
    c->pos  = 0;
    c->step = (rate << 16) / MIX_RATE;
    c->vol  = vol;
    c->active = 1;
    return channel;
}

int I_SoundIsPlaying(int channel)
{
    return channel >= 0 && channel < NUM_CHANNELS && chans[channel].active;
}

unsigned plat_audio_blocks;
static void mix_block(int16_t *dst)
{
    plat_audio_blocks++;
    int any = mus_playing();
    for (unsigned ch = 0; ch < NUM_CHANNELS; ch++) any |= chans[ch].active;
    if (!any) { memset(dst, 0, MIX_BLOCK * sizeof(int16_t)); return; }
    memset(musbuf, 0, sizeof musbuf);
    mus_render(musbuf, MIX_BLOCK);

    for (unsigned i = 0; i < MIX_BLOCK; i++) {
        int32_t acc = musbuf[i];
        for (unsigned ch = 0; ch < NUM_CHANNELS; ch++) {
            chan_t *c = &chans[ch];
            if (!c->active) continue;
            const uint32_t idx = c->pos >> 16;
            if (idx >= c->len) { c->active = 0; continue; }
            acc += (int32_t)(int8_t)c->data[idx] * c->vol * 2;
            c->pos += c->step;
        }
        if (acc > 32767) acc = 32767;
        if (acc < -32768) acc = -32768;
        dst[i] = (int16_t)acc;
    }
}

static unsigned underruns, started;
unsigned plat_audio_underruns(void) { return underruns; }

static void plat_audio_poll(void)
{
    if (!platform_speaker_playing()) {
        /* start, or restart after the DAC ran dry */
        mix_block(mixbuf[0]);
        if (platform_speaker_play(mixbuf[0], MIX_BLOCK, MIX_RATE)) {
            next_block = 1;
            underruns += started;
            started = 1;
        }
        return;
    }
    if (platform_speaker_ready()) {
        mix_block(mixbuf[next_block]);
        if (platform_speaker_queue(mixbuf[next_block], MIX_BLOCK)) next_block ^= 1u;
    }
}

void I_InitSound(void)
{
    for (unsigned i = 0; i < NUM_CHANNELS; i++) chans[i].active = 0;
    for (unsigned i = 0; i < NUMSFX; i++) lump_cache[i] = -2;
    if (!platform_speaker_start()) { lprintf("I_InitSound: audio init failed, sound off"); return; }
    mus_init(genmidi_instruments);
    sound_ready = 1;
    platform_on_service(plat_audio_poll);
    lprintf("I_InitSound: DAC ready, %u Hz mono", MIX_RATE);
}

/* Music: the scores are lumps of the game data, played by a small FM synthesizer (music_fm.c) with the GENMIDI instruments (music_data.inc, from the
 * shareware IWAD) and summed with the effects in mix_block(). A map's score goes away with the map: P_SetupLevel stops it before. */
void I_PlaySong(int handle, int looping)
{
    char name[9] = "D_E1M0";
    if (handle >= mus_e1m1 && handle <= mus_e1m9) name[5] = (char)('1' + handle - mus_e1m1);
    else if (handle == mus_inter) strcpy(name, "D_INTER");
    else if (handle == mus_victor) strcpy(name, "D_VICTOR");
    else if (handle == mus_intro || handle == mus_introa) strcpy(name, "D_INTROA");
    else { mus_stop(); return; }
    const int lump = W_CheckNumForName(name);
    if (lump < 0 || W_LumpLength(lump) <= 0) { printf("no music %s\n", name); mus_stop(); return; }
    mus_play(W_CacheLumpNum(lump), (unsigned)W_LumpLength(lump), looping);
}
void I_PauseSong(int handle)             { (void)handle; mus_pause(1); }
void I_ResumeSong(int handle)            { (void)handle; mus_pause(0); }
void I_StopSong(int handle)              { (void)handle; mus_stop(); }
void I_SetMusicVolume(int volume)        { mus_volume(volume); }
