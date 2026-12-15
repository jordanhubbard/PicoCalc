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
it in this folder. The firmware loads every .ACP file here, up to four
aircraft, and still shows a reminder to check the AFM.

The Pico does not run the language model. The model runs on the computer
that builds the pack.
