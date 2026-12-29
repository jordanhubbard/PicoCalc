# Offline Aviation weight & balance

The PicoCalc workspace follows Aviation's **choose a tail → setup → your load → fuel &
mission → results → CG envelope** flow. It uses the same pounds, inches, US
gallons, actual empty moment, station/group limits and phase terminology. The
320×320 display uses the stock 8×12 font with blue navigation, green numeric-fit
status and orange limits/input messages. The envelope is drawn as vectors over
the text screen without a framebuffer. The host terminal uses a text plot.

Open it with **Esc**, then **4** from Aviate. Left/right changes page; up/down
chooses an aircraft or field. Digits replace the selected value. Enter commits
and advances; Esc commits and returns to Aviate. Each tail retains its own load
in RAM until power off. Workbook snapshots retain their explicitly saved loading
values; other load fields start visibly at zero. A missing required seat arm
stays unset until entered on Setup. An occupied crew seat needs a positive weight.

Setup holds any declared editable station arms, oil onboard and the optional
normal/acrobatic category selector (0/1). Oil uses the source workbook's recorded
empty basis: its reference quantity, added mass at that reference, density and
arm. A negative oil adjustment removes only the difference from the recorded
basis; it never replaces the recorded empty-weight/moment pair. Category changes
apply the declared maximum, zero baggage for acrobatics, and the corresponding
upper envelope boundary.

Fuel is entered for each tank: ramp gallons, taxi burn and trip burn. Trip burn
excludes taxi. Tank quantities vary linearly during each of the two explicit burn
legs. There is no automatic tank selection, equal split, burn-order search,
mission-rate estimate or reserve assumption. Model sequential tank use as a
different profile/workflow; do not use a simultaneous draw to represent it.
Zero fuel is reported as a separate mass condition and is not another burn leg.

## Import the two actual saved profiles

The supplied N198JJ and N74628 workbooks can be imported directly, read-only:

```sh
python3 tools/wb_import.py --xlsx /path/to/N198JJ_Weight_and_Balance.xlsx \
  --tail N198JJ --out-dir .deps/wb
python3 tools/wb_import.py --xlsx /path/to/N74628_Weight_and_Balance.xlsx \
  --tail N74628 --out-dir .deps/wb
```

The reader follows named sheets and specific cells, preserves the recorded empty
moments rather than rounded CGs, and checks key cached formula results against
their underlying inputs. It does not modify the files, execute macros/external
links, or recalculate Excel. Changed layouts or inconsistent cached totals are
refused for review. A source arithmetic flag remains visible on the aircraft and
results pages.

N198JJ's active pilot arm is `Garmin setup!C22`. The updated workbook uses the
explicit seat selector at C73, approximate Forward/Aft reference arms at C74:C75,
and manual entry at C76. The saved selection remains unselected. On PicoCalc Setup,
select the pilot-arm field and press **F** for Forward, **A** for Aft, or type a
manual arm and press Enter. There is no automatic seat-position choice.

