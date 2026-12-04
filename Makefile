ifeq ($(strip $(DEVKITPRO)),)
$(error DEVKITPRO is not set)
endif

ifeq ($(PLATFORM),S2)
include $(DEVKITPRO)/libounce/switch2_rules
TARGET := NovaShop_S2
ARCH := $(SWITCH2_CPU) -mtp=soft -fPIE
SDK := $(DEVKITPRO)/libounce
PLATFORM_FLAGS := -DNOVASHOP_S2
S2_PORT := -I$(DEVKITPRO)/portlibs/switch2/include
S2_LIB := -L$(DEVKITPRO)/portlibs/switch2/lib
else
include $(DEVKITPRO)/libnx/switch_rules
TARGET := NovaShop_S1
ARCH := -march=armv8-a+crc+crypto -mtune=cortex-a57 -mtp=soft -fPIE
SDK := $(DEVKITPRO)/libnx
endif

PORT := $(DEVKITPRO)/portlibs/switch
ENGINE_ROOT := .deps/torrent-player
ENGINE := $(ENGINE_ROOT)/engine
BUILD := build/$(TARGET)
ENGINE_C := bencode torrent torrentfs peer swarm magnet udp_tracker dht dhtclient udpdiag
ENGINE_CXX := utp utp_utils utpbridge
OBJECTS := $(patsubst source/%.c,$(BUILD)/%.o,$(wildcard source/*.c)) \
           $(addprefix $(BUILD)/engine/,$(addsuffix .o,$(ENGINE_C) $(ENGINE_CXX)))

CPPFLAGS := -DPOSIX -DNOVASHOP_CONSOLE $(PLATFORM_FLAGS) -I$(SDK)/include $(S2_PORT) -I$(PORT)/include \
            -I$(ENGINE) -I$(ENGINE_ROOT)/include
CFLAGS := -std=gnu11 -O2 -Wall -ffunction-sections -fdata-sections $(ARCH)
CXXFLAGS := -std=gnu++17 $(filter-out -std=gnu11,$(CFLAGS))
LDFLAGS := -specs=$(SDK)/switch.specs $(ARCH) -Wl,--gc-sections -L$(SDK)/lib $(S2_LIB) -L$(PORT)/lib
LIBS := $(shell PKG_CONFIG_LIBDIR=$(PORT)/lib/pkgconfig pkg-config --static --libs libcurl json-c expat) \
        -lmbedtls -lmbedx509 -lmbedcrypto -lz -lnx

.PHONY: all clean
all: $(TARGET).nro

$(ENGINE_ROOT)/.ready: deps/fetch-torrent-engine.sh deps/torrent-engine.patch
	mkdir -p .deps
	sh deps/fetch-torrent-engine.sh "$(ENGINE_ROOT)"

$(BUILD)/%.o: source/%.c $(ENGINE_ROOT)/.ready
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $< -o $@

$(addprefix $(BUILD)/engine/,$(addsuffix .o,$(ENGINE_C))): $(BUILD)/engine/%.o: $(ENGINE_ROOT)/.ready
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) -MMD -MP -c $(ENGINE)/$*.c -o $@

$(addprefix $(BUILD)/engine/,$(addsuffix .o,$(ENGINE_CXX))): $(BUILD)/engine/%.o: $(ENGINE_ROOT)/.ready
	mkdir -p $(@D)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -MMD -MP -c $(ENGINE)/$*.cpp -o $@

$(TARGET).elf: $(OBJECTS)
	$(CXX) $(LDFLAGS) -o $@ $^ $(LIBS)

$(TARGET).nro: $(TARGET).elf $(ENGINE_ROOT)/.ready
	mkdir -p $(BUILD)/romfs
	cp $(ENGINE_ROOT)/assets/cacert.pem $(BUILD)/romfs/cacert.pem
	cp $(ENGINE_ROOT)/LICENSE $(BUILD)/romfs/torrent-engine-license.txt
	elf2nro $< $@ --romfsdir=$(BUILD)/romfs

clean:
	rm -rf build NovaShop_S1.elf NovaShop_S1.nro NovaShop_S2.elf NovaShop_S2.nro

-include $(wildcard $(BUILD)/*.d $(BUILD)/engine/*.d)
