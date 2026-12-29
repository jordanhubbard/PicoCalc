# Aviate kneeboard for the PicoCalc.
# Host checks always run here. The UF2 needs the Pico SDK and an ARM compiler.

CC ?= cc
CFLAGS ?= -std=c11 -Wall -Wextra -Werror -O2 -Iinclude
LDFLAGS ?= -lm

CORE := src/e6b.c src/acp.c src/plan.c src/fat.c
PACK := aircraft/avex_demo.acp
REAL_PACKS := aircraft/8KCAB.ACP aircraft/AA5B.ACP aircraft/N198JJ.ACP
EMBED := src/demo_pack.c

.PHONY: all test demo run pack firmware image clean self-test

all: test demo

pack: $(PACK) $(EMBED) $(REAL_PACKS)

aircraft/%.ACP: aircraft/%.json tools/poh_preprocess.py
	python3 tools/poh_preprocess.py --from-json $< --out $@

$(PACK) $(EMBED): aircraft/avex_demo.json tools/poh_preprocess.py
	python3 tools/poh_preprocess.py --from-json aircraft/avex_demo.json --out $(PACK) --emit-c $(EMBED)

test_aviate: $(PACK) $(EMBED) test/test_aviate.c $(wildcard include/*.h) $(CORE)
	$(CC) $(CFLAGS) -o test_aviate test/test_aviate.c $(CORE) $(EMBED) $(LDFLAGS)

aviate: $(PACK) $(EMBED) src/main_host.c src/ui.c $(wildcard include/*.h) $(CORE)
	$(CC) $(CFLAGS) -o aviate src/main_host.c src/ui.c $(CORE) $(EMBED) $(LDFLAGS)

test: pack test_aviate
	./test_aviate $(PACK) $(REAL_PACKS)
	python3 tools/poh_preprocess.py --self-test

demo: aviate
	./aviate demo

run: aviate
	./aviate

self-test: test

firmware: pack
	@if [ -d .deps/PicoCalc/Code/picocalc_helloworld/lcdspi ]; then python3 tools/prepare_lcd.py; fi
	@set -e; \
	sdk="$${PICO_SDK_PATH:-}"; \
	if [ -z "$$sdk" ] && [ -d .deps/pico-sdk ]; then sdk="$$PWD/.deps/pico-sdk"; fi; \
	if [ -z "$$sdk" ] && [ -d "$$HOME/pico/pico-sdk" ]; then sdk="$$HOME/pico/pico-sdk"; fi; \
	if [ -z "$$sdk" ]; then echo "Set PICO_SDK_PATH to the Pico SDK"; exit 1; fi; \
	tool="$${PICO_TOOLCHAIN_PATH:-}"; \
	if [ -z "$$tool" ] && [ -d .deps/arm-toolchain/bin ]; then tool="$$PWD/.deps/arm-toolchain/bin"; fi; \
	if [ -z "$$tool" ]; then \
	  gccbin=$$(find "$$HOME/pico/toolchains" /Applications/ArmGNUToolchain -name arm-none-eabi-gcc -type f 2>/dev/null | head -1); \
	  if [ -n "$$gccbin" ]; then tool=$$(dirname "$$gccbin"); fi; \
	fi; \
	if [ -n "$$tool" ]; then echo "Using toolchain $$tool"; fi; \
	cmake -S . -B build -DPICO_SDK_PATH="$$sdk" $${tool:+-DPICO_TOOLCHAIN_PATH="$$tool"}; \
	cmake --build build -j

image: pack
	mkdir -p image/SD/AVIATE image/SD/pico1-apps image/SD/firmware
	cp $(PACK) image/SD/AVIATE/AVEX.ACP
	cp $(REAL_PACKS) image/SD/AVIATE/
	cp aircraft/SOURCES.txt image/SD/AVIATE/SOURCES.TXT
	cp sd/README.txt image/SD/AVIATE/README.TXT
	@if [ -f build/picocalc_aviate.uf2 ]; then \
		cp build/picocalc_aviate.uf2 image/SD/pico1-apps/picocalc_aviate.uf2; \
	fi
	@if [ -f build/picocalc_aviate_sd.bin ]; then \
		python3 -c 'import pathlib; src=pathlib.Path("build/picocalc_aviate_sd.bin"); dst=pathlib.Path("image/SD/firmware/picocalc_aviate.bin"); data=src.read_bytes(); data += b"\xff" * ((-len(data)) % 4096); dst.write_bytes(data); old=pathlib.Path("image/SD/firmware/AVIATE.BIN"); old.unlink(missing_ok=True); print("staged", dst, len(data), "bytes")'; \
	fi
	@echo "SD tree is in image/SD"

clean:
	rm -rf build aviate test_aviate image $(PACK) $(EMBED)
