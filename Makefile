# Galaga '88 for the Adafruit Fruit Jam.
#
#   make            firmware: build/galaga88.uf2 (CMake + Ninja, Pico SDK from picox)
#   make host       host harness: build/host/ns1host (runs the emulator core on Linux)
#   make clean
#
# ROMSET=galaga88 (default, World), galaga88j (Japan), galaga88o (older World p6)

TOP = $(shell realpath .)
PICOX ?= $(HOME)/personal/picox
EXT = $(PICOX)/ext
BLD_PATH = $(TOP)/build
ROMSET ?= galaga88

BOARD = adafruit_fruit_jam
COMPILER = pico_arm_cortex_m33_gcc
PLATFORM = rp2350-arm-s

.PHONY: all
all: check_ext
	cmake -GNinja -S $(TOP)/src -B $(BLD_PATH) \
		-DPICO_SDK_PATH=$(EXT)/sdk \
		-DPICO_TOOLCHAIN_PATH=$(EXT)/usr/bin \
		-Dpicotool_DIR=$(EXT)/usr/lib/cmake/picotool \
		-Dpioasm_DIR=$(EXT)/usr/lib/cmake/pioasm \
		-DPICO_PLATFORM=$(PLATFORM) \
		-DPICO_COMPILER=$(COMPILER) \
		-DPICO_BOARD=$(BOARD) \
		-DROMSET=$(ROMSET)
	ninja -C $(BLD_PATH)

.PHONY: host
host:
	cmake -GNinja -S $(TOP)/src/host -B $(BLD_PATH)/host
	ninja -C $(BLD_PATH)/host
	python3 -I $(TOP)/tools/mkroms.py $(TOP)/roms $(ROMSET) $(BLD_PATH)/host/$(ROMSET).rom

.PHONY: check_ext
check_ext:
	@test -x $(EXT)/usr/bin/arm-none-eabi-gcc -a -d $(EXT)/sdk || \
		{ echo "picox SDK/tools not found under $(EXT): run make in $(PICOX), or set PICOX"; exit 1; }

.PHONY: clean
clean:
	-rm -rf $(BLD_PATH)
