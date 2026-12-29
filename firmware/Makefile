# DOOM for the Vision Print Camera 211646 (Action, AppoTech JT5295, OpenRISC).
#
#   make          build/doom.elf, the program; build/doom-linked.elf, the same with its symbols
#   make check    runs the loader of the game data (port/wad.c) on this computer, under the address sanitizer: needs clang, and VPC only
#   make clean
#
# Needs, all with defaults and all given by doom/image/Makefile of vision-print-cam:
#   VPC=/path     vision-print-cam (github.com/jonathanperret/vision-print-cam), beside this repository by default: its rust-sdk/doom-platform is all
#                 that the game stands on, and its tools/vpc checks and packs the program. `cargo vpc setup` there gets the Rust compiler
#   PREFIX=/path  the C compiler with its C library, picolibc (docs/TOOLCHAIN.md)
#   THUMBNAIL=/path/to/a.png  the picture the camera's launcher shows, 96 x 72
#   CLOSING=0     without the picture that closes while POWER is held: 30 KB more memory (MYHOUSE needs them)
#   MYHOUSE=1     the program for MYHOUSE.WAD, in build-myhouse/ (docs/MYHOUSE.md): sets ONE_MAP, CLOSING, WAD_KB
#                 and DRAWSEGS below, and reads APPS/myhouse.wad
#   TOUR=8        for tests: the game plays itself, 8 seconds in each map (port/tour.c)
#   BENCH=1       for tests: times the drawing of some views of E1M1 (port/bench.c)
#   ONE_MAP=1     for the data of tools/pack_map.py: starts in the map, without the title, and again there after the exit
#   START_MAP=3   a test: starts in this map
#   DRAWSEGS=192  the most wall pieces in a view (GBADoom/include/r_defs.h, MAXDRAWSEGS)
#   WAD_KB=2512    the memory for the game data of one map, in KB (port/wad_packed.c); tools/pack_map.py --room has the same in bytes
#   MAP=/path/to/a.wad  the first map of this WAD, with its nodes, in the program instead of E1M1: ../wad/portals/portals.wad
#   DEPTH=3       portals seen one behind another (GBADoom/source/r_hotpath.iwram.c)
#   ROW=336       bytes from a row of the engine's picture to the next, 320 of them shown (GBADoom/include/doomdef.h, SCREENPITCH)

ROOT    := $(abspath ..)
VPC     ?= $(abspath $(ROOT)/../vision-print-cam)
PREFIX  ?= $(ROOT)/toolchain/install
THUMBNAIL ?=
CC      := $(PREFIX)/bin/or1k-appotech-elf-gcc
SIZE    := $(PREFIX)/bin/or1k-appotech-elf-size
ifeq ($(MYHOUSE),1)
BUILD    ?= build-myhouse
ONE_MAP  := 1
CLOSING  := 0
WAD_KB   := 2512
DRAWSEGS := 768
WAD_FILE := APPS/myhouse.wad
endif
BUILD   ?= build
PORT    := port
GBA     := GBADoom
# 1 = print frame/timing statistics in the log every few seconds
DOOM_STATS ?= 1
TOUR    ?= 0
BENCH   ?= 0
ONE_MAP ?= 0
START_MAP ?= 1
ROW     ?= 336
MAP     ?=
DEPTH   ?= 3

PLATFORM := $(VPC)/rust-sdk/doom-platform
LIBRARY  := $(VPC)/rust-sdk/target/or1k-appotech-none/debug/libplatform.a
SCRIPT   := $(VPC)/rust-sdk/apx/apx.ld
VPCTOOL  := $(VPC)/tools/vpc/target/release/vpc
ifeq ($(wildcard $(PLATFORM)/platform.h),)
$(error no $(PLATFORM): give VPC=/path/to/vision-print-cam)
endif

