# Prehistorik 2 — openfpgaOS custom core
#
# This Makefile builds a CUSTOM CORE: a standalone openFPGA core
# wrapping a single app. It owns its own dist/, build/, and ZIP.
#
# Targets:
#   make              Build the custom core
#   make debug        Build, push via UART, stream console
#   make copy         Copy this custom core to Pocket SD
#   make package      Package this custom core into a ZIP
#   make test         Test on desktop (SDL2)
#   make clean        Remove build artifacts
#

APP       = prehistorik2
# Platform target: pocket (APF SD tree under build/pocket/<app>/) or
# mister (disk-image bundle under build/mister/<app>/). Overridable per
# invocation: `make TARGET=mister`, or from the SDK root Makefile.
TARGET   ?= pocket
# MiSTer network target for `make copy TARGET=mister` (override: MISTER_IP=...).
MISTER_IP ?= mister.local
# The SDK is a submodule at sdk/. Its packaging scripts take one root for
# runtime/, build/ and releases/, so ROOT is the SDK checkout: the staged core
# and the release ZIP land in sdk/build/ and sdk/releases/. GAME is this
# repository; object files stay here.
GAME      = $(realpath $(CURDIR)/..)
ROOT      = $(GAME)/sdk
SDK_DIR   = $(ROOT)/src/sdk
OBJ_DIR   = $(GAME)/.obj/$(APP)
BUILD_DIR = $(OBJ_DIR)
DIST      = $(GAME)/dist
OUT       = $(ROOT)/build/$(TARGET)/$(APP)
RUNTIME   = $(ROOT)/runtime
# The container mounts the repository its wrapper sits in: ours, through the
# links in tools/, so both the game and the SDK are inside.
SDK_CONTAINER = $(GAME)/tools/sdk-container.sh

SRCS     = util.c of_sys.c of_mixer.c of_main.c \
           p2/bosses.c p2/game.c p2/level.c p2/monsters.c p2/resource.c \
           p2/savestate.c p2/screen.c p2/sound.c p2/staticres.c p2/unpack.c \
           xmp/src/control.c \
           xmp/src/dataio.c \
           xmp/src/effects.c \
           xmp/src/filetype.c \
           xmp/src/filter.c \
           xmp/src/flow.c \
           xmp/src/format.c \
           xmp/src/hio.c \
           xmp/src/lfo.c \
           xmp/src/load.c \
           xmp/src/load_helpers.c \
           xmp/src/loaders/common.c \
           xmp/src/loaders/iff.c \
           xmp/src/loaders/masi_load.c \
           xmp/src/loaders/mod_load.c \
           xmp/src/loaders/sample.c \
           xmp/src/memio.c \
           xmp/src/misc.c \
           xmp/src/mix_all.c \
           xmp/src/mixer.c \
           xmp/src/period.c \
           xmp/src/player.c \
           xmp/src/read_event.c \
           xmp/src/rng.c \
           xmp/src/scan.c \
           xmp/src/smix.c \
           xmp/src/virtual.c \
           xmp/src/win32.c
CFLAGS  += -I$(CURDIR) -I$(CURDIR)/xmp -DOPENFPGA -Wno-unused-parameter -Wno-sign-compare

# The game's .TRK music is a plain ProTracker module behind the same SQZ
# packing as everything else, so libxmp plays it. Same library and same
# configuration the OpenJazz port already runs on this hardware.
CFLAGS  += -DLIBXMP_STATIC -DLIBXMP_CORE_PLAYER -DLIBXMP_CORE_DISABLE_IT -DHAVE_POWF
SRCS_CXX = $(wildcard *.cpp)

# Data files bundled into the per-target deliverable (override per core).
MISTER_ASSETS ?= $(wildcard *.mid *.mod *.wav *.dat *.png *.bin *.cfg *.iso)

# Declare default target before sdk.mk's rules
.DEFAULT_GOAL := all

include $(SDK_DIR)/sdk.mk

# sdk.mk guesses the toolchain prefix and lands on riscv64-elf-, which this
# host does not have. The size report is cosmetic, so point it at whatever
# size tool is actually installed and let it fail quietly if none is.
SIZE := $(firstword $(foreach s,riscv64-unknown-elf-size riscv-none-elf-size riscv64-elf-size,$(if $(shell command -v $(s) 2>/dev/null),$(s))) true)

$(CRT_DIR)/start.o: $(CRT_DIR)/start.S
	$(AS) $(ASFLAGS) -c -o $@ $<

# Build ELF, then assemble SD card image in build/<app>/
all: $(OBJ_DIR)/app.elf release
	@$(SIZE) $<

# Assemble the per-target deliverable.  Each platform owns its layout
# (pocket = APF tree, mister = disk image); the rule names no target —
# adding a target = add platforms/<target>/image.sh.
release: $(OBJ_DIR)/app.elf
	@$(SDK_DIR)/platforms/$(TARGET)/image.sh "$(APP)" "$(OBJ_DIR)/app.elf" "$(ROOT)" "$(DIST)" $(MISTER_ASSETS)
	@# The SDK's packaging adds its MIDI sound bank to every game. This one plays tracker
	@# modules through libxmp and never opens it: 2.8 MB the player would copy for nothing.
	@rm -f $(ROOT)/build/$(TARGET)/$(APP)/Assets/$(APP)/common/*.ofsf

debug: all
	@$(ROOT)/scripts/debug.sh $$(ls -d $(OUT)/Assets/*/common 2>/dev/null)/$(APP).elf

# Deploy to the device.  MISTER_IP rides the environment so the same
# invocation serves every platform's copy.sh (pocket ignores it and
# auto-detects the SD card; mister uses it as the network host).
copy: all
	@MISTER_IP="$(MISTER_IP)" $(SDK_DIR)/platforms/$(TARGET)/copy.sh "$(APP)" "$(OBJ_DIR)/app.elf"

# The release ZIP must not carry game data: players build p2.iso from their
# own Prehistorik 2 files with tools/mkp2.sh or tools/p2-iso.html. Stage
# without the assets for packaging only; `make` and `make copy` still include
# them so the SD card is ready to play during development.
package: $(OBJ_DIR)/app.elf
	@rm -rf $(ROOT)/build/$(TARGET)/$(APP)
	@$(SDK_DIR)/platforms/$(TARGET)/image.sh "$(APP)" "$(OBJ_DIR)/app.elf" "$(ROOT)" "$(DIST)"
	@rm -f $(ROOT)/build/$(TARGET)/$(APP)/Assets/$(APP)/common/*.ofsf
	@$(ROOT)/scripts/package.sh $(APP)

test: app_pc

clean: sdk-clean
	rm -rf $(ROOT)/build/pocket/$(APP) $(ROOT)/build/mister/$(APP)

.PHONY: all release debug copy package test clean
