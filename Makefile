# drip: Blood -> wasm -> C -> Xtensa. Uses the ESP-IDF libraries precompiled in the Arduino ESP32 package (3.3.11),
# without Arduino and without an ESP-IDF install.   make / make flash / make monitor / make sim
PKGS  := $(HOME)/Library/Arduino15/packages/esp32/tools
IDF   := $(PKGS)/esp32s3-libs/3.3.11
CC    := $(PKGS)/esp-x32/2601/bin/xtensa-esp32s3-elf-gcc
VAR   := qio_opi
PORT  ?= $(firstword $(wildcard /dev/cu.usbmodem*))
export PATH := $(HOME)/.blood/bin:$(PATH)

B := build
BLOOD_SRC := $(wildcard src/*.blood) package.blood
CFLAGS := @$(IDF)/flags/c_flags @$(IDF)/flags/defines -iprefix $(IDF)/include/ @$(IDF)/flags/includes \
          -I$(IDF)/$(VAR)/include -Iport -I$(B)/blood -I.tools/w2c2/w2c2 -w
# Never -funsafe-math-optimizations or -ffast-math: they cancel the rounding that Blood's sine and cosine are built on, and
# leave them only -1, 0 and 1. `make test-pie` looks.
FAST  := -O2 -mno-strict-align -fno-jump-tables -DW2C2_ALLOW_FP_CONTRACTION=1 -ffp-contract=fast -fno-math-errno -fno-trapping-math

all: $(B)/drip.bin
$(B)/drip.wasm: $(BLOOD_SRC) src/art.blood tools/wasm-ld.sh Makefile
	@mkdir -p $(B)/blood
	BLOOD_CPU=-mno-simd128 BLOOD_WASM_LD=$(CURDIR)/tools/wasm-ld.sh blood build drip --emit cdylib \
	  --target wasm32-unknown-unknown --opt 2 --wasm-stack-size 4608 -o $@
$(B)/blood/blood.c: $(B)/drip.wasm tools/wasm2c.py
	python3 tools/wasm2c.py .tools/w2c2/build/w2c2 $< $(B)/blood
$(B)/blood.o: $(B)/blood/blood.c port/port.h port/w2c2_base.h port/pie.h
	$(CC) $(CFLAGS) $(FAST) -c $< -o $@
$(B)/%.o: port/%.c $(B)/blood/blood.c port/port.h
	$(CC) $(CFLAGS) -O2 -c $< -o $@
$(B)/assets.o: $(B)/assets.bin
	printf '.section .rodata.assets,"a"\n.balign 64\n.global assets_start\nassets_start:\n.incbin "%s"\n.global assets_end\nassets_end:\n' $< > $(B)/assets.S
	$(CC) -c $(B)/assets.S -o $@
define LINK
	sed -E 's/-u _Z[0-9]+(setupv|loopv)//g' $(IDF)/flags/ld_flags > $(B)/ld_flags
	$(CC) -L$(IDF)/lib -L$(IDF)/ld -L$(IDF)/$(VAR) @$(B)/ld_flags @$(IDF)/flags/ld_scripts -Wl,-Map=$(@:elf=map) \
	  -Wl,--start-group $(filter %.o,$^) @$(IDF)/flags/ld_libs -Wl,--end-group -o $@
	$(CC:gcc=size) $@
endef
$(B)/drip.elf: $(B)/main.o $(B)/air.o $(B)/blood.o $(B)/assets.o
	$(LINK)
$(B)/%.bin: $(B)/%.elf
	esptool --chip esp32s3 elf2image --flash-mode dio --flash-freq 80m --flash-size 16MB --elf-sha256-offset 0xb0 -o $@ $< >/dev/null

BOOT := $(IDF)/bin/bootloader_qio_80m.elf
$(B)/boot.bin:
	esptool --chip esp32s3 elf2image --flash-mode dio --flash-freq 80m --flash-size 16MB -o $@ $(BOOT) >/dev/null
$(B)/part.bin: port/partitions.csv
	python3 $(HOME)/Library/Arduino15/packages/esp32/hardware/esp32/3.3.11/tools/gen_esp32part.py -q $< $@
flash: $(B)/drip.bin $(B)/boot.bin $(B)/part.bin
	esptool --chip esp32s3 --port $(PORT) --baud 921600 write-flash 0x0 $(B)/boot.bin 0x8000 $(B)/part.bin 0x10000 $(B)/drip.bin
	@cmp -s $(B)/rays.bin $(B)/rays.flashed || echo 'NOTE: the baked rays changed since they were last written: run make flash-rays'
# Every vector kernel against its Blood code, on the board. It takes the firmware's place: make flash brings that back.
$(B)/pie_test.elf: $(B)/pie_test.o $(B)/blood.o
	$(LINK)
$(B)/pie_test.o: port/pie.h
test-pie: $(B)/pie_test.bin $(B)/boot.bin $(B)/part.bin
	esptool --chip esp32s3 --port $(PORT) --baud 921600 write-flash 0x0 $(B)/boot.bin 0x8000 $(B)/part.bin 0x10000 $<
	python3 tools/board.py $(PORT) "until DONE"
clean:
	rm -rf $(B)
.PHONY: all flash test-pie clean
.SECONDARY:
$(B)/assets.bin: tools/assets.py
	uv run tools/assets.py
src/art.blood: $(B)/assets.bin
# The ray-traced shots have a partition of their own: written only when they change.
$(B)/rays.bin: tools/rays.py bake/bake.blood $(B)/assets.bin
	uv run tools/rays.py
flash-rays: $(B)/rays.bin
	esptool --chip esp32s3 --port $(PORT) --baud 921600 write-flash 0x210000 $(B)/rays.bin
	@cp $(B)/rays.bin $(B)/rays.flashed
