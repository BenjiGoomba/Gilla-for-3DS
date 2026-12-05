ifeq ($(strip $(DEVKITARM)),)
$(error "Please set DEVKITARM in your environment.")
endif

include $(DEVKITARM)/3ds_rules

TARGET     := gilla_3ds
ICON_PNG   := icon.png
BANNER_PNG := banner.png
BANNER_WAV := audio.wav
RSF_FILE   := gilla_3ds.rsf

BANNERTOOL ?= bannertool
MAKEROM    ?= makerom

ARCH     := -march=armv6k -mtune=mpcore -mfloat-abi=hard -mtp=soft
CXXFLAGS := -O2 -Wall -fno-rtti -fno-exceptions -std=gnu++17 $(ARCH) -I$(CTRULIB)/include -D__3DS__
LDFLAGS  := -specs=3dsx.specs $(ARCH) -L$(CTRULIB)/lib
LIBS     := -lcitro3d -lctru -lm

.PHONY: all 3dsx cia clean

all: 3dsx

3dsx: $(TARGET).3dsx

$(TARGET).elf: main.cpp
	$(CXX) $(CXXFLAGS) $< -o $@ $(LDFLAGS) $(LIBS)

$(TARGET).3dsx: $(TARGET).elf
	$(3DSXTOOL) $< $@

$(TARGET).smdh: $(ICON_PNG)
	$(BANNERTOOL) makesmdh -s "GILLA 3DS" -l "GILLA VR Demake for 3DS" -p "Gilla3DS" -i $(ICON_PNG) -o $@

$(TARGET).bnr: $(BANNER_PNG) $(BANNER_WAV)
	$(BANNERTOOL) makebanner -i $(BANNER_PNG) -a $(BANNER_WAV) -o $@

cia: $(TARGET).elf $(TARGET).smdh $(TARGET).bnr $(RSF_FILE)
	$(MAKEROM) -f cia -o $(TARGET).cia -rsf $(RSF_FILE) -target t -exefslogo -elf $(TARGET).elf -icon $(TARGET).smdh -banner $(TARGET).bnr

clean:
	rm -f $(TARGET).elf $(TARGET).3dsx $(TARGET).smdh $(TARGET).bnr $(TARGET).cia
