# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# What can be built here (docs/building.md has the details and what each needs):
#
#   make                 the two Switch programs: build/pkp2nx-game.nso, the runtime that every
#                        game's title runs, and build/PKP2NX.nro, the settings app
#   make game PROFILE=games/<folder>    one game's title, build/games/<name>.nsp
#   make gui             the desktop app, build/gui/pkp2nx-gui
#   make fast-dev        the Switch programs sooner, but slow ones, into build/fast-dev/: does it
#                        compile? make fast-dev-gui: the desktop app, build/gui-fast-dev/pkp2nx-gui
#   make shader-tools    uam with our changes, the shader translator and Python for the
#                        extractor, into external/
#   make check-cave      are the profiles' cave patches what their asm gives?
#   make check-public    is there anything in the tree that must not be published?
#   make clean           removes what was built, but not external/
SHELL := /bin/bash

DEVKITPRO ?= /opt/devkitpro
export DEVKITPRO
export DEVKITA64 := $(DEVKITPRO)/devkitA64
export DEVKITARM := $(DEVKITPRO)/devkitARM
export PATH := $(DEVKITPRO)/tools/bin:$(DEVKITA64)/bin:$(PATH)

PYTHON := python3 -I
CAVE_SRC := $(wildcard $(addsuffix /asm/*.s,games/* games/*/versions/*))

.PHONY: all app game gui fast-dev fast-dev-gui shader-tools check-cave check-public clean

all: app

app:
	$(MAKE) -C app
	./scripts/build-settings.sh switch
	$(PYTHON) scripts/o2n_payload.py build

game: app
	@[ -n "$(PROFILE)" ] || { echo "game: set PROFILE=games/<folder> (a game profile, docs/profile.md)"; exit 2; }
	$(PYTHON) scripts/pack-game.py pack "$(PROFILE)"

gui:
	./scripts/build-gui.sh

fast-dev:
	$(MAKE) -C app FAST_DEV=1
	FAST_DEV=1 ./scripts/build-settings.sh switch

fast-dev-gui:
	FAST_DEV=1 ./scripts/build-gui.sh

shader-tools:
	./scripts/build-shader-tools.sh

check-cave:
	$(PYTHON) scripts/o2n_cave.py --check $(CAVE_SRC)
	@echo "check-cave: $(words $(CAVE_SRC)) source(s) match"

# The second one: is the README about this version, and are its translations
# made from its current text?
check-public:
	./scripts/check-public-tree.sh
	$(PYTHON) scripts/check-readme-translations.py

clean:
	$(MAKE) -C app clean
	rm -rf app/build build
