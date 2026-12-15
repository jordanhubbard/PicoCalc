# Aviate

A PicoCalc image with three functions and nothing else:

1. A calculator with E6B pilot functions (wind, airspeed, altitude, time and fuel, crosswind, cloud-base rule of thumb, climb).
2. Aircraft performance from a compact pack: limits, takeoff, landing, climb, cruise, weight and balance.
3. A flight plan of up to six legs, using that same pack for cruise TAS and fuel flow.

The language model is not on the Pico. An RP2040 has 264 KB of RAM and a 320×320 screen (40×26 characters in the stock 8×12 font). `tools/poh_preprocess.py` runs on a computer, reads a POH or AFM as a PDF or as page images, and writes a few-kilobyte `ACP1` pack the device can interpolate. Every screen still says to check the current AFM. The built-in `AVEX` pack is synthetic and is not an airplane.

## Host build

From this directory:

```bash
make test
make demo
make run
```

`make test` checks the E6B math, pack interpolation, the flight plan, weight and balance, and FAT16/FAT32 reading. `make demo` prints a worked example. `make run` is the same kneeboard in the terminal (arrows, enter, escape, F1–F3 or 1–3).

## SD card

```bash
make image
```

The PicoCalc SD boot menu only lists files in the card's `firmware` folder whose names end in lowercase `.bin`. Copy `image/SD/firmware/picocalc_aviate.bin` there. The longer name matters: a short name such as `AVIATE.BIN` is stored in capitals and the menu skips it. That file is linked to run at flash offset 200 KB, which is where that menu writes it. A `.uf2` sitting next to those files is ignored.

Also copy `image/SD/AVIATE/` onto the card. Packs must use 8.3 names (`AVEX.ACP`). The firmware loads up to four `AVIATE/*.ACP` files. A file with the same ident replaces the built-in demo.

`image/SD/pico1-apps/picocalc_aviate.uf2` is the other image, for the BOOTSEL drive or for the older uf2loader menu. Do not put that file in `firmware`.

## Firmware

The UF2 target is the RP2040 (`pico`), which is the PicoCalc "pico1" slot. It needs the [Pico SDK](https://github.com/clockworkpi/PicoCalc/wiki/Setting-Up-the-Pico-SDK-on-Linux-for-Pico-Development) and an `arm-none-eabi-gcc` that includes newlib. The Homebrew `arm-none-eabi-gcc` formula does not. Use the Arm GNU toolchain and point `PICO_TOOLCHAIN_PATH` at its `bin` directory, or unpack it under `~/pico/toolchains`, which `make firmware` searches.

```bash
export PICO_SDK_PATH=$HOME/pico/pico-sdk
make firmware
make image
```

Flash `build/picocalc_aviate.uf2` by holding BOOTSEL, or copy it to `pico1-apps/` on the card and pick it from the stock loader. The image uses the stock LCD (SPI1), keyboard (I2C 0x1F), and SD socket (SPI0, CS on GPIO 17). It does not use PSRAM.

For a Pico 2, configure with `-DPICO_BOARD=pico2`.

## POH preprocessor

The model must be an OpenAI-compatible chat endpoint.

```bash
export AVIATE_LLM_API_KEY=...
export AVIATE_LLM_BASE_URL=https://api.openai.com/v1   # optional
export AVIATE_LLM_MODEL=gpt-4o                         # optional

python3 tools/poh_preprocess.py --pdf poh.pdf --pages 5-12 --out N12345.ACP
python3 tools/poh_preprocess.py --images page5.png page6.png --out N12345.ACP
python3 tools/poh_preprocess.py --from-json extract.json --out N12345.ACP
```

PDF text needs `pypdf`. A scanned page with no text layer should be passed as an image. The tool refuses missing cells, non-monotonic axes, and values that do not fit the 16-bit pack (weights up to 32767 lb, tables at most 8×6). `--pilot-checked` records that you compared the extract with the document. It does not clear the on-device warning.

`--print-prompt` shows the instructions the model is given. `--self-test` checks the encoder without calling a model.

## What the numbers are

E6B wind is the standard sine solution. True airspeed uses the troposphere pressure ratio and ignores compressibility, which is the usual light-aircraft approximation. Density altitude is 120 ft per °C from ISA. Cloud base is `(temp - dewpoint) × 400 ft`. Fuel weight defaults to 6.0 lb/gal unless the pack sets `fuel_lb_per_gal`. A performance table with no weight axis does not invent a weight correction; the value is clamped at the edge of the table and the screen says so.
