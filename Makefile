#---------------------------------------------------------------------------------
# 3DS menu: devkitARM + libctru + citro2d/citro3d. Builds menu.3dsx (Homebrew Launcher).
# Based on devkitPro's 3ds application template. A CIA target comes later (makerom +
# bannertool, which devkitPro doesn't ship).
#---------------------------------------------------------------------------------
.SUFFIXES:

ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment. export DEVKITARM=<path to>devkitARM")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules

TARGET          :=  menu
BUILD           :=  build
SOURCES         :=  source
DATA            :=  data
INCLUDES        :=  source ra/dsmod ra ra/include ra/rcheevos

APP_TITLE       :=  Game Shelf
APP_DESCRIPTION :=  Box art, manuals and achievements for your games
APP_AUTHOR      :=  3ds-menu
ICON            :=  icon.png

#---------------------------------------------------------------------------------
ARCH     :=  -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft

CFLAGS   :=  -g -Wall -O2 -mword-relocations -ffunction-sections $(ARCH)
CFLAGS   +=  $(INCLUDE) -D__3DS__ -std=gnu11 -DRC_NO_THREADS -DRC_STATIC
ASFLAGS  :=  -g $(ARCH) -Wa,-I$(TOPDIR)/out/ra
LDFLAGS   =  -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map) -Wl,--gc-sections

LIBS     :=  -lgpsp -lcitro2d -lcitro3d -ljpeg -lctru -lm
LIBDIRS  :=  $(PORTLIBS) $(CTRULIB) $(TOPDIR)/out/gba   # gpSP: gba/build.sh

#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT   :=  $(CURDIR)/$(TARGET)
export TOPDIR   :=  $(CURDIR)
export VPATH    :=  $(foreach dir,$(SOURCES),$(CURDIR)/$(dir)) \
                    $(foreach dir,$(DATA),$(CURDIR)/$(dir))
export DEPSDIR  :=  $(CURDIR)/$(BUILD)

CFILES          :=  $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
SFILES          :=  $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)))

export LD       :=  $(CC)
export OFILES   :=  $(CFILES:.c=.o) $(SFILES:.s=.o)

export INCLUDE  :=  $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                    $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                    -I$(CURDIR)/$(BUILD)
export LIBPATHS :=  $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

ifeq ($(strip $(ICON)),)
export APP_ICON :=  $(CTRULIB)/default_icon.png
else
export APP_ICON :=  $(TOPDIR)/$(ICON)
endif

export _3DSXFLAGS += --smdh=$(CURDIR)/$(TARGET).smdh

.PHONY: all clean

all: $(BUILD)
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

$(BUILD):
	@mkdir -p $@

clean:
	@echo clean ...
	@rm -fr $(BUILD) $(TARGET).3dsx $(TARGET).smdh $(TARGET).elf

#---------------------------------------------------------------------------------
else
#---------------------------------------------------------------------------------

$(OUTPUT).3dsx : $(OUTPUT).elf $(OUTPUT).smdh
$(OUTPUT).elf  : $(OFILES)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------
