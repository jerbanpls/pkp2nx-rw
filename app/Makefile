# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 PKP2NX contributors
#
# Builds the runtime: build/pkp2nx-game.nso and .npdm, which run inside every game's title
# (scripts/pack-game.py makes the titles). It uses devkitA64, libnx and deko3d. The settings app
# is built with CMake instead (scripts/build-settings.sh).
#
# make runs this file twice. The first time, here in app/, it only makes the build folder, and
# then starts a second make in that folder which does the work, so that objects, dependency files
# and generated sources stay there.

ifndef DEVKITPRO
$(error DEVKITPRO is not set. Say where devkitPro is, for example: export DEVKITPRO=/opt/devkitpro)
endif

.SUFFIXES:
.PHONY: all clean

HERE   := $(patsubst %/,%,$(dir $(abspath $(lastword $(MAKEFILE_LIST)))))
ROOT   := $(HERE)/..
OUTPUT := $(ROOT)/build/pkp2nx-game
BUILD  := $(HERE)/build/game
OPTIMIZE := -g -O2

# `make fast-dev`: compiles sooner, runs slower, and stays apart from the real one. To see whether
# a change compiles; no title is made of it.
ifdef FAST_DEV
OUTPUT := $(ROOT)/build/fast-dev/pkp2nx-game
BUILD  := $(HERE)/build/game-fast-dev
OPTIMIZE := -g0 -O1
endif

# A folder of mods, relative to app/, that is built into the runtime (docs/modding.md); it and
# the folders in it are searched for sources. One of them defines o2n_mods_install
# (o2n/modhook.h). `make app MODS=` builds without any.
MODS ?= ../mods/pokopia

ifndef O2N_INNER
# ==================================== the first make =============================================

# The runtime's log names it by the linker's build ID. The commit is not in it on purpose: a
# commit that changes nothing in the runtime must give the same file, or the desktop app would
# ask everyone to build their titles again. The script notes which commit an ID belongs to.
# Without a -j of yours: as many files at once as this computer has threads and free memory for.
JOBS = $(if $(findstring -j,$(MAKEFLAGS)),,-j$(or $(O2N_JOBS),$(shell python3 -I $(ROOT)/tools/host/o2n_guard.py)))

all:
	@mkdir -p $(BUILD) $(dir $(OUTPUT))
	@$(MAKE) $(JOBS) --no-print-directory -C $(BUILD) -f $(HERE)/Makefile O2N_INNER=1
	@$(if $(FAST_DEV),,$(ROOT)/scripts/runtime-build-id.sh $(OUTPUT).nso)

clean:
	@echo clean ...
	@rm -rf $(BUILD) $(addprefix $(OUTPUT).,elf nso npdm)

else
# ==================================== the second make ============================================

# devkitPro's rules: .c, .cpp and .s to .o, and .elf to .nso; the .npdm is made from APP_JSON.
# pack-game.py puts each game's own title ID into a copy of that file.
APP_JSON := $(HERE)/../config/game.npdm.json
DEPSDIR  := $(BUILD)
include $(DEVKITPRO)/libnx/switch_rules

LD := $(CXX)
# ccache, where there is one: what was compiled before is not compiled again.
CCACHE := $(shell command -v ccache 2>/dev/null)
CC     := $(CCACHE) $(CC)
CXX    := $(CCACHE) $(CXX)

all: $(OUTPUT).nso $(OUTPUT).npdm

# --- what is compiled -----------------------------------------------------------------------------

