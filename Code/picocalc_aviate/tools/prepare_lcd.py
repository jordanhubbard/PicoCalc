#!/usr/bin/env python3
"""Restore Aviate's small extensions to the stock PicoCalc LCD driver."""
from pathlib import Path
import sys

root = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / '.deps/PicoCalc/Code/picocalc_helloworld/lcdspi'
cfile = root / 'lcdspi.c'
hfile = root / 'lcdspi.h'
if not cfile.exists():
    raise SystemExit(f'Missing PicoCalc LCD driver: {cfile}')
source = cfile.read_text()
if 'void lcd_set_colors(' not in source:
    required = ('static int gui_fcolour;', 'static int gui_bcolour;',
                'static short current_x', 'static short gui_font_width')
    if not all(token in source for token in required):
        raise SystemExit('Unsupported LCD driver layout; cannot apply cursor/color extensions')
    source += '''
/* Aviate: character-cell positioning and screen style colors. */
void lcd_set_colors(int foreground, int background) {
    gui_fcolour = foreground;
    gui_bcolour = background;
}

void lcd_set_cursor(int column, int row) {
    if (column < 0) column = 0;
    if (row < 0) row = 0;
    if (column >= s_width) column = s_width - 1;
    if (row >= s_height) row = s_height - 1;
    current_x = column * gui_font_width;
    current_y = row * gui_font_height;
}
'''
    cfile.write_text(source)
header = hfile.read_text()
if 'void lcd_set_colors(' not in header:
    pos = header.rfind('#endif')
    if pos < 0:
        raise SystemExit('LCD header has no guard')
    header = header[:pos] + ('void lcd_set_colors(int foreground, int background);\n'
                             'void lcd_set_cursor(int column, int row);\n\n') + header[pos:]
    hfile.write_text(header)
print(f'LCD extensions ready: {root}')
