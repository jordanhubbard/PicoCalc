# Offline Aviation weight & balance

The PicoCalc workspace follows Aviation's **choose a tail → your load → fuel &
mission → results → CG envelope** flow. It uses the same pounds, inches, US
gallons, actual empty moment, station/group limits and phase terminology. The
320×320 display uses the stock 8×12 font with blue navigation, green numeric-fit
status and orange limits/input messages. The envelope is drawn as vectors over
the text screen without a framebuffer. The host terminal uses a text plot.

Open it with **Esc**, then **4** from Aviate. Left/right changes page; up/down
chooses an aircraft or field. Digits replace the selected value. Enter commits
and advances; Esc commits and returns to Aviate. Each tail retains its own load
in RAM until power off. There are no assumed occupant weights or initial fuel
quantities. An occupied crew seat needs an entered positive weight.

Fuel is entered for each tank: ramp gallons, taxi burn and trip burn. Trip burn
excludes taxi. Tank quantities vary linearly during each of the two explicit burn
legs. There is no automatic tank selection, equal split, burn-order search,
mission-rate estimate or reserve assumption. Model sequential tank use as a
different profile/workflow; do not use a simultaneous draw to represent it.
Zero fuel is reported as a separate mass condition and is not another burn leg.

## Import the two actual saved profiles

N198JJ and N74628 live in Aviation's private catalog, not in its Git checkout.
Use an existing local copy of that catalog, or a coherent JSON export containing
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
manifests retain the original three records, their IDs/revisions and the complete
resolved profile. Output files are created with mode 0600. Keep those private
files under ignored `.deps/wb`; only the `.WBP` files are copied to the SD image.
The generic `aviate/wb@1` format used by `aircraft/wb_demo.json` is also accepted
with `--profile`. That example is entirely synthetic.

The importer checks exact tail/configuration/empty-record bindings, matching
datums and the supported `basic-empty-includes-unusable` convention. It carries
the empty moment at binary64 precision without an oil or unusable-fuel
correction. Shared occupant stations become separate seat inputs while retaining
their combined station limit. It refuses missing essential geometry, unsupported
fuel quantity bases, stale bindings, and profiles exceeding device bounds.
Unknown optional phase/station limits remain unknown: they never become passing
limits. Explicit not-applicable phase limits retain that distinction.

## Run and install

```sh
make test
./aviate wb .deps/wb/N198JJ.WBP .deps/wb/N74628.WBP
make firmware
make image
```

The normal host kneeboard also loads those two paths when present. Copy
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
writes five 320×320 PNGs and a contact sheet in `.deps/wb-preview`. It is a
software preview, not a photograph or hardware test. An optional `--font` argument
selects the checked-out PicoCalc `font1.h` when the local dependency is absent.

`aviate wb-calc profile.WBP station-lb... ramp taxi trip...` returns JSON for a
noninteractive assessment. Supply station weights in profile order, followed by
one ramp/taxi/trip triple per tank.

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
binary parsing, continuous-path failures and keyboard navigation. Seven synthetic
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