The approximate +13.0 in Forward and +16.0 in Aft values are read from the labeled
pilot lines on American Champion [SL448, May 21 2018, p.2](https://www.americanchampionaircraft.com/_files/ugd/a61c16_8976c3af263c48d4a0625f52d73ceb16.pdf).
Its 8KCAB 180 HP serial range includes this aircraft. They are graph readings,
not printed numerical specifications. The TCDS A21CE front-seat station is +14 in;
that nominal station does not identify the actual adjustable seat position.
Confirm the actual position and aircraft AFM before choosing an arm. Its licensed
empty pair and drainable-oil addition remain separate. N74628 uses the recorded
empty pair and the workbook's owner-confirmed oil quantity already included in
that record. The imports use the exact passenger/baggage arms supplied in their
respective workbooks, without borrowing a different model-year type reference.

Both workbooks explicitly assess **takeoff W&B only**. Their profiles show a
takeoff point, leave ramp/landing/zero-fuel results and fuel-burn assessment
marked **not assessed**, and expose usable fuel at takeoff after taxi. They do
not infer individual seat/restraint limits from the gross-weight limit. The
numeric status therefore means only the worksheet's declared W&B checks; the
screen explicitly states that individual seat limits are not assessed.

Alternatively, use an existing local copy of Aviation's private catalog, or a
coherent JSON export containing
the selected tail, its bound configuration revision, and its current empty
record. These are separate from the older `aircraft/N198JJ.json` performance
pack; the importer never substitutes that pack for a saved catalog profile.

From `Code/picocalc_aviate`:

```sh
python3 tools/wb_import.py --database /path/to/library.sqlite3 \
  --tail N198JJ --tail N74628 --out-dir .deps/wb
```

For JSON instead, replace `--database ...` with `--catalog /path/to/records.json`.
The JSON can be an array of catalog records or an object with an `items` array;
all pages must be included. The SQLite importer opens the existing database
read-only, in one read transaction. It does not initialize a Store, alter values,
advance revisions, or issue reviews.

Each `.WBP` retains a SHA-256 snapshot fingerprint. Adjacent `.snapshot.json`
manifests retain the original catalog records or workbook SHA-256, cell values,
formulas and reconciliation evidence, plus the complete resolved profile.
Output files are created with mode 0600. Keep those private
files under ignored `.deps/wb`; only the `.WBP` files are copied to the SD image.
The generic `aviate/wb@1` format used by `aircraft/wb_demo.json` is also accepted
with `--profile`. That example is entirely synthetic.

For catalog input, the importer checks exact tail/configuration/empty-record bindings, matching
datums and the supported `basic-empty-includes-unusable` convention. It carries
the empty moment at binary64 precision without an oil or unusable-fuel
correction. Shared occupant stations become separate seat inputs while retaining
their combined station limit. It refuses missing essential geometry, unsupported
fuel quantity bases, stale bindings, and profiles exceeding device bounds.
Unknown optional phase/station limits remain unknown. Catalog assessments report
incomplete data; workbook assessments explicitly leave checks outside the sheet's
scope unassessed. Explicit not-applicable phase limits retain that distinction.
The device reads WBP1 versions 1, 2 and 3. Version 2 adds setup, oil,
category, scope and saved-load metadata. Version 3 appends a station mask and
Forward/Aft arm pairs for optional seat presets; install the matching firmware.

## Run and install

```sh
make test
./aviate wb .deps/wb/N198JJ.WBP .deps/wb/N74628.WBP
make firmware
make image
```

The normal host kneeboard also loads those two paths when present. When saved
profiles are loaded, Performance's W&B page opens this same workspace, so the
older ACP's rounded/full-oil assumptions cannot appear as the saved tail result.
Copy
`image/SD/AVIATE/*.WBP` to the card's `AVIATE` directory, alongside the existing
`.ACP` packs. Install the matching `image/SD/firmware/picocalc_aviate.bin` through
the SD boot menu, or use `image/SD/pico1-apps/picocalc_aviate.uf2` with BOOTSEL.
A missing or invalid profile is not replaced by another aircraft's values.
`WB n ERR` in the SD status indicates a rejected, duplicate or excess profile.

For an immediate demonstration without private records:

```sh
make wb-demo
python3 tools/wb_preview.py
```

The preview uses the actual scripted screen output and stock bitmap font. It
writes six 320×320 PNGs and a contact sheet in `.deps/wb-preview`. It is a
software preview, not a photograph or hardware test. An optional `--font` argument
selects the checked-out PicoCalc `font1.h` when the local dependency is absent.
Use `--profile .deps/wb/N74628.WBP --out-dir .deps/wb-preview-n74628` to render a
private snapshot's actual saved values. These preview files must remain local.

`aviate wb-calc profile.WBP station-lb... ramp taxi trip...` returns JSON for a
noninteractive assessment. Supply station weights in profile order, followed by
one ramp/taxi/trip triple per tank.
Optional `--arm=INDEX:INCHES`, `--oil=QUARTS` and `--acro` select the same explicit
setup inputs as the UI. Arm indices start at zero and must be declared editable.
Takeoff-only snapshots require taxi/trip burn to stay zero and serialize
`path_checked: false, path_ok: null`.

## Numerical scope and verification

The engine checks ramp, takeoff, landing and zero-fuel weight limits, seat/crew
occupancy, per-station and combined group maxima, tank capacities, explicit fuel
balance rules, and the complete entered fuel path. Fuel-moment curves are split
at their quantity knots. Linear weight/moment intervals are split at envelope
knots, and quadratic clearance extrema are checked between phase points. The
plot's 65 display samples do not decide whether a load fits.

Limits: four saved profiles; twelve independent stations; four fuel tanks;
32 CG-envelope rows; sixteen moment-curve rows per tank; eight station groups;
eight fuel rules; 8 KB per file. Missing, malformed, nonfinite, over-capacity or
over-burn inputs are refused or reported as incomplete. No clamping creates a
passing result.

`make test` covers the existing Aviate checks, import/binding/read-only tests,
binary parsing, continuous-path failures, worksheet scope/oil/category settings,
synthetic XLSX cell mappings and keyboard navigation. Seven synthetic
reference cases were captured from Aviation's SDK at revision
`107c182c569838db2c36483983e85da43351b831`; the checked-in vectors carry the
source path and exact expected phase values. Regenerate them deliberately with:

```sh
python3 tools/wb_sdk_vectors.py --aviation-root ~/Src/Aviation
```

Offline numerical agreement does not refresh Aviation's retained-source reviews
or establish that a historical weighing reflects current equipment. The device
labels its results as offline planning assessments. Source review, configuration
currency and flight approval remain separate, as in Aviation's web calculator.
