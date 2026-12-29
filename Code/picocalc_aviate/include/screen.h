#ifndef AVIATE_SCREEN_H
#define AVIATE_SCREEN_H

#include <stdint.h>

/* The ILI9488 is 320x320 and the stock font is 8x12, so the UI is 40x26. */
#define AV_COLS 40
#define AV_ROWS 26

enum {
    AV_STYLE_NORM = 0,
    AV_STYLE_TITLE = 1,
    AV_STYLE_WARN = 2,
    AV_STYLE_SEL = 3,
    AV_STYLE_DIM = 4,
    AV_STYLE_GOOD = 5,
    AV_STYLE_WB = 6,
    AV_STYLE_WB_SEL = 7
};

typedef struct { int16_t x, y; } av_pixel;
typedef struct {
    uint8_t enabled, nenvelope, npath, has_failure, phase_mask;
    av_pixel envelope[64], path[65], phase[4], failure;
} av_graph;

typedef struct {
    char text[AV_ROWS][AV_COLS + 1];
    uint8_t style[AV_ROWS];
    /* Optional vector overlay; the text contains a terminal equivalent. */
    av_graph graph;
} av_screen;

#endif
