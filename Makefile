#---------------------------------------------------------------------------------
.SUFFIXES:
#---------------------------------------------------------------------------------

ifeq ($(strip $(DEVKITPRO)),)
$(error "Please set DEVKITPRO in your environment. export DEVKITPRO=<path to>/devkitpro")
endif

TOPDIR ?= $(CURDIR)
include $(DEVKITPRO)/libnx/switch_rules

TARGET := Orpheus
BUILD := build
SOURCES := src
INCLUDES := src deps

APP_TITLE := Orpheus
APP_DESCRIPTION := Minimalist local audio player for UI & audio study
APP_AUTHOR := Orpheus
APP_VERSION := 1.3.0
APP_ICON := icon.jpg

#---------------------------------------------------------------------------------
# options for code generation
#---------------------------------------------------------------------------------
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE

CFLAGS := -g -O3 -fno-math-errno -Wall -ffunction-sections $(ARCH)

CFLAGS += $(INCLUDE) -D__SWITCH__

CXXFLAGS := $(CFLAGS) -fno-rtti -fno-exceptions -std=gnu++17

ASFLAGS := -g $(ARCH)

LDFLAGS = -specs=$(DEVKITPRO)/libnx/switch.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)

LIBS := -lnx -lpthread -lm

PORTLIBS := $(DEVKITPRO)/portlibs/switch
LIBDIRS := $(PORTLIBS) $(DEVKITPRO)/libnx
PKG_CONFIG := $(PORTLIBS)/bin/aarch64-none-elf-pkg-config
FFMPEG_LIBS := $(shell $(PKG_CONFIG) --static --libs libavformat libavcodec libswscale libswresample libavutil 2>/dev/null)
FFMPEG_CFLAGS := $(shell $(PKG_CONFIG) --cflags libavformat libavcodec libswscale libswresample libavutil 2>/dev/null)
ifeq ($(strip $(FFMPEG_LIBS)),)
FFMPEG_LIBS := $(shell PKG_CONFIG_PATH=$(PORTLIBS)/lib/pkgconfig pkg-config --static --libs libavformat libavcodec libswscale libswresample libavutil 2>/dev/null)
FFMPEG_CFLAGS := $(shell PKG_CONFIG_PATH=$(PORTLIBS)/lib/pkgconfig pkg-config --cflags libavformat libavcodec libswscale libswresample libavutil 2>/dev/null)
endif
ifneq ($(strip $(FFMPEG_LIBS)),)
$(info [Orpheus] switch-ffmpeg detected: enabling multi-format video + 1280x720 cinema fullscreen)
CFLAGS += -DORPHEUS_SWITCH_FFMPEG=1 $(FFMPEG_CFLAGS)
LIBS := $(FFMPEG_LIBS) $(LIBS)
else
$(warning [Orpheus] switch-ffmpeg NOT found via $(PKG_CONFIG); building audio-only Switch NRO)
endif

#---------------------------------------------------------------------------------
# list of directories containing libraries, this must be the top level
# containing include and lib
#---------------------------------------------------------------------------------
ifneq ($(BUILD),$(notdir $(CURDIR)))
#---------------------------------------------------------------------------------

export OUTPUT := $(CURDIR)/$(TARGET)
export TOPDIR := $(CURDIR)

export VPATH := $(foreach dir,$(SOURCES),$(CURDIR)/$(dir))

export DEPSDIR := $(CURDIR)/$(BUILD)

CFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.c)))
SFILES := $(foreach dir,$(SOURCES),$(notdir $(wildcard $(dir)/*.s)) $(notdir $(wildcard $(dir)/*.S)))

export LD := $(CXX)

export OFILES := $(CFILES:.c=.o) $(patsubst %.S,%.o,$(SFILES:.s=.o))

export INCLUDE := $(foreach dir,$(INCLUDES),-I$(CURDIR)/$(dir)) \
                  $(foreach dir,$(LIBDIRS),-I$(dir)/include) \
                  -I$(CURDIR)/$(BUILD)

export LIBPATHS := $(foreach dir,$(LIBDIRS),-L$(dir)/lib)

export NROFLAGS += --icon=$(CURDIR)/$(APP_ICON)
export NROFLAGS += --nacp=$(CURDIR)/$(TARGET).nacp

.PHONY: $(BUILD) all clean

#---------------------------------------------------------------------------------
all: $(BUILD)

$(BUILD):
	@[ -d $@ ] || mkdir -p $@
	@$(MAKE) --no-print-directory -C $(BUILD) -f $(CURDIR)/Makefile

#---------------------------------------------------------------------------------
clean:
	@echo clean ...
	@rm -fr $(BUILD) $(OUTPUT).elf $(OUTPUT).nro $(OUTPUT).nacp $(OUTPUT).lst

#---------------------------------------------------------------------------------
else

DEPENDS := $(OFILES:.o=.d)

#---------------------------------------------------------------------------------
# main targets
#---------------------------------------------------------------------------------
$(OUTPUT).nro: $(OUTPUT).elf $(OUTPUT).nacp
	@echo built ... $(notdir $@)
	@elf2nro $< $@ $(NROFLAGS)

$(OUTPUT).nacp: $(OUTPUT).elf
	@echo generating ... $(notdir $@)
	@nacptool --create "Orpheus" "Orpheus" "$(APP_VERSION)" $@

$(OUTPUT).elf: $(OFILES)

-include $(DEPSDIR)/*.d

#---------------------------------------------------------------------------------------
endif
#---------------------------------------------------------------------------------------
