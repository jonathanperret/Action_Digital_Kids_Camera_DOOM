/*
 * launcher.c - the way back to the memory card launcher of the Vision Print Camera 211646, when that started DOOM.
 *
 * The launcher leaves a small part of itself, its kernel, at the end of the RAM, from 0x023f2000: DOOM is linked below it. Its first words say
 * whether it is there, intact, and where to jump; it then loads the rest of the launcher from the card again. The C version of
 * rust-sdk/apx/src/exit.rs and rust-sdk/launcher/kernel/src/record.rs in https://github.com/jonathanperret/vision-print-cam
 */
#include <stdio.h>

#include <appotech/buttons.h>
#include <appotech/soc.h>
#include <appotech/display.h>
#include <appotech/usb.h>

#include "launcher.h"

#define KERNEL 0x023f2000u
#define KERNEL_SIZE 0x6000u
#define MAGIC 0x4b434142u       /* "BACK" */

struct record { uint32_t magic, checksum, end, back; };

extern uint32_t apx_storage_prepare_bootrom(void);
extern void apx_printer_shutdown(void), apx_camera_shutdown(void), apx_mic_shutdown(void), apx_audio_shutdown(void), apx_jpeg_shutdown(void);
extern void apx_uart_shutdown(void), apx_spi_shutdown(void), apx_battery_shutdown(void), apx_buttons_shutdown(void), apx_sd_shutdown(void);
extern void apx_exception_restore(void);

static int kernel_is_there(const volatile struct record *r)
{
    const uint32_t end = r->end;
    if (r->magic != MAGIC || end <= KERNEL || end > KERNEL + KERNEL_SIZE || (end & 3u)) return 0;
    uint32_t sum = 0;
    for (uint32_t at = KERNEL + 8u; at < end; at += 4u)
        sum = ((sum << 5 | sum >> 27) ^ *(const volatile uint32_t *)at) * 0x9e3779b1u;
    return sum == r->checksum;
}

void launcher_return(void)
{
    const volatile struct record *const r = (const volatile struct record *)KERNEL;
    if (!kernel_is_there(r)) return;
    printf("back to the launcher\n");
    /* Dark at once, so that whoever holds POWER lets go: held for longer, the key would reach the launcher. */
    apx_display_backlight(0);
    struct apx_buttons_info keys;
    uint32_t until = apx_ticks() + 10u * 32768u;
    do {
        apx_usb_poll();
        apx_buttons_poll();
        apx_buttons_get_info(&keys);
    } while ((keys.state & APX_BUTTON_POWER) && !apx_deadline_expired(until));
    if (apx_storage_prepare_bootrom()) return;
    for (until = apx_ticks() + 16384u; !apx_usb_tx_idle() && !apx_deadline_expired(until);) apx_usb_poll();
    apx_delay_ms(100);          /* the last lines of the log go to the computer */
    /* The order of apx_power_off, which leaves the clock and the USB pull-up alone too. */
    apx_printer_shutdown();
    apx_camera_shutdown();
    apx_mic_shutdown();
    apx_audio_shutdown();
    apx_jpeg_shutdown();
    apx_uart_shutdown();
    apx_spi_shutdown();
    apx_battery_shutdown();
    apx_buttons_shutdown();
    apx_display_shutdown();
    apx_sd_shutdown();
    apx_exception_restore();
    ((void (*)(void))r->back)();
}
