AVIATE SD FILES

The boot menu lists files from the firmware folder at the root of the
card, and only names that end in lowercase .bin. Copy
image/SD/firmware/picocalc_aviate.bin to firmware/picocalc_aviate.bin.
A short name such as AVIATE.BIN is stored in capitals and is skipped.
The .uf2 in pico1-apps is for the BOOTSEL drive, and this menu skips it.

Copy this folder to the FAT partition so the path is AVIATE/ on the
card. Names must be 8.3, for example AVEX.ACP.

AVEX.ACP is synthetic. It is not a real airplane and it is not approved
performance data. Replace it with a pack you built from your own POH:

  python3 tools/poh_preprocess.py --pdf poh.pdf --pages 5-8 --out N123.ACP

Then rename the file to 8.3 (N123.ACP is already short enough) and put
it in this folder. The firmware loads every .ACP file here, up to eight
aircraft, and still shows a reminder to check the AFM.

The Pico does not run the language model. The model runs on the computer
that builds the pack.

8KCAB.ACP and AA5B.ACP are public-manual TYPE REFERENCES, not tail numbers.
Select with up/down on Home or the Aircraft page. See SOURCES.TXT for
applicability and conditions. Reference takeoff/landing require the fixed
chart weight (1800 / 2400 lb). Cruise requires ISA temperature. Inputs beyond
the reference axes are rejected. W&B awaits aircraft-specific documents.

For later tail-number packs use registration as ident and aircraft type as
name. Omit type_reference or set it false. Keep the generic type packs.

N198JJ.ACP uses the owner's OM-603 Rev A (2004) and 2014 W&B worksheet.
It requires this updated firmware. It includes the normal and aerobatic
CG/loading limits, rear passenger input, and the 1950 lb takeoff/landing
charts. Climb/cruise charts remain 1800 lb and ISA only. The full-oil loading
baseline already includes unusable fuel; do not add these twice.
Seat arms default to annotations supplied in the POH; confirm actual positions.
See SOURCES.TXT for the 1326-to-1340 lb full-oil calculation and source history.
SAVED-AIRCRAFT WEIGHT & BALANCE
Press Esc, then 4 for Aircraft / Your load / Fuel / Results / CG envelope.
Copy private N198JJ.WBP and N74628.WBP offline snapshots into AVIATE/.
These are separate from ACP performance packs. Import them from the existing
Aviation catalog with tools/wb_import.py; see WEIGHT_BALANCE.md in the source.
Left/right changes page; up/down selects a field; digits replace its value.
Enter commits and advances. Loads stay in RAM until power off.
Enter each tank's ramp gallons, taxi burn and trip burn (excluding taxi).
Workbook snapshots instead use takeoff fuel only, after taxi, and mark other
phases and burn checks not assessed. Setup holds oil quantity and any required
actual seat-position arm; normal/acrobatic is 0/1 when supported.
Profiles are offline snapshots. Verify current aircraft records and limits.

Graphical E6B: HDG/GS has a wind triangle; XWIND has a runway compass.
Up/down selects inputs; digits replace; left/right changes function.
Wind is entered FROM; orange arrows show airflow TO. Use the same bearing
reference for all angles. W&B Setup: F/A chooses sourced Forward/Aft seat
arm presets when available; typing a numeric arm enters a manual value.
Select the actual seat position before using the W&B results.
