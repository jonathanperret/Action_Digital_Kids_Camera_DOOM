# Getting back

Everything goes over the camera's USB port. For the Vision camera, nothing has to be opened up unless a bad flash stops the camera from booting.

Tools live in `tools/`; they need `python3` with `pyusb` and `pyelftools` and a udev rule so you
can talk to the camera without root: `appotech-sdk/udev/99-appotech-sdk.rules` (copy it to `/etc/udev/rules.d/`, reload udev).

Running or installing a build of the two cameras of the README is on the branch `main`, which has those builds and their scripts:
[docs/FLASHING.md](https://github.com/jonathanperret/Action_Digital_Kids_Camera_DOOM/blob/main/docs/FLASHING.md) there. This page is about getting a camera back.

`dumps/flash.bin` is the stock firmware of the author's camera with the user-saved photos removed. Your camera's stock image differs in the
user-data area at the end (photos, settings): keep a dump of your own.

## Going back

```sh
tools/rescue.sh --yes restore dumps/flash.bin --backup before-restore.bin   # needs the BootROM loader, see below
```

or, with the camera running a DOOM/SDK image over USB, `python3 -m apxtool debug --port 7-1 flash install YOUR_BACKUP.bin
--backup new-backup.bin --expect-current-sha256 HASH_OF_WHAT_IS_ON_THE_CHIP_NOW`.

## When the camera does not start

A bad image can leave the camera black: no stock firmware, no USB. The BootROM is in the chip, not in the flash, so it is still
there. Forcing it:

1. Open the camera (see [DISASSEMBLY.md](DISASSEMBLY.md) on how to open either cameras).
2. Find the SPI flash (`25Q16ETJG`, 8 pins, next to the SoC). **Pins 2 and 3** are `DO` and `/WP` on the standard 25Qxx pinout.
3. Hold RESET (or disconnect the battery), short pins 2 and 3 with tweezers, release RESET after a few seconds, and hold POWER for about a second.
4. Release the short **as soon as BLDR shows (`lsusb` lists `1908:3319 BLDR v1.00`)** - the loader needs the flash. Do not leave the camera idle: the loader's watchdog
   resets it a couple of seconds after the last USB traffic, which is why the tools run it continuously.
5. `tools/rescue.sh jedec` (read-only; expect `5E4015` on the Vision, `944016` on the Silvergear), then `tools/rescue.sh dump bricked.bin`, then the `restore` above.

`tools/rescue.sh` uses the SPI flasher payload in `tools/flasher/` (built on first use with `make -C tools/flasher`) and detects a 2 MiB
or 4 MiB chip. Keep POWER held if the power-management chip is in a bad state.

**Silvergear.** The same idea, with the SDK's Silvergear restore tool instead of `tools/rescue.sh restore`: build the payload with `make -C tools/flasher
silvergear-restore` and run `python3 -m apxtool.silvergear_install IMAGE --expect-sha256 H --payload tools/flasher/build/silvergear-full-restore.bin
--expect-payload-sha256 ... --output PREFIX --yes` from the forced BootROM (keep POWER held). It writes the image you give it (the pre-install backup, or
`dumps/stock-silvergear.bin` for a pure stock camera), journals every sector and verifies the chip. The exact command line and the payload hash are in the
SDK's `research/silvergear/spi-install-plan.md` (Result log). That path was not exercised for DOOM. More detail, and the history of why the SPI boot needs what it needs, is in `appotech-sdk/research/spi-boot-recovery.md`.

Things that made SPI cold boots fail while the SDK was being written, in case a modified image misbehaves: the BootROM leaves its
watchdog armed (the SDK feeds it from the first instruction), the PM chip needs its stock power sequence on every cold boot
(`apx_power_domain_enable`), USB needs two registers the BootROM sets, and the timer-control gate opens a fixed time after
reset (the SDK retries for up to 3 s). `appotech-sdk/src/runtime.c` does all of it; do not strip it.
