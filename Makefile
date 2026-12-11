#---------------------------------------------------------------------------------
# Tok3DS
#
# Needs devkitPro with devkitARM, libctru, citro2d and the 3ds-curl portlibs:
#   pacman -S 3ds-dev 3ds-curl 3ds-mbedtls
#
# The .3dsx runs from the Homebrew Launcher. The .cia is unsigned: install
# it with Luma3DS and its signature patch. The .cia is the one that gets the
# 124 MB, the 804 MHz clock and the video decoder permission.
#
# Every build also remakes docs/qr-cia.png (the FBI install code) with
# python and the qrcode package: python -m pip install "qrcode[pil]"
#---------------------------------------------------------------------------------
ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET      := tiktok3ds
BUILD       := build
SOURCES     := source
INCLUDES    := source

APP_TITLE       := TikTok 3DS
APP_DESCRIPTION := TikTok viewer for New 3DS
APP_AUTHOR      := oliverdoesshid

ARCH    := -march=armv6k -mtune=mpcore -mfpu=vfp -mfloat-abi=hard -mtp=soft

LIBS    := -lopendsp -lcurl -lmbedtls -lmbedx509 -lmbedcrypto -lz -lcitro2d -lcitro3d -lctru -lm
LIBDIRS := $(CURDIR)/libs/opendsp $(CTRULIB) $(PORTLIBS)
LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)
INCLUDEPATHS := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                $(foreach dir,$(LIBDIRS),-I$(dir)/include)

CFLAGS  := -g -Wall -O3 -mword-relocations -fno-strict-aliasing \
           -ffunction-sections -fdata-sections $(ARCH) $(INCLUDEPATHS) -D__3DS__
LDFLAGS := -specs=3dsx.specs -g $(ARCH) -Wl,--gc-sections \
           -Wl,-Map,$(TARGET).map

SRC := $(wildcard $(SOURCES)/*.c)
OBJ := $(patsubst $(SOURCES)/%.c,$(BUILD)/%.o,$(SRC))
ICON := $(firstword $(wildcard icon.png) $(CTRULIB)/default_icon.png)

.PHONY: all clean cia qr

# Python for the QR script: python3 or python on PATH, else a standard
# Windows install. Empty when none is found.
PYTHON := $(shell command -v python3 2>/dev/null || command -v python 2>/dev/null || ls /c/Users/*/AppData/Local/Programs/Python/Python*/python.exe 2>/dev/null | head -n 1)

all: $(TARGET).3dsx $(TARGET).cia
	@$(MAKE) --no-print-directory qr || echo "warning: FBI QR code not updated (see docs/BUILD.md)"

cia: $(TARGET).cia

# The FBI install QR code. It points at the newest release CIA, so it
# only changes when tools/make_qr.py changes.
qr:
	@if [ -z "$(PYTHON)" ]; then echo "python not found: cannot make the QR code (see docs/BUILD.md)"; exit 1; fi
	@$(PYTHON) tools/make_qr.py

$(BUILD):
	@mkdir -p $(BUILD)

$(BUILD)/%.o: $(SOURCES)/%.c $(wildcard $(SOURCES)/*.h) | $(BUILD)
	@echo $(notdir $<)
	@$(CC) $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJ)
	@echo linking $(notdir $@)
	@$(CC) $(LDFLAGS) $(OBJ) $(LIBPATHS) $(LIBS) -o $@

$(TARGET).smdh: $(ICON)
	smdhtool --create "$(APP_TITLE)" "$(APP_DESCRIPTION)" "$(APP_AUTHOR)" $(ICON) $@

$(TARGET).3dsx: $(TARGET).elf $(TARGET).smdh
	3dsxtool $< $@ --smdh=$(TARGET).smdh
	@echo built ... $(notdir $@)

# Banner art for the Home Menu tile. Without bannertool the .cia builds
# with no banner.
BANNERTOOL := $(shell command -v bannertool 2>/dev/null)
BANNERBNR := $(BUILD)/banner.bnr
BANNERDEP :=
BANNERFLAG :=
ifdef BANNERTOOL
BANNERDEP := $(BANNERBNR)
BANNERFLAG := -banner $(BANNERBNR)
$(BANNERBNR): resources/banner.png resources/banner.wav | $(BUILD)
	@echo $(notdir $@)
	@bannertool makebanner -i resources/banner.png -a resources/banner.wav -o $@
endif

$(TARGET).cia: $(TARGET).elf $(TARGET).smdh resources/cia.rsf $(BANNERDEP)
	@if command -v makerom >/dev/null 2>&1; then \
		if [ -z "$(BANNERTOOL)" ]; then echo "bannertool not found: no banner in $(notdir $@)"; fi; \
		makerom -f cia -o $@ -rsf resources/cia.rsf -target t -exefslogo \
			-elf $(TARGET).elf -icon $(TARGET).smdh $(BANNERFLAG) && echo built ... $(notdir $@); \
	else \
		echo "makerom not found: skipped $(notdir $@) (see README)"; \
	fi

clean:
	@rm -rf $(BUILD) $(TARGET).elf $(TARGET).3dsx $(TARGET).smdh $(TARGET).cia $(TARGET).map
