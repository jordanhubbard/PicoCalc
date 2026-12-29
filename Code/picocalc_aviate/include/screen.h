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

enum { AV_INK_DIM, AV_INK_WHITE, AV_INK_AIR, AV_INK_GROUND, AV_INK_WIND, AV_INK_BLUE };
#define AV_DRAW_LINES 96
#define AV_DRAW_LABELS 8
typedef struct {
    av_pixel a, b;
    uint8_t ink;
} av_stroke;
typedef struct {
    av_pixel at;
    uint8_t ink;
    char text[5];
} av_graph_label;
typedef struct {
    uint8_t nlines, nlabels;
    av_pixel top_left, bottom_right;
    av_stroke lines[AV_DRAW_LINES];
    av_graph_label labels[AV_DRAW_LABELS];
} av_drawing;

typedef struct {
    char text[AV_ROWS][AV_COLS + 1];
    uint8_t style[AV_ROWS];
    /* Optional vector overlay; the text contains a terminal equivalent. */
    av_graph graph;
    av_drawing drawing;
} av_screen;

#endif
