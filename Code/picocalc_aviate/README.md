# Aviate

A PicoCalc image with four functions:

1. A calculator with E6B pilot functions, including a graphical wind triangle and runway crosswind compass (plus airspeed, altitude, time and fuel, cloud-base rule of thumb, and climb).
2. Aircraft performance from a compact pack: limits, takeoff, landing, climb, cruise, weight and balance.
3. A flight plan of up to six legs, using that same pack for cruise TAS and fuel flow.
4. An offline version of Aviation's saved-aircraft weight and balance workspace, with individual seats, baggage, per-tank fuel, phase results, and a graphical CG envelope.

For the saved-aircraft calculator, press **Esc**, then **4**. See
[Weight & balance](WEIGHT_BALANCE.md) for importing the separate N198JJ and
N74628 catalog snapshots and running the terminal preview. Saved private catalog
records are not bundled in the public source or replaced with type examples.
The supplied W&B workbooks are also supported: their exact empty moments, oil
bases, missing seat-arm inputs and takeoff-only assessment scope are preserved.

The language model is not on the Pico. An RP2040 has 264 KB of RAM and a 320×320 screen (40×26 characters in the stock 8×12 font). `tools/poh_preprocess.py` runs on a computer, reads a POH or AFM as a PDF or as page images, and writes a few-kilobyte `ACP1` pack the device can interpolate. Every screen still says to check the current AFM. The built-in `AVEX` pack is synthetic and is not an airplane.

## Graphical E6B

The HDG/GS and XWIND pages include north-up vector diagrams and numeric results.
Use up/down to select the input, type digits to replace it, and left/right to
change function. Inputs and diagrams update as you type. Wind direction is
**FROM**; the orange arrow shows the direction the air moves **TO**. Use the same
angle reference for course/runway and wind: no magnetic/true conversion is applied.

The wind triangle draws air velocity in cyan, ground velocity in green and the
connecting wind velocity in orange, at a common automatic scale. The crosswind
compass draws the runway, airflow, and along/across motion components. Numeric
results distinguish headwind/tailwind and crosswind from the left/right. Calm
wind has no wind arrow; invalid inputs suppress the diagram and explain the error.
The terminal shows the same geometry with `a`, `g`, `w` and `#` symbols. These
pages reuse the navigation conventions in Aviation's shared SDK `navigation/wind.ts`.

`python3 tools/e6b_preview.py` produces four software previews with the stock font
in `.deps/e6b-preview` (wind triangle, crosswind, tailwind and missing/invalid input).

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

Also copy `image/SD/AVIATE/` onto the card. Packs must use 8.3 names (`AVEX.ACP`). The firmware loads up to eight `AVIATE/*.ACP` files. A file with the same ident replaces the built-in demo.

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

## Public aircraft references

`make pack` also builds `8KCAB.ACP` and `AA5B.ACP`. These are type references,
not registrations. Source links, page numbers, PDF checksums, chart conditions,
and omissions are recorded in `aircraft/SOURCES.txt` and staged to the SD card.
The Super Decathlon pack follows the 180 hp / 1800 lb public manual; the Tiger
pack follows the 1977-1979 AA-5B POH. Neither supplies aircraft-specific W&B.
The UI labels generic packs TYPE REF; existing registration packs remain TAIL.
Reference distance lookups require the chart's gross weight; out-of-axis inputs
are rejected. ISA cruise accepts OAT within 0.6 C of ISA. Climb remains fixed at
the displayed reference weight. Tables contain selected exact source cells.

For a tail-specific extract, use registration as `ident`, type as `name`, and
omit `type_reference` (or set false). `speeds_cas` marks limit speeds as KCAS;
`cruise_isa` restricts cruise to standard temperature. Retain chart-specific
conditions in the note and source record; do not relabel a type pack as a tail.

The restored local build uses `.deps/pico-sdk` (SDK 2.2.0),
`.deps/PicoCalc/Code` (clockworkpi/PicoCalc commit
4961fb991cd24b1c85712ab777bd940973951568), and `.deps/arm-toolchain/bin`
(Arm GNU 14.2.rel1). `make firmware` detects the local SDK and toolchain;
`AVIATE_PICOCALC_PATH` can override the board driver directory in CMake.

`make firmware` restores the LCD cursor/color extensions using
`tools/prepare_lcd.py`; the stock upstream driver lacks these Aviate APIs.

## N198JJ owner documents

`N198JJ.ACP` adds the supplied OM-603 Rev A (2004-01-13) and the W&B
worksheet for serial 1151-2014 (2014-09-17). The owner identifies the current
registration as N198JJ; the historical worksheet prints N943AM. Source PDF
and photo snapshots are in `.deps/manuals/N198JJ`; hashes, exact source pages,
chart conditions and all loading-basis calculations are in `aircraft/SOURCES.txt`.

The POH has 1950 lb takeoff/landing data and 1800 lb ISA climb/cruise data.
The W&B implementation now supports a rear passenger, the sloping forward CG
boundary, capacity/baggage checks and separate normal/acro loading results.
The full-oil operational baseline is 1340 lb @ 11.8 in, derived from the supplied
1326 lb licensed empty weight plus 14 lb drainable oil at -34 in. The photo's
1322 lb full-oil weighing precedes the unusable-fuel corrections. Default seat
and baggage arms come from the supplied handwritten POH annotations and remain
editable. This does not assert that the historical weighing reflects subsequent
equipment changes. No pilot-checked flag or maneuver approval is asserted.

Climb rate is transcribed; the time/distance/fuel shown by the existing climb
calculator are explicitly labeled estimates at the starting rate and entered
GS/GPH. The POH cumulative climb time/fuel/distance columns are not encoded.

Matching updated firmware is required for the extended ACP1 limit IDs 20-24,
forward-CG table ID 8 and inches value kind 6 (tenths). Old packs still load.
Flags: strict performance 0x20, ISA climb 0x40, full-oil baseline 0x80.
The loader supports eight profiles, scans up to 32 directory entries, ignores
hidden/system metadata, and keeps its 4 KB SD transfer buffer off the stack.
