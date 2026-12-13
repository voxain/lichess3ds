#---------------------------------------------------------------------------------
# lichess3ds - build with devkitARM (devkitPro), libctru, citro2d and 3ds-curl.
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      := lichess3ds
BUILD       := build
SOURCES     := source engine engine/stockfish engine/stockfish/syzygy
INCLUDES    := source engine
ROMFS       := romfs

APP_TITLE       := Lichess 3DS
APP_DESCRIPTION := Unofficial Lichess client
APP_AUTHOR      := lichess3ds contributors

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS   := -g -Wall -O2 -mword-relocations -ffunction-sections $(ARCH)
CFLAGS   += $(INCLUDE) -D__3DS__ -DNDEBUG
# Stockfish 11 is C++11 and is built without exceptions, as upstream does.
CXXFLAGS := $(CFLAGS) -std=gnu++11 -fno-exceptions -Wno-class-memaccess
ASFLAGS  := -g $(ARCH)
LDFLAGS   = -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS     := -lcitro2d -lcitro3d -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz -lctru -lm
LIBDIRS  := $(PORTLIBS) $(CTRULIB)

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT   := $(CURDIR)/$(TARGET)
export TOPDIR   := $(CURDIR)
export VPATH    := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))
export DEPSDIR  := $(CURDIR)/$(BUILD)

CFILES          := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
CPPFILES        := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.cpp)))
export LD       := $(CXX)
export OFILES   := $(CPPFILES:.cpp=.o) $(CFILES:.c=.o)

export INCLUDE  := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                   $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                   -I$(CURDIR)/$(BUILD)
export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

ifneq (,$(wildcard icon.png))
	export APP_ICON := $(TOPDIR)/icon.png
else
	export APP_ICON := $(CTRULIB)/default_icon.png
endif

export _3DSXDEPS  := $(OUTPUT).smdh
export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh
export _3DSXFLAGS += --romfs=$(CURDIR)/$(ROMFS)

.PHONY: all clean cia
.DEFAULT_GOAL := all

MAKEROM ?= makerom

# Installable Home Menu title. Needs makerom (github.com/3DSGuy/Project_CTR).
cia: all
	$(MAKEROM) -f cia -o $(TARGET).cia -target t -elf $(TARGET).elf -rsf cia/app.rsf -icon $(TARGET).smdh \
		$(if $(wildcard cia/banner.bnr),-banner cia/banner.bnr)

# One texture atlas per piece set (gfx/pieces_<set>.t3s, written by tools/fetch_pieces.sh).
PIECE_T3S := $(wildcard gfx/pieces_*.t3s)
PIECE_T3X := $(patsubst gfx/%.t3s,$(ROMFS)/gfx/%.t3x,$(PIECE_T3S))

all: $(BUILD) $(ROMFS)/cacert.pem $(PIECE_T3X) $(ROMFS)/gfx/splash.t3x
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

$(ROMFS)/gfx/pieces_%.t3x: gfx/pieces_%.t3s
	@mkdir -p $(ROMFS)/gfx
	@echo pieces_$*.t3x
	@$(DEVKITPRO)/tools/bin/tex3ds -i $< -o $@

# Splash art (400x240, rendered by tools/render_art.py).
$(ROMFS)/gfx/splash.t3x: gfx/splash.t3s gfx/splash.png
	@mkdir -p $(ROMFS)/gfx
	@echo splash.t3x
	@$(DEVKITPRO)/tools/bin/tex3ds -i gfx/splash.t3s -o $@

gfx/splash.png:
	@echo "Missing $@ - run tools/render_art.py first" && false

# Piece atlas: 12 sprites at 30x30 packed by tex3ds.
$(ROMFS)/gfx/pieces.t3x: gfx/pieces.t3s $(PIECE_PNGS)
	@mkdir -p $(ROMFS)/gfx
	@echo pieces.t3x
	@$(DEVKITPRO)/tools/bin/tex3ds -i gfx/pieces.t3s -o $@

$(PIECE_PNGS):
	@echo "Missing $@ - run tools/fetch_pieces.sh first" && false

$(ROMFS)/cacert.pem:
	@echo "Missing $(ROMFS)/cacert.pem - download it from https://curl.se/ca/cacert.pem" && false

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(OUTPUT).smdh $(TARGET).elf $(TARGET).cia $(ROMFS)/gfx

#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------

$(OUTPUT).3dsx : $(OUTPUT).elf $(_3DSXDEPS)
$(OUTPUT).elf  : $(OFILES)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------
