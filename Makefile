.DEFAULT_GOAL := all
PLATFORM ?= S1

ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO is not set)
endif

ifeq ($(PLATFORM),S2)
include $(DEVKITPRO)/libounce/switch2_rules
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
else ifeq ($(PLATFORM),S1)
include $(DEVKITPRO)/libnx/switch_rules
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
else
$(error Unsupported PLATFORM "$(PLATFORM)"; expected S1 or S2)
endif

TARGET := NovaShop_$(PLATFORM)
OBJ := build/$(PLATFORM)/main.o
CPPFLAGS += -D__SWITCH__ -I$(LIBNX)/include -I$(PORTLIBS)/include
CFLAGS += $(ARCH) -O2 -Wall -ffunction-sections -fdata-sections
LDFLAGS += -specs=$(LIBNX)/switch.specs $(ARCH) -Wl,--gc-sections
LIBS := $(shell PKG_CONFIG_LIBDIR=$(PORTLIBS)/lib/pkgconfig pkg-config --static --libs libcurl libarchive) -lz -lnx

.PHONY: all clean
all: $(TARGET).nro

$(OBJ): source/main.c source/ui.h source/font.h source/archives.h source/resume.h Makefile
	@mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -c $< -o $@

$(TARGET).elf: $(OBJ)
	$(CC) $(LDFLAGS) -o $@ $^ $(OVERLAY_LIBPATHS) -L$(LIBNX)/lib -L$(PORTLIBS)/lib $(LIBS)

$(TARGET).nro: $(TARGET).elf
	elf2nro $< $@

clean:
	rm -rf build/S1 build/S2
	rm -f NovaShop_S1.elf NovaShop_S1.nro NovaShop_S2.elf NovaShop_S2.nro
