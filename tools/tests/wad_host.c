/*
 * wad_host.c - port/wad.c on a computer, with a file in place of the memory card. `make check` in firmware/ builds and runs it.
 *
 *   wad_host doom1.wad              loads all nine maps and prints a checksum of what the engine would get for each
 *   wad_host doom1.wad --dump DIR   writes those: DIR/0 what is always loaded, DIR/1 to 9 with a map; an ordinary WAD each
 *   wad_host doom1.wad --damage N   N times: changes some bytes of the file's contents, and loads it all. For the address sanitizer
 */
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <platform.h>

#include "doom_iwad.h"
#include "info.h"
#include "plat.h"

/* What info.c and the others refer to, and never call here. */
#define NO_ACTION(a) void A_##a(void) { abort(); }
INFO_ACTIONS(NO_ACTION)

static uint8_t *file;
static uint32_t length, position;
static jmp_buf failed;
static unsigned reads, bytes;

int platform_card_mount(void) { return 0; }
int platform_card_unmount(void) { return 0; }
int platform_file_open(const char *path) { (void)path; position = 0; return length ? 0 : PLATFORM_CARD_NOT_FOUND; }
void platform_file_close(void) {}
uint32_t platform_file_length(void) { return length; }
int platform_file_seek(uint32_t to) { if (to > length) abort(); position = to; return 0; }
int32_t platform_file_read(void *to, size_t n)
{
    if (n > length - position) n = length - position;
    memcpy(to, file + position, n);
    position += n;
    reads++;
    bytes += (unsigned)n;
    return (int32_t)n;
}
void plat_poll(void) {}
uint32_t plat_ms(void) { static uint32_t t; return t += 1000; }
void plat_display_clear(void) {}
static int quiet;
void plat_status(const char *a, const char *b, const char *c, int error)
{
    if (!error) return;
    if (!quiet) printf("on the screen: %s / %s / %s\n", a, b, c);
    longjmp(failed, 1);
}
int plat_input_wait(void) { return 0; }

struct entry { int32_t position, size; char name[8]; };

static uint32_t checksum(void)
{
    const uint32_t count = ((const uint32_t *)doom_iwad)[1];
    const struct entry *e = (const struct entry *)(doom_iwad + 16);
    uint32_t sum = 2166136261u;
    for (uint32_t i = 0; i < count; i++) {
        for (unsigned k = 0; k < 8; k++) sum = (sum ^ (uint8_t)e[i].name[k]) * 16777619u;
        for (int32_t k = 0; k < e[i].size; k++) sum = (sum ^ doom_iwad[(ptrdiff_t)e[i].position + k]) * 16777619u;
    }
    return sum;
}

static void dump(const char *folder, int map)
{
    char path[1024];
    snprintf(path, sizeof path, "%s/%d", folder, map);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    const uint32_t count = ((const uint32_t *)doom_iwad)[1];
    const struct entry *e = (const struct entry *)(doom_iwad + 16);
    uint32_t header[3] = { 0x44415749u, count, 12u }, at = 12u + 16u * count;
    fwrite(header, 12, 1, f);
    for (uint32_t i = 0; i < count; i++) {
        struct entry x = e[i];
        x.position = (int32_t)at;
        at += (uint32_t)x.size;
        fwrite(&x, 16, 1, f);
    }
    for (uint32_t i = 0; i < count; i++) fwrite(doom_iwad + (ptrdiff_t)e[i].position, 1, (size_t)e[i].size, f);
    fclose(f);
}

int main(int argc, char **argv)
{
    FILE *f = argc > 1 ? fopen(argv[1], "rb") : NULL;
    if (!f) { fprintf(stderr, "wad_host doom1.wad [--dump DIR | --damage N]\n"); return 1; }
    static uint8_t original[8u << 20];
    const uint32_t real = (uint32_t)fread(original, 1, sizeof original, f);
    fclose(f);
    length = real;
    file = malloc(real ? real : 1);
    memcpy(file, original, real);

    if (argc > 3 && !strcmp(argv[2], "--damage")) {
        unsigned refused = 0, times = (unsigned)atoi(argv[3]);
        quiet = 1;
        if (!freopen("/dev/null", "w", stdout)) return 1;
        for (unsigned n = 0; n < times; n++) {
            srandom(n);
            memcpy(file, original, real);
            /* A few bytes or some hundreds, in one place or anywhere, before the directory so that this is reached. */
            const unsigned count = 1u << random() % 11, from = (unsigned)random() % 4175796u, over = random() % 2 ? 4175796u : 4096u;
            for (unsigned k = 0; k < count; k++) file[12u + (from + (unsigned)random() % over) % (4175796u - 12u)] = random() % 3 ? (uint8_t)random() : 0xff;
            if (setjmp(failed)) { refused++; continue; }
            plat_load_wad();
            for (int map = 1; map <= 9; map++) plat_load_map(map);
        }
        fprintf(stderr, "%u damaged files: %u refused, the others loaded\n", times, refused);
        return 0;
    }
    if (setjmp(failed)) return 2;
    for (int map = 0; map <= 9; map++) {
        reads = bytes = 0;
        if (map) plat_load_map(map); else plat_load_wad();
        printf("  %08x, %u reads, %u bytes\n", checksum(), reads, bytes);
        if (argc > 3 && !strcmp(argv[2], "--dump")) dump(argv[3], map);
    }
    return 0;
}
