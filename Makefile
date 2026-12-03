ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO is not set)
endif
ifeq ($(PLATFORM),S2)
include $(DEVKITPRO)/libounce/switch2_rules
TARGET := NovaShop_S2
ARCH := $(SWITCH2_CPU)
SDK := $(DEVKITPRO)/libounce
else
include $(DEVKITPRO)/libnx/switch_rules
TARGET := NovaShop_S1
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft
SDK := $(DEVKITPRO)/libnx
endif
PORT := $(DEVKITPRO)/portlibs/switch
CFLAGS := -O2 -Wall -ffunction-sections -fdata-sections $(ARCH) -I$(SDK)/include -I$(PORT)/include
LDFLAGS := -specs=$(SDK)/switch.specs $(ARCH) -Wl,--gc-sections -L$(SDK)/lib -L$(PORT)/lib
LIBS := $(shell PKG_CONFIG_PATH=$(PORT)/lib/pkgconfig pkg-config --static --libs libcurl) -lnx
.PHONY: all clean
all: $(TARGET).nro
$(TARGET).elf: source/main.c
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $< $(LIBS)
$(TARGET).nro: $(TARGET).elf
	elf2nro $< $@
clean:
	rm -f NovaShop_S1.elf NovaShop_S1.nro NovaShop_S2.elf NovaShop_S2.nro
