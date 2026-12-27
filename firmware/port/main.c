/*
 * Entry point. What starts the camera and drives it is the Rust library behind platform.h: it has set up the clock, the caches, the watchdog and the
 * memory by the time main() runs. This reads the game data and hands over to GBADoom's own main, which i_main.c renames to
 * doom_main at build time.
 */
#include <stdio.h>

#include <platform.h>

#include "plat.h"

extern int doom_main(int argc, const char *const *argv);

/* printf goes to the log, which the computer reads over USB. */
static int put(char c, FILE *file)
{
    (void)file;
    platform_log(&c, 1);
    return (unsigned char)c;
}
static FILE out = FDEV_SETUP_STREAM(put, NULL, NULL, _FDEV_SETUP_WRITE);
FILE *const stdout = &out;
FILE *const stderr = &out;

/* The C library's exit() ends here. */
void _exit(int code)
{
    (void)code;
    platform_exit();
}

int main(void)
{
    const int faster = platform_faster();       /* the library sets the clock back on every way out */
    platform_start();
    if (!faster) printf("the CPU stays at 144 MHz\n");
    printf("DOOM for the %s, build %s\n", BOARD_NAME, platform_build_id());
    plat_display_clear();
    plat_input_init();
    plat_load_wad();
    plat_load_saves();
    plat_display_clear();
    return doom_main(0, 0);
}