# Engine: everything except the GBA-only IWAD blob and the Maxmod audio layer (replaced by port/i_sound_jt5295.c).
# The game data: doom1.wad, converted on the camera (wad.c), or with ONE_MAP=1 a file made on the
# computer by tools/pack_map.py (wad_packed.c), which has the engine's tables too.
OTHER_LOADER := $(if $(filter 1,$(ONE_MAP)),wad.c wad_convert.c,wad_packed.c)
SOURCES := $(wildcard $(GBA)/source/*.c) \
    $(filter-out $(OTHER_LOADER:%=$(PORT)/%),$(wildcard $(PORT)/*.c))
OBJECTS := $(patsubst %,$(BUILD)/doom/%.o,$(notdir $(SOURCES)))
VPATH   := $(GBA)/source:$(PORT)

# The music scores and instruments, taken from the shareware IWAD.
MUSIC_GEN := ../tools/music/gen_tables.py
MUSIC_WAD := ../wad/shareware/doom1.wad

CFLAGS := $(EXTRA_CFLAGS) -g -O2 -std=gnu23 -mappotech -fno-delayed-branch -fno-pic -ffunction-sections -fdata-sections -fno-common -Wall -Wextra \
    -I$(GBA)/include -I$(PORT) -I$(BUILD)/music -Iboards/vision-211646 -I$(PLATFORM) \
    -Wno-switch-outside-range -Wno-unused -Wno-sign-compare -Wno-incompatible-pointer-types -Wno-implicit-fallthrough \
    -Wno-missing-field-initializers -Wno-old-style-declaration -Wno-enum-conversion -Wno-uninitialized -Wno-maybe-uninitialized -Wno-switch -Wno-unused-parameter -Wno-array-bounds -Wno-stringop-overflow -DDOOM_STATS=$(DOOM_STATS) -DDOOM_TOUR=$(TOUR) -DDOOM_BENCH=$(BENCH) -DDOOM_ONE_MAP=$(ONE_MAP) -DSTART_MAP=$(START_MAP) $(if $(DRAWSEGS),-DMAXDRAWSEGS=$(DRAWSEGS)) $(if $(WAD_KB),-DWAD_KB=$(WAD_KB)u) $(if $(BENCH_SPOTS),"-DBENCH_SPOTS=$(BENCH_SPOTS)") '-DSCREENPITCH=($(ROW)/2)' -DPORTAL_DEPTH=$(DEPTH) $(if $(WAD_FILE),'-DWAD_FILE="$(WAD_FILE)"') $(if $(MAP),'-DOWN_MAP="$(abspath $(MAP))"')

COMMA := ,
.PHONY: all check clean FORCE
all: $(BUILD)/doom.elf
FORCE:

$(BUILD)/doom.elf: $(BUILD)/doom-linked.elf $(THUMBNAIL)
	$(VPCTOOL) check $<
	$(VPCTOOL) pack $< $@ $(if $(THUMBNAIL),--thumbnail $(THUMBNAIL))

# The library first: its multiply, divide and heap are the ones to use.
$(BUILD)/doom-linked.elf: $(OBJECTS) $(LIBRARY) $(SCRIPT)
	$(CC) -mappotech -nostartfiles -nostdlib -T$(SCRIPT) -Wl,-e,_start,--gc-sections,--build-id=none,--no-warn-rwx-segments,-Map,$(BUILD)/doom.map -o $@ \
	    $(OBJECTS) -Wl,--start-group $(LIBRARY) -lc -lgcc -Wl,--end-group
	$(SIZE) $@

# Cargo knows what to build again. Its settings for the camera are those of rust-sdk/, and they call vpc.
$(LIBRARY): FORCE
	cd $(VPC) && cargo build --release --quiet --manifest-path tools/vpc/Cargo.toml
	cd $(PLATFORM) && cargo build --quiet $(if $(filter 0,$(CLOSING)),--no-default-features)

$(BUILD)/doom/%.c.o: %.c Makefile | $(BUILD)/doom
	$(CC) $(CFLAGS) $(if $(filter i_main.c,$(notdir $<)),-Dmain=doom_main) -MMD -MP -c $< -o $@

$(BUILD)/music/music_data.inc: $(MUSIC_GEN) $(MUSIC_WAD)
	mkdir -p $(@D) && python3 $(MUSIC_GEN) $(MUSIC_WAD) $(@D)
$(BUILD)/doom/i_sound_jt5295.c.o: $(BUILD)/music/music_data.inc

# Small rather than fast: what runs between two maps, or draws menus and still pictures. The heap needs the room (64 KB at least, apx.ld).
SMALL := wad wad_packed saves d_main p_setup m_menu m_cheat wi_stuff f_finale f_wipe am_map hu_lib hu_stuff st_lib st_stuff g_game
$(SMALL:%=$(BUILD)/doom/%.c.o): CFLAGS += -Os

$(BUILD)/doom:
	mkdir -p $@

# The checksums are those of the original doom1.wad: what the engine gets for each map, which a change of the loader that is meant to load the same keeps.
check: | $(BUILD)/doom
	clang -std=gnu23 -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -w '-Dsection(name)=unused' -I$(GBA)/include -I$(PORT) \
	    -Iboards/vision-211646 -I$(PLATFORM) '-DSCREENPITCH=($(ROW)/2)' -DDOOM_STATS=0 -DDOOM_TOUR=0 -DDOOM_BENCH=0 -DDOOM_ONE_MAP=0 -Wl,$(if $(filter Darwin,$(shell uname)),-dead_strip$(COMMA)-undefined$(COMMA)dynamic_lookup,--gc-sections$(COMMA)--unresolved-symbols=ignore-all) \
	    -ffunction-sections -fdata-sections ../tools/tests/wad_host.c $(PORT)/wad.c $(PORT)/wad_convert.c \
	    $(GBA)/source/infotables.c $(GBA)/source/info.c $(GBA)/source/p_spec.c $(GBA)/source/p_switch.c -o $(BUILD)/wad_host
	$(BUILD)/wad_host $(MUSIC_WAD) | grep -o '^  [0-9a-f]*' | diff - ../tools/tests/wad_host.expected
	$(BUILD)/wad_host $(MUSIC_WAD) --damage 200

clean:
	rm -rf $(BUILD)

-include $(wildcard $(BUILD)/doom/*.d)