CODE     := $(addprefix $(ROOT)/src/,game runtime common)
ifneq ($(strip $(MODS)),)
MOD_CODE := $(HERE)/$(strip $(MODS))
CODE     += $(MOD_CODE) $(patsubst %/,%,$(wildcard $(MOD_CODE)/*/))
endif
PICTURES := $(ROOT)/src/runtime/pictures
SHADERS  := $(ROOT)/src/runtime/shaders
VPATH    := $(CODE) $(PICTURES) $(SHADERS)

# The names of the files that end in $1 in the folders $2.
named     = $(foreach folder,$2,$(notdir $(wildcard $(folder)/*$1)))
# remove.c and settings_model.c in src/common are the settings app's (src/settings/CMakeLists.txt); the runtime calls neither.
OBJECTS  := $(patsubst %.cpp,%.o,$(call named,.cpp,$(CODE))) \
            $(patsubst %.c,%.o,$(filter-out remove.c settings_model.c,$(call named,.c,$(CODE)))) \
            $(patsubst %.s,%.o,$(call named,.s,$(CODE)))

# Data that is linked in: the loading pictures, and shaders compiled to .dksh (see below).
GLSL     := $(call named,.glsl,$(SHADERS))
UPSCALER := $(filter up%,$(GLSL))
TONEMAP  := $(patsubst %_fsh.glsl,%tm_fsh.dksh,$(filter %_fsh.glsl,$(UPSCALER)))
DATA     := $(call named,.*,$(PICTURES)) $(GLSL:.glsl=.dksh) $(TONEMAP)
# Each file x.y comes with a header x_y.h, which has to be there before its user is compiled.
$(OBJECTS): $(addsuffix .h,$(subst .,_,$(DATA)))

OFILES   := $(addsuffix .o,$(DATA)) $(OBJECTS)

# --- flags ----------------------------------------------------------------------------------------

LIBDIRS  := $(PORTLIBS) $(LIBNX)
SYSTEM   := $(foreach folder,$(LIBDIRS),-I$(folder)/include)
INCLUDE  := -I$(ROOT)/include -I$(ROOT)/third_party/lsfg-deko3d/include \
            $(addprefix -I,$(MOD_CODE)) $(SYSTEM) -I$(BUILD)
ARCH     := -march=armv8-a -mtune=cortex-a57 -mtp=soft -fPIE
SECTIONS := -ffunction-sections -fdata-sections

CFLAGS   := $(OPTIMIZE) -Wall -Wextra -Wno-unused-parameter $(SECTIONS) -std=gnu11 \
            -D_GNU_SOURCE -D_FILE_OFFSET_BITS=64 $(ARCH) $(INCLUDE) -D__SWITCH__
ASFLAGS  := -g $(ARCH)

# uam compiles the shaders. devkitPro's own pairs a texture instruction with the one before it,
# which breaks shaders that read many textures, as the upscalers do. Those need the patched uam
# (make shader-tools). Without it the runtime is still built, but keeps its upscalers off.
ifeq ($(OS),Windows_NT)
EXE      := .exe
endif
UAM      := $(DEVKITPRO)/tools/bin/uam$(EXE)
O2N_UAM  := $(wildcard $(abspath $(ROOT)/external/bin/o2n-uam$(EXE)))
ifdef O2N_UAM
UAM_KIND := o2n
CFLAGS   += -DO2N_UAM_PATCHED=1
else
UAM_KIND := stock
$(info No external/bin/o2n-uam$(EXE) yet: the upscalers are left off in this build. Run make shader-tools, then make)
endif

# C++ here has no exceptions and no run-time types. Statics are not guarded: a guard needs
# threads, and the runtime starts before there are any.
CXXFLAGS := $(filter-out -std=gnu11,$(CFLAGS)) -std=gnu++20 -fno-rtti -fno-exceptions \
            -fno-threadsafe-statics -fno-math-errno

# --- calls that lead to our code instead of the library's --------------------------------------------
#
#   __libnx_exception_entry     lazy memory looks at a fault first (src/runtime/commit_asm.s)
#   nvioctlChannel_KickoffPb    the GPU submission: asks again while the driver is busy, like
#                               the console's own library, and keeps the reason of a refusal,
#                               which deko3d does not tell (nvn_dk.c)
#   nvGpuChannelAppendEntry     gives the driver fewer entries at a time than libnx's 2040:
#                               KICK_ENTRIES (nvn_dk.c)
#   dkMemBlockDestroy           notes which GPU memory goes, for the report of a GPU fault (nvn_dk.c)
#   viOpenDisplay               keeps libnx's display. One program can open it only once, and
#                               the game's vsync needs it too (gfx_service.c)
#   nwindowQueueBuffer          can keep the game's picture until the display has taken the
#                               generated one before it (frame_gen_turns hold, nvn_fgpace.c)
#   bqQueueBuffer               can give a picture the time to show it at (frame_gen_turns times)
#   dk::detail::Blit2DEngine, Device::calcZcullStorageInfo
#                               put right on their way into deko3d (third_party/deko3d)
WRAPPED  := __libnx_exception_entry nvioctlChannel_KickoffPb nvGpuChannelAppendEntry \
            dkMemBlockDestroy viOpenDisplay nwindowQueueBuffer bqQueueBuffer \
            _ZN2dk6detail12Blit2DEngineEPNS0_6CmdBufERKNS0_9ImageInfoES5_RKNS0_10BlitParamsEiijj \
            _ZN2dk6detail6Device20calcZcullStorageInfoERNS0_16ZcullStorageInfoEjjj13DkImageFormat8DkMsMode

LDFLAGS   = -specs=$(LIBNX)/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) \
            $(addprefix -Wl$(comma)--wrap=,$(WRAPPED))
comma    := ,
LIBS     := -lo2nvpx -ldeko3d -lm -lnx
LIBPATHS := $(foreach folder,$(LIBDIRS),-L$(folder)/lib) -L$(BUILD)

# --- flags of single files -----------------------------------------------------------------------------

# These run on the game's threads, whose floating point registers belong to the game and which have
# no newlib. The compiler must not use such a register, nor make a loop into a call of memset.
# (romfs.o does call newlib, in what boot does before the game runs.)
# tests/test_game_thread_objects.py looks through the objects of this list.
GAME_THREAD_OBJS := gate.o ipc.o ipc_msg.o ipc_table.o ipc_am.o ipc_media.o ipc_fs.o ipc_net.o \
                    iface.o gfx.o gfx_hooks.o crash.o s2only.o gamelog.o gift.o readplan.o \
                    zerofill.o commit.o commit_wait.o nvn_cmd.o romfs.o romfs_io.o romfs_ring.o \
                    log.o util.o donespans.o
$(GAME_THREAD_OBJS): CFLAGS += -mgeneral-regs-only -fno-tree-loop-distribute-patterns
# On the game's threads as well, but these take or make floating point numbers, as their callers
# expect: NVN's functions, the movie decoder and nn::codec's. Of libraries they may call memcpy
# and memset, nothing more.
FLOAT_OBJS := nvn.o nvn_fmt.o nvn_vmap.o movie.o movie_core.o yuv.o \
              vdec.o vdec_core.o vdec_event.o vdec_image.o
$(FLOAT_OBJS): CFLAGS += -fno-tree-loop-distribute-patterns
# These find out who called them by following the frames.
gfx.o gfx_hooks.o: CFLAGS += -fno-omit-frame-pointer

# --- shaders ---------------------------------------------------------------------------------------------

STAGE_vsh := vert
STAGE_fsh := frag
STAGE_gsh := geom
STAGE_csh := comp
up%.dksh: UAM := $(or $(O2N_UAM),$(UAM))
%.dksh: %.glsl
	@echo $(notdir $<)
	@$(UAM) -s $(STAGE_$(lastword $(subst _, ,$*))) -o $@ $<

# The upscalers' passes exist twice (o2n/upscale.h): upx_fsh, and upxtm_fsh for a tone-mapped
# picture, which is the same source with O2N_TM defined below its #version line.
.PRECIOUS: %tm_fsh.glsl
%tm_fsh.glsl: %_fsh.glsl
	@awk '1; NR == 1 { print "#define O2N_TM" }' $< > $@

# Which uam it was is kept in a file that changes only when the answer does. What depends on it
# is built again once the patched uam is there; scripts/build-switch-update.py reads it too.
ifneq ($(file < uam-kind),$(UAM_KIND))
$(file > uam-kind,$(UAM_KIND))
endif
$(UPSCALER:.glsl=.dksh) $(TONEMAP) nvn_upscale.o: uam-kind

%.bin.o %_bin.h: %.bin
	@echo $(notdir $<)
	@$(bin2o)
%.dksh.o %_dksh.h: %.dksh
	@echo $(notdir $<)
	@$(bin2o)

# --- libvpx: the VP8 and VP9 decoders, as they come (third_party/libvpx/README.md) ----------------------------

# Without vpx_thread.c: movie_vpx.c has its functions, on libnx's threads. It also has the
# malloc and free that vpx_mem.c is given here, which take large pieces from the GPU's memory.
VPX      := $(ROOT)/third_party/libvpx
VPX_C    := $(filter-out %/vpx_util/vpx_thread.c,$(shell find $(VPX) -name '*.c'))
VPX_OBJ  := $(VPX_C:$(VPX)/%.c=vpx/%.o)
VPX_INC  := -I$(VPX) -I$(VPX)/config
VPX_FLAGS = $(filter -O%,$(OPTIMIZE)) $(ARCH) $(SECTIONS) -D__SWITCH__ -DNDEBUG -w $(VPX_INC) $(SYSTEM)
vpx/vpx_mem/vpx_mem.o: VPX_FLAGS += -Dmalloc=o2n_vpx_malloc -Dfree=o2n_vpx_free
movie_vpx.o vdec_vpx.o: CFLAGS += $(VPX_INC)

$(VPX_OBJ): vpx/%.o: $(VPX)/%.c
	@mkdir -p $(@D)
	@$(CC) $(VPX_FLAGS) -MMD -MP -c $< -o $@
libo2nvpx.a: $(VPX_OBJ)
	@echo $@
	@rm -f $@
	@$(AR) rcs $@ $^

# --- parts of deko3d 0.5.0 (third_party/deko3d/README.md) ---------------------------------------------------------

# cmdbuf: the library's command buffer with our patch, linked in its place.
# extra: ours, what the library gets wrong or does not have.
DK       := $(ROOT)/third_party/deko3d
DK_OBJ   := o2n_dk_cmdbuf.o o2n_dk_extra.o
# The flags deko3d's own release is built with.
DK_FLAGS := -g -Wall $(SECTIONS) -O2 $(ARCH) \
            -fpredictive-commoning -fgcse-after-reload -ftree-loop-distribution \
            -ftree-loop-distribute-patterns -ftree-vectorize -floop-interchange \
            -fsplit-paths -fvect-cost-model=cheap -ftree-partial-pre \
            -DNDEBUG=1 -D__SWITCH__ -D__DK_INTERNAL__ -fno-rtti -fno-exceptions \
            -std=gnu++17 -I$(DK)/source $(SYSTEM)

o2n_dk_cmdbuf.cpp: $(DK)/source/dk_cmdbuf.cpp $(DK)/cmdbuf-clear.patch
	@echo $(notdir $(lastword $^))
	@patch -s --fuzz=0 --no-backup-if-mismatch -r - -o $@ $^

define compile_dk
@echo $(notdir $<)
@$(CXX) $(DK_FLAGS) -MMD -MP -c $< -o $@
endef
o2n_dk_cmdbuf.o: %.o: %.cpp
	$(compile_dk)
o2n_dk_extra.o: %.o: $(DK)/%.cpp
	$(compile_dk)

# --- frame generation: the run-time half of third_party/lsfg-deko3d (o2n/lsfg.h) --------------------------------------

# The other half prepares the shaders on the PC (tools/lsfg); pe_resources and spirv_module are only for that one.
LSFG     := $(ROOT)/third_party/lsfg-deko3d
LSFG_OBJ := $(patsubst %,lsfg_%.o,binding cache_format cache_load cache_store dksh error \
              image_graph layout schedule sha256 shader_set)
$(LSFG_OBJ): lsfg_%.o: $(LSFG)/src/%.cpp
	@echo $(notdir $<)
	@$(CXX) $(CXXFLAGS) -w -I$(LSFG)/include -MMD -MP -c $< -o $@

# --- the whole ------------------------------------------------------------------------------------------------------------

OFILES   += $(DK_OBJ) $(LSFG_OBJ)
$(OUTPUT).elf: $(OFILES) libo2nvpx.a

-include $(OFILES:.o=.d) $(VPX_OBJ:.o=.d)

endif
