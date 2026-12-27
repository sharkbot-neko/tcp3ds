ifeq ($(strip $(DEVKITARM)),)
$(error DEVKITARM is not set; install devkitPro 3DS tools)
endif
TOPDIR ?= $(CURDIR)
include $(DEVKITARM)/3ds_rules
.DEFAULT_GOAL := all

TARGET := tcp3ds
BUILD := build
SOURCES := source
INCLUDES := include
override SYS_UNIQUE_ID := 0xF1D4
SYS_ID_HEX := F1D4
SYS_TITLE_ID := 0004013000F1D402
ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CFLAGS := -g -Wall -Wextra -O2 -mword-relocations -ffunction-sections $(ARCH)
CFLAGS += $(INCLUDE) -D__3DS__
LDFLAGS := -specs=3dsx.specs -g $(ARCH) -Wl,-Map,$(notdir $*.map)
LIBS := -lctru -lm
LIBDIRS := $(CTRULIB)
LD := $(DEVKITARM)/bin/arm-none-eabi-gcc

CC := $(DEVKITARM)/bin/arm-none-eabi-gcc
SOURCES_C := $(wildcard source/*.c)
SOURCES_S := $(wildcard source/*.s)
OBJECTS := $(patsubst source/%.c,$(BUILD)/%.o,$(SOURCES_C)) $(patsubst source/%.s,$(BUILD)/%.o,$(SOURCES_S))
ARCH := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
.PHONY: all sysmodule clean
all: $(TARGET).3dsx
$(BUILD):
	@mkdir -p $@
$(BUILD)/%.o: source/%.c | $(BUILD)
	$(CC) -c $< -o $@ -MMD -MP -MF $(BUILD)/$*.d $(CFLAGS) $(ARCH) -Iinclude -I$(CTRULIB)/include
$(BUILD)/%.o: source/%.s | $(BUILD)
	$(CC) -c $< -o $@ $(ARCH)
$(TARGET).elf: $(OBJECTS)
	$(CC) -specs=3dsx.specs $(ARCH) -Wl,-Map,$(TARGET).map $^ -L$(CTRULIB)/lib -lctru -lm -o $@
$(TARGET).3dsx: $(TARGET).elf $(TARGET).smdh romfs/tcp3ds.cxi
	$(DEVKITPRO)/tools/bin/3dsxtool $(TARGET).elf $@ --smdh=$(TARGET).smdh --romfs=romfs

$(TARGET).smdh: assets/tcp3ds_icon.png
	$(DEVKITPRO)/tools/bin/smdhtool.exe --create "TCP3DS" "TCP debugger launcher" "tcp3ds" assets/tcp3ds_icon.png $@

romfs/tcp3ds.cxi: $(SYS_TITLE_ID).cxi
	@mkdir -p romfs
	cp $< $@

# Build a custom-ID Luma external module; it does not replace an existing system title.
SYS_TARGET := $(SYS_TITLE_ID)
SYS_OBJECTS := build/sys_main.o build/sys_protocol.o build/sys_luma_svc.o build/ar_engine.o build/ar_memory.o
sysmodule:
	$(MAKE) $(SYS_TARGET).cxi SYS_UNIQUE_ID=$(SYS_UNIQUE_ID)
build/sys_main.o: sysmodule/main.c include/protocol.h sysmodule/ar_memory.h | $(BUILD)
	$(CC) -c $< -o $@ $(CFLAGS) $(ARCH) -Iinclude -I$(CTRULIB)/include
build/sys_protocol.o: source/protocol.c include/protocol.h | $(BUILD)
	$(CC) -c $< -o $@ $(CFLAGS) $(ARCH) -Iinclude -I$(CTRULIB)/include
build/sys_luma_svc.o: sysmodule/luma_svc.s | $(BUILD)
	$(CC) -c $< -o $@ $(ARCH)
build/ar_engine.o: sysmodule/ar_engine.c sysmodule/ar_engine.h sysmodule/ar_memory.h | $(BUILD)
	$(CC) -c $< -o $@ $(CFLAGS) $(ARCH) -Iinclude -Isysmodule -I$(CTRULIB)/include
build/ar_memory.o: sysmodule/ar_memory.c sysmodule/ar_memory.h sysmodule/luma_svc.s | $(BUILD)
	$(CC) -c $< -o $@ $(CFLAGS) $(ARCH) -Isysmodule -I$(CTRULIB)/include
$(SYS_TARGET).elf: $(SYS_OBJECTS)
	$(CC) -specs=3dsx.specs $(ARCH) -Wl,-Map,$@.map $^ -L$(CTRULIB)/lib -lctru -lm -o $@
$(SYS_TARGET).cxi: $(SYS_TARGET).elf sysmodule/tcp3ds.rsf
	$(DEVKITPRO)/tools/bin/makerom.exe -f cxi -rsf sysmodule/tcp3ds.rsf -DSYS_UNIQUE_ID=$(SYS_UNIQUE_ID) -elf $< -target t -ignoresign -o $@
clean:
	$(RM) -r $(BUILD) $(TARGET).elf $(TARGET).3dsx $(TARGET).smdh $(TARGET).map $(SYS_TARGET).elf $(SYS_TARGET).elf.map $(SYS_TARGET).cxi romfs/tcp3ds.cxi
-include $(wildcard $(BUILD)/*.d)
