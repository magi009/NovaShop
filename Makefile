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
BUILD := build/$(PLATFORM)
ENGINE_ROOT := .deps/torrent-player
ENGINE := $(ENGINE_ROOT)/engine
ENGINE_C := bencode torrent torrentfs peer swarm magnet udp_tracker dht dhtclient udpdiag
ENGINE_CXX := utp utp_utils utpbridge
OBJ := $(patsubst source/%.c,$(BUILD)/%.o,$(wildcard source/*.c)) \
       $(addprefix $(BUILD)/engine/,$(addsuffix .o,$(ENGINE_C) $(ENGINE_CXX)))
CPPFLAGS += -D__SWITCH__ -DNOVASHOP_CONSOLE -DPOSIX -I$(LIBNX)/include -I$(PORTLIBS)/include \
            -I$(ENGINE) -I$(ENGINE_ROOT)/include
CFLAGS += -std=gnu11 $(ARCH) -O2 -Wall -ffunction-sections -fdata-sections
CXXFLAGS += -std=gnu++17 $(filter-out -std=gnu11,$(CFLAGS))
LDFLAGS += -specs=$(LIBNX)/switch.specs $(ARCH) -Wl,--gc-sections
LIBS := $(shell PKG_CONFIG_LIBDIR=$(PORTLIBS)/lib/pkgconfig pkg-config --static --libs libcurl libarchive) \
        -ljson-c -lexpat -lmbedtls -lmbedx509 -lmbedcrypto -lz -lnx

.PHONY: all clean
all: $(TARGET).nro

$(ENGINE_ROOT)/.ready: deps/fetch-torrent-engine.sh deps/torrent-engine.patch
	mkdir -p .deps
	sh deps/fetch-torrent-engine.sh "$(ENGINE_ROOT)"

$(BUILD)/%.o: source/%.c $(ENGINE_ROOT)/.ready Makefile
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(addprefix $(BUILD)/engine/,$(addsuffix .o,$(ENGINE_C))): $(BUILD)/engine/%.o: $(ENGINE_ROOT)/.ready Makefile
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $(ENGINE)/$*.c -o $@

$(addprefix $(BUILD)/engine/,$(addsuffix .o,$(ENGINE_CXX))): $(BUILD)/engine/%.o: $(ENGINE_ROOT)/.ready Makefile
	mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $(ENGINE)/$*.cpp -o $@

$(TARGET).elf: $(OBJ)
	$(CXX) $(LDFLAGS) -o $@ $^ $(OVERLAY_LIBPATHS) -L$(LIBNX)/lib -L$(PORTLIBS)/lib $(LIBS)

$(TARGET).nro: $(TARGET).elf $(ENGINE_ROOT)/.ready
	mkdir -p $(BUILD)/romfs
	cp $(ENGINE_ROOT)/assets/cacert.pem $(BUILD)/romfs/cacert.pem
	cp $(ENGINE_ROOT)/LICENSE $(BUILD)/romfs/torrent-engine-license.txt
	elf2nro $< $@ --romfsdir=$(BUILD)/romfs

clean:
	rm -rf build/S1 build/S2
	rm -f NovaShop_S1.elf NovaShop_S1.nro NovaShop_S2.elf NovaShop_S2.nro

-include $(OBJ:.o=.d)
